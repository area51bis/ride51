/*
 * emu/atari/atari_machine.c - An Atari 8-bit computer (see atari_machine.h).
 */
#include "emu/atari/atari_machine.h"

#include "core/alloc.h"
#include "emu/atari/atari_xex.h"

#include <string.h>

#define SLICE_CYCLES 0x10000u     /* the CPU's cycles are rebased this often ... */
#define REBASE_KEEP  0x400u       /* ... but for these, more than an instruction */
#define IO_PAGE      26u          /* D000h-D7FFh */
#define PIA_PORTB    1u
#define GTIA_TRIG_CART 3u          /* TRIG3 on the XL/XE: a cartridge's ROM (none: low) */
#define CART_PAGE    16u          /* 8000h: a cartridge's first page */
#define RD5_PAGE     4u           /* A000h in its pages */
#define IRQ_POKEY    0u           /* the CPU's IRQ sources */
#define IRQ_PIA      1u
#define PIA_STICKS   2u           /* joysticks on the PIA's port: 2 (XL/XE), 4 (400/800) */
#define SIOV         0xE459u      /* the OS's SIO vector */
#define XEX_RETURN   0x0100u      /* where a program's INITAD returns to (a trap) */
#define DCB          0x0300u      /* SIO's device control block */
#define BOOT_DEVICE  0x31u        /* the OS's boot: D1 */
#define CASSETTE     0x60u        /* the program recorder's device id */
#define RECORD_MAX   (ATARI_DISK_FRAME_MAX + 1u)

/* ---- Time ------------------------------------------------------------------------ */

/* An absolute cycle as the CPU counts it (M6502_NEVER for EMU_TIME_NEVER, 0 if past). */
static uint32_t cpu_cycle(const AtariMachine *m, EmuTime cycle)
{
    if (cycle == EMU_TIME_NEVER) {
        return M6502_NEVER;
    }
    return cycle <= m->slice_start ? 0u : (uint32_t)CORE_MIN(cycle - m->slice_start,
                                                             (EmuTime)M6502_NEVER - 1u);
}

/* ---- The CPU's map --------------------------------------------------------------- */

/* What a page holds as the map is made: its read side (NULL: open) and write side (NULL: lost). */
typedef struct Side {
    const uint8_t *read;
    uint8_t       *write;
} Side;

/* The map's state for one remap: PORTB's choices, worked out once. */
typedef struct MapState {
    bool           xl;
    bool           os;           /* the OS ROM on */
    bool           self_test;    /* the self-test on (XL/XE, OS on) */
    uint8_t       *bank;         /* what the CPU sees at 4000h-7FFFh (XL/XE) */
    const uint8_t *left;         /* A000h-BFFFh's ROM, or NULL */
} MapState;

static Side side(const uint8_t *read, uint8_t *write)
{
    Side s;
    s.read = read;
    s.write = write;
    return s;
}

/* The RAM at `address`, or nothing past the model's RAM (the 400/800's). */
static Side ram_side(AtariMachine *m, uint16_t address)
{
    uint8_t *ram = address < m->model->ram_kb * 1024u ? m->ram + address : NULL;
    return side(ram, ram);
}

static Side area_ram(AtariMachine *m, const MapState *st, uint16_t address)
{
    CORE_UNUSED(st);
    return ram_side(m, address);
}

/* 4000h-7FFFh: the bank (XL/XE), the self-test at 5000h-57FFh. */
static Side area_bank(AtariMachine *m, const MapState *st, uint16_t address)
{
    if (!st->xl) {
        return ram_side(m, address);
    }
    if (address == 0x5000u && st->self_test) {
        return side(m->roms.os + 0x1000u, NULL);
    }
    return side(st->bank + (address - 0x4000u), st->bank + (address - 0x4000u));
}

/* A000h-BFFFh: BASIC or the game when on, else the RAM. */
static Side area_left(AtariMachine *m, const MapState *st, uint16_t address)
{
    return st->left != NULL ? side(st->left + (address - 0xA000u), NULL) : ram_side(m, address);
}

/* C000h-CFFFh: the XL's OS or its RAM; open on the 400/800. */
static Side area_c000(AtariMachine *m, const MapState *st, uint16_t address)
{
    if (!st->xl) {
        return side(NULL, NULL);
    }
    return st->os ? side(m->roms.os + (address - 0xC000u), NULL) : ram_side(m, address);
}

/* D800h-FFFFh: the OS, or (XL/XE, OS off) the RAM. */
static Side area_os(AtariMachine *m, const MapState *st, uint16_t address)
{
    return st->os ? side(m->roms.os + (address - 0xC000u), NULL) : ram_side(m, address);
}

/* The areas by page (2 KB): 0000h, 4000h, 8000h RAM, A000h, C000h, D000h I/O, D800h. */
typedef Side (*AreaFn)(AtariMachine *m, const MapState *st, uint16_t address);
enum { AR_RAM, AR_BANK, AR_LEFT, AR_C000, AR_IO, AR_OS };
static const uint8_t AREA_OF[M6502_PAGE_COUNT] = {
    AR_RAM,  AR_RAM,  AR_RAM,  AR_RAM,  AR_RAM,  AR_RAM,  AR_RAM,  AR_RAM,
    AR_BANK, AR_BANK, AR_BANK, AR_BANK, AR_BANK, AR_BANK, AR_BANK, AR_BANK,
    AR_RAM,  AR_RAM,  AR_RAM,  AR_RAM,  AR_LEFT, AR_LEFT, AR_LEFT, AR_LEFT,
    AR_C000, AR_C000, AR_IO,   AR_OS,   AR_OS,   AR_OS,   AR_OS,   AR_OS,
};
static const AreaFn AREAS[] = { area_ram, area_bank, area_left, area_c000, NULL, area_os };

