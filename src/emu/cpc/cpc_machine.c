/*
 * emu/cpc/cpc_machine.c - The CPC (see cpc_machine.h).
 */
#include "emu/cpc/cpc_machine.h"

#include "core/alloc.h"
#include "core/assert.h"
#include "emu/cpc/cpc_amsdos.h"
#include "fileformat/cpc/fmt_cpc_cdt.h"

#include <string.h>

/* The T-state (mod 4) at which the Gate Array lets the CPU sample /WAIT,
 * and where each kind of cycle samples it (15 §3). */
#define WAIT_PHASE     0u
#define MEMORY_SAMPLE  1u    /* T2 of an opcode fetch, a read, a write */
#define IO_SAMPLE      2u    /* TW of an I/O cycle */
#define ACK_SAMPLE     1u    /* the interrupt acknowledge's */

#define CHAR_TSTATES   4u    /* a character: 1 µs */
#define INK_CHANGE_CHARS 0u  /* the character an ink written changes in, from the next shown */
#define SLICE_TSTATES  CPC_FRAME_TSTATES   /* the CPU's T-states are rebased this often */
#define INT_LOOKAHEAD  256u  /* characters: the interrupt is looked at this often at least */

/* The PAL's eight configurations: the bank at each CPU page. */
static const uint8_t RAM_CONFIGS[8][4] = {
    { 0, 1, 2, 3 }, { 0, 1, 2, 7 }, { 4, 5, 6, 7 }, { 0, 3, 2, 7 },
    { 0, 4, 2, 3 }, { 0, 5, 2, 3 }, { 0, 6, 2, 3 }, { 0, 7, 2, 3 },
};

/* PPI port B's inputs: bits 1-3 the manufacturer (7: Amstrad), bit 4 50
 * Hz, bit 5 no expansion, bit 6 the printer busy (none attached). */
#define PORT_B_FIXED 0x7Eu
#define PORT_B_VSYNC 0x01u
#define PORT_B_TAPE  0x80u
#define PORT_C_MOTOR 0x10u

/* ---- Memory ---------------------------------------------------------------- */

static const uint8_t *upper_rom(const CpcMachine *m)
{
    unsigned rom = m->upper_rom == CPC_UPPER_DOS && m->model->dos_file != NULL ? CPC_ROM_DOS
                                                                                : CPC_ROM_BASIC;
    return m->rom + (size_t)rom * CPC_PAGE_SIZE;
}

bool cpc_machine_page_rom(const CpcMachine *m, unsigned page)
{
    return (page == 0 && !(m->ga.mode_register & CPC_GA_LOWER_OFF)) ||
           (page == 3 && !(m->ga.mode_register & CPC_GA_UPPER_OFF));
}

static void remap(CpcMachine *m)
{
    uint32_t ram_at[Z80_PAGE_COUNT];
    unsigned page;
    for (page = 0; page < 4; page++) {
        uint8_t *ram;
        const uint8_t *read;
        m->bank_at[page] = RAM_CONFIGS[m->ram_config][page];
        ram = cpc_machine_bank(m, m->bank_at[page]);
        read = ram;
        if (cpc_machine_page_rom(m, page)) {
            read = page == 0 ? m->rom + (size_t)CPC_ROM_LOWER * CPC_PAGE_SIZE : upper_rom(m);
        }
        z80_map(&m->z, page, read, ram, true);
        ram_at[page] = m->bank_at[page] * CPC_PAGE_SIZE;
    }
    emu_watches_map(&m->watch, ram_at);
}

/* ---- Video -------------------------------------------------------------------- */

/* Characters after the one shown next until the one in which the Gate Array sees the end of
 * a HSYNC (its interrupt counter steps there), as the CRTC is now; -1 if it makes none. The
 * Gate Array takes the CRTC's HSYNC as it was the character before (the ASICs, types 3 and 4,
 * a character later still), so a HSYNC the CRTC has just ended is seen in the next one. */
static int chars_to_counter_step(const CpcMachine *m)
{
    const CpcCrtc *c = &m->crtc;
    unsigned width = c->regs[3] & 0x0Fu, r0 = c->regs[0], r2 = c->regs[2], start;
    int late = c->type >= 3 ? 1 : 0;
    bool seen_next = late ? m->asic_hsync : c->hsync;   /* what the Gate Array takes next */
    if (m->ga.hsync && !seen_next) {
        return 0;
    }
    if (late && m->asic_hsync && !c->hsync) {
        return 1;
    }
    if (width == 0) {
        width = c->kind->hsync_zero;
    }
    if (c->hsync) {
        return (width > c->hsync_count ? (int)(width - c->hsync_count) : 1) + late;
    }
    if (width == 0 || r2 > r0) {
        return -1;
    }
    start = r2 > c->hcc ? r2 - c->hcc : r0 - c->hcc + 1u + r2;
    return (int)(start + width) + late;
}

/* The character the CRTC points at, read (the Gate Array shows it later). */
static void fetch(CpcMachine *m, CpcFetched *f)
{
    const CpcCrtc *c = &m->crtc;
    f->shown = cpc_crtc_disp(c);
    if (f->shown) {
        unsigned ma = cpc_crtc_ma(c);
        size_t address = ((size_t)(ma & 0x3000u) << 2) | ((size_t)(cpc_crtc_ra(c) & 7u) << 11) |
                         ((size_t)(ma & 0x03FFu) << 1);
        f->bytes[0] = m->ram[address];
        f->bytes[1] = m->ram[address + 1u];
    }
}

