/*
 * emu/c64/c64_machine.c - A Commodore 64 (see c64_machine.h).
 */
#include "emu/c64/c64_machine.h"

#include "emu/c64/c64_disk_load.h"
#include "emu/c64/c64_tape.h"

#include "core/alloc.h"

#include <string.h>

#define SLICE_CYCLES 0x10000u     /* the CPU's cycles are rebased this often ... */
#define REBASE_KEEP  0x400u       /* ... but for these, more than an instruction */
#define IO_PAGE      26u          /* D000h */
#define AHEAD        20000u       /* the cycles foreseen ahead (about a frame) */
#define BA_AHEAD     140u         /* the VIC-II's BA foreseen ahead (two lines) */
#define IRQ_VIC      0u           /* the CPU's IRQ sources */
#define IRQ_CIA1     1u
#define PORT_PULLED  0x1Fu        /* the port's inputs that read 1: bits 0-4 */
#define PORT_SENSE   0x10u        /* bit 4: low while PLAY is down */
#define PORT_MOTOR   0x20u        /* bit 5: low runs the motor */
#define PORT_WRITE   0x08u        /* bit 3: the tape's write line */
#define PORT_FADING  0xC0u        /* bits 6-7: their charge */
#define NEVER        EMU_TIME_NEVER

/* What an area holds; Ultimax's holes are open (OPN). */
enum { RAM, BAS, KER, CHR, IO, ROML, ROMH, OPN, SOURCES };

/* The areas the PLA switches: 1000h-7FFFh, 8000h, A000h, C000h, D000h (4 KB), E000h; and each
 * 2 KB page's (0000h-0FFFh always RAM). */
enum { A_LOW, A_8000, A_A000, A_C000, A_D000, A_E000, A_RAM };
static const uint8_t AREA_OF[M6502_PAGE_COUNT] = {
    A_RAM, A_RAM, A_LOW, A_LOW, A_LOW, A_LOW, A_LOW, A_LOW, A_LOW, A_LOW, A_LOW, A_LOW,
    A_LOW, A_LOW, A_LOW, A_LOW, A_8000, A_8000, A_8000, A_8000, A_A000, A_A000, A_A000, A_A000,
    A_C000, A_C000, A_D000, A_D000, A_E000, A_E000, A_E000, A_E000,
};

/* The PLA (19 §1), by LORAM | HIRAM << 1 | CHAREN << 2 | /GAME << 3 | /EXROM << 4: 16 KB, 8 KB,
 * Ultimax and no cartridge, each area's source. */
#define PLA_ROWS 32u
static const uint8_t PLA[PLA_ROWS][A_RAM] = {
    { RAM, RAM, RAM, RAM, RAM, RAM }, { RAM, RAM, RAM, RAM, RAM, RAM },        /* 16 KB */
    { RAM, RAM, ROMH, RAM, CHR, KER }, { RAM, ROML, ROMH, RAM, CHR, KER },
    { RAM, RAM, RAM, RAM, RAM, RAM }, { RAM, RAM, RAM, RAM, IO, RAM },
    { RAM, RAM, ROMH, RAM, IO, KER }, { RAM, ROML, ROMH, RAM, IO, KER },
    { RAM, RAM, RAM, RAM, RAM, RAM }, { RAM, RAM, RAM, RAM, CHR, RAM },        /* 8 KB */
    { RAM, RAM, RAM, RAM, CHR, KER }, { RAM, ROML, BAS, RAM, CHR, KER },
    { RAM, RAM, RAM, RAM, RAM, RAM }, { RAM, RAM, RAM, RAM, IO, RAM },
    { RAM, RAM, RAM, RAM, IO, KER }, { RAM, ROML, BAS, RAM, IO, KER },
    { OPN, ROML, OPN, OPN, IO, ROMH }, { OPN, ROML, OPN, OPN, IO, ROMH },     /* Ultimax */
    { OPN, ROML, OPN, OPN, IO, ROMH }, { OPN, ROML, OPN, OPN, IO, ROMH },
    { OPN, ROML, OPN, OPN, IO, ROMH }, { OPN, ROML, OPN, OPN, IO, ROMH },
    { OPN, ROML, OPN, OPN, IO, ROMH }, { OPN, ROML, OPN, OPN, IO, ROMH },
    { RAM, RAM, RAM, RAM, RAM, RAM }, { RAM, RAM, RAM, RAM, CHR, RAM },        /* none */
    { RAM, RAM, RAM, RAM, CHR, KER }, { RAM, RAM, BAS, RAM, CHR, KER },
    { RAM, RAM, RAM, RAM, RAM, RAM }, { RAM, RAM, RAM, RAM, IO, RAM },
    { RAM, RAM, RAM, RAM, IO, KER }, { RAM, RAM, BAS, RAM, IO, KER },
};
#define PLA_GAME  0x08u
#define PLA_EXROM 0x10u

/* ---- Time ------------------------------------------------------------------------ */

/* An absolute cycle as the CPU counts it (M6502_NEVER for NEVER, 0 if past). */
static uint32_t cpu_cycle(const C64Machine *m, EmuTime cycle)
{
    if (cycle == NEVER) {
        return M6502_NEVER;
    }
    return cycle > m->slice_start ? (uint32_t)(cycle - m->slice_start) : 0u;
}

/* The 1541 run up to now, before the C64 reads or changes the bus. */
static void drive_catch_up(C64Machine *m)
{
    if (m->has_drive) {
        c64_drive_run(&m->drive, emu_clock_ticks(&m->drive_clock, c64_machine_now(m)));
    }
}

