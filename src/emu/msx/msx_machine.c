/*
 * emu/msx/msx_machine.c - The MSX1 and MSX2 (see msx_machine.h).
 */
#include "emu/msx/msx_machine.h"

#include "core/alloc.h"
#include "core/assert.h"

#include <string.h>

#define IO_OFFSET     1u        /* the T-state of an I/O cycle its device takes the data at */
#define SLICE_TSTATES 0x10000u  /* the CPU's T-states are rebased this often */

/* PPI port C's outputs. */
#define PORT_C_ROW    0x0Fu
#define PORT_C_MOTOR  0x10u     /* low: the motor runs */
#define PORT_C_TAPE   0x20u     /* the tape's output */
#define PORT_C_CLICK  0x80u
#define CLICK_LEVEL   6000      /* of 32767 */

/* The AY's port A: bit 6 the kana's layout (1: JIS, 0: 50-on), bit 7 the
 * tape; its port B's bit 6 chooses the joystick port A reads. */
#define PSG_A_LAYOUT      0x40u
#define PSG_A_TAPE        0x80u
#define PSG_B_JOYSTICK    0x40u
#define PSG_PORT_B        15u
#define PSG_REGISTER_MASK 0x0Fu

/* ---- Memory ---------------------------------------------------------------- */

CORE_INLINE bool expanded(const MsxMachine *m, unsigned slot)
{
    return (m->model->expanded >> slot) & 1u;
}

uint8_t msx_machine_slot_select(const MsxMachine *m)
{
    /* an input after a reset: every page in slot 0, where the BIOS is */
    return (m->ppi.control & PPI_A_INPUT) ? 0u : m->ppi.out[0];
}

/* The CPU's halves from the slots chosen. */
static void remap(MsxMachine *m)
{
    uint8_t select = msx_machine_slot_select(m);
    const MsxSlot *ram = m->slots[m->ram_at >> 2][m->ram_at & 3u];
    uint32_t ram_at[Z80_PAGE_COUNT];
    unsigned half;
    for (half = 0; half < MSX_HALVES; half++) {
        unsigned page = half >> 1, slot = (select >> (2u * page)) & 3u;
        unsigned sub = expanded(m, slot) ? (m->subslot[slot] >> (2u * page)) & 3u : 0u;
        MsxSlot *s = m->slots[slot][sub];
        MsxHalf *h = &m->map[half];
        h->read = s->read[half];
        h->write = s->write[half];
        h->slot = s;
        h->io = s->io[half];
    }
    if (expanded(m, (select >> 6) & 3u)) {
        m->map[MSX_HALVES - 1u].io |= MSX_IO_SUBSLOT;
    }
    for (half = 0; half < MSX_HALVES; half += 2) {
        const MsxHalf *h = &m->map[half];      /* an even half's base is its page's RAM */
        ram_at[half >> 1] = h->slot == ram && h->write != NULL ? (uint32_t)(h->write - m->ram)
                                                               : EMU_NO_RAM;
    }
    emu_watches_map(&m->watch, ram_at);
}

/* The mapper's slot's halves: each page the segment its port chose (the number wraps at the
 * mapper's size). */
static void map_segments(MsxMachine *m)
{
    MsxSlot *s = &m->own[m->ram_at >> 2][m->ram_at & 3u];
    unsigned half;
    for (half = 0; half < MSX_HALVES; half++) {
        uint8_t *page = m->ram + (size_t)(m->mapper[half >> 1] & (m->segments - 1u)) *
                                     MSX_PAGE_SIZE;
        s->read[half] = page;
        s->write[half] = page;
    }
}

/* ---- The VDP ------------------------------------------------------------------ */

/* /INT from the VDP's state (its ports change it, not when F rises next). */
CORE_FORCE_INLINE void update_int(MsxMachine *m)
{
    z80_set_int(&m->z, tms_irq(&m->vdp));
}

/* The CPU's run ends by `when` (its limit lowered). */
static void stop_by(MsxMachine *m, EmuTime when)
{
    if (when < m->slice_start + m->z.limit) {
        m->z.limit = when > m->slice_start ? (uint32_t)(when - m->slice_start) : 0u;
    }
}

/* /INT as the VDP has it now, and the run stopped where it may rise next (after the VDP moved
 * or was read). */
static void follow_vdp(MsxMachine *m)
{
    update_int(m);
    m->flag_at = tms_next_irq(&m->vdp);
    if (m->flag_at > msx_machine_now(m)) {
        stop_by(m, m->flag_at);
    }
}

/* The VDP up to now: the picture drawn, F set. */
static void sync_vdp(MsxMachine *m)
{
    tms_sync(&m->vdp, msx_machine_now(m));
    if (m->vdp.frames != m->picture_frames) {
        m->picture_frames = m->vdp.frames;
        m->picture_at = m->vdp.frame_start / MSX_VDP_TICKS;
    }
    follow_vdp(m);
}

/* ---- The bus --------------------------------------------------------------------- */

/* An access to a half where a device or the secondary slot register is. */
static void device_access(MsxMachine *m, Z80 *z, Z80Access kind, uint16_t address,
                          uint8_t value)
{
    const MsxHalf *half = &m->map[address >> 13];
    Z80Page *page = &z->page[address >> Z80_PAGE_SHIFT];
    EmuTime now = msx_machine_now(m);
    int byte = -1;
    if ((half->io & MSX_IO_SUBSLOT) && address == 0xFFFFu) {
        unsigned slot = msx_machine_slot_select(m) >> 6;
        if (kind == Z80_ACCESS_WRITE) {
            m->subslot[slot] = value;
            remap(m);
            page->write = NULL;          /* the register, not the memory under it */
            return;
        }
        byte = (uint8_t)~m->subslot[slot];
    } else if (kind == Z80_ACCESS_WRITE) {
        if ((half->io & MSX_IO_WRITE) && half->slot->write_io(half->slot->device, address, value,
                                                               now)) {
            remap(m);
            page->write = m->map[address >> 13].write;
        }
        return;
    } else if (half->io & MSX_IO_READ) {
        byte = half->slot->read_io(half->slot->device, address, now);
    }
    if (byte >= 0) {
        m->scratch[address & Z80_PAGE_MASK] = (uint8_t)byte;
        page->read = m->scratch;
    }
}

