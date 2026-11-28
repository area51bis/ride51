/*
 * emu/bios/bios_mouse.c - The pointing device BIOS of a PS/2: INT 15h
 * AH=C2h and INT 74h (IRQ 12), with its data in the extended BIOS data
 * area as IBM keeps it.
 *
 * A driver installs a far handler (C207h), enables the device (C200h), and
 * the BIOS calls the handler for each packet the mouse sends, with the
 * packet's status, X and Y bytes and a zero pushed as words (the handler
 * returns far, the BIOS takes them off). Packets are put together a byte
 * per IRQ 12 from port 60h, re-synchronised on the status byte's bit 3.
 *
 * Commands go to the mouse straight (pc_kbc_mouse_command), as a BIOS
 * polling the controller with its interrupts off would send them, so
 * their answers never reach INT 74h.
 *
 * EBDA (1 KB at the top of conventional memory, 40:0Eh): 00h its size in
 * KB; 22h the handler; 26h the next byte's index; 27h bit 7 a handler is
 * installed, bits 0-2 the package size less one; 28h-2Fh the package.
 * Limits: the device is a standard mouse (ID 0); no wheel.
 */
#include "emu/bios/bios_internal.h"

enum {
    EBDA_SIZE_KB = 0x00, EBDA_HANDLER = 0x22, EBDA_INDEX = 0x26, EBDA_FLAGS = 0x27,
    EBDA_PACKAGE = 0x28,
    FLAG_HANDLER = 0x80
};

enum { ERR_FUNCTION = 1, ERR_INPUT = 2, ERR_INTERFACE = 3, ERR_NO_HANDLER = 5 };

static uint32_t ebda(const Bios *b, unsigned offset)
{
    return (uint32_t)bios_bda16(b, BDA_EBDA) * 16u + offset;
}

static uint8_t ebda8(const Bios *b, unsigned offset)
{
    return x86_cpu_peek8(b->cpu, ebda(b, offset));
}

static void set_ebda8(Bios *b, unsigned offset, unsigned value)
{
    x86_cpu_poke8(b->cpu, ebda(b, offset), (uint8_t)value);
}

void bios_mouse_init(Bios *b)
{
    unsigned kb = bios_bda16(b, BDA_MEMORY_KB) - BIOS_EBDA_KB, i;
    bios_set_bda16(b, BDA_MEMORY_KB, kb);
    bios_set_bda16(b, BDA_EBDA, kb * 64u);
    for (i = 0; i < BIOS_EBDA_KB * 1024u; i++) {
        set_ebda8(b, i, 0);
    }
    set_ebda8(b, EBDA_SIZE_KB, BIOS_EBDA_KB);
    set_ebda8(b, EBDA_FLAGS, 2);   /* packages of 3 bytes */
    bios_set_bda16(b, BDA_EQUIPMENT, bios_bda16(b, BDA_EQUIPMENT) | 0x04);   /* pointing device */
    b->mouse_enabled = false;
}

/* ---- INT 74h -------------------------------------------------------------- */

void bios_mouse_interrupt(Bios *b, X86State *s)
{
    uint8_t byte = bios_in(b, 0x60);
    unsigned index = ebda8(b, EBDA_INDEX) & 7, size = (ebda8(b, EBDA_FLAGS) & 7) + 1u;
    bios_set_r16(s, X86_EDX, 0);
    if (index == 0 && size == 3 && !(byte & 0x08)) {
        return;   /* not a status byte: wait for one */
    }
    set_ebda8(b, EBDA_PACKAGE + index, byte);
    if (++index < size) {
        set_ebda8(b, EBDA_INDEX, index);
        return;
    }
    set_ebda8(b, EBDA_INDEX, 0);
    if (b->mouse_enabled && (ebda8(b, EBDA_FLAGS) & FLAG_HANDLER)) {
        bios_set_r16(s, X86_EAX, ebda8(b, EBDA_PACKAGE));
        bios_set_r16(s, X86_EBX, size > 1 ? ebda8(b, EBDA_PACKAGE + 1) : 0);
        bios_set_r16(s, X86_ECX, size > 2 ? ebda8(b, EBDA_PACKAGE + 2) : 0);
        bios_set_r16(s, X86_EDX, 1);   /* the stub calls the handler */
        x86_cpu_load_segment(b->cpu, X86_DS, bios_bda16(b, BDA_EBDA));
    }
}