/* A character's 16 pixels in `ga`'s colors: black while a sync blanks
 * them, the character fetched the µs before, or the border. */
static void color_char(const CpcMachine *m, const CpcGa *ga, uint8_t pixels[16])
{
    uint16_t blank = cpc_ga_blank(ga);
    unsigned i;
    if (m->fetched.shown) {
        cpc_ga_draw(ga, pixels, m->fetched.bytes[0], m->fetched.bytes[1]);
    } else {
        cpc_ga_fill(pixels, ga->ink[CPC_GA_BORDER]);
    }
    for (i = 0; blank != 0; i++, blank >>= 1) {
        if (blank & 1u) {
            pixels[i] = CPC_COLOR_BLACK;
        }
    }
}

/* Each CRTC type's syncs inside the µs (cpc_ga.h). */
static const CpcGaSyncs SYNCS[CPC_CRTC_TYPES] = {
    { 4, 5, 4, false }, { 5, 6, 5, false }, { 3, 3, 4, false },
    { 0, 0, 0, true },  { 0, 0, 1, true },
};

/* One character (1 µs): the Gate Array's syncs and interrupt; its 16
 * pixels to the monitor, the character fetched the µs before (the Gate
 * Array shows a character 1 µs after the CRTC points at it), black while
 * a sync blanks it; the CRTC's character fetched; the CRTC to the next. */
static void video_char(CpcMachine *m)
{
    CpcCrtc *c = &m->crtc;
    CpcGa *ga = &m->ga;
    uint8_t pixels[16], out[16];
    bool asic = c->type >= 3;
    /* the ASICs (types 3, 4) see HSYNC a µs late, as they show characters */
    cpc_ga_character(ga, asic ? m->asic_hsync : c->hsync, c->vsync, &SYNCS[c->type]);
    m->asic_hsync = c->hsync;
    color_char(m, ga, pixels);
    /* Longshot's 9.1, 9.2.2: the Gate Arrays but the 40489 (type 3) show
     * mode 2 a pixel sooner than the other modes; the 40226 (type 4) all its
     * pixels a pixel sooner than the others (Shaker on AMSpiriT); an ink
     * changes on the same pixel in every mode, but on the 40226 */
    bool mode2_sooner = ga->mode == 2 && c->type != 3;
    if (m->ink_change.pending && m->video_t == m->ink_change.t) {
        /* an ink written in this character: its first half in the colors before */
        CpcGa before = *ga;
        uint8_t old[16];
        unsigned split = (c->type == 3 ? 5u : 8u)      /* the ASIC 40489 a little sooner */
                         + (mode2_sooner && c->type != 4 ? 1u : 0u);
        memcpy(before.ink, m->ink_change.ink, sizeof before.ink);
        color_char(m, &before, old);
        memcpy(pixels, old, split);
        m->ink_change.pending = false;
    }
    {
        unsigned delay = (c->type == 4 ? 0u : 1u) + (mode2_sooner ? 0u : c->type != 3 ? 1u : 0u);
        memcpy(out, m->pixel_carry + 2 - delay, delay);
        memcpy(out + delay, pixels, 16u - delay);
        memcpy(m->pixel_carry, pixels + 14, 2);
    }
    cpc_monitor_output(&m->monitor, out, ga->c_hsync, ga->c_vsync);
    if (asic) {                      /* the ASICs show a character a µs later still */
        m->fetched = m->asic_fetched;
    }
    fetch(m, asic ? &m->asic_fetched : &m->fetched);
    cpc_crtc_step(c);
}

/* The video up to T-state `t`: every character that started before it;
 * then /INT and when to look at it again. */
static void video_to(CpcMachine *m, uint32_t t)
{
    unsigned ahead;
    int step;
    while (m->video_t < t) {
        video_char(m);
        m->video_t += CHAR_TSTATES;
    }
    if (m->monitor.fields != m->picture_fields) {
        m->picture_fields = m->monitor.fields;
        m->picture_at = m->slice_start + m->video_t;
    }
    z80_set_int(&m->z, m->ga.interrupt);
    step = chars_to_counter_step(m);
    ahead = step < 0 || step > (int)INT_LOOKAHEAD ? INT_LOOKAHEAD : (unsigned)step;
    m->int_check = m->video_t + ahead * CHAR_TSTATES + 1u;
    if (m->int_check < m->z.limit) {
        m->z.limit = m->int_check;
    }
}

/* ---- The bus --------------------------------------------------------------------- */

/* Wait states until the cycle's /WAIT sample (`sample` T-states after it
 * starts) falls on the Gate Array's phase. */
CORE_FORCE_INLINE void wait_for_bus(Z80 *z, unsigned sample)
{
    z->t += (WAIT_PHASE - (z->t + sample)) & 3u;
}

/* The ED opcodes that do nothing (SSM's neutral ones). */
static bool ssm_neutral(uint8_t op)
{
    return op <= 0x3Fu || (op >= 0x7Fu && op <= 0x9Fu) || (op >= 0xA4u && op <= 0xA7u) ||
           (op >= 0xACu && op <= 0xAFu) || (op >= 0xB4u && op <= 0xB7u) ||
           (op >= 0xBCu && op <= 0xBFu) || (op >= 0xC0u && op <= 0xFDu);
}