/* Every access: the M1 wait state; the half's memory put where the core
 * reads and writes it; a device's own. */
static void on_access(void *user, Z80 *z, Z80Access kind, uint16_t address, uint8_t value)
{
    MsxMachine *m = (MsxMachine *)user;
    const MsxHalf *half;
    Z80Page *page;
    if (kind == Z80_ACCESS_INTERNAL) {
        return;
    }
    if (kind == Z80_ACCESS_FETCH) {
        z->t += 1;
    }
    half = &m->map[address >> 13];
    page = &z->page[address >> Z80_PAGE_SHIFT];
    page->read = half->read;
    page->write = half->write;
    if (CORE_UNLIKELY(half->io != 0)) {
        device_access(m, z, kind, address, value);
    }
    if (CORE_UNLIKELY(emu_watches_page(&m->watch, address)) && kind != Z80_ACCESS_FETCH) {
        emu_watches_memory(&m->watch, address,
                           kind == Z80_ACCESS_READ ? EMU_WATCH_READ : EMU_WATCH_WRITE, false);
    }
}

/* The acknowledge is an M1 cycle: its wait state. Nothing drives the bus (RST 38h in IM 0,
 * FFh in IM 2). */
static uint8_t on_int_ack(void *user, Z80 *z)
{
    MsxMachine *m = (MsxMachine *)user;
    z->t += 1;
    if (CORE_UNLIKELY(m->watch.interrupts)) {
        emu_watches_vector(&m->watch, z80_watches_int_vector(z));
    }
    return 0xFF;
}

/* RST n: a software interrupt watched by its address. */
static void on_rst(void *user, Z80 *z, uint8_t address)
{
    CORE_UNUSED(z);
    emu_watches_vector(&((MsxMachine *)user)->watch, address);
}

/* ---- The tape -------------------------------------------------------------------- */

/* The tape turns while it is in and the motor runs. */
static void tape_turn(MsxMachine *m)
{
    bool turn = m->tape_motor && tape_loaded(&m->tape);
    if (turn && !m->tape.playing) {
        tape_play(&m->tape, msx_machine_now(m));
    } else if (!turn && m->tape.playing) {
        tape_stop(&m->tape, msx_machine_now(m));
    }
}

static bool tape_signal(MsxMachine *m)
{
    return m->tape.playing && tape_level(&m->tape, msx_machine_now(m));
}

/* The routine's RET, with carry `error`. */
static void trap_return(MsxMachine *m, bool error)
{
    Z80Regs *r = &m->z.r;
    r->af.b.l = (uint8_t)((r->af.b.l & ~Z80_FLAG_C) | (error ? Z80_FLAG_C : 0u));
    r->pc.b.l = msx_machine_peek(m, r->sp.w++);
    r->pc.b.h = msx_machine_peek(m, r->sp.w++);
}

/* TAPION: the next block of bytes, from the current one if no loader has begun it (nor TAPIN
 * read it). */
static void tapion(MsxMachine *m)
{
    size_t block = m->tape.cursor.block, length;
    const uint8_t *bytes;
    if (!tape_block_unstarted(&m->tape) || (m->tape_reading && block == m->tape_block)) {
        block++;
    }
    while (tape_block_quiet(&m->tape, block)) {
        block++;
    }
    m->tape_reading = tape_block_bytes(&m->tape, block, &bytes, &length);
    if (m->tape_reading) {
        m->tape_block = block;
        m->tape_byte = 0;
        tape_go_to_block(&m->tape, block, msx_machine_now(m));
    }
    trap_return(m, !m->tape_reading);
}

/* TAPIN: the block's next byte in A; after its last, the tape at the next block. */
static void tapin(MsxMachine *m)
{
    const uint8_t *bytes;
    size_t length;
    bool ok = m->tape_reading && tape_block_bytes(&m->tape, m->tape_block, &bytes, &length) &&
              m->tape_byte < length;
    if (ok) {
        m->z.r.af.b.h = bytes[m->tape_byte++];
        if (m->tape_byte == length) {
            tape_go_to_block(&m->tape, m->tape_block + 1u, msx_machine_now(m));
        }
    }
    trap_return(m, !ok);
}

/* The tape made again of its CAS once blocks were saved on it, at its end. */
static void rebuild_tape(MsxMachine *m);

/* TAPOON: a block begins; TAPOUT: its byte in A; TAPOOF: it ends. */
static void tapoon(MsxMachine *m)
{
    msx_tape_rec_block(&m->tape_rec);
    trap_return(m, false);
}

static void tapout(MsxMachine *m)
{
    msx_tape_rec_byte(&m->tape_rec, m->z.r.af.b.h);
    trap_return(m, false);
}

static void tapoof(MsxMachine *m)
{
    rebuild_tape(m);
    trap_return(m, false);
}

/* The BIOS's tape routines fast load answers: reading a tape there, saving on one that takes
 * it. */
static const struct {
    uint16_t address;
    bool     saving;
    void   (*answer)(MsxMachine *m);
} TRAPS[] = {
    { MSX_BIOS_TAPION, false, tapion }, { MSX_BIOS_TAPIN, false, tapin },
    { MSX_BIOS_TAPOON, true, tapoon },  { MSX_BIOS_TAPOUT, true, tapout },
    { MSX_BIOS_TAPOOF, true, tapoof },
};

/* The trap at `address`, or NULL. */
static void (*trap_at(const MsxMachine *m, uint16_t address))(MsxMachine *)
{
    size_t i;
    for (i = 0; m->tape_traps && i < CORE_ARRAY_COUNT(TRAPS); i++) {
        if (TRAPS[i].address == address &&
            (TRAPS[i].saving ? m->tape_recording : tape_loaded(&m->tape))) {
            return TRAPS[i].answer;
        }
    }
    return NULL;
}