/* The VIC-II run through the current cycle (its φ1 comes before the CPU's access). */
static void vic_catch_up(C64Machine *m)
{
    c64_vic_run(&m->vic, c64_machine_now(m) + 1u);
}

/* The VIC-II's /IRQ given to the CPU: low now, or from its raster's cycle; and BA's next fall
 * as RDY. While its collisions' IRQ is enabled the run goes an instruction at a time. */
static void follow_vic(C64Machine *m)
{
    EmuTime at = NEVER;
    if (c64_vic_irq(&m->vic)) {
        at = m->vic.now - 1u;
    } else if ((m->vic.reg[0x1A] & C64_VIC_IRQ_RASTER) != 0) {
        at = c64_vic_raster_at(&m->vic);
    }
    m6502_set_irq(&m->cpu, IRQ_VIC, cpu_cycle(m, at));
    m->cpu.halt_at = cpu_cycle(m, c64_vic_next_ba(&m->vic, BA_AHEAD));
    m->lockstep = (m->vic.reg[0x1A] & (C64_VIC_IRQ_MBC | C64_VIC_IRQ_MMC)) != 0
                  && m->vic.reg[0x15] != 0;
}

/* CIA 1's /IRQ given to the CPU, foreseen ahead (looked at again past the horizon if not by
 * then; once foreseen it holds until an access changes it). */
static void follow_cia1(C64Machine *m)
{
    EmuTime now = c64_machine_now(m), at = cia_irq_at(&m->cia1, now + AHEAD);
    m6502_set_irq(&m->cpu, IRQ_CIA1, cpu_cycle(m, at));
    if (at == NEVER) {
        emu_sched_at(&m->sched, m->cia1_event, now + AHEAD);
    } else {
        emu_sched_cancel(&m->sched, m->cia1_event);
    }
}

/* CIA 2's /IRQ, the /NMI's: released (an access cleared it) or foreseen, the event at its fall
 * giving the CPU the edge. */
static void follow_cia2(C64Machine *m)
{
    EmuTime now = c64_machine_now(m), at = cia_irq_at(&m->cia2, now + AHEAD);
    if (at == NEVER || at > now) {
        m->nmi_low_at = NEVER;   /* high now */
    }
    emu_sched_at(&m->sched, m->cia2_event, at == NEVER ? now + AHEAD : at);
}

static void on_cia1_event(void *user, EmuTime when)
{
    CORE_UNUSED(when);
    follow_cia1((C64Machine *)user);
}

/* CIA 2's /IRQ fell (or the horizon came): an edge on /NMI unless RESTORE holds it low. */
static void on_cia2_event(void *user, EmuTime when)
{
    C64Machine *m = (C64Machine *)user;
    EmuTime now = c64_machine_now(m), fell;
    CORE_UNUSED(when);
    cia_sync(&m->cia2, now);
    fell = m->cia2.irq_at;
    if (fell != NEVER && fell <= now) {
        if (m->nmi_low_at == NEVER) {
            m->nmi_low_at = fell;
            if (!m->restore && !m->cart.nmi) {
                m6502_nmi(&m->cpu, cpu_cycle(m, fell));
            }
        }
        emu_sched_cancel(&m->sched, m->cia2_event);   /* low until an access clears it */
        return;
    }
    follow_cia2(m);
}

/* ---- The datasette ------------------------------------------------------------- */

/* The tape turns while PLAY is down and the motor runs; the event at its next change. */
static void follow_tape(C64Machine *m)
{
    EmuTime now = c64_machine_now(m);
    if (m->tape_out_run != (m->tape_recording && m->tape_motor)) {
        /* the cycle under way goes on when the tape moves again: its time the tape's */
        m->tape_out_run = !m->tape_out_run;
        if (m->tape_out_run && m->tape_out_rise != NEVER) {
            m->tape_out_rise = now - m->tape_out_held;
        } else if (!m->tape_out_run && m->tape_out_rise != NEVER) {
            m->tape_out_held = now - m->tape_out_rise;
        }
        if (!m->tape_out_run) {
            tape_c64_index(&m->tape);                /* stopped: what was written found */
        }
    }
    if (m->tape_pressed && !m->tape_recording && m->tape_motor && tape_loaded(&m->tape)) {
        tape_play(&m->tape, now);
    } else {
        tape_stop(&m->tape, now);
    }
    if (m->tape.playing) {
        emu_sched_at(&m->sched, m->tape_event, tape_next_edge(&m->tape));
    } else {
        emu_sched_cancel(&m->sched, m->tape_event);
    }
}

/* The port's bit 3 while recording: each cycle (rise to rise) a pulse at the tape's end. */
static void record_out(C64Machine *m, bool level)
{
    EmuTime now = c64_machine_now(m);
    bool rise = level && !m->tape_out;
    m->tape_out = level;
    if (rise && m->tape_out_run) {
        if (m->tape_out_rise != NEVER && now > m->tape_out_rise) {
            tape_c64_record(&m->tape, now - m->tape_out_rise);
            m->tape_written = true;
        }
        m->tape_out_rise = now;
    }
}

/* A change of the tape's signal: a fall is CIA 1's /FLAG. */
static void on_tape_event(void *user, EmuTime when)
{
    C64Machine *m = (C64Machine *)user;
    bool was = m->tape.level;
    if (!tape_level(&m->tape, when) && was) {
        cia_flag(&m->cia1, when);
        follow_cia1(m);
    }
    if (m->tape.playing) {
        emu_sched_at(&m->sched, m->tape_event, tape_next_edge(&m->tape));
    }
}

/* ---- The CPU's map --------------------------------------------------------------- */