/* 4000h-7FFFh's memory: the main RAM or the extended bank PORTB chooses. */
static uint8_t *bank_area(AtariMachine *m, bool extended)
{
    unsigned bank = (m->portb & ATARI_PORTB_BANK) >> 2;
    return extended && m->model->banks != 0u ? m->ext + bank * ATARI_BANK_SIZE
                                             : m->ram + 0x4000u;
}

/* What A000h-BFFFh shows on the XL/XE: BASIC, the XEGS's game, or the RAM (NULL). */
static const uint8_t *left_rom(const AtariMachine *m)
{
    if (m->model->basic && !(m->portb & ATARI_PORTB_BASIC)) {
        return m->roms.basic;
    }
    return m->model->game && !(m->portb & ATARI_PORTB_GAME) ? m->roms.game : NULL;
}

/* What the cartridge shows at 8000h-BFFFh (a right slot's kind only in the 800's). */
static void cart_pages(const AtariMachine *m, int32_t pages[ATARI_CART_PAGES])
{
    unsigned i;
    atari_cart_pages(&m->cart, pages);
    for (i = 0; m->cart.type != NULL && m->cart.type->right && !m->model->right_slot
                && i < ATARI_CART_PAGES; i++) {
        pages[i] = ATARI_CART_OFF;
    }
}

/* Whether the cartridge switches its banks by accesses of page `page` (Bounty Bob's). */
static bool hot_page(const AtariMachine *m, unsigned page)
{
    return page >= CART_PAGE && page < CART_PAGE + ATARI_CART_PAGES
           && (atari_cart_hot(&m->cart) >> (page - CART_PAGE) & 1u);
}

/* Page `page`'s sides given to the CPU, but where watched memory is or the cartridge's
 * accesses switch its banks (the bus then). */
static void map(AtariMachine *m, unsigned page, const uint8_t *read, uint8_t *write)
{
    bool bus = emu_watches_watched(&m->watch, page) || hot_page(m, page);
    m->page_read[page] = read;
    m->page_write[page] = write;
    m6502_map(&m->cpu, page, bus ? NULL : read, bus ? NULL : write);
}

/* The pages as the model and PORTB say (22 §1), a cartridge over them; I/O through the bus. */
static void remap(AtariMachine *m)
{
    MapState st;
    unsigned page;
    uint8_t antic_off;
    int32_t cart[ATARI_CART_PAGES];
    st.xl = m->model->family == ATARI_XL;
    st.os = !st.xl || (m->portb & ATARI_PORTB_OS);
    st.self_test = st.xl && st.os && !(m->portb & ATARI_PORTB_SELF_TEST);
    st.bank = bank_area(m, st.xl && !(m->portb & ATARI_PORTB_CPU_EXT));
    st.left = st.xl ? left_rom(m) : NULL;
    cart_pages(m, cart);
    for (page = 0; page < M6502_PAGE_COUNT; page++) {
        uint16_t address = (uint16_t)(page * M6502_PAGE_SIZE);
        int32_t at = page >= CART_PAGE && page < CART_PAGE + ATARI_CART_PAGES
                         ? cart[page - CART_PAGE] : ATARI_CART_OFF;
        Side sd;
        if (AREA_OF[page] == AR_IO) {
            map(m, page, NULL, NULL);
            continue;
        }
        sd = at == ATARI_CART_OFF    ? AREAS[AREA_OF[page]](m, &st, address)
             : at == ATARI_CART_FILL ? side(m->fill, NULL)
                                     : side(m->cart.rom + at, NULL);
        map(m, page, sd.read, sd.write != NULL ? sd.write : m->nowhere);
    }
    if (st.xl) {                                       /* RD5 */
        m->gtia.trig[GTIA_TRIG_CART] = cart[RD5_PAGE] != ATARI_CART_OFF ? 1u : 0u;
    }
    antic_off = m->model->antic_banks ? ATARI_PORTB_ANTIC_EXT : ATARI_PORTB_CPU_EXT;
    m->antic_bank = bank_area(m, st.xl && !(m->portb & antic_off));
    m->antic.bank = st.xl && m->antic_bank != st.bank ? m->antic_bank : NULL;
}

/* PORTB as the PIA drives it now: the map follows a change (the XL/XE's). */
static void follow_portb(AtariMachine *m)
{
    uint8_t portb = pia_port_out(&m->pia, PIA_PORT_B);
    if (m->model->family == ATARI_XL && portb != m->portb) {
        m->portb = portb;
        remap(m);
    }
}

/* ---- I/O ------------------------------------------------------------------------- */

/* The PIA's pins: port A joysticks 1 and 2; port B joysticks 3 and 4 (400/800) or pulled up. */
static uint8_t pia_pins(const AtariMachine *m, unsigned reg)
{
    unsigned port = (reg >> 1) & 1u;
    if (port == PIA_PORT_B && m->model->family == ATARI_XL) {
        return 0xFFu;
    }
    return (uint8_t)((m->sticks[port * 2u] & 0x0Fu) | (m->sticks[port * 2u + 1u] << 4));
}

/* ANTIC run through the CPU's current cycle (its DMA comes before the CPU's access). */
static void antic_catch_up(AtariMachine *m)
{
    atari_antic_run(&m->antic, atari_machine_now(m) + 1u);
}

/* The CPU's next cycle ANTIC may hold or decides at. */
static void follow_antic(AtariMachine *m)
{
    m->cpu.halt_at = cpu_cycle(m, atari_antic_next_hold(&m->antic, atari_machine_now(m)));
}

static uint8_t antic_io_read(AtariMachine *m, uint16_t address)
{
    antic_catch_up(m);
    return atari_antic_read(&m->antic, (uint8_t)address, atari_machine_now(m));
}