static void update_mark(MsxMachine *m, uint16_t address)
{
    z80_set_mark(&m->z, address,
                 msx_machine_breakpoint(m, address) || trap_at(m, address) != NULL);
}

static void update_trap_marks(MsxMachine *m)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(TRAPS); i++) {
        update_mark(m, TRAPS[i].address);
    }
}

/* A breakpoint stops; with fast load and the BIOS in page 0, its tape routines answer at
 * once. */
static Z80MarkResult on_mark(void *user, Z80 *z)
{
    MsxMachine *m = (MsxMachine *)user;
    uint16_t pc = z->r.pc.w;
    void (*answer)(MsxMachine *);
    if (msx_machine_breakpoint(m, pc)) {
        return Z80_MARK_STOP;
    }
    answer = trap_at(m, pc);
    if (answer != NULL && m->map[0].slot == m->slots[m->bios_at / 4u][m->bios_at % 4u]) {
        answer(m);
    }
    return Z80_MARK_RUN;
}

/* ---- Ports ------------------------------------------------------------------------- */

static EmuTime io_now(const MsxMachine *m)
{
    return msx_machine_now(m) + IO_OFFSET;
}

static uint8_t read_vdp(MsxMachine *m, uint8_t port)
{
    uint8_t value = tms_read(&m->vdp, port & 3u, io_now(m));
    follow_vdp(m);
    return value;
}

static void write_vdp(MsxMachine *m, uint8_t port, uint8_t value)
{
    tms_write(&m->vdp, port & 3u, value, io_now(m));
    update_int(m);
}

static void write_psg_register(MsxMachine *m, uint8_t port, uint8_t value)
{
    (void)port;
    ay_select(&m->ay, (uint8_t)(value & PSG_REGISTER_MASK));
}

static void write_psg_data(MsxMachine *m, uint8_t port, uint8_t value)
{
    (void)port;
    ay_write(&m->ay, io_now(m), value);
}

/* The AY's port A: the joystick its port B chooses, the layout, the tape. */
static uint8_t psg_port_a(MsxMachine *m)
{
    unsigned joystick = (ay_reg(&m->ay, PSG_PORT_B) & PSG_B_JOYSTICK) ? 1u : 0u;
    uint8_t in = (uint8_t)((~m->joystick[joystick] & 0x3Fu) |
                           (m->model->kana_50on ? 0u : PSG_A_LAYOUT) |
                           (tape_signal(m) ? PSG_A_TAPE : 0u));
    return (uint8_t)(ay_port_a(&m->ay) & in);
}

static uint8_t read_psg(MsxMachine *m, uint8_t port)
{
    (void)port;
    return m->ay.selected == AY_PORT_A ? psg_port_a(m) : ay_read(&m->ay);
}

/* PPI port B: the keyboard's row port C chooses. */
static uint8_t keyboard_row(const MsxMachine *m)
{
    unsigned row = ppi_output(&m->ppi, 2) & PORT_C_ROW;
    return row < MSX_KEY_ROWS ? (uint8_t)~m->keys[row] : 0xFFu;
}

static uint8_t read_ppi(MsxMachine *m, uint8_t port)
{
    unsigned which = port & 3u;
    if (which == 3) {
        return 0xFF;
    }
    return ppi_read(&m->ppi, which, which == 1 ? keyboard_row(m) : 0xFFu);
}

/* The PPI's outputs: the slots, the tape's motor and output, the click. */
static void ppi_changed(MsxMachine *m, EmuTime when)
{
    bool motor = (ppi_output(&m->ppi, 2) & PORT_C_MOTOR) == 0;
    remap(m);
    if (m->tape_recording && motor) {
        msx_tape_rec_signal(&m->tape_rec, msx_machine_now(m),
                            (ppi_output(&m->ppi, 2) & PORT_C_TAPE) != 0);
    } else if (m->tape_recording && m->tape_motor) {
        msx_tape_rec_stop(&m->tape_rec);
        rebuild_tape(m);
    }
    m->tape_motor = motor;
    tape_turn(m);
    emu_beeper_set(&m->click, when, 0, (ppi_output(&m->ppi, 2) & PORT_C_CLICK) ? CLICK_LEVEL
                                                                               : 0);
}

static void write_ppi(MsxMachine *m, uint8_t port, uint8_t value)
{
    ppi_write(&m->ppi, port & 3u, value);
    ppi_changed(m, io_now(m));
}

/* The MSX2's clock, if the model has it. */
static uint8_t read_rtc(MsxMachine *m, uint8_t port)
{
    return m->model->clock ? rp5c01_read(&m->rtc, port & 1u, io_now(m)) : 0xFFu;
}

static void write_rtc(MsxMachine *m, uint8_t port, uint8_t value)
{
    if (m->model->clock) {
        rp5c01_write(&m->rtc, port & 1u, value, io_now(m));
    }
}

/* The memory mapper's registers, if the model has one: read back with the bits past its
 * segments set. */
static uint8_t read_mapper(MsxMachine *m, uint8_t port)
{
    return m->segments != 0 ? (uint8_t)(m->mapper[port & 3u] | ~(m->segments - 1u)) : 0xFFu;
}

/* MSX-MUSIC's ports: 7Ch the address, 7Dh the data (written only), while it is in. */
static void write_opll(MsxMachine *m, uint8_t port, uint8_t value)
{
    if (m->cart[0].opll || m->cart[1].opll) {
        ym2413_write(&m->opll, io_now(m), port & 1u, value);
    }
}

static void write_mapper(MsxMachine *m, uint8_t port, uint8_t value)
{
    if (m->segments != 0) {
        m->mapper[port & 3u] = value;
        map_segments(m);
        remap(m);
    }
}

/* The devices by port (A7-A0): those whose `mask` bits equal `value` (`mask[1]` on a model
 * with the S-3527's mirrors). */