/* Page `page`'s sides given to the CPU, but where watched memory is (the bus then). */
static void map(C64Machine *m, unsigned page, const uint8_t *read, uint8_t *write)
{
    bool watched = emu_watches_watched(&m->watch, page);
    m->page_read[page] = read;
    m->page_write[page] = write;
    m6502_map(&m->cpu, page, watched ? NULL : read, watched ? NULL : write);
}

/* The map given to the CPU again (the watched pages changed). */
static void map_again(C64Machine *m)
{
    unsigned page;
    for (page = 0; page < M6502_PAGE_COUNT; page++) {
        map(m, page, m->page_read[page], m->page_write[page]);
    }
}

/* The pages as the PLA's row says (the port's bits, the cartridge's lines); a cartridge's
 * window NULL, or its writes asked for, sends the CPU's accesses to on_read / on_write. */
static void remap(C64Machine *m)
{
    const C64Cart *cart = &m->cart;
    bool has_cart = cart->type != NULL;
    unsigned row = m->pla | (has_cart && cart->game ? 0u : PLA_GAME)
                   | (has_cart && cart->exrom ? 0u : PLA_EXROM), page;
    const uint8_t *base[SOURCES] = {
        NULL, m->roms.basic, m->roms.kernal, m->roms.chargen, NULL, cart->roml, cart->romh, NULL,
    };
    static const uint16_t MASK[SOURCES] = { 0, 0x1FFFu, 0x1FFFu, 0x0FFFu, 0, 0x1FFFu, 0x1FFFu,
                                            0 };
    m->ultimax = (row & (PLA_GAME | PLA_EXROM)) == PLA_EXROM;
    m->io_mapped = PLA[row][A_D000] == IO;
    m->kernal_mapped = PLA[row][A_E000] == KER;
    if (m->vic.ultimax != (m->ultimax ? cart->romh : NULL)) {   /* from this cycle on */
        vic_catch_up(m);
        m->vic.ultimax = m->ultimax ? cart->romh : NULL;
    }
    for (page = 1; page < M6502_PAGE_COUNT; page++) {
        unsigned src = AREA_OF[page] == A_RAM ? RAM : PLA[row][AREA_OF[page]];
        uint16_t address = (uint16_t)(page * M6502_PAGE_SIZE);
        uint8_t *ram = m->ram + address;
        const uint8_t *read = base[src] != NULL ? base[src] + (address & MASK[src]) : NULL;
        uint8_t *write = m->ultimax ? m->nowhere : ram;
        if (src == RAM) {
            read = ram;
            write = ram;
        } else if (src == IO || (src == ROML && cart->roml_writes)
                   || (src == ROMH && cart->romh_writes)) {
            write = NULL;
        }
        map(m, page, read, write);
    }
    map(m, 0, NULL, NULL);   /* the port */
}

/* RESTORE or the cartridge pulls /NMI low now: an edge unless CIA 2 holds it low. */
static void nmi_fall(C64Machine *m)
{
    EmuTime now = c64_machine_now(m);
    if (m->nmi_low_at == NEVER || m->nmi_low_at > now) {
        m6502_nmi(&m->cpu, cpu_cycle(m, now));
    }
}

/* The cartridge pulled /NMI (an edge unless RESTORE holds it) or changed the map (its lines,
 * its banks). */
static void follow_cart(C64Machine *m)
{
    if (m->cart.nmi != m->cart_nmi) {
        if (m->cart.nmi && !m->restore) {
            nmi_fall(m);
        }
        m->cart_nmi = m->cart.nmi;
    }
    if (m->cart.changed) {
        m->cart.changed = false;
        remap(m);
    }
}

/* A read the pages send here outside I/O: the cartridge's, else the RAM below a window (the
 * open bus in Ultimax's holes). */
static uint8_t cart_read(C64Machine *m, uint16_t address, bool peek)
{
    uint8_t value;
    bool driven = m->cart.type != NULL
                  && c64_cart_read(&m->cart, address, c64_machine_now(m), peek, &value);
    if (!peek) {
        follow_cart(m);
    }
    return driven ? value : !m->ultimax ? m->ram[address] : m->vic.bus;
}

/* ---- The 6510's port ------------------------------------------------------------- */

static uint8_t port_read(const C64Machine *m)
{
    uint8_t charge = c64_machine_now(m) < m->port_fade_at ? m->port_charge : 0u;
    uint8_t inputs = (uint8_t)((m->tape_pressed ? PORT_PULLED & ~PORT_SENSE : PORT_PULLED)
                               | (charge & PORT_FADING));
    return (uint8_t)((m->port_data & m->port_dir) | (inputs & (uint8_t)~m->port_dir));
}

static void port_write(C64Machine *m, uint16_t address, uint8_t value)
{
    uint8_t driven;
    vic_catch_up(m);
    m->ram[address] = m->vic.bus;
    if (address == 0) {
        m->port_dir = value;
    } else {
        m->port_data = value;
    }
    driven = (uint8_t)(m->port_data & m->port_dir & PORT_FADING);
    if ((m->port_dir & PORT_FADING) != 0) {
        m->port_charge = (uint8_t)((m->port_charge & ~(m->port_dir & PORT_FADING)) | driven);
        m->port_fade_at = c64_machine_now(m) + m->model->port_fade;
    }
    m->pla = (uint8_t)((m->port_data | (uint8_t)~m->port_dir) & 7u);
    remap(m);
    if (m->tape_motor != ((m->port_data & m->port_dir & PORT_MOTOR) == 0)) {
        m->tape_motor = !m->tape_motor;
        follow_tape(m);
    }
    if (m->tape_out != (((m->port_data | (uint8_t)~m->port_dir) & PORT_WRITE) != 0)) {
        record_out(m, !m->tape_out);
    }
}