/* An opcode fetched, for SSM: ED LL then ED HH, nothing between. */
static void ssm_fetch(CpcMachine *m, uint8_t op)
{
    if (m->ssm.prefix) {
        m->ssm.prefix = false;
        if (!ssm_neutral(op)) {
            m->ssm.low = false;
        } else if (m->ssm.low) {
            m->ssm.low = false;
            m->ssm.fn(m->ssm.user, (unsigned)op << 8 | m->ssm.code);
        } else {
            m->ssm.low = true;
            m->ssm.code = op;
        }
    } else if (op == 0xEDu) {
        m->ssm.prefix = true;
    } else {
        m->ssm.low = false;
    }
}

static void on_access(void *user, Z80 *z, Z80Access kind, uint16_t address, uint8_t value)
{
    CpcMachine *m = (CpcMachine *)user;
    (void)value;
    if (kind == Z80_ACCESS_INTERNAL) {
        return;
    }
    if (kind == Z80_ACCESS_FETCH && m->ssm.fn != NULL) {
        ssm_fetch(m, z->page[address >> Z80_PAGE_SHIFT].read[address & Z80_PAGE_MASK]);
    }
    if (CORE_UNLIKELY(emu_watches_page(&m->watch, address)) && kind != Z80_ACCESS_FETCH) {
        bool read = kind == Z80_ACCESS_READ;
        emu_watches_memory(&m->watch, address, read ? EMU_WATCH_READ : EMU_WATCH_WRITE,
                           read && cpc_machine_page_rom(m, address >> Z80_PAGE_SHIFT));
    }
    wait_for_bus(z, MEMORY_SAMPLE);
    if (kind == Z80_ACCESS_WRITE) {
        video_to(m, z->t + MEMORY_SAMPLE);
    }
}

static uint8_t on_int_ack(void *user, Z80 *z)
{
    CpcMachine *m = (CpcMachine *)user;
    wait_for_bus(z, ACK_SAMPLE);
    video_to(m, z->t + ACK_SAMPLE);
    cpc_ga_acknowledge(&m->ga);
    z80_set_int(z, false);
    if (CORE_UNLIKELY(m->watch.interrupts)) {
        emu_watches_vector(&m->watch, z80_watches_int_vector(z));
    }
    return 0xFF;
}

/* RST n: a software interrupt watched by its address. */
static void on_rst(void *user, Z80 *z, uint8_t address)
{
    CORE_UNUSED(z);
    emu_watches_vector(&((CpcMachine *)user)->watch, address);
}

/* CAS READ's routine with fast load: the next record on the tape of the sync byte in A
 * (quiet blocks and records of another sync skipped, as the routine skips them), its DE
 * bytes to HL, the tape at the block after it, carry set and the routine's RET done. False
 * (the routine reads the tape itself) if the tape has begun a block or the record is not
 * one the firmware could read whole (a custom loader's, a bad CRC). */
static bool tape_read(CpcMachine *m)
{
    Z80Regs *r = &m->z.r;
    size_t block = m->tape.cursor.block, length, i;
    const uint8_t *bytes;
    uint8_t *data;
    bool ok;
    if (!tape_block_unstarted(&m->tape)) {
        return false;
    }
    for (;; block++) {
        while (tape_block_quiet(&m->tape, block)) {
            block++;
        }
        if (!tape_block_bytes(&m->tape, block, &bytes, &length) || length == 0) {
            return false;
        }
        if (bytes[0] == r->af.b.h) {
            break;
        }
    }
    data = (uint8_t *)core_alloc((size_t)r->de.w + 1u);
    ok = fmt_cpc_cdt_record(bytes, length, r->af.b.h, r->de.w, data);
    for (i = 0; ok && i < r->de.w; i++) {
        cpc_machine_poke(m, (uint16_t)(r->hl.w + i), data[i]);
    }
    core_free(data);
    if (!ok) {
        return false;
    }
    tape_go_to_block(&m->tape, block + 1u, cpc_machine_now(m));
    r->af.b.l = Z80_FLAG_C;
    r->pc.b.l = cpc_machine_peek(m, r->sp.w++);       /* the routine's RET */
    r->pc.b.h = cpc_machine_peek(m, r->sp.w++);
    return true;
}

/* The wait for the motor's speed with fast load: over at once, as when it ends unbroken
 * (BC and A 0, carry and zero set), through its RET. */
static void tape_wait(CpcMachine *m)
{
    Z80Regs *r = &m->z.r;
    r->bc.w = 0;
    r->af.b.h = 0;
    r->af.b.l = Z80_FLAG_C | Z80_FLAG_Z;
    r->pc.b.l = cpc_machine_peek(m, r->sp.w++);
    r->pc.b.h = cpc_machine_peek(m, r->sp.w++);
}

/* A breakpoint stops; with fast load and the lower ROM in, CAS READ's routine loads at once
 * (tape_read) and the motor's wait ends at once (tape_wait). */
static Z80MarkResult on_mark(void *user, Z80 *z)
{
    CpcMachine *m = (CpcMachine *)user;
    if (cpc_machine_breakpoint(m, z->r.pc.w)) {
        return Z80_MARK_STOP;
    }
    if (cpc_machine_page_rom(m, 0)) {
        if (z->r.pc.w == m->model->tape_read) {
            tape_read(m);
        } else if (z->r.pc.w == m->model->tape_wait) {
            tape_wait(m);
        }
    }
    return Z80_MARK_RUN;
}

static bool trap_at(const CpcMachine *m, uint16_t address)
{
    return m->tape_traps && tape_loaded(&m->tape) &&
           (address == m->model->tape_read || address == m->model->tape_wait);
}