static const struct Device {
    uint8_t mask[2], value;
    uint8_t (*read)(MsxMachine *m, uint8_t port);
    void    (*write)(MsxMachine *m, uint8_t port, uint8_t value);
} DEVICES[] = {
    { { 0xFE, 0xFE }, 0x7C, NULL, write_opll },              /* 7Ch-7Dh */
    { { 0xFC, 0xF8 }, 0x98, read_vdp, write_vdp },          /* 98h-99h (the V9938's to 9Bh) */
    { { 0xFF, 0xFB }, 0xA0, NULL, write_psg_register },      /* A0h */
    { { 0xFF, 0xFB }, 0xA1, NULL, write_psg_data },          /* A1h */
    { { 0xFF, 0xFB }, 0xA2, read_psg, NULL },                /* A2h */
    { { 0xFC, 0xF8 }, 0xA8, read_ppi, write_ppi },           /* A8h-ABh */
    { { 0xFE, 0xFE }, 0xB4, read_rtc, write_rtc },           /* B4h-B5h */
    { { 0xFC, 0xFC }, 0xFC, read_mapper, write_mapper },     /* FCh-FFh */
};

static uint8_t port_in(MsxMachine *m, uint8_t port, bool effects)
{
    uint8_t value = 0xFF;
    unsigned i, mirrors = m->model->engine;
    for (i = 0; i < CORE_ARRAY_COUNT(DEVICES); i++) {
        if (DEVICES[i].read != NULL && (port & DEVICES[i].mask[mirrors]) == DEVICES[i].value &&
            (effects || DEVICES[i].read != read_vdp)) {
            value &= DEVICES[i].read(m, port);
        }
    }
    return value;
}

static void port_out(MsxMachine *m, uint8_t port, uint8_t value)
{
    unsigned i, mirrors = m->model->engine;
    for (i = 0; i < CORE_ARRAY_COUNT(DEVICES); i++) {
        if (DEVICES[i].write != NULL && (port & DEVICES[i].mask[mirrors]) == DEVICES[i].value) {
            DEVICES[i].write(m, port, value);
        }
    }
}

static uint8_t on_in(void *user, Z80 *z, uint16_t port)
{
    MsxMachine *m = (MsxMachine *)user;
    uint8_t value = port_in(m, (uint8_t)port, true);
    CORE_UNUSED(z);
    if (CORE_UNLIKELY(m->watch.ports)) {
        emu_watches_port(&m->watch, port, EMU_WATCH_READ);
    }
    return value;
}

static void on_out(void *user, Z80 *z, uint16_t port, uint8_t value)
{
    MsxMachine *m = (MsxMachine *)user;
    CORE_UNUSED(z);
    port_out(m, (uint8_t)port, value);
    if (CORE_UNLIKELY(m->watch.ports)) {
        emu_watches_port(&m->watch, port, EMU_WATCH_WRITE);
    }
}

/* ---- The scheduler's clock ----------------------------------------------------- */

static EmuTime sched_now(void *user)
{
    return msx_machine_now((const MsxMachine *)user);
}

static void sched_sooner(void *user, EmuTime when)
{
    stop_by((MsxMachine *)user, when);
}

/* ---- Typing ------------------------------------------------------------------------ */

/* Typing's times, in frames: a key held 4 (the BIOS scans the keyboard every third
 * interrupt: SCNCNT), up 4, 4 before the same key again, 8 after RETURN. Measured: test_msx
 * msx51/test_cartridge. */
#define TYPE_HOLD    4u
#define TYPE_RELEASE 4u
#define TYPE_REPEAT  4u
#define TYPE_ENTER   8u

/* The model's keyboard's keys for c */
static bool keys_of(void *machine, char c, int keys[EMU_TYPING_KEYS])
{
    MsxKey own[MSX_KEYS_OF_CHAR];
    unsigned i;
    if (!msx_keys_of_char(((MsxMachine *)machine)->model->layout, c, own)) {
        return false;
    }
    for (i = 0; i < MSX_KEYS_OF_CHAR; i++) {
        keys[i] = own[i] != MSX_KEY_COUNT ? (int)own[i] : EMU_TYPING_NO_KEY;
    }
    return true;
}

static void press_key(void *machine, int key, bool down)
{
    msx_machine_set_key((MsxMachine *)machine, (MsxKey)key, down);
}

void msx_machine_type(MsxMachine *m, const char *text, EmuTime start, EmuTypedFn done, void *user)
{
    emu_typing_start(&m->typing, text, start, done, user);
}

/* ---- The slots ------------------------------------------------------------------- */

/* The ROMs' total size. */
static size_t rom_size(const MsxModel *model)
{
    size_t size = 0;
    unsigned i;
    for (i = 0; i < model->part_count; i++) {
        if (model->parts[i].kind == MSX_PART_ROM) {     /* the disk's: the interface's own */
            size += (size_t)model->parts[i].pages * MSX_PAGE_SIZE;
        }
    }
    return size;
}