/* ---- I/O ------------------------------------------------------------------------- */

static uint8_t open_bus(C64Machine *m)
{
    vic_catch_up(m);
    return m->vic.bus;
}

static uint8_t io_read(C64Machine *m, uint16_t address)
{
    EmuTime now = c64_machine_now(m);
    uint8_t value;
    switch ((address >> 8) & 0x0Fu) {
    case 0x0: case 0x1: case 0x2: case 0x3:
        vic_catch_up(m);
        value = c64_vic_read(&m->vic, address & 0x3Fu);
        return value;
    case 0x8: case 0x9: case 0xA: case 0xB:
        return (uint8_t)((open_bus(m) & 0xF0u) | (m->color[address & 0x3FFu] & 0x0Fu));
    case 0xC:
        value = cia_read(&m->cia1, address & 0x0Fu, now);
        if ((address & 0x0Fu) == CIA_ICR) {
            follow_cia1(m);
        }
        return value;
    case 0xD:
        if ((address & 0x0Fu) == CIA_PRA) {
            drive_catch_up(m);
        }
        value = cia_read(&m->cia2, address & 0x0Fu, now);
        if ((address & 0x0Fu) == CIA_ICR) {
            follow_cia2(m);
        }
        return value;
    case 0x4: case 0x5: case 0x6: case 0x7:
        return sid_read(&m->sid, address, now);
    default:   /* the expansion port's I/O 1 and 2 */
        value = open_bus(m);
        if (m->cart.type != NULL) {
            c64_cart_io_read(&m->cart, address, now, false, &value);
            follow_cart(m);
        }
        return value;
    }
}

static void io_write(C64Machine *m, uint16_t address, uint8_t value)
{
    EmuTime now = c64_machine_now(m);
    unsigned reg = address & 0x0Fu;
    switch ((address >> 8) & 0x0Fu) {
    case 0x0: case 0x1: case 0x2: case 0x3:
        vic_catch_up(m);
        c64_vic_write(&m->vic, address & 0x3Fu, value);
        follow_vic(m);
        break;
    case 0x8: case 0x9: case 0xA: case 0xB:
        m->color[address & 0x3FFu] = (uint8_t)(value & 0x0Fu);
        break;
    case 0xC:
        cia_write(&m->cia1, reg, value, now);
        if (reg >= CIA_TALO) {
            follow_cia1(m);
        }
        break;
    case 0xD:
        if (reg == CIA_PRA || reg == CIA_DDRA) {
            drive_catch_up(m);
        }
        cia_write(&m->cia2, reg, value, now);
        if (reg >= CIA_TALO) {
            follow_cia2(m);
        }
        break;
    case 0x4: case 0x5: case 0x6: case 0x7:
        sid_write(&m->sid, address, value, now);
        break;
    default:
        if (m->cart.type != NULL) {
            c64_cart_io_write(&m->cart, address, value, now);
            follow_cart(m);
        }
        break;
    }
}

/* ---- The bus --------------------------------------------------------------------- */

/* A read of a page the map does not give the CPU: the port, I/O, a cartridge's window. */
static uint8_t bus_read(C64Machine *m, uint16_t address)
{
    if (address < M6502_PAGE_SIZE) {
        return address == 0 ? m->port_dir : address == 1 ? port_read(m) : m->ram[address];
    }
    if (m->io_mapped && (address & 0xF000u) == 0xD000u) {
        return io_read(m, address);
    }
    return cart_read(m, address, false);
}

static void bus_write(C64Machine *m, uint16_t address, uint8_t value)
{
    if (address < 2u) {
        port_write(m, address, value);
    } else if (address < M6502_PAGE_SIZE) {
        m->ram[address] = value;
    } else if (m->io_mapped && (address & 0xF000u) == 0xD000u) {
        io_write(m, address, value);
    } else {                                     /* a cartridge's window asked for writes */
        if (!m->ultimax) {
            m->ram[address] = value;
        }
        c64_cart_write(&m->cart, address, value);
        follow_cart(m);
    }
}

/* Whether the CPU's access at `address` reaches the RAM's byte there (else a ROM, I/O, the
 * port, a cartridge's window or nothing over it). */
static bool reaches_ram(const C64Machine *m, uint16_t address, bool write)
{
    unsigned page = address >> M6502_PAGE_SHIFT;
    const uint8_t *side = write ? m->page_write[page] : m->page_read[page];
    const uint8_t *ram = m->ram + page * M6502_PAGE_SIZE;
    if (page == 0) {
        return address >= 2u;
    }
    if (side != NULL) {
        return side == ram;
    }
    return write && !m->ultimax && !(m->io_mapped && (address & 0xF000u) == 0xD000u);
}

/* A page holding watched memory: the access watched, then made as the map has it. */
static CORE_NOINLINE uint8_t watched_read(C64Machine *m, M6502 *c, uint16_t address)
{
    const uint8_t *page = m->page_read[address >> M6502_PAGE_SHIFT];
    m6502_watches_access(&m->watch, c, address, EMU_WATCH_READ, !reaches_ram(m, address, false));
    return page != NULL ? page[address & M6502_PAGE_MASK] : bus_read(m, address);
}

static CORE_NOINLINE void watched_write(C64Machine *m, M6502 *c, uint16_t address,
                                        uint8_t value)
{
    uint8_t *page = m->page_write[address >> M6502_PAGE_SHIFT];
    m6502_watches_access(&m->watch, c, address, EMU_WATCH_WRITE, !reaches_ram(m, address, true));
    if (page != NULL) {
        page[address & M6502_PAGE_MASK] = value;
    } else {
        bus_write(m, address, value);
    }
}