static void update_mark(CpcMachine *m, uint16_t address)
{
    z80_set_mark(&m->z, address, cpc_machine_breakpoint(m, address) || trap_at(m, address));
}

/* The fast load's marks, after a change of the tape or of fast load. */
static void update_trap_marks(CpcMachine *m)
{
    update_mark(m, m->model->tape_read);
    update_mark(m, m->model->tape_wait);
}

/* ---- Tape -------------------------------------------------------------------------- */

/* The tape turns while PLAY is down and the motor runs. */
static void tape_turn(CpcMachine *m)
{
    bool turn = m->tape_pressed && m->tape_motor && tape_loaded(&m->tape);
    if (turn && !m->tape.playing) {
        tape_play(&m->tape, cpc_machine_now(m));
    } else if (!turn && m->tape.playing) {
        tape_stop(&m->tape, cpc_machine_now(m));
    }
}

/* The cassette's signal on PPI port B bit 7 (0 without one turning). */
static bool tape_signal(CpcMachine *m)
{
    bool level;
    if (!m->tape.playing) {
        return false;
    }
    level = tape_level(&m->tape, cpc_machine_now(m));
    if (!m->tape.playing) {      /* it ended: PLAY comes up */
        m->tape_pressed = false;
    }
    return level;
}

/* ---- Ports ------------------------------------------------------------------------- */

/* The AY as PPI port C's bits 7-6 (BDIR, BC1) drive it: select a
 * register, write it, or nothing (a read is done when port A is read). */
static void ay_bus(CpcMachine *m)
{
    uint8_t function = (uint8_t)(ppi_output(&m->ppi, 2) >> 6);
    uint8_t data = ppi_output(&m->ppi, 0);
    if (function == 3) {
        ay_select(&m->ay, data);
    } else if (function == 2) {
        ay_write(&m->ay, cpc_machine_now(m), data);
    }
}

/* What the AY drives on PPI port A in a read (BC1 alone), else FFh:
 * register 14 is port A, which reads the keyboard's row. */
static uint8_t ay_data(const CpcMachine *m)
{
    uint8_t c = ppi_output(&m->ppi, 2);
    if ((c >> 6) != 1) {
        return 0xFF;
    }
    if (m->ay.selected == AY_PORT_A) {
        unsigned row = c & 0x0Fu;
        uint8_t keys = row < CPC_KEY_ROWS ? (uint8_t)~m->keys[row] : 0xFFu;
        return (uint8_t)(ay_port_a(&m->ay) & keys);
    }
    return ay_read(&m->ay);
}

static uint8_t read_crtc(CpcMachine *m, uint16_t port)
{
    switch ((port >> 8) & 3u) {
    case 2:
        return cpc_crtc_status(&m->crtc);
    case 3:
        return cpc_crtc_read(&m->crtc);
    default:
        return 0xFF;
    }
}

/* Whether the I/O is an OUTI, OUTD, OTIR or OTDR's (PC past its ED and second opcode). */
static bool block_output(const CpcMachine *m)
{
    uint16_t pc = m->z.r.pc.w;
    uint8_t op = cpc_machine_peek(m, (uint16_t)(pc - 1u));
    return cpc_machine_peek(m, (uint16_t)(pc - 2u)) == 0xEDu && (op & 0xE7u) == 0xA3u;
}

static void write_crtc(CpcMachine *m, uint16_t port, uint8_t value)
{
    switch ((port >> 8) & 3u) {
    case 0:
        cpc_crtc_select(&m->crtc, value);
        break;
    case 1:
        if (block_output(m)) {
            cpc_crtc_write_block(&m->crtc, value);
        } else {
            cpc_crtc_write(&m->crtc, value);
        }
        break;
    default:
        break;
    }
}

static uint8_t read_ppi(CpcMachine *m, uint16_t port)
{
    unsigned which = (port >> 8) & 3u;
    switch (which) {
    case 0:
        return ppi_read(&m->ppi, 0, ay_data(m));
    case 1:
        return ppi_read(&m->ppi, 1,
                            (uint8_t)(PORT_B_FIXED | (m->crtc.vsync ? PORT_B_VSYNC : 0u) |
                                      (tape_signal(m) ? PORT_B_TAPE : 0u)));
    case 2:
        return ppi_read(&m->ppi, 2, 0xFF);
    default:
        return 0xFF;
    }
}

static void write_ppi(CpcMachine *m, uint16_t port, uint8_t value)
{
    ppi_write(&m->ppi, (port >> 8) & 3u, value);
    ay_bus(m);
    m->tape_motor = (ppi_output(&m->ppi, 2) & PORT_C_MOTOR) != 0;
    tape_turn(m);
}

static void write_ga(CpcMachine *m, uint16_t port, uint8_t value)
{
    (void)port;
    if ((value >> 6) == CPC_GA_INK && !m->ink_change.pending) {
        memcpy(m->ink_change.ink, m->ga.ink, sizeof m->ink_change.ink);
        m->ink_change.pending = true;
        m->ink_change.t = m->video_t + INK_CHANGE_CHARS * CHAR_TSTATES;
    }
    if (cpc_ga_write(&m->ga, value) == CPC_GA_MODE) {
        remap(m);
    }
}

static void write_ram_config(CpcMachine *m, uint16_t port, uint8_t value)
{
    (void)port;
    if ((value >> 6) == 3 && (m->model->devices & CPC_DEVICE_RAM_BANKING)) {
        m->ram_config = (uint8_t)(value & 7u);
        remap(m);
    }
}