static void antic_io_write(AtariMachine *m, uint16_t address, uint8_t value)
{
    antic_catch_up(m);
    atari_antic_write(&m->antic, (uint8_t)address, value, atari_machine_now(m));
    follow_antic(m);
}

/* GTIA's color clocks from a write's cycle to its effect, by register (22 §4): HPOS 5,
 * SIZE and GRAF 3 (Altirra's; Acid800's player resizing). */
static const uint8_t GTIA_DELAY[32] = {
    5, 5, 5, 5, 5, 5, 5, 5, 3, 3, 3, 3, 3, 3, 3, 3,
    3, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2, 0, 0, 0, 0,
};

static uint32_t gtia_clock(AtariMachine *m)
{
    antic_catch_up(m);
    return atari_antic_clock(&m->antic, atari_machine_now(m));
}

static uint8_t gtia_io_read(AtariMachine *m, uint16_t address)
{
    atari_gtia_draw(&m->gtia, gtia_clock(m));
    return atari_gtia_read(&m->gtia, (uint8_t)address);
}

static void gtia_io_write(AtariMachine *m, uint16_t address, uint8_t value)
{
    uint8_t reg = address & 0x1Fu;
    atari_gtia_write(&m->gtia, reg, value, gtia_clock(m) + GTIA_DELAY[reg]);
}

/* POKEY's /IRQ given to the CPU: low now, or from when it falls. */
/* POKEY's IRQ given to the CPU ahead; asked again where its foresight ends (two-tone). */
static void follow_pokey(AtariMachine *m)
{
    m6502_set_irq(&m->cpu, IRQ_POKEY, cpu_cycle(m, pokey_irq_at(&m->pokey)));
    emu_sched_at(&m->sched, m->pokey_event, pokey_irq_known_until(&m->pokey));
}

static void pokey_due(void *user, EmuTime when)
{
    AtariMachine *m = (AtariMachine *)user;
    pokey_run(&m->pokey, when);
    follow_pokey(m);
}

static uint8_t pokey_io_read(AtariMachine *m, uint16_t address)
{
    uint8_t value = pokey_read(&m->pokey, (uint8_t)address, atari_machine_now(m));
    follow_pokey(m);
    return value;
}

static void pokey_io_write(AtariMachine *m, uint16_t address, uint8_t value)
{
    pokey_write(&m->pokey, (uint8_t)address, value, atari_machine_now(m));
    follow_pokey(m);
}

static uint8_t open_read(AtariMachine *m, uint16_t address)
{
    CORE_UNUSED(address);
    return m->cpu.data;
}

static void open_write(AtariMachine *m, uint16_t address, uint8_t value)
{
    CORE_UNUSED(m);
    CORE_UNUSED(address);
    CORE_UNUSED(value);
}

/* The PIA's register at `address`: A0 chooses the port (RS1), A1 the control register (RS0):
 * D300h PORTA, D301h PORTB, D302h PACTL, D303h PBCTL. */
static unsigned pia_reg(uint16_t address)
{
    return ((address & 1u) << 1) | ((address >> 1) & 1u);
}

/* The PIA's /IRQA and /IRQB, wired together to the CPU's /IRQ. */
static void follow_pia(AtariMachine *m)
{
    bool low = pia_irq(&m->pia, PIA_PORT_A) || pia_irq(&m->pia, PIA_PORT_B);
    m6502_set_irq(&m->cpu, IRQ_PIA, low ? m->cpu.t : M6502_NEVER);
}

static uint8_t pia_io_read(AtariMachine *m, uint16_t address)
{
    unsigned reg = pia_reg(address);
    uint8_t value = pia_read(&m->pia, reg, pia_pins(m, reg), atari_machine_now(m));
    follow_pia(m);
    return value;
}

/* The serial bus's next byte for POKEY, when it has come. */
/* The devices' next byte's start bit (EMU_TIME_NEVER: none). */
static EmuTime sio_start(const AtariMachine *m)
{
    EmuTime end = atari_sio_next(&m->sio);
    return end != EMU_TIME_NEVER ? end - m->sio.byte_cycles : EMU_TIME_NEVER;
}

static void follow_sio(AtariMachine *m)
{
    emu_sched_at(&m->sched, m->sio_event, sio_start(m));
}

/* The devices' bytes to POKEY's input from their start bits. */
static void sio_due(void *user, EmuTime when)
{
    AtariMachine *m = (AtariMachine *)user;
    while (sio_start(m) <= when) {
        EmuTime start = sio_start(m);
        pokey_serial_frame(&m->pokey, atari_sio_take(&m->sio), start, m->sio.bit_cycles);
    }
    follow_pokey(m);
    follow_sio(m);
}

/* ---- The program recorder ---- */

/* The tape turning while PLAY is down and the motor on; its next step foreseen. */
static void follow_tape(AtariMachine *m)
{
    EmuTime now = atari_machine_now(m);
    if (m->tape_loaded && m->tape_pressed && m->motor) {
        atari_cas_play(&m->tape, now);
    } else {
        atari_cas_stop(&m->tape, now);
    }
    emu_sched_at(&m->sched, m->tape_event, atari_cas_next(&m->tape));
}

/* The tape's steps due: the line to POKEY, its bytes whole. */
static void tape_due(void *user, EmuTime when)
{
    AtariMachine *m = (AtariMachine *)user;
    while (atari_cas_next(&m->tape) <= when) {
        EmuTime at = atari_cas_next(&m->tape);
        int byte = atari_cas_step(&m->tape);
        pokey_set_serial_line(&m->pokey, m->tape.level, at);
        if (byte >= 0) {
            pokey_serial_in(&m->pokey, (uint8_t)byte, at);
        }
    }
    follow_pokey(m);
    emu_sched_at(&m->sched, m->tape_event, atari_cas_next(&m->tape));
}