static uint8_t on_read(void *user, M6502 *c, uint16_t address)
{
    C64Machine *m = (C64Machine *)user;
    if (CORE_UNLIKELY(emu_watches_page(&m->watch, address))) {
        return watched_read(m, c, address);
    }
    return bus_read(m, address);
}

static void on_write(void *user, M6502 *c, uint16_t address, uint8_t value)
{
    C64Machine *m = (C64Machine *)user;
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
    emu_watches_vector(&((C64Machine *)user)->watch, vector);
}

/* RDY: the CPU's read cycle waits while the VIC-II's BA is low. */
static void on_halt(void *user, M6502 *c, uint16_t address)
{
    C64Machine *m = (C64Machine *)user;
    CORE_UNUSED(address);
    c64_vic_run(&m->vic, c64_machine_now(m));
    for (;;) {
        vic_catch_up(m);
        if (!m->vic.ba) {
            break;
        }
        c->t++;
    }
    follow_vic(m);
}

/* Fast load's traps: at the KERNAL's reads and writes of a tape's block, its disk LOAD. */
static bool fast_trap_at(const C64Machine *m, uint16_t pc)
{
    return m->fast_load && (c64_tape_trap_at(pc) || c64_disk_trap_at(pc));
}

/* Whether the CPU stops at `address` for the machine: a breakpoint, a trap, fast load's. */
static void update_mark(C64Machine *m, uint16_t address)
{
    m6502_set_mark(&m->cpu, address,
                   (m->breaks[address >> 3] & (1u << (address & 7u))) != 0
                       || (address == m->trap_at && m->trap != NULL)
                       || fast_trap_at(m, address));
}

static M6502MarkResult on_mark(void *user, M6502 *c)
{
    C64Machine *m = (C64Machine *)user;
    uint16_t pc = c->r.pc;
    if (fast_trap_at(m, pc) && m->kernal_mapped
        && (c64_tape_trap_at(pc) ? c64_tape_trap(m, pc) : c64_disk_trap(m, pc))) {
        return M6502_MARK_RUN;
    }
    if (pc == m->trap_at && m->trap != NULL) {
        m->trap(m->trap_user, m);
        if (c->r.pc != pc) {
            return M6502_MARK_RUN;
        }
    }
    return (m->breaks[pc >> 3] & (1u << (pc & 7u))) != 0 ? M6502_MARK_STOP : M6502_MARK_RUN;
}

/* ---- The CIAs' ports ------------------------------------------------------------- */

/* CIA 1: the keyboard's matrix both ways, the joysticks. */
static uint8_t cia1_in(void *user, unsigned port, uint8_t driven)
{
    C64Machine *m = (C64Machine *)user;
    uint8_t other = cia_port_out(&m->cia1, port ^ 1u), v;
    unsigned i;
    if (port == 0) {
        other &= (uint8_t)~m->joy[0];
        v = (uint8_t)(driven & ~m->joy[1]);
        for (i = 0; i < 8u; i++) {
            if ((m->keys[i] & (uint8_t)~other) != 0) {
                v &= (uint8_t)~(1u << i);
            }
        }
        return v;
    }
    other &= (uint8_t)~m->joy[1];
    v = (uint8_t)(driven & ~m->joy[0]);
    for (i = 0; i < 8u; i++) {
        if ((other & (1u << i)) == 0) {
            v &= (uint8_t)~m->keys[i];
        }
    }
    return v;
}

/* ---- The serial bus ------------------------------------------------------------- */

#define SERIAL_ATN_OUT  0x08u     /* CIA 2's port A */
#define SERIAL_CLK_OUT  0x10u
#define SERIAL_DATA_OUT 0x20u
#define SERIAL_CLK_IN   0x40u
#define SERIAL_DATA_IN  0x80u

/* The lines the C64 pulls: CIA 2's port A bits 3-5 high (or inputs) through the 7406. */
static uint8_t c64_pulls(uint8_t driven)
{
    return (uint8_t)(((driven & SERIAL_ATN_OUT) ? C64_LINE_ATN : 0u)
                     | ((driven & SERIAL_CLK_OUT) ? C64_LINE_CLK : 0u)
                     | ((driven & SERIAL_DATA_OUT) ? C64_LINE_DATA : 0u));
}

/* CIA 2's port A: CLK and DATA read on bits 6-7 (high: 1). */
static uint8_t cia2_in(void *user, unsigned port, uint8_t driven)
{
    C64Machine *m = (C64Machine *)user;
    uint8_t lines;
    if (port != 0) {
        return driven;
    }
    lines = m->has_drive ? c64_drive_lines(&m->drive) : c64_pulls(driven);
    driven = (uint8_t)(driven & (uint8_t)~(SERIAL_CLK_IN | SERIAL_DATA_IN));
    return (uint8_t)(driven | ((lines & C64_LINE_CLK) ? 0u : SERIAL_CLK_IN)
                     | ((lines & C64_LINE_DATA) ? 0u : SERIAL_DATA_IN));
}

/* CIA 2's port A: bits 0-1 the VIC-II's bank (inverted), bits 3-5 the bus's lines. */
static void cia2_out(void *user, unsigned port, uint8_t driven)
{
    C64Machine *m = (C64Machine *)user;
    if (port != 0) {
        return;
    }
    if (m->vic.frame != NULL) {
        vic_catch_up(m);
        c64_vic_set_bank(&m->vic, (uint16_t)((3u - (driven & 3u)) << 14));
    }
    if (m->has_drive) {
        c64_drive_set_c64_lines(&m->drive, c64_pulls(driven));
    }
}

