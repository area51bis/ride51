/*
 * emu/pc/pc_kbc.c - The 8042 keyboard controller and an MF2 keyboard.
 */
#include "emu/pc/pc_kbc_internal.h"

#include "core/assert.h"

#include <string.h>

/* Status register (port 64h). */
enum {
    ST_OUTPUT_FULL = 0x01,
    ST_SYSTEM      = 0x04,   /* the system flag of the command byte */
    ST_COMMAND     = 0x08,   /* the last write was to port 64h */
    ST_UNLOCKED    = 0x10,   /* the keyboard is not inhibited */
    ST_AUX         = 0x20    /* the output buffer's byte is the mouse's */
};

/* Command byte. */
enum {
    CB_KBD_IRQ      = 0x01,
    CB_AUX_IRQ      = 0x02,
    CB_SYSTEM       = 0x04,
    CB_KBD_DISABLED = 0x10,
    CB_AUX_DISABLED = 0x20,
    CB_TRANSLATE    = 0x40
};

/* Output port. */
enum {
    OP_RESET = 0x01,   /* low: CPU in reset */
    OP_A20   = 0x02
};

/* Keyboard answers. */
enum { KBD_ACK = 0xFA, KBD_TEST_OK = 0xAA, KBD_ECHO = 0xEE };

static void update_irq(PcKbc *k)
{
    bool full = k->output_full;
    if (k->host.irq1 != NULL) {
        k->host.irq1(k->host.user, full && !k->output_aux && (k->command_byte & CB_KBD_IRQ));
    }
    if (k->host.irq12 != NULL) {
        k->host.irq12(k->host.user, full && k->output_aux && (k->command_byte & CB_AUX_IRQ));
    }
}

static void fill(PcKbc *k, uint8_t value, bool aux)
{
    k->output = value;
    k->output_full = true;
    k->output_aux = aux;
    update_irq(k);
}

static void fill_output(PcKbc *k, uint8_t value)
{
    fill(k, value, false);
}

/* Which device has a byte to send now: 1 the keyboard (first), 2 the
 * mouse, 0 none. */
static unsigned sender(const PcKbc *k)
{
    if (k->output_full) {
        return 0;
    }
    if (k->count > 0 && !(k->command_byte & CB_KBD_DISABLED)) {
        return 1;
    }
    return k->mouse.count > 0 && !(k->command_byte & CB_AUX_DISABLED) ? 2 : 0;
}

/* The devices send their next byte once the buffer is free, a byte time
 * after the last one. */
void pc_kbc_schedule_send(PcKbc *k)
{
    if (sender(k) != 0 && emu_sched_when(k->sched, k->event) == EMU_TIME_NEVER) {
        emu_sched_at(k->sched, k->event, emu_sched_now(k->sched) + k->byte_time);
    }
}

static void schedule_send(PcKbc *k)
{
    pc_kbc_schedule_send(k);
}

static void send(void *user, EmuTime when)
{
    PcKbc *k = (PcKbc *)user;
    CORE_UNUSED(when);
    switch (sender(k)) {
    case 1:
        fill(k, k->queue[k->head], false);
        k->head = (k->head + 1) % PC_KBC_QUEUE;
        k->count--;
        break;
    case 2:
        fill(k, k->mouse.queue[k->mouse.head], true);
        k->mouse.head = (k->mouse.head + 1) % PC_KBC_QUEUE;
        k->mouse.count--;
        break;
    default:
        break;
    }
}

static void queue_byte(PcKbc *k, uint8_t value)
{
    if (k->count < PC_KBC_QUEUE) {
        k->queue[(k->head + k->count) % PC_KBC_QUEUE] = value;
        k->count++;
    }
    schedule_send(k);
}

static void set_output_port(PcKbc *k, uint8_t value)
{
    uint8_t old = k->output_port;
    k->output_port = value;
    if (((old ^ value) & OP_A20) && k->host.a20 != NULL) {
        k->host.a20(k->host.user, (value & OP_A20) != 0);
    }
    if (!(value & OP_RESET) && k->host.reset != NULL) {
        k->output_port |= OP_RESET;   /* the reset is a pulse */
        k->host.reset(k->host.user);
    }
}

void pc_kbc_init(PcKbc *k, EmuSched *sched, uint64_t master_hz, const PcKbcHost *host)
{
    memset(k, 0, sizeof(*k));
    if (host != NULL) {
        k->host = *host;
    }
    k->sched = sched;
    k->byte_time = master_hz / 1000;   /* 11 bits at about 10 kHz */
    k->event = emu_sched_add(sched, "keyboard", send, k);
    pc_mouse_init(k);
    pc_kbc_reset(k);
}