/* The model's parts into the slots' own halves. */
static void fill_slots(MsxMachine *m)
{
    uint8_t *rom = m->rom;
    unsigned i, slot, sub, carts = 0;
    bool bios = false;
    for (slot = 0; slot < 4; slot++) {
        for (sub = 0; sub < 4; sub++) {
            msx_slot_clear(&m->own[slot][sub], m->unmapped);
            m->slots[slot][sub] = &m->own[slot][sub];
        }
    }
    for (i = 0; i < m->model->part_count; i++) {
        const MsxPart *part = &m->model->parts[i];
        MsxSlot *s = &m->own[part->slot][part->sub];
        unsigned page;
        if (part->kind == MSX_PART_ROM && part->page == 0 && !bios) {
            m->bios_at = (uint8_t)(part->slot * 4u + part->sub);   /* the first: the MSX2's
                                                                   * sub-ROM is at 0000h too */
            bios = true;
        } else if (part->kind == MSX_PART_RAM || part->kind == MSX_PART_MAPPER) {
            m->ram_at = (uint8_t)(part->slot * 4u + part->sub);
        }
        if (part->kind == MSX_PART_CARTRIDGE) {
            CORE_ASSERT(carts < MSX_CARTRIDGES);
            m->cart_at[carts++] = (uint8_t)(part->slot * 4u + part->sub);
            continue;
        }
        if (part->kind == MSX_PART_DISK) {
            m->slots[part->slot][part->sub] = &m->disk->slot;
            continue;
        }
        if (part->kind == MSX_PART_MAPPER) {
            m->segments = part->pages;
            continue;                   /* map_segments, at each reset and port write */
        }
        for (page = part->page; page < part->page + (unsigned)part->pages; page++) {
            unsigned half;
            for (half = page * 2u; half < page * 2u + 2u; half++) {
                if (part->kind == MSX_PART_RAM) {
                    uint8_t *block = m->ram + (size_t)half * MSX_HALF_SIZE;
                    s->read[half] = msx_half_base(block, half);
                    s->write[half] = msx_half_base_rw(block, half);
                } else {
                    s->read[half] = msx_half_base(rom, half);
                    rom += MSX_HALF_SIZE;
                }
            }
        }
    }
    CORE_ASSERT(carts == MSX_CARTRIDGES);
}

/* The disk interface closed, its disks with it. */
static void close_disk(MsxMachine *m)
{
    if (m->disk != NULL) {
        msx_disk_if_close(m->disk);
        core_free(m->disk);
        m->disk = NULL;
    }
}

/* ---- API ------------------------------------------------------------------------- */

MsxMachine *msx_machine_create(const MsxModel *model)
{
    MsxMachine *m = CORE_NEW(MsxMachine);
    size_t roms = rom_size(model);
    Z80Bus bus;
    unsigned page, i;
    m->model = model;
    m->ram_size = msx_model_ram_size(model);
    m->memory = (uint8_t *)core_alloc_zero(MSX_HALF_SIZE + roms + m->ram_size + MSX_PAGE_SIZE);
    m->rom = m->memory + MSX_HALF_SIZE;
    m->ram = m->rom + roms;
    memset(m->ram + m->ram_size, 0xFF, MSX_PAGE_SIZE);
    m->unmapped = m->ram + m->ram_size;
    z80_watches_init(&m->watch, &m->z);
    if (model->disk != NULL) {                  /* built in: its ROM loaded with the model's */
        m->disk = CORE_NEW(MsxDiskIf);
        msx_disk_if_open(m->disk, model->disk, NULL, 0, MSX_CPU_HZ, m->unmapped, NULL);
    }
    fill_slots(m);
    memset(&bus, 0, sizeof bus);
    bus.user = m;
    bus.access = on_access;
    bus.in = on_in;
    bus.out = on_out;
    bus.int_ack = on_int_ack;
    bus.mark = on_mark;
    z80_init(&m->z, &bus);
    for (page = 0; page < Z80_PAGE_COUNT; page++) {
        z80_map(&m->z, page, m->unmapped, NULL, true);   /* on_access maps each access */
    }
    tms_init(&m->vdp, model->vdp, MSX_VDP_TICKS);
    emu_sched_init(&m->sched, sched_now, sched_sooner, m);
    emu_sound_init(&m->sound, &m->sched, MSX_CPU_HZ);
    ay_init(&m->ay, &m->sound, MSX_AY_HZ, MSX_CPU_HZ, 1);
    ay_set_stereo(&m->ay, 0, AY_MONO);
    rp5c01_init(&m->rtc, MSX_CPU_HZ);
    emu_beeper_init(&m->click, &m->sound);
    for (i = 0; i < MSX_CARTRIDGES; i++) {
        scc_init(&m->scc[i], &m->sound, MSX_CPU_HZ, MSX_CPU_HZ);
    }
    ym2413_init(&m->opll, &m->sound, MSX_CPU_HZ, MSX_CPU_HZ);
    {
        EmuTypingTimes times;
        EmuTime frame = msx_machine_frame_tstates(m);
        times.hold = TYPE_HOLD * frame;
        times.release = TYPE_RELEASE * frame;
        times.repeat = TYPE_REPEAT * frame;
        times.enter = TYPE_ENTER * frame;
        emu_typing_init(&m->typing, &m->sched, &times, keys_of, press_key, m);
    }
    msx_machine_power_on(m);
    return m;
}

void msx_machine_destroy(MsxMachine *m)
{
    unsigned i;
    if (m == NULL) {
        return;
    }
    emu_typing_fini(&m->typing);
    tape_close(&m->tape);
    msx_tape_rec_fini(&m->tape_rec);
    for (i = 0; i < MSX_CARTRIDGES; i++) {
        msx_cart_close(&m->cart[i]);
    }
    close_disk(m);
    emu_sound_fini(&m->sound);
    emu_watches_fini(&m->watch);
    core_free(m->memory);
    core_free(m);
}

/* ROM `part` read by `read`: its file, or its pages of the dump of the model's ROMs. */
static CoreStatus read_part(const MsxPart *part, MsxRomReader read, void *user, char **data,
                            size_t *size, CoreError *error)
{
    MsxPart whole;
    CoreStatus status = read(user, part, data, size, error);
    if (status != CORE_STATUS_NOT_FOUND || part->dump == NULL) {
        return status;
    }
    whole = *part;
    whole.file = part->dump->file;
    whole.sha1 = part->dump->sha1;
    whole.pages = part->dump->pages;
    whole.dump = NULL;
    status = read(user, &whole, data, size, NULL);
    if (status == CORE_STATUS_OK && *size == (size_t)whole.pages * MSX_PAGE_SIZE) {
        *size = (size_t)part->pages * MSX_PAGE_SIZE;
        memmove(*data, *data + (size_t)part->dump_page * MSX_PAGE_SIZE, *size);
        return CORE_STATUS_OK;
    }
    if (status == CORE_STATUS_OK) {
        core_free(*data);
        *data = NULL;
    }
    return core_error_set(error, CORE_STATUS_NOT_FOUND, "%s (nor %s, the whole dump): %s",
                          part->file, whole.file, error != NULL ? error->message : "");
}