static void write_upper_rom(CpcMachine *m, uint16_t port, uint8_t value)
{
    (void)port;
    m->upper_rom = value;
    remap(m);
}

static uint8_t read_fdc_status(CpcMachine *m, uint16_t port)
{
    (void)port;
    return disk_upd_read_status(&m->upd, cpc_machine_now(m));
}

static uint8_t read_fdc_data(CpcMachine *m, uint16_t port)
{
    (void)port;
    return disk_upd_read_data(&m->upd, cpc_machine_now(m));
}

static void write_fdc_data(CpcMachine *m, uint16_t port, uint8_t value)
{
    (void)port;
    disk_upd_write_data(&m->upd, value, cpc_machine_now(m));
}

static void write_disk_motor(CpcMachine *m, uint16_t port, uint8_t value)
{
    (void)port;
    disk_upd_set_motor(&m->upd, (value & 1u) != 0, cpc_machine_now(m));
}

/* The devices by the address lines that select them (low): a port
 * reaches those whose `mask` bits equal `value`. */
static const struct Device {
    uint16_t mask, value;
    uint32_t needs;              /* CPC_DEVICE_* the model must have (0: every model) */
    bool     crtc;               /* takes a write when the CRTC does (crtc_takes) */
    uint8_t (*read)(CpcMachine *m, uint16_t port);
    void    (*write)(CpcMachine *m, uint16_t port, uint8_t value);
} DEVICES[] = {
    { 0x4000, 0x0000, 0, true, read_crtc, write_crtc },                    /* BCxxh-BFxxh */
    { 0xC000, 0x4000, 0, false, NULL, write_ga },                          /* 7Fxxh */
    { 0x8000, 0x0000, CPC_DEVICE_RAM_BANKING, false, NULL, write_ram_config },   /* the PAL */
    { 0x2000, 0x0000, 0, false, NULL, write_upper_rom },                   /* DFxxh */
    { 0x0800, 0x0000, 0, false, read_ppi, write_ppi },                     /* F4xxh-F7xxh */
    { 0x0580, 0x0000, CPC_DEVICE_FDC, false, NULL, write_disk_motor },     /* FA7Eh */
    { 0x0581, 0x0100, CPC_DEVICE_FDC, false, read_fdc_status, NULL },      /* FB7Eh */
    { 0x0581, 0x0101, CPC_DEVICE_FDC, false, read_fdc_data, write_fdc_data },   /* FB7Fh */
};

static bool selects(const CpcMachine *m, const struct Device *d, uint16_t port)
{
    return (port & d->mask) == d->value && (d->needs & ~m->model->devices) == 0;
}

/* When the CRTC takes a value written, or gives one read (Longshot's 4.4,
 * 21.3.4): the data is on the bus from the I/O cycle's T2 (before the Gate
 * Array's waits, which are its TW: our core adds them before the cycle),
 * and the CRTC latches it at the next character's start; the ASICs (types 3, 4), clocked a
 * little sooner in the µs, one T-state later. So OUT (C),r reaches types
 * 0-2 in its 3rd µs and the ASICs in its 4th, OUT (n),A every type in its
 * 3rd, OUTI its 5th; IN r,(C) reads the ASICs in its 4th (the other
 * types are read at the bus's sample). */
static uint32_t crtc_takes(const CpcMachine *m, uint32_t cycle_start)
{
    uint32_t t2 = cycle_start + 1u + (m->crtc.type >= 3 ? 1u : 0u);
    return (t2 + CHAR_TSTATES - 1u) & ~(CHAR_TSTATES - 1u);
}

static uint8_t on_in(void *user, Z80 *z, uint16_t port)
{
    CpcMachine *m = (CpcMachine *)user;
    uint32_t start = z->t;
    uint8_t value = 0xFF;
    unsigned i;
    wait_for_bus(z, IO_SAMPLE);
    for (i = 0; i < CORE_ARRAY_COUNT(DEVICES); i++) {
        if (DEVICES[i].read != NULL && selects(m, &DEVICES[i], port)) {
            bool asic = DEVICES[i].crtc && m->crtc.type >= 3;
            video_to(m, asic ? crtc_takes(m, start) : z->t + IO_SAMPLE);
            value &= DEVICES[i].read(m, port);
        }
    }
    video_to(m, z->t + IO_SAMPLE);
    if (CORE_UNLIKELY(m->watch.ports)) {
        emu_watches_port(&m->watch, port, EMU_WATCH_READ);
    }
    return value;
}

static void on_out(void *user, Z80 *z, uint16_t port, uint8_t value)
{
    CpcMachine *m = (CpcMachine *)user;
    uint32_t start = z->t;
    unsigned i;
    wait_for_bus(z, IO_SAMPLE);
    for (i = 0; i < CORE_ARRAY_COUNT(DEVICES); i++) {
        if (DEVICES[i].write != NULL && selects(m, &DEVICES[i], port)) {
            video_to(m, DEVICES[i].crtc ? crtc_takes(m, start) : z->t + IO_SAMPLE);
            DEVICES[i].write(m, port, value);
        }
    }
    video_to(m, z->t + IO_SAMPLE);
    if (CORE_UNLIKELY(m->watch.ports)) {
        emu_watches_port(&m->watch, port, EMU_WATCH_WRITE);
    }
}

/* ---- The scheduler's clock ----------------------------------------------------- */

static EmuTime sched_now(void *user)
{
    return cpc_machine_now((const CpcMachine *)user);
}