/* ---- The scheduler's clock ------------------------------------------------------- */

static EmuTime sched_now(void *user)
{
    return c64_machine_now((const C64Machine *)user);
}

static void sched_sooner(void *user, EmuTime when)
{
    C64Machine *m = (C64Machine *)user;
    uint32_t limit = cpu_cycle(m, when);
    if (limit < m->cpu.limit) {
        m->cpu.limit = limit;
    }
}

/* ---- API ------------------------------------------------------------------------- */

C64Machine *c64_machine_create(const C64Model *model, const C64Roms *roms)
{
    C64Machine *m = CORE_NEW(C64Machine);
    M6502Bus bus;
    CiaBus cia1, cia2;
    uint32_t ram_at[M6502_PAGE_COUNT];
    unsigned i;
    m->model = model;
    m->roms = *roms;
    if (!c64_vic_init(&m->vic, model->vic, m->ram, m->roms.chargen, m->color)) {
        core_free(m);
        return NULL;
    }
    memset(&bus, 0, sizeof bus);
    bus.user = m;
    bus.read = on_read;
    bus.write = on_write;
    bus.halt = on_halt;
    bus.mark = on_mark;
    m6502_init(&m->cpu, &m6502_nmos, &bus);
    m6502_watches_init(&m->watch, &m->cpu);
    for (i = 0; i < M6502_PAGE_COUNT; i++) {
        ram_at[i] = i * M6502_PAGE_SIZE;           /* the RAM under everything */
    }
    emu_watches_map(&m->watch, ram_at);
    memset(&cia1, 0, sizeof cia1);
    cia1.user = m;
    cia1.in = cia1_in;
    cia_init(&m->cia1, model->cia, &cia1, model->cpu_hz, model->power_hz);
    memset(&cia2, 0, sizeof cia2);
    cia2.user = m;
    cia2.in = cia2_in;
    cia2.out = cia2_out;
    cia_init(&m->cia2, model->cia, &cia2, model->cpu_hz, model->power_hz);
    emu_sched_init(&m->sched, sched_now, sched_sooner, m);
    m->cia1_event = emu_sched_add(&m->sched, "cia1", on_cia1_event, m);
    m->cia2_event = emu_sched_add(&m->sched, "cia2", on_cia2_event, m);
    m->tape_event = emu_sched_add(&m->sched, "tape", on_tape_event, m);
    m->has_drive = roms->drive != NULL;
    if (m->has_drive) {
        c64_drive_init(&m->drive, roms->drive, roms->dos, 8);
        emu_clock_init(&m->drive_clock, C64_DRIVE_HZ, 1, model->cpu_hz);
    }
    emu_sound_init(&m->sound, &m->sched, model->cpu_hz);
    sid_init(&m->sid, model->sid, &m->sound, model->cpu_hz, model->cpu_hz);
    c64_machine_power_on(m);
    return m;
}

void c64_machine_destroy(C64Machine *m)
{
    if (m == NULL) {
        return;
    }
    sid_fini(&m->sid);
    emu_watches_fini(&m->watch);
    tape_close(&m->tape);
    c64_cart_close(&m->cart);
    if (m->has_drive) {
        c64_drive_fini(&m->drive);
    }
    emu_sound_fini(&m->sound);
    c64_vic_fini(&m->vic);
    core_free(m);
}

void c64_machine_reset(C64Machine *m)
{
    EmuTime now = c64_machine_now(m);
    m6502_reset(&m->cpu);
    if (m->has_drive) {                  /* the serial bus's /RESET */
        drive_catch_up(m);
        c64_drive_reset(&m->drive);
    }
    c64_vic_run(&m->vic, now);
    c64_vic_reset(&m->vic, now);
    cia_reset(&m->cia1, now);
    cia_reset(&m->cia2, now);
    sid_reset(&m->sid, now);
    m->port_dir = 0;
    m->port_data = 0;
    m->port_charge = 0;
    m->port_fade_at = 0;
    m->pla = 7u;
    m->nmi_low_at = NEVER;
    m->cart_nmi = false;
    if (m->cart.type != NULL) {
        c64_cart_reset(&m->cart, now);
        m->cart.changed = false;
    }
    m->tape_motor = true;          /* bit 5 an input: low */
    m->tape_out = true;            /* bit 3 an input: pulled up */
    m->tape_out_rise = NEVER;
    remap(m);
    follow_tape(m);
    follow_vic(m);
    follow_cia1(m);
    follow_cia2(m);
}

void c64_machine_power_on(C64Machine *m)
{
    unsigned i;
    for (i = 0; i < C64_RAM_SIZE; i++) {
        m->ram[i] = (i & 0x40u) != 0 ? 0xFFu : 0x00u;   /* the chips' stripes, VICE's */
    }
    memset(m->color, 0, sizeof m->color);
    m->cpu.r.a = m->cpu.r.x = m->cpu.r.y = 0;
    m->cpu.r.s = 0;
    m->cpu.r.p = M6502_FLAG_U;
    c64_machine_reset(m);
}

/* The CPU's cycles rebased once a slice is past, so they never wrap. */
static void rebase(C64Machine *m)
{
    uint32_t done = m->cpu.t;
    if (done < SLICE_CYCLES) {
        return;
    }
    done -= REBASE_KEEP;
    m6502_rebase(&m->cpu, done);
    m->slice_start += done;
}