/* POKEY's serial output: to the bus, and onto the tape while it records. */
static void pokey_serial_out(void *user, uint8_t byte, EmuTime at)
{
    AtariMachine *m = (AtariMachine *)user;
    atari_sio_byte(&m->sio, byte, at);
    follow_sio(m);
    if (m->tape_recording && m->tape.playing) {
        atari_cas_record_byte(&m->tape, byte, at);
    }
}

static void pia_io_write(AtariMachine *m, uint16_t address, uint8_t value)
{
    EmuTime now = atari_machine_now(m);
    pia_write(&m->pia, pia_reg(address), value, now);
    follow_pia(m);
    follow_portb(m);
    atari_sio_command_line(&m->sio, !pia_c2_out(&m->pia, PIA_PORT_B, now), now);  /* CB2 */
    follow_sio(m);
    if (m->motor != !pia_c2_out(&m->pia, PIA_PORT_A, now)) {                        /* CA2 */
        m->motor = !m->motor;
        follow_tape(m);
    }
}

/* The cartridge's control area: its banks switched by the access. */
static uint8_t cart_io_read(AtariMachine *m, uint16_t address)
{
    uint8_t value = atari_cart_read(&m->cart, (uint8_t)address, m->cpu.data);
    if (atari_cart_access(&m->cart, (uint8_t)address, 0, false)) {
        remap(m);
    }
    return value;
}

static void cart_io_write(AtariMachine *m, uint16_t address, uint8_t value)
{
    if (atari_cart_access(&m->cart, (uint8_t)address, value, true)) {
        remap(m);
    }
}

/* The chips by address bits 8-10: GTIA, the parallel bus, POKEY, the PIA, ANTIC, the
 * cartridge's control, nothing. */
typedef uint8_t (*IoRead)(AtariMachine *m, uint16_t address);
typedef void (*IoWrite)(AtariMachine *m, uint16_t address, uint8_t value);
static const IoRead IO_READ[8] = {
    gtia_io_read, open_read, pokey_io_read, pia_io_read, antic_io_read, cart_io_read,
    open_read, open_read,
};
static const IoWrite IO_WRITE[8] = {
    gtia_io_write, open_write, pokey_io_write, pia_io_write, antic_io_write, cart_io_write,
    open_write, open_write,
};

/* A memory access the CPU makes through the bus: its banks switched if the cartridge's. */
static void cart_touch(AtariMachine *m, unsigned page, uint16_t address)
{
    if (hot_page(m, page) && atari_cart_touch(&m->cart, address)) {
        remap(m);
    }
}

/* An access the CPU's map does not make: I/O, an open area, a watched page, a cartridge's
 * page whose accesses switch its banks. */
static uint8_t bus_read(AtariMachine *m, uint16_t address)
{
    unsigned page = address >> M6502_PAGE_SHIFT;
    const uint8_t *read = m->page_read[page];
    uint8_t value;
    if (page == IO_PAGE) {
        return IO_READ[(address >> 8) & 7u](m, address);
    }
    value = read != NULL ? read[address & M6502_PAGE_MASK] : m->cpu.data;  /* NULL: open */
    cart_touch(m, page, address);
    return value;
}

static void bus_write(AtariMachine *m, uint16_t address, uint8_t value)
{
    unsigned page = address >> M6502_PAGE_SHIFT;
    if (page == IO_PAGE) {
        IO_WRITE[(address >> 8) & 7u](m, address, value);
        return;
    }
    m->page_write[page][address & M6502_PAGE_MASK] = value;
    cart_touch(m, page, address);
}

/* Whether the access at `address` reaches the RAM's own byte there. */
static bool reaches_ram(const AtariMachine *m, uint16_t address, bool write)
{
    unsigned page = address >> M6502_PAGE_SHIFT;
    const uint8_t *sd = write ? m->page_write[page] : m->page_read[page];
    return sd == m->ram + page * M6502_PAGE_SIZE;
}

/* A page holding watched memory: the access watched, then made as the map has it. */
static CORE_NOINLINE uint8_t watched_read(AtariMachine *m, M6502 *c, uint16_t address)
{
    m6502_watches_access(&m->watch, c, address, EMU_WATCH_READ, !reaches_ram(m, address, false));
    return bus_read(m, address);
}

static CORE_NOINLINE void watched_write(AtariMachine *m, M6502 *c, uint16_t address,
                                        uint8_t value)
{
    m6502_watches_access(&m->watch, c, address, EMU_WATCH_WRITE, !reaches_ram(m, address, true));
    bus_write(m, address, value);
}

static uint8_t on_read(void *user, M6502 *c, uint16_t address)
{
    AtariMachine *m = (AtariMachine *)user;
    if (CORE_UNLIKELY(emu_watches_page(&m->watch, address))) {
        return watched_read(m, c, address);
    }
    return bus_read(m, address);
}

static void on_write(void *user, M6502 *c, uint16_t address, uint8_t value)
{
    AtariMachine *m = (AtariMachine *)user;
    if (CORE_UNLIKELY(emu_watches_page(&m->watch, address))) {
        watched_write(m, c, address, value);
    } else {
        bus_write(m, address, value);
    }
}

/* An interrupt taken, watched by its vector. */
static void on_interrupt(void *user, M6502 *c, uint16_t vector)
{
    CORE_UNUSED(c);
    emu_watches_vector(&((AtariMachine *)user)->watch, vector);
}

/* HALT (ANTIC's DMA) and RDY (WSYNC): the CPU's cycle waits while ANTIC holds it. */
static void on_halt(void *user, M6502 *c, uint16_t address)
{
    AtariMachine *m = (AtariMachine *)user;
    CORE_UNUSED(address);
    for (;;) {
        antic_catch_up(m);
        if (!atari_antic_holds(&m->antic, atari_machine_now(m), c->halt_write)) {
            break;
        }
        c->t++;
    }
    follow_antic(m);
}