void pc_kbc_reset(PcKbc *k)
{
    k->command_byte = CB_KBD_IRQ | CB_SYSTEM | CB_AUX_DISABLED | CB_TRANSLATE;
    k->output_port = OP_RESET | 0xCC;   /* A20 off; buffers and clock lines idle */
    k->output_full = false;
    k->output_aux = false;
    k->last_was_command = false;
    k->pending = 0;
    k->kbd_pending = 0;
    k->scanning = true;
    k->head = k->count = 0;
    emu_sched_cancel(k->sched, k->event);
    pc_mouse_reset(k);
    update_irq(k);
}

/* A byte written to port 60h for the keyboard. */
static void keyboard_command(PcKbc *k, uint8_t v)
{
    if (k->kbd_pending != 0) {
        k->kbd_pending = 0;   /* the parameter of ED, F0 or F3 */
        queue_byte(k, KBD_ACK);
        return;
    }
    switch (v) {
    case 0xED:   /* LEDs */
    case 0xF0:   /* scan code set */
    case 0xF3:   /* typematic rate */
        k->kbd_pending = v;
        queue_byte(k, KBD_ACK);
        break;
    case 0xEE:
        queue_byte(k, KBD_ECHO);
        break;
    case 0xF2:   /* identify: MF2, translated */
        queue_byte(k, KBD_ACK);
        queue_byte(k, 0xAB);
        queue_byte(k, 0x41);
        break;
    case 0xF4:
        k->scanning = true;
        queue_byte(k, KBD_ACK);
        break;
    case 0xF5:
    case 0xF6:   /* disable, or set defaults */
        k->scanning = v == 0xF6;
        queue_byte(k, KBD_ACK);
        break;
    case 0xFF:   /* reset: the buffer is emptied, then the self-test passes */
        k->count = 0;
        k->scanning = true;
        queue_byte(k, KBD_ACK);
        queue_byte(k, KBD_TEST_OK);
        break;
    default:     /* typematic modes of set 3 and others: acknowledged */
        queue_byte(k, KBD_ACK);
        break;
    }
}

/* The data byte of a controller command. */
static void command_data(PcKbc *k, uint8_t command, uint8_t v)
{
    switch (command) {
    case 0x60:
        k->command_byte = v;
        update_irq(k);
        schedule_send(k);
        break;
    case 0xD1:
        set_output_port(k, v);
        break;
    case 0xD2:
        fill_output(k, v);   /* as if the keyboard had sent it */
        break;
    case 0xD3:
        fill(k, v, true);    /* as if the mouse had sent it */
        break;
    case 0xD4:
        k->command_byte &= (uint8_t)~CB_AUX_DISABLED;   /* writing enables the port */
        pc_mouse_write(k, v);
        break;
    default:
        break;
    }
}

static void controller_command(PcKbc *k, uint8_t v)
{
    switch (v) {
    case 0x20: fill_output(k, k->command_byte); break;
    case 0x60: case 0xD1: case 0xD2: case 0xD3: case 0xD4: k->pending = v; break;
    case 0xA7: k->command_byte |= CB_AUX_DISABLED; break;
    case 0xA8:
        k->command_byte &= (uint8_t)~CB_AUX_DISABLED;
        schedule_send(k);
        break;
    case 0xA9: fill_output(k, 0x00); break;           /* auxiliary interface test passed */
    case 0xAA: fill_output(k, 0x55); break;           /* self-test passed */
    case 0xAB: fill_output(k, 0x00); break;           /* keyboard interface test passed */
    case 0xAD: k->command_byte |= CB_KBD_DISABLED; break;
    case 0xAE:
        k->command_byte &= (uint8_t)~CB_KBD_DISABLED;
        schedule_send(k);
        break;
    case 0xC0: fill_output(k, 0xBF); break;           /* input port: keyboard not locked */
    case 0xD0: fill_output(k, k->output_port); break;
    case 0xDD: set_output_port(k, (uint8_t)(k->output_port & ~OP_A20)); break;
    case 0xDF: set_output_port(k, (uint8_t)(k->output_port | OP_A20)); break;
    default:
        if (v >= 0xF0) {
            /* Pulse the output port bits that are clear in the low nibble;
             * bit 0 is the CPU reset. */
            if (!(v & 0x01)) {
                set_output_port(k, (uint8_t)(k->output_port & ~OP_RESET));
            }
        }
        break;
    }
}

void pc_kbc_write(PcKbc *k, unsigned port, uint8_t v)
{
    if (port == 0x64) {
        k->last_was_command = true;
        k->pending = 0;
        controller_command(k, v);
        return;
    }
    k->last_was_command = false;
    if (k->pending != 0) {
        uint8_t command = k->pending;
        k->pending = 0;
        command_data(k, command, v);
    } else {
        k->command_byte &= (uint8_t)~CB_KBD_DISABLED;   /* writing enables the interface */
        keyboard_command(k, v);
    }
}