/* ---- INT 15h AH=C2h --------------------------------------------------------- */

/* A command (and its parameter, if not negative) acknowledged; the answer's
 * other bytes into `extra`. */
static bool command(Bios *b, uint8_t cmd, int param, uint8_t extra[3])
{
    uint8_t answer[4] = { 0, 0, 0, 0 };
    unsigned n = pc_kbc_mouse_command(&b->m->kbc, cmd, answer, 4), i;
    if (n == 0 || answer[0] != 0xFA) {
        return false;
    }
    for (i = 1; i < 4 && extra != NULL; i++) {
        extra[i - 1] = answer[i];
    }
    if (param >= 0) {
        n = pc_kbc_mouse_command(&b->m->kbc, (uint8_t)param, answer, 4);
        return n > 0 && answer[0] == 0xFA;
    }
    return true;
}

/* The controller's command byte with the auxiliary port and IRQ 12 on or
 * off, and IRQ 12 at the PIC. */
static void port_on(Bios *b, bool on)
{
    uint8_t cb;
    bios_out(b, 0x64, 0x20);
    cb = bios_in(b, 0x60);
    cb = on ? (uint8_t)((cb | 0x02) & ~0x20) : (uint8_t)((cb & ~0x02) | 0x20);
    bios_out(b, 0x64, 0x60);
    bios_out(b, 0x60, cb);
    if (on) {
        bios_out(b, 0xA1, bios_in(b, 0xA1) & ~0x10);
        bios_out(b, 0x21, bios_in(b, 0x21) & ~0x04);
    }
}

static BiosResult answer(Bios *b, X86State *s, unsigned error)
{
    bios_set_r8(s, X86_AH, error);
    bios_return_cf(b, s, error != 0);
    return BIOS_DONE;
}

/* C200h: BH=1 enables, 0 disables; the error code. */
static unsigned enable(Bios *b, unsigned bh)
{
    if (bh == 1 && !(ebda8(b, EBDA_FLAGS) & FLAG_HANDLER)) {
        return ERR_NO_HANDLER;
    }
    if (bh > 1) {
        return ERR_INPUT;
    }
    set_ebda8(b, EBDA_INDEX, 0);
    if (!command(b, bh ? 0xF4 : 0xF5, -1, NULL)) {
        return ERR_INTERFACE;
    }
    b->mouse_enabled = bh == 1;
    port_on(b, bh == 1);
    return 0;
}

static BiosResult f_enable(Bios *b, X86State *s)
{
    return answer(b, s, enable(b, bios_r8(s, X86_BH)));
}

static BiosResult f_reset(Bios *b, X86State *s)
{
    uint8_t extra[3];
    b->mouse_enabled = false;
    set_ebda8(b, EBDA_INDEX, 0);
    if (!command(b, 0xFF, -1, extra) || extra[0] != 0xAA) {
        return answer(b, s, ERR_INTERFACE);
    }
    bios_set_r8(s, X86_BH, extra[1]);
    bios_set_r8(s, X86_BL, extra[0]);
    return answer(b, s, 0);
}

static BiosResult f_rate(Bios *b, X86State *s)
{
    static const uint8_t RATES[7] = { 10, 20, 40, 60, 80, 100, 200 };
    unsigned i = bios_r8(s, X86_BH);
    if (i >= sizeof(RATES)) {
        return answer(b, s, ERR_INPUT);
    }
    return answer(b, s, command(b, 0xF3, RATES[i], NULL) ? 0 : ERR_INTERFACE);
}