/* ANTIC's side of the bus: the CPU's /NMI, its data bus. */
static void antic_nmi(void *user, EmuTime at)
{
    AtariMachine *m = (AtariMachine *)user;
    m6502_nmi(&m->cpu, cpu_cycle(m, at));
}

static void antic_cancel_nmi(void *user)
{
    m6502_cancel_nmi(&((AtariMachine *)user)->cpu);
}

/* ---- Traps: fast load, a program loaded ------------------------------------------- */

static uint16_t peek_word(const AtariMachine *m, uint16_t address)
{
    return (uint16_t)(atari_machine_peek(m, address)
                      | atari_machine_peek(m, (uint16_t)(address + 1u)) << 8);
}

static void poke_word(AtariMachine *m, uint16_t address, uint16_t value)
{
    atari_machine_poke(m, address, (uint8_t)value);
    atari_machine_poke(m, (uint16_t)(address + 1u), (uint8_t)(value >> 8));
}

static bool breakpoint_at(const AtariMachine *m, uint16_t address)
{
    return (m->breaks[address >> 3] >> (address & 7u)) & 1u;
}

/* Whether the CPU stops at `address` for the machine: a breakpoint, SIOV while fast load or
 * a program waits, the program's return while its INITADs are called. */
static void update_mark(AtariMachine *m, uint16_t address)
{
    m6502_set_mark(&m->cpu, address,
                   breakpoint_at(m, address)
                       || (address == m->sio_entry && (m->fast_load || m->xex != NULL))
                       || (address == XEX_RETURN && m->xex_loading));
}

static void update_marks(AtariMachine *m)
{
    update_mark(m, m->sio_entry);
    update_mark(m, XEX_RETURN);
}

/* The OS ROM on at SIOV (the XL/XE's PORTB). */
static bool os_on(const AtariMachine *m)
{
    return m->model->family != ATARI_XL || (m->portb & ATARI_PORTB_OS);
}

/* SIO returns with `status` (in Y and DSTATS, N set from it). */
static void sio_return(AtariMachine *m, uint8_t status)
{
    M6502Regs *r = &m->cpu.r;
    uint16_t back;
    atari_machine_poke(m, DCB + 3u, status);
    r->y = status;
    r->p = (uint8_t)((r->p & ~(M6502_FLAG_N | M6502_FLAG_Z)) | (status & 0x80u ? M6502_FLAG_N : 0)
                     | (status == 0 ? M6502_FLAG_Z : 0));
    back = (uint16_t)(m->ram[0x100u | (uint8_t)(r->s + 1u)]
                      | m->ram[0x100u | (uint8_t)(r->s + 2u)] << 8);
    r->s = (uint8_t)(r->s + 2u);
    r->pc = (uint16_t)(back + 1u);
}

/* The program recorder's call: a record read (its checksum checked) or written. */
static uint8_t cassette_call(AtariMachine *m, uint8_t command, uint8_t *data, unsigned length,
                             bool write)
{
    uint8_t record[RECORD_MAX];
    size_t size;
    EmuTime now = atari_machine_now(m);
    if (write) {
        memcpy(record, data, length);
        record[length] = atari_sio_checksum(data, length);
        atari_cas_write_record(&m->tape, record, length + 1u, now);
        follow_tape(m);
        return ATARI_SIO_OK;
    }
    if (command != 'R'
        || !atari_cas_read_record(&m->tape, record, sizeof record, &size, now)) {
        return ATARI_SIO_TIMEOUT;
    }
    follow_tape(m);
    memcpy(data, record, CORE_MIN(size, length));
    return size == length + 1u && atari_sio_checksum(record, length) == record[length]
               ? ATARI_SIO_OK : ATARI_SIO_CHECKSUM;
}

/* The call SIOV is given (the DCB), done at once if it is for a device of ours. */
static bool fast_sio(AtariMachine *m)
{
    uint8_t data[ATARI_DISK_FRAME_MAX], status, device;
    uint16_t buffer = peek_word(m, DCB + 4u), length = peek_word(m, DCB + 8u), i;
    bool write = (atari_machine_peek(m, DCB + 3u) & 0x80u) != 0;
    unsigned copied = CORE_MIN(length, ATARI_DISK_FRAME_MAX);
    for (i = 0; write && i < copied; i++) {
        data[i] = atari_machine_peek(m, (uint16_t)(buffer + i));
    }
    device = (uint8_t)(atari_machine_peek(m, DCB) + atari_machine_peek(m, DCB + 1u) - 1u);
    if (atari_machine_peek(m, DCB) == CASSETTE) {               /* SIO's own: no unit */
        if (!m->tape_loaded || length >= RECORD_MAX) {
            return false;
        }
        status = cassette_call(m, atari_machine_peek(m, DCB + 2u), data, length, write);
    } else {
        status = atari_sio_call(&m->sio, device, atari_machine_peek(m, DCB + 2u),
                                peek_word(m, DCB + 10u), data, length, write);
    }
    if (status == 0) {
        return false;
    }
    for (i = 0; !write && i < copied; i++) {
        atari_machine_poke(m, (uint16_t)(buffer + i), data[i]);
    }
    sio_return(m, status);
    return true;
}

/* Whether SIO's call is the OS's boot: D1's (its status asked, then its first sector). */
static bool boot_call(const AtariMachine *m)
{
    return atari_machine_peek(m, DCB) == BOOT_DEVICE && atari_machine_peek(m, DCB + 1u) == 1u;
}

/* The program's next segments put in memory up to one that sets INITAD (called, returning to
 * XEX_RETURN), or to the end: RUNAD (or the first segment's start) jumped to. */