CoreStatus msx_machine_load_roms(MsxMachine *m, MsxRomReader read, void *user, CoreError *error)
{
    uint8_t *rom = m->rom;
    unsigned i;
    for (i = 0; i < m->model->part_count; i++) {
        const MsxPart *part = &m->model->parts[i];
        size_t size = (size_t)part->pages * MSX_PAGE_SIZE, got = 0;
        char *data = NULL;
        uint8_t *to = part->kind == MSX_PART_DISK ? m->disk->rom : rom;
        CoreStatus status;
        if (part->kind != MSX_PART_ROM && part->kind != MSX_PART_DISK) {
            continue;
        }
        status = read_part(part, read, user, &data, &got, error);
        if (status == CORE_STATUS_OK &&
            !msx_rom_check(part, m->model->name, (const uint8_t *)data, got, error)) {
            status = error != NULL ? error->code : CORE_STATUS_PARSE_ERROR;
        }
        if (status == CORE_STATUS_OK) {
            memcpy(to, data, size);
        }
        core_free(data);
        if (status != CORE_STATUS_OK) {
            return status;
        }
        rom += to == rom ? size : 0u;
    }
    return CORE_STATUS_OK;
}

void msx_machine_reset(MsxMachine *m)
{
    EmuTime now = msx_machine_now(m);
    unsigned i;
    z80_reset(&m->z);
    tms_reset(&m->vdp, now);
    ppi_reset(&m->ppi, false);
    ay_reset(&m->ay, now);
    memset(m->subslot, 0, sizeof m->subslot);
    for (i = 0; i < 4; i++) {
        m->mapper[i] = (uint8_t)(3u - i);
    }
    if (m->segments != 0) {
        map_segments(m);
    }
    rp5c01_reset(&m->rtc, now);
    ym2413_reset(&m->opll, now);
    for (i = 0; i < MSX_CARTRIDGES; i++) {
        scc_reset(&m->scc[i], now);
        if (m->cart[i].memory != NULL) {
            msx_cart_reset(&m->cart[i]);
        }
    }
    if (m->disk != NULL) {
        msx_disk_if_reset(m->disk, now);
    }
    ppi_changed(m, now);
    sync_vdp(m);
}

void msx_machine_power_on(MsxMachine *m)
{
    memset(m->ram, 0, m->ram_size);
    memset(m->vdp.vram, 0, sizeof m->vdp.vram);
    memset(m->keys, 0, sizeof m->keys);
    memset(m->joystick, 0, sizeof m->joystick);
    m->picture_frames = m->vdp.frames;
    m->picture_at = msx_machine_now(m);
    msx_machine_reset(m);
}

void msx_machine_set_clock(MsxMachine *m, int64_t local_seconds)
{
    rp5c01_set_time(&m->rtc, local_seconds, msx_machine_now(m));
}

/* The CPU's T-states rebased once a slice is past, so they never wrap. */
static void rebase(MsxMachine *m)
{
    uint32_t done = m->z.t;
    if (done < SLICE_TSTATES) {
        return;
    }
    m->slice_start += done;
    m->z.t = 0;
}

MsxStop msx_machine_run(MsxMachine *m, EmuTime until)
{
    MsxStop stop = MSX_STOP_TIME;
    emu_watches_rearm(&m->watch);
    while (msx_machine_now(m) < until) {
        EmuTime now, end;
        Z80Stop why;
        emu_sched_run_due(&m->sched, msx_machine_now(m));
        now = msx_machine_now(m);
        end = CORE_MIN(until, emu_sched_next(&m->sched));     /* later than now */
        if (m->flag_at > now) {
            end = CORE_MIN(end, m->flag_at);
        }
        end = CORE_MIN(end, m->slice_start + 2u * SLICE_TSTATES);
        why = z80_run(&m->z, (uint32_t)(end - m->slice_start));
        sync_vdp(m);
        if (why != Z80_STOP_LIMIT) {
            stop = why == Z80_STOP_MARK ? MSX_STOP_BREAK
                   : m->watch.hit       ? MSX_STOP_WATCH
                                        : MSX_STOP_REQUEST;
            break;
        }
        rebase(m);
    }
    emu_sound_flush(&m->sound);
    return stop;
}

MsxStop msx_machine_run_frame(MsxMachine *m)
{
    return msx_machine_run(m, msx_machine_now(m) + msx_machine_frame_tstates(m));
}

void msx_machine_request_stop(MsxMachine *m)
{
    z80_request_stop(&m->z);
}

void msx_machine_set_key(MsxMachine *m, MsxKey key, bool pressed)
{
    uint8_t bit = (uint8_t)(1u << msx_key_bit(key));
    if (pressed) {
        m->keys[msx_key_row(key)] |= bit;
    } else {
        m->keys[msx_key_row(key)] &= (uint8_t)~bit;
    }
}

void msx_machine_release_keys(MsxMachine *m)
{
    memset(m->keys, 0, sizeof m->keys);
}

void msx_machine_set_joystick(MsxMachine *m, unsigned port, uint8_t pressed)
{
    m->joystick[port % 2u] = pressed;
}

/* Cartridge slot `index` emptied: its cartridge closed, or the disk interface. */
static void empty_slot(MsxMachine *m, unsigned index)
{
    unsigned at = m->cart_at[index];
    m->slots[at / 4u][at % 4u] = &m->own[at / 4u][at % 4u];
    msx_cart_close(&m->cart[index]);
    if (index == MSX_DISK_SLOT && msx_machine_disk_in_slot(m)) {
        close_disk(m);
    }
    remap(m);
}