EmuStop c64_machine_run(C64Machine *m, EmuTime until)
{
    EmuStop stop = EMU_STOP_TIME;
    emu_watches_rearm(&m->watch);
    while (c64_machine_now(m) < until) {
        EmuTime end;
        M6502Stop why;
        emu_sched_run_due(&m->sched, c64_machine_now(m));
        end = CORE_MIN(until, emu_sched_next(&m->sched));
        end = CORE_MIN(end, m->slice_start + 2u * SLICE_CYCLES);
        if (m->lockstep) {
            end = c64_machine_now(m) + 1u;
        }
        why = m6502_run(&m->cpu, cpu_cycle(m, end));
        if (m->lockstep) {
            c64_vic_run(&m->vic, c64_machine_now(m));
            follow_vic(m);
        }
        if (why != M6502_STOP_LIMIT) {
            stop = emu_stop_of(why == M6502_STOP_MARK, m->watch.hit);
            break;
        }
        rebase(m);
    }
    c64_vic_run(&m->vic, c64_machine_now(m));
    follow_vic(m);
    drive_catch_up(m);
    emu_sound_flush(&m->sound);
    return stop;
}

void c64_machine_start(C64Machine *m)
{
    if (m->cpu.reset_pending) {
        c64_machine_run(m, c64_machine_now(m) + 1u);   /* the sequence alone: past it */
    }
}

EmuStop c64_machine_run_frame(C64Machine *m)
{
    return c64_machine_run(m, c64_machine_now(m) + c64_vic_frame_cycles(&m->vic));
}

void c64_machine_request_stop(C64Machine *m)
{
    m6502_request_stop(&m->cpu);
}

void c64_machine_set_key(C64Machine *m, unsigned key, bool down)
{
    uint8_t bit = (uint8_t)(1u << (key & 7u));
    if (key >= C64_KEYS) {
        return;
    }
    m->keys[key >> 3] = (uint8_t)(down ? m->keys[key >> 3] | bit : m->keys[key >> 3] & ~bit);
}

void c64_machine_set_restore(C64Machine *m, bool down)
{
    if (down && !m->restore && !m->cart.nmi) {
        nmi_fall(m);
    }
    m->restore = down;
}

bool c64_machine_insert_cart(C64Machine *m, const uint8_t *data, size_t size, CoreError *err)
{
    C64Cart cart;
    if (!c64_cart_open(&cart, data, size, err)) {
        return false;
    }
    c64_cart_close(&m->cart);
    m->cart = cart;
    c64_machine_reset(m);
    return true;
}

void c64_machine_eject_cart(C64Machine *m)
{
    c64_cart_close(&m->cart);
    c64_machine_reset(m);
}

void c64_machine_move_cart(C64Machine *to, C64Machine *from)
{
    if (from->cart.type != NULL) {
        c64_cart_close(&to->cart);
        to->cart = from->cart;
        memset(&from->cart, 0, sizeof from->cart);
        c64_machine_reset(to);
    }
}

bool c64_machine_cart_saved(C64Machine *m)
{
    bool modified = m->cart.modified;
    m->cart.modified = false;
    return modified;
}

bool c64_machine_freeze(C64Machine *m)
{
    bool held = m->cart_nmi;
    if (m->cart.type == NULL || !c64_cart_freeze(&m->cart)) {
        return false;
    }
    if (!held && !m->cart.nmi && !m->restore) {     /* a button not holding /NMI: its edge */
        nmi_fall(m);
    }
    follow_cart(m);                                  /* one holding it: the edge there */
    return true;
}

void c64_machine_set_joystick(C64Machine *m, unsigned port, uint8_t held)
{
    if (port == 1u || port == 2u) {
        m->joy[port - 1u] = (uint8_t)(held & 0x1Fu);
    }
}

CoreStatus c64_machine_insert_tape(C64Machine *m, const uint8_t *data, size_t size,
                                   CoreError *error)
{
    Tape tape;
    uint8_t blank[TAPE_C64_HEADER];
    CoreStatus status;
    if (data == NULL) {
        tape_c64_header(blank, m->model->cpu_hz);
        data = blank;
        size = sizeof blank;
    }
    status = tape_open(&tape, data, size, m->model->cpu_hz, error);
    if (status != CORE_STATUS_OK) {
        return status;
    }
    if (tape.format != TAPE_C64_TAP) {
        tape_close(&tape);
        return core_error_set(error, CORE_STATUS_PARSE_ERROR, "not a C64 tape (.tap)");
    }
    c64_machine_eject_tape(m);
    m->tape = tape;
    follow_tape(m);
    return CORE_STATUS_OK;
}

void c64_machine_eject_tape(C64Machine *m)
{
    c64_machine_press_play(m, false);
    tape_close(&m->tape);
    m->tape_written = false;
    follow_tape(m);
}

void c64_machine_press_play(C64Machine *m, bool down)
{
    m->tape_pressed = down && tape_loaded(&m->tape);
    if (!m->tape_pressed) {
        m->tape_recording = false;
    }
    follow_tape(m);
}

void c64_machine_press_record(C64Machine *m)
{
    if (!tape_loaded(&m->tape)) {
        return;
    }
    tape_stop(&m->tape, c64_machine_now(m));
    m->tape_pressed = true;
    m->tape_recording = true;
    m->tape_out_rise = NEVER;
    follow_tape(m);
}

void c64_machine_tape_written(C64Machine *m)
{
    m->tape_written = true;
    if (!m->tape_out_run) {
        tape_c64_index(&m->tape);
    }
}

bool c64_machine_tape_saved(C64Machine *m)
{
    bool written = m->tape_written;
    m->tape_written = false;
    return written;
}