static void xex_next(AtariMachine *m)
{
    AtariXexSegment seg;
    uint16_t run, i;
    while (atari_xex_segment(m->xex, m->xex_size, &m->xex_pos, &seg)) {
        if (m->xex_first == 0) {
            m->xex_first = seg.start;
        }
        poke_word(m, ATARI_INITAD, 0);
        for (i = 0; i < seg.size; i++) {
            atari_machine_poke(m, (uint16_t)(seg.start + i), seg.bytes[i]);
        }
        if (peek_word(m, ATARI_INITAD) != 0) {
            M6502Regs *r = &m->cpu.r;
            m->ram[0x100u | r->s] = (uint8_t)((XEX_RETURN - 1u) >> 8);
            m->ram[0x100u | (uint8_t)(r->s - 1u)] = (uint8_t)(XEX_RETURN - 1u);
            r->s = (uint8_t)(r->s - 2u);
            r->pc = peek_word(m, ATARI_INITAD);
            return;
        }
    }
    run = peek_word(m, ATARI_RUNAD);
    m->cpu.r.pc = run != 0 ? run : m->xex_first;
    core_free(m->xex);
    m->xex = NULL;
    m->xex_loading = false;
    update_marks(m);
}

static void xex_start(AtariMachine *m)
{
    m->sio.commands++;
    m->xex_pos = 0;
    m->xex_first = 0;
    m->xex_loading = true;
    poke_word(m, ATARI_RUNAD, 0);
    update_marks(m);
    xex_next(m);
}

/* The machine's traps run (the instruction it leaves at PC looked at again); else a breakpoint
 * stops the CPU. */
static M6502MarkResult on_mark(void *user, M6502 *c)
{
    AtariMachine *m = (AtariMachine *)user;
    uint16_t pc = c->r.pc;
    if (pc == XEX_RETURN && m->xex_loading) {
        xex_next(m);
        return M6502_MARK_RUN;
    }
    if (pc == m->sio_entry && (m->fast_load || m->xex != NULL) && os_on(m)) {
        if (m->xex != NULL && !m->xex_loading && boot_call(m)) {
            xex_start(m);
            return M6502_MARK_RUN;
        }
        if (m->fast_load) {
            fast_sio(m);
            return M6502_MARK_RUN;
        }
    }
    return breakpoint_at(m, pc) ? M6502_MARK_STOP : M6502_MARK_RUN;
}

/* Where SIOV's JMP goes in the OS ROM (SIOV itself if it is not a JMP). */
static uint16_t sio_entry(const AtariRoms *roms)
{
    const uint8_t *at = roms->os + (SIOV - 0xC000u);
    return at[0] == 0x4Cu ? (uint16_t)(at[1] | at[2] << 8) : SIOV;
}

/* ---- The scheduler's clock ------------------------------------------------------- */

static EmuTime sched_now(void *user)
{
    return atari_machine_now((const AtariMachine *)user);
}

static void sched_sooner(void *user, EmuTime when)
{
    AtariMachine *m = (AtariMachine *)user;
    uint32_t limit = cpu_cycle(m, when);
    if (limit < m->cpu.limit) {
        m->cpu.limit = limit;
    }
}

/* ---- API ------------------------------------------------------------------------- */

AtariMachine *atari_machine_create(const AtariModel *model, bool pal, const AtariRoms *roms)
{
    AtariMachine *m = CORE_NEW(AtariMachine);
    PokeyBus pokey_bus;
    M6502Bus bus;
    m->model = model;
    m->pal = pal;
    m->cpu_hz = pal ? ATARI_PAL_HZ : ATARI_NTSC_HZ;
    m->roms = *roms;
    m->sio_entry = sio_entry(roms);
    memset(&bus, 0, sizeof bus);
    bus.user = m;
    bus.read = on_read;
    bus.write = on_write;
    bus.halt = on_halt;
    bus.mark = on_mark;
    m6502_init(&m->cpu, &m6502_sally, &bus);
    m6502_watches_init(&m->watch, &m->cpu);
    {
        uint32_t ram_at[M6502_PAGE_COUNT];
        unsigned i;
        for (i = 0; i < M6502_PAGE_COUNT; i++) {
            ram_at[i] = i * M6502_PAGE_SIZE;   /* the RAM under everything */
        }
        emu_watches_map(&m->watch, ram_at);
    }
    emu_sched_init(&m->sched, sched_now, sched_sooner, m);
    emu_sound_init(&m->sound, &m->sched, m->cpu_hz);
    pokey_bus.user = m;
    pokey_bus.serial_out = pokey_serial_out;
    pokey_init(&m->pokey, &m->sound, &pokey_bus);
    atari_sio_init(&m->sio, m->cpu_hz);
    m->sio_event = emu_sched_add(&m->sched, "sio", sio_due, m);
    m->pokey_event = emu_sched_add(&m->sched, "pokey", pokey_due, m);
    m->tape_event = emu_sched_add(&m->sched, "tape", tape_due, m);
    memset(m->sticks, 0x0F, sizeof m->sticks);
    memset(m->fill, 0xFF, sizeof m->fill);
    atari_machine_power_on(m);
    return m;
}

void atari_machine_destroy(AtariMachine *m)
{
    if (m == NULL) {
        return;
    }
    emu_sound_fini(&m->sound);
    emu_watches_fini(&m->watch);
    atari_sio_fini(&m->sio);
    atari_cas_close(&m->tape);
    atari_cart_close(&m->cart);
    core_free(m->xex);
    core_free(m);
}

void atari_machine_reset(AtariMachine *m)
{
    antic_catch_up(m);
    m6502_reset(&m->cpu);
    pia_reset(&m->pia);
    follow_pia(m);
    atari_antic_reset(&m->antic);
    m->portb = pia_port_out(&m->pia, PIA_PORT_B);
    remap(m);
    follow_antic(m);
}