static void sched_sooner(void *user, EmuTime when)
{
    CpcMachine *m = (CpcMachine *)user;
    if (when < m->slice_start + m->z.limit) {
        m->z.limit = when > m->slice_start ? (uint32_t)(when - m->slice_start) : 0u;
    }
}

/* ---- Typing ------------------------------------------------------------------------ */

/* Typing's times, in quarters of a frame, quicker than a person's: a key held 2 frames
 * (the firmware scans once a frame; a program reading the keys itself may look less
 * often), up 1, 2 before the same key again; 10 after ENTER (RUN" flushes the keys before
 * its "Press PLAY then any key"). Measured: test_cpc cpc_machine/test_typed_fast,
 * cpc_tape. */
#define TYPE_HOLD    8uLL
#define TYPE_RELEASE 4uLL
#define TYPE_REPEAT  8uLL
#define TYPE_ENTER   40uLL

static bool keys_of(void *machine, char c, int keys[EMU_TYPING_KEYS])
{
    CpcKey first, second;
    CORE_UNUSED(machine);
    if (!cpc_keys_of_char(c, &first, &second)) {
        return false;
    }
    keys[0] = (int)first;
    keys[1] = second != CPC_KEY_COUNT ? (int)second : EMU_TYPING_NO_KEY;
    keys[2] = EMU_TYPING_NO_KEY;
    return true;
}

static void press_key(void *machine, int key, bool down)
{
    cpc_machine_set_key((CpcMachine *)machine, (CpcKey)key, down);
}

void cpc_machine_type(CpcMachine *m, const char *text, EmuTime start, EmuTypedFn done, void *user)
{
    emu_typing_start(&m->typing, text, start, done, user);
}

/* ---- Disks ------------------------------------------------------------------------- */

/* The 6128's drives: its 3" drive, and an FD-1 (the same) once a disk is put in; either a
 * 3.5" drive (two heads, 80 tracks and some) for a disk only one can read. */
static const DiskUpdDrive DRIVES[CPC_DRIVES] = { { 1, 41, true }, { 1, 41, false } };
static const DiskUpdDrive DRIVE_3_5 = { 2, 82, false };
#define DRIVE_3_CYLINDERS 42u   /* the 3" drive's: a disk of more, or of two sides, is 3.5" */

static const DiskFormat *const DISK_FORMATS[] = { &disk_format_dsk };

const DiskFormat *cpc_disk_format_of(const char *name)
{
    return disk_format_of(DISK_FORMATS, CORE_ARRAY_COUNT(DISK_FORMATS), name);
}

void cpc_machine_insert_disk(CpcMachine *m, unsigned drive, Disk *disk)
{
    if (!cpc_machine_has_disks(m)) {
        disk_free(disk);
        return;
    }
    drive %= CPC_DRIVES;
    disk_upd_sync(&m->upd, cpc_machine_now(m));
    disk_upd_set_drive(&m->upd, drive,
                       disk->cylinders > DRIVE_3_CYLINDERS || disk->sides > 1u ? &DRIVE_3_5
                                                                              : &DRIVES[drive]);
    disk_upd_insert(&m->upd, drive, disk);
}

void cpc_machine_eject_disk(CpcMachine *m, unsigned drive)
{
    if (cpc_machine_has_disks(m)) {
        disk_upd_sync(&m->upd, cpc_machine_now(m));
        disk_upd_eject(&m->upd, drive % CPC_DRIVES);
    }
}

/* ---- API ------------------------------------------------------------------------- */

CpcMachine *cpc_machine_create(const CpcModel *model, unsigned crtc_type)
{
    CpcMachine *m = CORE_NEW(CpcMachine);
    Z80Bus bus;
    CORE_ASSERT(model->bank_count <= CPC_MAX_BANKS);
    m->model = model;
    z80_watches_init(&m->watch, &m->z);
    m->rom = (uint8_t *)core_alloc_zero((size_t)CPC_ROMS * CPC_PAGE_SIZE);
    m->ram = (uint8_t *)core_alloc_zero((size_t)CPC_MAX_BANKS * CPC_PAGE_SIZE);
    memset(&bus, 0, sizeof bus);
    bus.user = m;
    bus.access = on_access;
    bus.in = on_in;
    bus.out = on_out;
    bus.int_ack = on_int_ack;
    bus.mark = on_mark;
    z80_init(&m->z, &bus);
    cpc_crtc_init(&m->crtc, crtc_type);
    emu_sched_init(&m->sched, sched_now, sched_sooner, m);
    emu_sound_init(&m->sound, &m->sched, CPC_CPU_HZ);
    ay_init(&m->ay, &m->sound, CPC_AY_HZ, CPC_CPU_HZ, 1);
    ay_set_stereo(&m->ay, 0, AY_ABC);
    {
        EmuTypingTimes times;
        times.hold = TYPE_HOLD * CPC_FRAME_TSTATES / 4u;
        times.release = TYPE_RELEASE * CPC_FRAME_TSTATES / 4u;
        times.repeat = TYPE_REPEAT * CPC_FRAME_TSTATES / 4u;
        times.enter = TYPE_ENTER * CPC_FRAME_TSTATES / 4u;
        emu_typing_init(&m->typing, &m->sched, &times, keys_of, press_key, m);
    }
    disk_upd_init(&m->upd, CPC_CPU_HZ, DRIVES);
    m->tape_traps = true;
    cpc_machine_power_on(m);
    return m;
}