uint8_t c64_machine_peek(const C64Machine *m, uint16_t address)
{
    unsigned page = address / M6502_PAGE_SIZE;
    EmuTime now = c64_machine_now(m);
    if (address < 2u) {
        return address == 0 ? m->port_dir : port_read(m);
    }
    if (page == 0) {
        return m->ram[address];
    }
    if (m->page_read[page] != NULL) {
        return m->page_read[page][address & M6502_PAGE_MASK];
    }
    if (!m->io_mapped || (address & 0xF000u) != 0xD000u) {
        return cart_read((C64Machine *)m, address, true);
    }
    switch ((address >> 8) & 0x0Fu) {
    case 0x0: case 0x1: case 0x2: case 0x3:
        return c64_vic_peek(&m->vic, address & 0x3Fu);
    case 0x8: case 0x9: case 0xA: case 0xB:
        return (uint8_t)((m->vic.bus & 0xF0u) | m->color[address & 0x3FFu]);
    case 0xC:
        return cia_peek(&m->cia1, address & 0x0Fu, now);
    case 0xD:
        return cia_peek(&m->cia2, address & 0x0Fu, now);
    case 0x4: case 0x5: case 0x6: case 0x7:
        return sid_peek(&m->sid, address, now);
    default: {
        uint8_t value = m->vic.bus;
        if (m->cart.type != NULL) {
            c64_cart_io_read((C64Cart *)&m->cart, address, now, true, &value);
        }
        return value;
    }
    }
}

void c64_machine_poke(C64Machine *m, uint16_t address, uint8_t value)
{
    if (address < 2u) {
        port_write(m, address, value);
    } else if (address >= 0xD800u && address < 0xDC00u && m->io_mapped) {
        m->color[address & 0x3FFu] = (uint8_t)(value & 0x0Fu);
    } else {
        m->ram[address] = value;
    }
}

void c64_machine_set_breakpoint(C64Machine *m, uint16_t address, bool on)
{
    uint8_t bit = (uint8_t)(1u << (address & 7u));
    m->breaks[address >> 3] = (uint8_t)(on ? m->breaks[address >> 3] | bit
                                           : m->breaks[address >> 3] & ~bit);
    update_mark(m, address);
}

bool c64_machine_breakpoint(const C64Machine *m, uint16_t address)
{
    return (m->breaks[address >> 3] >> (address & 7u)) & 1u;
}

void c64_machine_set_watches(C64Machine *m, const EmuWatch *watches, unsigned count)
{
    emu_watches_set(&m->watch, watches, count);
    m->cpu.bus.interrupt = m->watch.interrupts ? on_interrupt : NULL;   /* nothing without */
    map_again(m);
}

bool c64_machine_watch_hit(const C64Machine *m, unsigned *index)
{
    return emu_watches_hit(&m->watch, index);
}

void c64_machine_set_trap(C64Machine *m, uint16_t address, C64TrapFn fn, void *user)
{
    uint16_t old = m->trap_at;
    m->trap_at = address;
    m->trap = fn;
    m->trap_user = user;
    update_mark(m, old);
    update_mark(m, address);
}

bool c64_machine_insert_disk(C64Machine *m, const uint8_t *data, size_t size, CoreError *err)
{
    C64Disk disk;
    if (!m->has_drive) {
        core_error_set(err, CORE_STATUS_UNSUPPORTED, "no 1541: its DOS is not among the firmware");
        return false;
    }
    if (!c64_disk_open(&disk, data, size, err)) {
        return false;
    }
    drive_catch_up(m);
    c64_drive_insert(&m->drive, &disk);
    return true;
}

void c64_machine_eject_disk(C64Machine *m)
{
    if (m->has_drive) {
        drive_catch_up(m);
        c64_drive_insert(&m->drive, NULL);
    }
}

bool c64_machine_move_disk(C64Machine *to, C64Machine *from)
{
    bool written;
    if (!to->has_drive || !c64_machine_has_disk(from)) {
        return false;
    }
    drive_catch_up(from);
    drive_catch_up(to);
    written = from->drive.written;
    c64_drive_insert(&to->drive, &from->drive.disk);
    to->drive.written = written;
    return true;
}

bool c64_machine_has_disk(const C64Machine *m)
{
    return m->has_drive && m->drive.disk.loaded;
}

void c64_machine_set_write_protect(C64Machine *m, bool on)
{
    if (c64_machine_has_disk(m)) {
        drive_catch_up(m);
        m->drive.disk.write_protected = on;
    }
}

bool c64_machine_disk_saved(C64Machine *m)
{
    return m->has_drive && c64_drive_disk_saved(&m->drive);
}

bool c64_machine_drive_busy(const C64Machine *m)
{
    return m->has_drive && c64_drive_motor(&m->drive);
}

void c64_machine_set_fast_load(C64Machine *m, bool on)
{
    static const uint16_t TRAPS[] = { C64_TRAP_HEADER, C64_TRAP_DATA, C64_TRAP_WRITE_HEADER,
                                      C64_TRAP_WRITE_DATA, C64_TRAP_DISK_OPEN,
                                      C64_TRAP_DISK_DATA };
    size_t i;
    m->fast_load = on;
    m->disk_loaded = false;
    for (i = 0; i < CORE_ARRAY_COUNT(TRAPS); i++) {
        update_mark(m, TRAPS[i]);
    }
}

bool c64_machine_tape_busy(const C64Machine *m)
{
    return m->tape.playing || (m->tape_recording && m->tape_motor)
           || (m->tape_pressed && m->cpu.r.pc >= C64_FOUND_WAIT
               && m->cpu.r.pc <= C64_FOUND_WAIT_END);
}