void atari_machine_power_on(AtariMachine *m)
{
    AtariAnticBus bus;
    memset(m->ram, 0, sizeof m->ram);
    memset(m->ext, 0, sizeof m->ext);
    bus.user = m;
    bus.nmi = antic_nmi;
    bus.cancel_nmi = antic_cancel_nmi;
    bus.data = &m->cpu.data;
    atari_gtia_init(&m->gtia, m->pal);
    atari_cart_reset(&m->cart);
    atari_antic_init(&m->antic, &m->gtia, &bus, (const uint8_t *const *)m->cpu.read, m->pal,
                     atari_machine_now(m));
    pokey_reset(&m->pokey, atari_machine_now(m));
    emu_sched_cancel(&m->sched, m->pokey_event);
    atari_sio_reset(&m->sio);
    emu_sched_cancel(&m->sched, m->sio_event);
    m->xex_loading = false;
    update_marks(m);
    m->motor = false;
    pokey_set_serial_line(&m->pokey, true, atari_machine_now(m));
    follow_tape(m);
    m->cpu.r.a = m->cpu.r.x = m->cpu.r.y = 0;
    m->cpu.r.s = 0;
    m->cpu.r.p = M6502_FLAG_U;
    atari_machine_reset(m);
}

/* The CPU's cycles rebased once a slice is past, so they never wrap. */
static void rebase(AtariMachine *m)
{
    uint32_t done = m->cpu.t;
    if (done < SLICE_CYCLES) {
        return;
    }
    done -= REBASE_KEEP;
    m6502_rebase(&m->cpu, done);
    m->slice_start += done;
}

EmuStop atari_machine_run(AtariMachine *m, EmuTime until)
{
    EmuStop stop = EMU_STOP_TIME;
    emu_watches_rearm(&m->watch);
    while (atari_machine_now(m) < until) {
        EmuTime end;
        M6502Stop why;
        emu_sched_run_due(&m->sched, atari_machine_now(m));
        end = CORE_MIN(until, emu_sched_next(&m->sched));
        end = CORE_MIN(end, m->slice_start + 2u * SLICE_CYCLES);
        why = m6502_run(&m->cpu, cpu_cycle(m, end));
        atari_antic_run(&m->antic, atari_machine_now(m));
        if (why != M6502_STOP_LIMIT) {
            stop = emu_stop_of(why == M6502_STOP_MARK, m->watch.hit);
            break;
        }
        rebase(m);
    }
    atari_antic_run(&m->antic, atari_machine_now(m));
    emu_sound_flush(&m->sound);
    follow_pokey(m);
    if (m->ran != NULL) {
        m->ran(m->ran_user);
    }
    return stop;
}

void atari_machine_set_ran(AtariMachine *m, void (*fn)(void *user), void *user)
{
    m->ran = fn;
    m->ran_user = user;
}

void atari_machine_set_breakpoint(AtariMachine *m, uint16_t address, bool on)
{
    uint8_t bit = (uint8_t)(1u << (address & 7u));
    m->breaks[address >> 3] = (uint8_t)(on ? m->breaks[address >> 3] | bit
                                           : m->breaks[address >> 3] & ~bit);
    update_mark(m, address);
}

bool atari_machine_breakpoint(const AtariMachine *m, uint16_t address)
{
    return breakpoint_at(m, address);
}

void atari_machine_set_watches(AtariMachine *m, const EmuWatch *watches, unsigned count)
{
    unsigned page;
    emu_watches_set(&m->watch, watches, count);
    m->cpu.bus.interrupt = m->watch.interrupts ? on_interrupt : NULL;   /* nothing without */
    for (page = 0; page < M6502_PAGE_COUNT; page++) {
        map(m, page, m->page_read[page], m->page_write[page]);
    }
}

bool atari_machine_watch_hit(const AtariMachine *m, unsigned *index)
{
    return emu_watches_hit(&m->watch, index);
}

EmuStop atari_machine_run_frame(AtariMachine *m)
{
    EmuTime end = m->antic.line_start
                  + (EmuTime)(m->antic.lines - m->antic.line) * ATARI_LINE_CYCLES;
    if (end <= atari_machine_now(m)) {           /* at a frame's end: the next one */
        end += (EmuTime)m->antic.lines * ATARI_LINE_CYCLES;
    }
    return atari_machine_run(m, end);
}

/* ---- Input ----------------------------------------------------------------------- */

void atari_machine_set_key(AtariMachine *m, unsigned code, bool down)
{
    pokey_set_key(&m->pokey, code, down, atari_machine_now(m));
    follow_pokey(m);
}

void atari_machine_set_modifiers(AtariMachine *m, bool shift, bool control, bool brk)
{
    pokey_set_modifiers(&m->pokey, shift, control, brk, atari_machine_now(m));
    follow_pokey(m);
}

void atari_machine_set_console(AtariMachine *m, uint8_t pressed)
{
    atari_gtia_draw(&m->gtia, gtia_clock(m));
    atari_gtia_set_console(&m->gtia, (uint8_t)(~pressed & 0x07u));
}

void atari_machine_set_stick(AtariMachine *m, unsigned stick, uint8_t pressed)
{
    unsigned sticks = m->model->family == ATARI_XL ? PIA_STICKS : 4u;
    if (stick >= sticks) {
        return;
    }
    m->sticks[stick] = (uint8_t)(~pressed & 0x0Fu);
    atari_gtia_draw(&m->gtia, gtia_clock(m));
    atari_gtia_set_trigger(&m->gtia, stick, (pressed & ATARI_STICK_FIRE) != 0);
}