void cpc_machine_destroy(CpcMachine *m)
{
    if (m == NULL) {
        return;
    }
    emu_typing_fini(&m->typing);
    tape_close(&m->tape);
    disk_upd_fini(&m->upd);
    emu_sound_fini(&m->sound);
    emu_watches_fini(&m->watch);
    core_free(m->rom);
    core_free(m->ram);
    core_free(m);
}

static CoreStatus load_rom(CpcMachine *m, unsigned index, const char *name, size_t size,
                           CpcRomReader read, void *user, CoreError *error)
{
    char *data = NULL;
    size_t got = 0;
    CoreStatus status = read(user, name, &data, &got, error);
    if (status == CORE_STATUS_OK && got != size) {
        status = core_error_set(error, CORE_STATUS_PARSE_ERROR, "%s: %zu bytes, not %zu", name,
                                got, size);
    }
    if (status == CORE_STATUS_OK) {
        memcpy(m->rom + (size_t)index * CPC_PAGE_SIZE, data, size);
    }
    core_free(data);
    return status;
}

CoreStatus cpc_machine_load_roms(CpcMachine *m, CpcRomReader read, void *user, CoreError *error)
{
    CoreStatus status = load_rom(m, CPC_ROM_LOWER, m->model->rom_file, 2u * CPC_PAGE_SIZE, read,
                                 user, error);
    if (status == CORE_STATUS_OK && m->model->dos_file != NULL) {
        status = load_rom(m, CPC_ROM_DOS, m->model->dos_file, CPC_PAGE_SIZE, read, user, error);
    }
    return status;
}

void cpc_machine_reset(CpcMachine *m)
{
    z80_reset(&m->z);
    cpc_ga_reset(&m->ga);
    cpc_crtc_reset(&m->crtc);
    ppi_reset(&m->ppi, m->crtc.type == 3);
    ay_reset(&m->ay, cpc_machine_now(m));
    disk_upd_reset(&m->upd, cpc_machine_now(m));
    m->upper_rom = 0;
    m->ram_config = 0;
    m->fetched.shown = false;
    cpc_machine_state_changed(m);
    z80_set_int(&m->z, false);
}

void cpc_machine_state_changed(CpcMachine *m)
{
    remap(m);
    m->tape_motor = (ppi_output(&m->ppi, 2) & PORT_C_MOTOR) != 0;
    tape_turn(m);
}

void cpc_machine_power_on(CpcMachine *m)
{
    memset(m->ram, 0, (size_t)CPC_MAX_BANKS * CPC_PAGE_SIZE);
    memset(m->keys, 0, sizeof m->keys);
    cpc_monitor_reset(&m->monitor);
    m->z.t = 0;
    m->video_t = 0;
    m->int_check = 0;
    m->picture_fields = 0;           /* as the monitor's, reset with it */
    m->picture_at = m->slice_start;
    cpc_machine_reset(m);
}

/* The CPU's T-states rebased once a slice is past, so they never wrap. */
static void rebase(CpcMachine *m)
{
    uint32_t done = m->video_t < m->z.t ? m->video_t : m->z.t;
    done -= done % CHAR_TSTATES;
    if (done < SLICE_TSTATES) {
        return;
    }
    m->slice_start += done;
    m->z.t -= done;
    m->video_t -= done;
    m->int_check = m->int_check > done ? m->int_check - done : 0u;
}

CpcStop cpc_machine_run(CpcMachine *m, EmuTime until)
{
    CpcStop stop = CPC_STOP_TIME;
    emu_watches_rearm(&m->watch);
    while (cpc_machine_now(m) < until) {
        EmuTime end;
        uint32_t limit;
        Z80Stop why;
        emu_sched_run_due(&m->sched, cpc_machine_now(m));
        end = CORE_MIN(until, emu_sched_next(&m->sched));     /* later than now */
        end = CORE_MIN(end, m->slice_start + 2u * SLICE_TSTATES);
        limit = (uint32_t)(end - m->slice_start);
        if (m->int_check > m->z.t) {
            limit = CORE_MIN(limit, m->int_check);
        }
        why = z80_run(&m->z, limit);
        video_to(m, m->z.t);
        if (why != Z80_STOP_LIMIT) {
            stop = why == Z80_STOP_MARK ? CPC_STOP_BREAK
                   : m->watch.hit       ? CPC_STOP_WATCH
                                        : CPC_STOP_REQUEST;
            break;
        }
        rebase(m);
    }
    emu_sound_flush(&m->sound);
    return stop;
}

CpcStop cpc_machine_run_frame(CpcMachine *m)
{
    return cpc_machine_run(m, cpc_machine_now(m) + CPC_FRAME_TSTATES);
}

void cpc_machine_request_stop(CpcMachine *m)
{
    z80_request_stop(&m->z);
}

void cpc_machine_set_key(CpcMachine *m, CpcKey key, bool pressed)
{
    uint8_t bit = (uint8_t)(1u << cpc_key_bit(key));
    if (pressed) {
        m->keys[cpc_key_row(key)] |= bit;
    } else {
        m->keys[cpc_key_row(key)] &= (uint8_t)~bit;
    }
}

void cpc_machine_release_keys(CpcMachine *m)
{
    memset(m->keys, 0, sizeof m->keys);
}

CoreStatus cpc_machine_insert_tape(CpcMachine *m, const uint8_t *data, size_t size,
                                   CoreError *error)
{
    Tape tape;
    CoreStatus status;
    memset(&tape, 0, sizeof tape);
    status = tape_open(&tape, data, size, CPC_CPU_HZ, error);
    if (status != CORE_STATUS_OK) {
        return status;
    }
    if (!tape.is_tzx) {
        tape_close(&tape);
        return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                              "not a CDT (a TZX file): a TAP is the Spectrum's");
    }
    cpc_machine_eject_tape(m);
    m->tape = tape;
    m->tape.mode_48k = false;          /* a Spectrum's 48K stop is not the CPC's */
    m->tape_pressed = true;
    tape_turn(m);
    update_trap_marks(m);
    return CORE_STATUS_OK;
}