/* What cartridge slot `index` holds now. */
static void fill_slot(MsxMachine *m, unsigned index, MsxSlot *slot)
{
    unsigned at = m->cart_at[index];
    m->slots[at / 4u][at % 4u] = slot;
    remap(m);
}

void msx_machine_insert_cartridge(MsxMachine *m, unsigned index, MsxCart *cart)
{
    index %= MSX_CARTRIDGES;
    empty_slot(m, index);
    m->cart[index] = *cart;
    memset(cart, 0, sizeof *cart);
    m->cart[index].slot.device = &m->cart[index];
    m->cart[index].scc = &m->scc[index];
    scc_reset(&m->scc[index], msx_machine_now(m));
    ym2413_reset(&m->opll, msx_machine_now(m));
    fill_slot(m, index, &m->cart[index].slot);
}

void msx_machine_eject_cartridge(MsxMachine *m, unsigned index)
{
    index %= MSX_CARTRIDGES;
    if (index != MSX_DISK_SLOT || !msx_machine_disk_in_slot(m)) {
        empty_slot(m, index);
    }
}

CoreStatus msx_machine_plug_disk(MsxMachine *m, const uint8_t *rom, size_t size,
                                 CoreError *error)
{
    MsxDiskIf *disk;
    if (m->model->disk != NULL) {
        return core_error_set(error, CORE_STATUS_INVALID_ARGUMENT,
                              "the %s has its own disk drive", m->model->name);
    }
    disk = CORE_NEW(MsxDiskIf);
    if (msx_disk_if_open(disk, &msx_disk_nms1200, rom, size, MSX_CPU_HZ, m->unmapped, error) !=
        CORE_STATUS_OK) {
        core_free(disk);
        return error != NULL ? error->code : CORE_STATUS_PARSE_ERROR;
    }
    empty_slot(m, MSX_DISK_SLOT);
    m->disk = disk;
    msx_disk_if_reset(disk, msx_machine_now(m));
    fill_slot(m, MSX_DISK_SLOT, &disk->slot);
    return CORE_STATUS_OK;
}

void msx_machine_unplug_disk(MsxMachine *m)
{
    if (msx_machine_disk_in_slot(m)) {
        empty_slot(m, MSX_DISK_SLOT);
    }
}

bool msx_machine_insert_disk(MsxMachine *m, unsigned drive, Disk *disk)
{
    return m->disk != NULL && msx_disk_if_insert(m->disk, drive, disk, msx_machine_now(m));
}

void msx_machine_eject_disk(MsxMachine *m, unsigned drive)
{
    if (m->disk != NULL) {
        msx_disk_if_eject(m->disk, drive, msx_machine_now(m));
    }
}

void msx_machine_set_breakpoint(MsxMachine *m, uint16_t address, bool on)
{
    uint8_t bit = (uint8_t)(1u << (address & 7u));
    if (on) {
        m->breaks[address >> 3] |= bit;
    } else {
        m->breaks[address >> 3] &= (uint8_t)~bit;
    }
    update_mark(m, address);
}

void msx_machine_set_watches(MsxMachine *m, const EmuWatch *watches, unsigned count)
{
    Z80Bus bus = m->z.bus;
    emu_watches_set(&m->watch, watches, count);
    bus.rst = m->watch.interrupts ? on_rst : NULL;    /* nothing per RST without them */
    m->z.bus = bus;
}

bool msx_machine_watch_hit(const MsxMachine *m, unsigned *index)
{
    return emu_watches_hit(&m->watch, index);
}

bool msx_machine_breakpoint(const MsxMachine *m, uint16_t address)
{
    return (m->breaks[address >> 3] >> (address & 7u)) & 1u;
}

void msx_machine_poke(MsxMachine *m, uint16_t address, uint8_t value)
{
    uint8_t *write = m->map[address >> 13].write;
    if (write != NULL) {
        write[address & (MSX_PAGE_SIZE - 1u)] = value;
    }
}

uint8_t msx_machine_peek_port(MsxMachine *m, uint16_t port)
{
    return port_in(m, (uint8_t)port, false);
}

void msx_machine_out(MsxMachine *m, uint16_t port, uint8_t value)
{
    port_out(m, (uint8_t)port, value);
}

/* ---- The tape ------------------------------------------------------------------------- */

CoreStatus msx_machine_insert_tape(MsxMachine *m, const uint8_t *data, size_t size,
                                   CoreError *error)
{
    uint8_t *tzx = NULL;
    size_t tzx_size = 0;
    CoreStatus status = CORE_STATUS_OK;
    Tape tape;
    bool cas = msx_cas_is(data, size);
    memset(&tape, 0, sizeof tape);
    if (size == 0) {                   /* a blank tape */
        msx_machine_eject_tape(m);
        m->tape_recording = true;
        msx_tape_rec_init(&m->tape_rec, NULL, 0);
        update_trap_marks(m);
        return CORE_STATUS_OK;
    }
    if (cas) {
        status = msx_cas_to_tzx(data, size, &tzx, &tzx_size, error);
    }
    if (status == CORE_STATUS_OK) {
        status = tape_open(&tape, cas ? tzx : data, cas ? tzx_size : size, MSX_CPU_HZ, error);
    }
    core_free(tzx);
    if (status == CORE_STATUS_OK && !tape.is_tzx) {
        tape_close(&tape);
        status = core_error_set(error, CORE_STATUS_PARSE_ERROR,
                                "a Spectrum's TAP file, not an MSX tape");
    }
    if (status != CORE_STATUS_OK) {
        return status;
    }
    msx_machine_eject_tape(m);
    m->tape = tape;
    m->tape.mode_48k = false;          /* a Spectrum's 48K stop is not the MSX's */
    if (cas) {
        m->tape_recording = true;
        msx_tape_rec_init(&m->tape_rec, data, size);
        m->tape_built = size;
    }
    tape_turn(m);
    update_trap_marks(m);
    return CORE_STATUS_OK;
}