static BiosResult f_resolution(Bios *b, X86State *s)
{
    unsigned r = bios_r8(s, X86_BH);
    if (r > 3) {
        return answer(b, s, ERR_INPUT);
    }
    return answer(b, s, command(b, 0xE8, (int)r, NULL) ? 0 : ERR_INTERFACE);
}

static BiosResult f_type(Bios *b, X86State *s)
{
    uint8_t extra[3];
    if (!command(b, 0xF2, -1, extra)) {
        return answer(b, s, ERR_INTERFACE);
    }
    bios_set_r8(s, X86_BH, extra[0]);
    return answer(b, s, 0);
}

/* C205h: packages of `size` bytes, the device's defaults, disabled. */
static unsigned initialize(Bios *b, unsigned size)
{
    if (size < 1 || size > 8) {
        return ERR_INPUT;
    }
    set_ebda8(b, EBDA_FLAGS, (ebda8(b, EBDA_FLAGS) & FLAG_HANDLER) | (size - 1));
    set_ebda8(b, EBDA_INDEX, 0);
    b->mouse_enabled = false;
    return command(b, 0xF6, -1, NULL) ? 0 : ERR_INTERFACE;
}

static BiosResult f_initialize(Bios *b, X86State *s)
{
    return answer(b, s, initialize(b, bios_r8(s, X86_BH)));
}

static BiosResult f_extended(Bios *b, X86State *s)
{
    uint8_t extra[3];
    switch (bios_r8(s, X86_BH)) {
    case 0:
        if (!command(b, 0xE9, -1, extra)) {
            return answer(b, s, ERR_INTERFACE);
        }
        bios_set_r8(s, X86_BL, extra[0]);
        bios_set_r8(s, X86_CL, extra[1]);
        bios_set_r8(s, X86_DL, extra[2]);
        return answer(b, s, 0);
    case 1: return answer(b, s, command(b, 0xE6, -1, NULL) ? 0 : ERR_INTERFACE);
    case 2: return answer(b, s, command(b, 0xE7, -1, NULL) ? 0 : ERR_INTERFACE);
    default: return answer(b, s, ERR_INPUT);
    }
}

/* C207h: the far handler (0:0 removes it). */
static void set_handler(Bios *b, uint16_t seg, uint16_t off)
{
    x86_cpu_poke16(b->cpu, ebda(b, EBDA_HANDLER), off);
    x86_cpu_poke16(b->cpu, ebda(b, EBDA_HANDLER + 2), seg);
    set_ebda8(b, EBDA_FLAGS, (ebda8(b, EBDA_FLAGS) & ~FLAG_HANDLER) |
                             (seg != 0 || off != 0 ? FLAG_HANDLER : 0));
}

static BiosResult f_handler(Bios *b, X86State *s)
{
    set_handler(b, s->seg[X86_ES].selector, (uint16_t)bios_r16(s, X86_EBX));
    return answer(b, s, 0);
}

bool bios_mouse_attach(Bios *b, uint16_t seg, uint16_t offset)
{
    if (!(bios_bda16(b, BDA_EQUIPMENT) & 0x04) || initialize(b, 3) != 0) {
        return false;
    }
    set_handler(b, seg, offset);
    return enable(b, 1) == 0;
}

typedef BiosResult (*MouseFn)(Bios *b, X86State *s);

static const MouseFn FUNCTIONS[8] = {
    f_enable, f_reset, f_rate, f_resolution, f_type, f_initialize, f_extended, f_handler,
};

BiosResult bios_int15_mouse(Bios *b, X86State *s)
{
    unsigned al = bios_r8(s, X86_AL);
    if (al >= CORE_ARRAY_COUNT(FUNCTIONS)) {
        return answer(b, s, ERR_FUNCTION);
    }
    return FUNCTIONS[al](b, s);
}