uint8_t pc_kbc_read(PcKbc *k, unsigned port, bool take)
{
    if (port == 0x64) {
        return (uint8_t)((k->output_full ? ST_OUTPUT_FULL : 0) |
                         (k->output_full && k->output_aux ? ST_AUX : 0) |
                         (k->command_byte & CB_SYSTEM ? ST_SYSTEM : 0) |
                         (k->last_was_command ? ST_COMMAND : 0) | ST_UNLOCKED);
    }
    if (k->output_full && take) {
        k->output_full = false;
        update_irq(k);
        schedule_send(k);
    }
    return k->output;   /* the last byte stays readable */
}

/* Set 1 make codes by USB HID usage; 0x100: E0h-prefixed; 0: none. */
#define E 0x100
static const uint16_t BY_USAGE[232] = {
    [4] = 0x1E, [5] = 0x30, [6] = 0x2E, [7] = 0x20, [8] = 0x12, [9] = 0x21, [10] = 0x22,
    [11] = 0x23, [12] = 0x17, [13] = 0x24, [14] = 0x25, [15] = 0x26, [16] = 0x32, [17] = 0x31,
    [18] = 0x18, [19] = 0x19, [20] = 0x10, [21] = 0x13, [22] = 0x1F, [23] = 0x14, [24] = 0x16,
    [25] = 0x2F, [26] = 0x11, [27] = 0x2D, [28] = 0x15, [29] = 0x2C,
    [30] = 0x02, [31] = 0x03, [32] = 0x04, [33] = 0x05, [34] = 0x06, [35] = 0x07, [36] = 0x08,
    [37] = 0x09, [38] = 0x0A, [39] = 0x0B,
    [40] = 0x1C, [41] = 0x01, [42] = 0x0E, [43] = 0x0F, [44] = 0x39, [45] = 0x0C, [46] = 0x0D,
    [47] = 0x1A, [48] = 0x1B, [49] = 0x2B, [50] = 0x2B, [51] = 0x27, [52] = 0x28, [53] = 0x29,
    [54] = 0x33, [55] = 0x34, [56] = 0x35, [57] = 0x3A,
    [58] = 0x3B, [59] = 0x3C, [60] = 0x3D, [61] = 0x3E, [62] = 0x3F, [63] = 0x40, [64] = 0x41,
    [65] = 0x42, [66] = 0x43, [67] = 0x44, [68] = 0x57, [69] = 0x58,
    [70] = E | 0x37, [71] = 0x46, [73] = E | 0x52, [74] = E | 0x47, [75] = E | 0x49,
    [76] = E | 0x53, [77] = E | 0x4F, [78] = E | 0x51, [79] = E | 0x4D, [80] = E | 0x4B,
    [81] = E | 0x50, [82] = E | 0x48, [83] = 0x45, [84] = E | 0x35, [85] = 0x37, [86] = 0x4A,
    [87] = 0x4E, [88] = E | 0x1C, [89] = 0x4F, [90] = 0x50, [91] = 0x51, [92] = 0x4B,
    [93] = 0x4C, [94] = 0x4D, [95] = 0x47, [96] = 0x48, [97] = 0x49, [98] = 0x52, [99] = 0x53,
    [100] = 0x56, [101] = E | 0x5D,
    [224] = 0x1D, [225] = 0x2A, [226] = 0x38, [227] = E | 0x5B, [228] = E | 0x1D, [229] = 0x36,
    [230] = E | 0x38, [231] = E | 0x5C,
};
#undef E

bool pc_kbc_host_key(PcKbc *k, unsigned usage, bool down)
{
    static const uint8_t PAUSE[] = { 0xE1, 0x1D, 0x45, 0xE1, 0x9D, 0xC5 };
    uint8_t codes[2];
    size_t n = 0;
    uint16_t code;
    if (usage == 72) {   /* Pause: one sequence when pressed, nothing when released */
        if (down) {
            pc_kbc_keys(k, PAUSE, sizeof(PAUSE));
        }
        return true;
    }
    code = usage < CORE_ARRAY_COUNT(BY_USAGE) ? BY_USAGE[usage] : 0;
    if (code == 0) {
        return false;
    }
    if (code & 0x100) {
        codes[n++] = 0xE0;
    }
    codes[n++] = (uint8_t)((code & 0x7F) | (down ? 0 : 0x80));
    pc_kbc_keys(k, codes, n);
    return true;
}

void pc_kbc_keys(PcKbc *k, const uint8_t *codes, size_t count)
{
    size_t i;
    if (!k->scanning) {
        return;
    }
    for (i = 0; i < count; i++) {
        queue_byte(k, codes[i]);
    }
}