static void rebuild_tape(MsxMachine *m)
{
    uint8_t *tzx = NULL;
    size_t size = 0;
    Tape tape;
    if (m->tape_rec.size == m->tape_built) {
        return;
    }
    m->tape_built = m->tape_rec.size;
    memset(&tape, 0, sizeof tape);
    if (msx_cas_to_tzx(m->tape_rec.cas, m->tape_rec.size, &tzx, &size, NULL) ==
            CORE_STATUS_OK &&
        tape_open(&tape, tzx, size, MSX_CPU_HZ, NULL) == CORE_STATUS_OK) {
        if (m->tape.playing) {
            tape_stop(&m->tape, msx_machine_now(m));
        }
        tape_close(&m->tape);
        m->tape = tape;
        m->tape.mode_48k = false;
        tape_seek(&m->tape, m->tape.block_count);
        m->tape_reading = false;
        tape_turn(m);
        update_trap_marks(m);
    }
    core_free(tzx);
}

void msx_machine_eject_tape(MsxMachine *m)
{
    if (m->tape.playing) {
        tape_stop(&m->tape, msx_machine_now(m));
    }
    tape_close(&m->tape);
    memset(&m->tape, 0, sizeof m->tape);
    m->tape_reading = false;
    msx_tape_rec_fini(&m->tape_rec);
    m->tape_recording = false;
    m->tape_built = 0;
    update_trap_marks(m);
}

void msx_machine_move_tape(MsxMachine *to, MsxMachine *from)
{
    if (from->tape.playing) {
        tape_stop(&from->tape, msx_machine_now(from));
    }
    msx_machine_eject_tape(to);
    to->tape = from->tape;
    memset(&from->tape, 0, sizeof from->tape);
    from->tape_reading = false;
    to->tape_recording = from->tape_recording;
    to->tape_rec = from->tape_rec;
    to->tape_built = from->tape_built;
    memset(&from->tape_rec, 0, sizeof from->tape_rec);
    from->tape_recording = false;
    if (tape_loaded(&to->tape)) {
        tape_seek(&to->tape, to->tape.cursor.block);   /* its time is the old machine's */
    }
    tape_turn(to);
    update_trap_marks(to);
}

void msx_machine_seek_tape(MsxMachine *m, size_t block)
{
    if (!tape_loaded(&m->tape)) {
        return;
    }
    tape_seek(&m->tape, block);
    m->tape_reading = false;
    tape_turn(m);
}

void msx_machine_rewind_tape(MsxMachine *m)
{
    msx_machine_seek_tape(m, 0);
}

void msx_machine_set_tape_traps(MsxMachine *m, bool on)
{
    m->tape_traps = on;
    update_trap_marks(m);
}

/* The next block of bytes from `block`, quiet ones skipped; its index, or the blocks'
 * count. */
static size_t bytes_block(const Tape *tape, size_t block, const uint8_t **bytes,
                          size_t *length)
{
    for (; block < tape->block_count; block++) {
        if (!tape_block_quiet(tape, block)) {
            return tape_block_bytes(tape, block, bytes, length) ? block : tape->block_count;
        }
    }
    return tape->block_count;
}

MsxTapeFile msx_machine_tape_file(const MsxMachine *m, char *name)
{
    const uint8_t *bytes;
    size_t length;
    if (!tape_loaded(&m->tape) ||
        bytes_block(&m->tape, m->tape.cursor.block, &bytes, &length) >= m->tape.block_count) {
        return MSX_TAPE_NONE;
    }
    return msx_tape_file(bytes, length, name);
}

/* A binary file's data block: first and last addresses, entry, then the bytes. */
#define BINARY_FIELDS   6u
#define PROGRAM_LOWEST  0x8000u     /* BLOAD's RAM: pages 2 and 3 */
#define PROGRAM_STACK   0xF380u     /* below the BIOS's variables */

bool msx_machine_start_tape_program(MsxMachine *m)
{
    const uint8_t *header, *data;
    size_t header_length, length, at, after;
    unsigned first, last, entry, address;
    Z80Regs *r = &m->z.r;
    unsigned bios = m->bios_at / 4u, ram = m->ram_at / 4u;
    if (!tape_loaded(&m->tape)) {
        return false;
    }
    at = bytes_block(&m->tape, m->tape.cursor.block, &header, &header_length);
    if (at >= m->tape.block_count ||
        msx_tape_file(header, header_length, NULL) != MSX_TAPE_BINARY) {
        return false;
    }
    after = bytes_block(&m->tape, at + 1u, &data, &length);
    if (after >= m->tape.block_count || length < BINARY_FIELDS) {
        return false;
    }
    first = data[0] | (unsigned)data[1] << 8;
    last = data[2] | (unsigned)data[3] << 8;
    entry = data[4] | (unsigned)data[5] << 8;
    if (first < PROGRAM_LOWEST || last < first || length - BINARY_FIELDS < last - first + 1u) {
        return false;
    }
    msx_machine_out(m, 0xAB, 0x82);   /* the PPI as the BIOS sets it: A and C out, B in */
    msx_machine_out(m, 0xA8, (uint8_t)(bios | bios << 2 | ram << 4 | ram << 6));
    if (expanded(m, ram)) {
        m->subslot[ram] = (uint8_t)((m->subslot[ram] & 0x0Fu) | (m->ram_at % 4u) * 0x50u);
    }
    if (expanded(m, bios)) {
        m->subslot[bios] = (uint8_t)((m->subslot[bios] & 0xF0u) | (m->bios_at % 4u) * 0x05u);
    }
    remap(m);
    for (address = first; address <= last; address++) {
        msx_machine_poke(m, (uint16_t)address, data[BINARY_FIELDS + address - first]);
    }
    tape_go_to_block(&m->tape, after + 1u, msx_machine_now(m));
    m->tape_reading = false;
    r->sp.w = PROGRAM_STACK;
    r->pc.w = (uint16_t)entry;
    r->iff1 = r->iff2 = 1;
    r->im = 1;
    r->halted = false;
    return true;
}