void atari_machine_set_paddle(AtariMachine *m, unsigned paddle, uint8_t count)
{
    if (paddle < (m->model->family == ATARI_XL ? ATARI_PADDLES_XL : ATARI_PADDLES_800)) {
        pokey_set_pot(&m->pokey, paddle, count);
    }
}

void atari_machine_reset_key(AtariMachine *m)
{
    if (m->model->family == ATARI_XL) {
        atari_machine_reset(m);
    } else {
        antic_catch_up(m);
        atari_antic_reset_key(&m->antic, atari_machine_now(m));
    }
}

void atari_machine_set_fast_load(AtariMachine *m, bool on)
{
    m->fast_load = on;
    update_marks(m);
}

bool atari_machine_insert_disk(AtariMachine *m, unsigned drive, const uint8_t *atr, size_t size,
                               CoreError *err)
{
    AtariDisk disk;
    if (drive >= ATARI_DRIVES || !atari_disk_open(&disk, atr, size, err)) {
        return false;
    }
    atari_disk_close(&m->sio.drives[drive]);
    m->sio.drives[drive] = disk;
    return true;
}

void atari_machine_eject_disk(AtariMachine *m, unsigned drive)
{
    if (drive < ATARI_DRIVES) {
        atari_disk_close(&m->sio.drives[drive]);
    }
}

bool atari_machine_insert_tape(AtariMachine *m, const uint8_t *cas, size_t size,
                               CoreError *err)
{
    AtariCas tape;
    if (!atari_cas_open(&tape, cas, size, m->cpu_hz, err)) {
        return false;
    }
    atari_cas_close(&m->tape);
    m->tape = tape;
    m->tape_loaded = true;
    m->tape_pressed = m->tape_recording = false;
    follow_tape(m);
    return true;
}

void atari_machine_eject_tape(AtariMachine *m)
{
    atari_cas_close(&m->tape);
    m->tape_loaded = m->tape_pressed = m->tape_recording = false;
    follow_tape(m);
}

void atari_machine_press_play(AtariMachine *m, bool down)
{
    m->tape_pressed = down && m->tape_loaded;
    m->tape_recording = false;
    follow_tape(m);
}

void atari_machine_press_record(AtariMachine *m)
{
    m->tape_pressed = m->tape_recording = m->tape_loaded;
    follow_tape(m);
}

bool atari_machine_insert_cart(AtariMachine *m, const uint8_t *data, size_t size,
                               CoreError *err)
{
    AtariCart cart;
    if (!atari_cart_open(&cart, data, size, err)) {
        return false;
    }
    atari_cart_close(&m->cart);
    m->cart = cart;
    remap(m);
    return true;
}

void atari_machine_eject_cart(AtariMachine *m)
{
    atari_cart_close(&m->cart);
    remap(m);
}

void atari_machine_move_media(AtariMachine *to, AtariMachine *from)
{
    unsigned d;
    for (d = 0; d < ATARI_DRIVES; d++) {
        atari_machine_eject_disk(to, d);
    }
    memcpy(to->sio.drives, from->sio.drives, sizeof from->sio.drives);
    memset(from->sio.drives, 0, sizeof from->sio.drives);
    atari_cart_close(&to->cart);
    to->cart = from->cart;
    memset(&from->cart, 0, sizeof from->cart);
    atari_cart_reset(&to->cart);
    remap(to);
    atari_machine_press_play(from, false);
    atari_cas_close(&to->tape);
    to->tape = from->tape;
    to->tape.elapsed = to->tape.elapsed * to->cpu_hz / from->cpu_hz;
    to->tape.pause = to->tape.pause * to->cpu_hz / from->cpu_hz;
    to->tape.hz = to->cpu_hz;
    to->tape_loaded = from->tape_loaded;
    memset(&from->tape, 0, sizeof from->tape);
    from->tape_loaded = false;
    follow_tape(to);
}

void atari_machine_load_xex(AtariMachine *m, const uint8_t *xex, size_t size)
{
    core_free(m->xex);
    m->xex = (uint8_t *)core_alloc(size);
    memcpy(m->xex, xex, size);
    m->xex_size = size;
    m->xex_loading = false;
    update_marks(m);
}

void atari_machine_start(AtariMachine *m)
{
    if (m->cpu.reset_pending) {
        atari_machine_run(m, atari_machine_now(m) + 1u);   /* the sequence alone: past it */
    }
}

void atari_machine_request_stop(AtariMachine *m)
{
    m6502_request_stop(&m->cpu);
}

/* An I/O register without effects: the PIA's, ANTIC's, GTIA's (as drawn so far). */
static uint8_t io_peek(const AtariMachine *m, uint16_t address)
{
    switch ((address >> 8) & 7u) {
    case 0:
        return atari_gtia_read(&m->gtia, (uint8_t)address);
    case 3:
        return pia_peek(&m->pia, pia_reg(address), pia_pins(m, pia_reg(address)));
    case 4:
        return atari_antic_read(&m->antic, (uint8_t)address, atari_machine_now(m));
    case 5:
        return atari_cart_read(&m->cart, (uint8_t)address, m->cpu.data);
    default:
        return m->cpu.data;
    }
}

uint8_t atari_machine_peek(const AtariMachine *m, uint16_t address)
{
    unsigned page = address >> M6502_PAGE_SHIFT;
    const uint8_t *read = m->page_read[page];
    if (read != NULL) {
        return read[address & M6502_PAGE_MASK];
    }
    if (page == IO_PAGE) {
        return io_peek(m, address);
    }
    return m->cpu.data;
}

void atari_machine_poke(AtariMachine *m, uint16_t address, uint8_t value)
{
    unsigned page = address >> M6502_PAGE_SHIFT;
    if (page == IO_PAGE) {
        on_write(m, &m->cpu, address, value);
    } else {
        m->page_write[page][address & M6502_PAGE_MASK] = value;
    }
}