void cpc_machine_eject_tape(CpcMachine *m)
{
    if (m->tape.playing) {
        tape_stop(&m->tape, cpc_machine_now(m));
    }
    tape_close(&m->tape);
    m->tape_pressed = false;
    update_trap_marks(m);
}

void cpc_machine_set_tape_traps(CpcMachine *m, bool on)
{
    m->tape_traps = on;
    update_trap_marks(m);
}

void cpc_machine_press_play(CpcMachine *m, bool down)
{
    m->tape_pressed = down && tape_loaded(&m->tape);
    tape_turn(m);
}

/* `program` started as RUN" does once it has loaded it: its bytes at its address (in the
 * 64 KB without banks paged), then MC BOOT PROGRAM's end in the OS. */
static void start_program(CpcMachine *m, const CpcProgram *program)
{
    size_t i;
    cpc_machine_set_paging(m, (uint8_t)(m->ga.mode_register & ~CPC_GA_LOWER_OFF), 0,
                           m->upper_rom);
    for (i = 0; i < program->length; i++) {
        cpc_machine_poke(m, (uint16_t)(program->load + i), program->data[i]);
    }
    m->z.r.hl.w = program->exec;
    m->z.r.bc.w = 0x00FFu;
    m->z.r.pc.w = m->model->start_program;
    m->z.r.iff1 = 0;
    m->z.r.iff2 = 0;
    m->z.r.halted = false;
}

bool cpc_machine_start_disk_program(CpcMachine *m)
{
    CpcProgram program;
    bool ok;
    if (!cpc_machine_has_disks(m)) {
        return false;
    }
    program.data = (uint8_t *)core_alloc(CPC_PROGRAM_MAX);
    ok = cpc_amsdos_read_program(cpc_machine_disk(m, 0), &program);
    if (ok) {
        start_program(m, &program);
    }
    core_free(program.data);
    return ok;
}

bool cpc_machine_start_tape_program(CpcMachine *m)
{
    CpcProgram program;
    size_t after;
    bool ok;
    program.data = (uint8_t *)core_alloc(CPC_PROGRAM_MAX);
    ok = cpc_program_from_tape(&m->tape, &program, &after);
    if (ok) {
        tape_seek(&m->tape, after);
        start_program(m, &program);
    }
    core_free(program.data);
    return ok;
}

void cpc_machine_set_breakpoint(CpcMachine *m, uint16_t address, bool on)
{
    uint8_t bit = (uint8_t)(1u << (address & 7u));
    if (on) {
        m->breaks[address >> 3] |= bit;
    } else {
        m->breaks[address >> 3] &= (uint8_t)~bit;
    }
    update_mark(m, address);
}

void cpc_machine_set_ssm(CpcMachine *m, CpcSsmFn fn, void *user)
{
    m->ssm.fn = fn;
    m->ssm.user = user;
    m->ssm.prefix = m->ssm.low = false;
}

bool cpc_machine_breakpoint(const CpcMachine *m, uint16_t address)
{
    return (m->breaks[address >> 3] >> (address & 7u)) & 1u;
}

void cpc_machine_set_watches(CpcMachine *m, const EmuWatch *watches, unsigned count)
{
    Z80Bus bus = m->z.bus;
    emu_watches_set(&m->watch, watches, count);
    bus.rst = m->watch.interrupts ? on_rst : NULL;    /* nothing per RST without them */
    m->z.bus = bus;
}

bool cpc_machine_watch_hit(const CpcMachine *m, unsigned *index)
{
    return emu_watches_hit(&m->watch, index);
}

void cpc_machine_poke(CpcMachine *m, uint16_t address, uint8_t value)
{
    cpc_machine_bank(m, m->bank_at[address >> Z80_PAGE_SHIFT])[address & Z80_PAGE_MASK] = value;
}

uint8_t cpc_machine_peek_port(CpcMachine *m, uint16_t port)
{
    uint8_t value = 0xFF;
    unsigned i;
    for (i = 0; i < CORE_ARRAY_COUNT(DEVICES); i++) {
        if (DEVICES[i].read != NULL && DEVICES[i].read != read_fdc_data &&
            selects(m, &DEVICES[i], port)) {
            value &= DEVICES[i].read(m, port);
        }
    }
    return value;
}

void cpc_machine_out(CpcMachine *m, uint16_t port, uint8_t value)
{
    unsigned i;
    video_to(m, m->z.t);
    for (i = 0; i < CORE_ARRAY_COUNT(DEVICES); i++) {
        if (DEVICES[i].write != NULL && selects(m, &DEVICES[i], port)) {
            DEVICES[i].write(m, port, value);
        }
    }
}

void cpc_machine_set_paging(CpcMachine *m, uint8_t mode_register, uint8_t ram_config,
                            uint8_t upper_rom_select)
{
    m->ga.mode_register = (uint8_t)(mode_register & 0x0Fu);
    m->ram_config = (m->model->devices & CPC_DEVICE_RAM_BANKING) ? (uint8_t)(ram_config & 7u)
                                                                  : 0u;
    m->upper_rom = upper_rom_select;
    remap(m);
}
