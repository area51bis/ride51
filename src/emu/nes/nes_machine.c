/*
 * emu/nes/nes_machine.c - A NES (see nes_machine.h).
 */
#include "emu/nes/nes_machine.h"

#include "core/alloc.h"
#include "emu/nes/nes_fds.h"

#include <string.h>

#define SLICE_CYCLES 0x10000u     /* the CPU's cycles are rebased this often ... */
#define REBASE_KEEP  0x400u       /* ... but for these, more than an instruction and a DMA */
#define RAM_PAGES    4u           /* 0000h-1FFFh */
#define LOW_PAGE     12u          /* 6000h: PRG RAM */
#define ROM_PAGE     16u          /* 8000h: PRG ROM */
#define PAGES_SLOT   (NES_PRG_BANK / M6502_PAGE_SIZE)
#define REG_OAM_DMA  0x14u
#define REG_PAD1     0x16u
#define REG_PAD2     0x17u
#define REG_OAMDATA  4u
#define REG_STATUS   0x15u        /* the APU's */
#define REG_FRAME    0x17u
#define MIC_BIT      0x04u        /* 4016h's: the Famicom's microphone */
#define IRQ_FRAME    0u           /* the CPU's IRQ sources */
#define IRQ_DMC      1u
#define IRQ_CART     2u
#define IRQ_HELD     3u           /* the frame IRQ's flag, read and not cleared yet */
#define RESET_WRITE  2u           /* 4017h counts as written this many cycles before a reset
                                     (the sequence's 7: blargg's 9 to 12 before the first
                                     instruction) */
#define NEVER        NES_APU_NEVER

/* Each nametable quarter's 1 KB by the mirroring: 0-1 the VRAM's, 2-3 the cartridge's. */
static const uint8_t QUARTERS[NES_MIRROR_MAPPED][4] = {
    { 0, 0, 1, 1 }, { 0, 1, 0, 1 }, { 0, 0, 0, 0 }, { 1, 1, 1, 1 }, { 0, 1, 2, 3 },
};

/* ---- Time ------------------------------------------------------------------------ */

/* The CPU's current cycle, absolute. */
/* An absolute cycle as the CPU counts it (M6502_NEVER for NEVER, 0 if past). */
static uint32_t cpu_cycle(const NesMachine *m, uint64_t cycle)
{
    if (cycle == NEVER) {
        return M6502_NEVER;
    }
    return cycle > m->slice_start ? (uint32_t)(cycle - m->slice_start) : 0u;
}

/* An APU's IRQ flag set at `cycle` pulls /IRQ from the next. */
static uint32_t irq_cycle(const NesMachine *m, uint64_t cycle)
{
    return cpu_cycle(m, cycle == NEVER ? NEVER : cycle + 1u);
}

/* What the APU will do given to the CPU: its IRQs, and RDY for the DMC's or OAM's DMA. */
static void follow_apu(NesMachine *m)
{
    uint64_t until, held = nes_apu_frame_irq_held(&m->apu, &until);
    m6502_set_irq_window(&m->cpu, IRQ_HELD, irq_cycle(m, held), irq_cycle(m, until));
    m6502_set_irq(&m->cpu, IRQ_FRAME, irq_cycle(m, nes_apu_frame_irq_at(&m->apu)));
    m6502_set_irq(&m->cpu, IRQ_DMC, irq_cycle(m, nes_apu_dmc_irq_at(&m->apu)));
    m->cpu.halt_at = cpu_cycle(m, CORE_MIN(m->oam_at, nes_apu_dma_at(&m->apu)));
}

/* The external data bus (open bus): the CPU's last byte, but for the cycle after a read of
 * 4015h (inside the 2A03: the internal bus only) or a DMA's access (the external only). */
static uint8_t open_bus(const NesMachine *m)
{
    return nes_machine_cycle(m) == m->bus_at ? m->bus : m->cpu.data;
}

/* The external bus left at `value` for the next cycle, the CPU's (internal) as it was. */
static void external_only(NesMachine *m, uint8_t value)
{
    m->bus = value;
    m->bus_at = nes_machine_cycle(m) + 1u;
}

/* When the access at the CPU's current cycle happens, `offset` ticks into it. */
static EmuTime access_time(const NesMachine *m, unsigned offset)
{
    return nes_machine_now(m) + offset;
}

/* The CPU's run ends by `when` (its limit lowered). */
static void stop_by(NesMachine *m, EmuTime when)
{
    uint32_t limit = cpu_cycle(m, (when + m->model->cpu_div - 1u) / m->model->cpu_div);
    if (limit < m->cpu.limit) {
        m->cpu.limit = limit;
    }
}

/* The CPU cycle that samples a PPU's line changed at `when` (the NMI's, the mapper's IRQ). */
static uint64_t sampling_cycle(const NesMachine *m, EmuTime when)
{
    uint64_t div = m->model->cpu_div;
    EmuTime sampled = when > m->timing.nmi ? when - m->timing.nmi : 0u;
    return (sampled + div - 1u) / div;
}

/* An NMI edge the PPU made given to the CPU, with the cycle that samples it, unless the
 * line fell again (an access at `access`, 0 for none, cleared PPUCTRL's bit or the flag)
 * before that sampling: the CPU never saw it. The next edge the PPU foresees scheduled (a
 * tick after it, so the PPU has run its dot). */
static void follow_ppu(NesMachine *m, EmuTime access)
{
    EmuTime edge, next;
    if (nes_ppu_take_nmi(&m->ppu, &edge)) {
        uint64_t cycle = sampling_cycle(m, edge);
        if (nes_ppu_nmi_line(&m->ppu) || cycle * m->model->cpu_div + m->timing.nmi < access) {
            m6502_nmi(&m->cpu, cpu_cycle(m, cycle));
        }
    }
    next = nes_ppu_next_nmi(&m->ppu);
    if (next == EMU_TIME_NEVER) {
        emu_sched_cancel(&m->sched, m->nmi_event);
    } else {
        emu_sched_at(&m->sched, m->nmi_event, next + 1u);
    }
}

static void on_nmi_event(void *user, EmuTime when)
{
    NesMachine *m = (NesMachine *)user;
    CORE_UNUSED(when);
    nes_ppu_sync(&m->ppu, nes_machine_now(m));
    follow_ppu(m, 0);
}

/* A BRK's or an IRQ's sequence chooses its vector: the NMI's event, if it is due within
 * the instruction, run now. */
static void on_catch_up(void *user, M6502 *c)
{
    NesMachine *m = (NesMachine *)user;
    CORE_UNUSED(c);
    if (emu_sched_when(&m->sched, m->nmi_event) <= nes_machine_now(m)) {
        on_nmi_event(m, nes_machine_now(m));
    }
}

/* ---- The mapper's IRQ ------------------------------------------------------------ */

/* The mapper's IRQ given to the CPU: held, or at the cycle its timers foresee, or at the
 * A12 rise the PPU foresees that sets it (asked again a frame on if it does not come by
 * then). */
static void follow_cart(NesMachine *m)
{
    const NesMapper *mapper = m->cart.mapper;
    unsigned rises;
    EmuTime at = EMU_TIME_NEVER, horizon = EMU_TIME_NEVER;
    m->ppu.a12_dirty = false;
    if (m->cart.prg != NULL && m->cart.irq) {
        emu_sched_cancel(&m->sched, m->cart_event);
        return;   /* held since the rise (on_a12_rise) or the timer's cycle */
    }
    if (m->cart.prg != NULL && mapper->irq_at != NULL) {
        m6502_set_irq(&m->cpu, IRQ_CART, cpu_cycle(m, mapper->irq_at(&m->cart)));
        return;
    }
    rises = m->cart.prg != NULL && mapper->irq_rises != NULL ? mapper->irq_rises(&m->cart) : 0u;
    if (rises != 0) {
        at = nes_ppu_a12_rise_at(&m->ppu, rises, &horizon);
    }
    if (m->cart.prg != NULL && mapper->irq_lines != NULL) {
        unsigned lines = m->ppu.chip->lines;
        unsigned ahead = mapper->irq_lines(&m->cart, m->ppu.line, lines);
        at = ahead != NES_CART_NO_LINE
                 ? nes_ppu_time_of(&m->ppu, (m->ppu.line + ahead) % lines, NES_PPU_LINE_DOT)
                 : EMU_TIME_NEVER;
    }
    m6502_set_irq(&m->cpu, IRQ_CART,
                  at == EMU_TIME_NEVER ? M6502_NEVER : cpu_cycle(m, sampling_cycle(m, at)));
    if (horizon == EMU_TIME_NEVER) {
        emu_sched_cancel(&m->sched, m->cart_event);
    } else {
        emu_sched_at(&m->sched, m->cart_event, horizon);
    }
}

/* What the IRQ depends on in the PPU changed (a register's access). */
static void follow_a12(NesMachine *m)
{
    if (m->ppu.a12_dirty) {
        follow_cart(m);
    }
}

static void on_cart_event(void *user, EmuTime when)
{
    NesMachine *m = (NesMachine *)user;
    CORE_UNUSED(when);
    nes_ppu_sync(&m->ppu, nes_machine_now(m));
    follow_cart(m);
}

/* A counted rise of A12, as the PPU runs: the mapper's counter clocked; its IRQ held from the
 * cycle that samples it (as foreseen). */
static void remap(NesMachine *m);

/* A line's start, as the PPU runs: the mapper's count; its IRQ held from the cycle that
 * samples it (as foreseen). */
static void on_line(void *user, unsigned line, unsigned lines, bool rendering, EmuTime when)
{
    NesMachine *m = (NesMachine *)user;
    bool held = m->cart.irq;
    if (m->cart.mapper->ppu_line(&m->cart, line, lines, rendering) & NES_CART_BANKS) {
        remap(m);
    }
    if (m->cart.irq && !held) {
        m6502_set_irq(&m->cpu, IRQ_CART, cpu_cycle(m, sampling_cycle(m, when)));
    }
}

static void on_a12_rise(void *user, EmuTime when)
{
    NesMachine *m = (NesMachine *)user;
    bool held = m->cart.irq;
    m->cart.mapper->a12_rise(&m->cart);
    if (m->cart.irq && !held) {
        m6502_set_irq(&m->cpu, IRQ_CART, cpu_cycle(m, sampling_cycle(m, when)));
    }
}

/* ---- The controller ports ---------------------------------------------------------- */

/* What pad `port` latches: its buttons (the Famicom's pad 2 has no Select or Start). */
static uint8_t pad_state(const NesMachine *m, unsigned port)
{
    uint8_t held = m->pad[port];
    if (port == 1 && m->model->famicom) {
        held &= (uint8_t)~(NES_PAD_SELECT | NES_PAD_START);
    }
    return held;
}

/* OUT0 to the pads: high, they load their buttons (and keep them as it falls). */
static void set_strobe(NesMachine *m, bool high)
{
    unsigned port;
    if (high || m->strobe) {
        for (port = 0; port < NES_PADS; port++) {
            m->shift[port] = pad_state(m, port);
        }
    }
    m->strobe = high;
    m->strobe_at = NEVER;
}

/* A strobe written in a put cycle, by `now`'s start. */
static void settle_strobe(NesMachine *m, uint64_t now)
{
    if (m->strobe_at <= now) {
        set_strobe(m, m->strobe_next);
    }
}

static uint8_t read_pad(NesMachine *m, unsigned port, uint8_t bus)
{
    uint8_t bit;
    settle_strobe(m, nes_machine_cycle(m));
    if (m->strobe) {
        m->shift[port] = pad_state(m, port);
    }
    bit = m->shift[port] & 1u;
    if (!m->strobe) {
        m->shift[port] = (uint8_t)(m->shift[port] >> 1 | 0x80u);   /* then 1s */
    }
    if (port == 0 && m->model->famicom && m->microphone) {
        bit |= MIC_BIT;
    }
    return (uint8_t)((bus & 0xE0u) | bit);
}

/* 4016h's bit 0: OUT0 takes it as a get cycle ends (get cycles are odd). */
static void write_strobe(NesMachine *m, uint8_t value)
{
    uint64_t now = nes_machine_cycle(m);
    bool high = (value & 1u) != 0;
    settle_strobe(m, now - 1u);   /* one reaching them after this cycle is overwritten */
    if (now & 1u) {
        set_strobe(m, high);
    } else {
        m->strobe_next = high;
        m->strobe_at = now + 2u;
    }
}

/* ---- The bus: areas by page ------------------------------------------------------- */

static uint8_t read_none(NesMachine *m, M6502 *c, uint16_t address)
{
    CORE_UNUSED(c);
    CORE_UNUSED(address);
    return open_bus(m);
}

static void write_none(NesMachine *m, M6502 *c, uint16_t address, uint8_t value)
{
    CORE_UNUSED(m);
    CORE_UNUSED(c);
    CORE_UNUSED(address);
    CORE_UNUSED(value);
}

static uint8_t read_ppu(NesMachine *m, M6502 *c, uint16_t address)
{
    EmuTime now = access_time(m, m->timing.read);
    uint8_t value;
    CORE_UNUSED(c);
    value = nes_ppu_read(&m->ppu, address & 7u, now);
    follow_ppu(m, now);
    follow_a12(m);
    return value;
}

/* A PPU register written; what the mapper's IRQ depends on followed by the caller. */
static void ppu_write(NesMachine *m, unsigned reg, uint8_t value)
{
    EmuTime now = access_time(m, m->timing.write);
    nes_ppu_write(&m->ppu, reg, value, now);
    follow_ppu(m, now);
}

static void cart_before(NesMachine *m);
static void cart_after(NesMachine *m, unsigned changed);

static void write_ppu(NesMachine *m, M6502 *c, uint16_t address, uint8_t value)
{
    CORE_UNUSED(c);
    ppu_write(m, address & 7u, value);
    if ((address == 0x2000u || address == 0x2001u) && m->cart.prg != NULL &&
        m->cart.mapper->ppu_write != NULL) {
        cart_before(m);
        cart_after(m, m->cart.mapper->ppu_write(&m->cart, address, value));
    }
    follow_a12(m);
}

static uint8_t read_cart(NesMachine *m, M6502 *c, uint16_t address);

/* 4000h-47FFh: the APU's status at 4015h, the pads at 4016h-4017h; above 401Fh the
 * cartridge's. */
static uint8_t read_io(NesMachine *m, M6502 *c, uint16_t address)
{
    if (address >= 0x4020u) {
        return read_cart(m, c, address);
    }
    if (address == 0x4000u + REG_PAD1 || address == 0x4000u + REG_PAD2) {
        return read_pad(m, address & 1u, open_bus(m));
    }
    if (address == 0x4000u + REG_STATUS) {   /* bit 5 the internal bus's, which it alone sets */
        uint8_t value = nes_apu_read_status(&m->apu, nes_machine_cycle(m), c->data);
        external_only(m, open_bus(m));
        follow_apu(m);
        return value;
    }
    return open_bus(m);
}

static uint8_t read_cart(NesMachine *m, M6502 *c, uint16_t address);
static void write_cart(NesMachine *m, M6502 *c, uint16_t address, uint8_t value);

static void write_io(NesMachine *m, M6502 *c, uint16_t address, uint8_t value)
{
    unsigned reg = address - 0x4000u;
    if (reg < NES_IO_REGS) {
        m->io_written[reg] = value;
    }
    if (address >= 0x4020u) {
        write_cart(m, c, address, value);
    } else if (reg == REG_OAM_DMA) {
        m->dma_page = value;
        m->oam_at = nes_machine_cycle(m) + 1u;   /* RDY: the next read halts */
        follow_apu(m);
    } else if (reg == REG_PAD1) {
        write_strobe(m, value);
    } else if (reg < REG_OAM_DMA || reg == REG_STATUS || reg == REG_FRAME) {
        nes_apu_write(&m->apu, nes_machine_cycle(m), reg, value);
        follow_apu(m);
    }
}

#define EX_CHR_MASK 0x3FFFFu   /* the extended attributes' CHR: 256 KB, 5130h the rest */

/* The cartridge before an access to it: the PPU brought up to it (it saw the old banks; a
 * counter of its A12 is clocked up to now), its timers and its sound run to it. */
static void cart_before(NesMachine *m)
{
    if (m->cart.mapper->sound != NULL) {
        nes_apu_sync(&m->apu, nes_machine_cycle(m));
    }
    if (m->cart.mapper->a12_rise != NULL || m->cart.mapper->ppu_line != NULL) {
        nes_ppu_sync(&m->ppu, access_time(m, m->timing.write));
    }
    if (m->cart.mapper->sync != NULL) {
        m->cart.mapper->sync(&m->cart, nes_machine_cycle(m));
    }
    m->cart_held = m->cart.irq;
}

/* What an access to the cartridge changed (NES_CART_*) followed. */
static void cart_after(NesMachine *m, unsigned changed)
{
    if (changed & NES_CART_BANKS) {
        nes_ppu_sync(&m->ppu, access_time(m, m->timing.write));
        remap(m);
    }
    if (changed & NES_CART_IRQ) {
        if (m->cart.irq && !m->cart_held) {   /* set by the access itself */
            m6502_set_irq(&m->cpu, IRQ_CART, cpu_cycle(m, nes_machine_cycle(m)));
        }
        follow_cart(m);
    }
}

static void write_cart(NesMachine *m, M6502 *c, uint16_t address, uint8_t value)
{
    CORE_UNUSED(c);
    if (m->cart.prg == NULL || m->cart.mapper->write == NULL) {
        return;
    }
    cart_before(m);
    cart_after(m, nes_cart_write(&m->cart, nes_machine_cycle(m), address, value));
}

/* A read where the cartridge maps no memory: its registers', or the open bus. */
static uint8_t read_cart(NesMachine *m, M6502 *c, uint16_t address)
{
    unsigned changed = 0;
    uint8_t value;
    CORE_UNUSED(c);
    if (m->cart.prg == NULL || m->cart.mapper->read == NULL) {
        return open_bus(m);
    }
    cart_before(m);
    value = m->cart.mapper->read(&m->cart, nes_machine_cycle(m), address, open_bus(m),
                                 &changed);
    cart_after(m, changed);
    return value;
}

typedef enum Area { AREA_RAM, AREA_PPU, AREA_IO, AREA_CART, AREA_COUNT } Area;

static const struct {
    uint8_t (*read)(NesMachine *m, M6502 *c, uint16_t address);
    void    (*write)(NesMachine *m, M6502 *c, uint16_t address, uint8_t value);
} AREAS[AREA_COUNT] = {
    { read_none, write_none },   /* RAM: always mapped */
    { read_ppu, write_ppu },
    { read_io, write_io },
    { read_cart, write_cart },   /* what the cartridge maps no memory at */
};

/* Each 2 KB page's area. */
static const uint8_t PAGE_AREA[M6502_PAGE_COUNT] = {
    AREA_RAM, AREA_RAM, AREA_RAM, AREA_RAM, AREA_PPU, AREA_PPU, AREA_PPU, AREA_PPU,
    AREA_IO, AREA_CART, AREA_CART, AREA_CART, AREA_CART, AREA_CART, AREA_CART, AREA_CART,
    AREA_CART, AREA_CART, AREA_CART, AREA_CART, AREA_CART, AREA_CART, AREA_CART, AREA_CART,
    AREA_CART, AREA_CART, AREA_CART, AREA_CART, AREA_CART, AREA_CART, AREA_CART, AREA_CART,
};

/* A read or write where the map has no page. */
static uint8_t area_read(NesMachine *m, M6502 *c, uint16_t address)
{
    return AREAS[PAGE_AREA[address >> M6502_PAGE_SHIFT]].read(m, c, address);
}

static void area_write(NesMachine *m, M6502 *c, uint16_t address, uint8_t value)
{
    AREAS[PAGE_AREA[address >> M6502_PAGE_SHIFT]].write(m, c, address, value);
}

/* A read as the map has it: its page's byte, or its area's. */
static uint8_t map_read(NesMachine *m, M6502 *c, uint16_t address)
{
    const uint8_t *page = m->page_read[address >> M6502_PAGE_SHIFT];
    return page != NULL ? page[address & M6502_PAGE_MASK] : area_read(m, c, address);
}

/* A page holding watched memory: the access watched, then made as the map has it. */
static CORE_NOINLINE uint8_t watched_read(NesMachine *m, M6502 *c, uint16_t address)
{
    m6502_watches_access(&m->watch, c, address, EMU_WATCH_READ);
    return map_read(m, c, address);
}

static CORE_NOINLINE void watched_write(NesMachine *m, M6502 *c, uint16_t address,
                                        uint8_t value)
{
    m6502_watches_access(&m->watch, c, address, EMU_WATCH_WRITE);
    nes_machine_write(m, address, value);
}

static uint8_t on_read(void *user, M6502 *c, uint16_t address)
{
    NesMachine *m = (NesMachine *)user;
    if (CORE_UNLIKELY(emu_watches_page(&m->watch, address))) {
        return watched_read(m, c, address);
    }
    return area_read(m, c, address);
}

static void on_write(void *user, M6502 *c, uint16_t address, uint8_t value)
{
    NesMachine *m = (NesMachine *)user;
    if (CORE_UNLIKELY(emu_watches_page(&m->watch, address))) {
        watched_write(m, c, address, value);
    } else {
        area_write(m, c, address, value);
    }
}

/* An interrupt taken, watched by its vector. */
static void on_interrupt(void *user, M6502 *c, uint16_t vector)
{
    CORE_UNUSED(c);
    emu_watches_vector(&((NesMachine *)user)->watch, vector);
}

/* A read on the CPU's bus at its current cycle, as the CPU makes it (the DMA's). */
static uint8_t bus_read(NesMachine *m, uint16_t address)
{
    uint8_t value = map_read(m, &m->cpu, address);
    m->cpu.data = value;
    return value;
}

/* A DMA's read: the external bus only. While the halted CPU's address is in 4000h-401Fh,
 * the 2A03's registers answer too, at the DMA address's low 5 bits (Mesen's, AccuracyCoin):
 * 4015h is read (its flag cleared; bit 5 the external value's) without driving the bus, a
 * pad drives its bits under the external value's open ones (not clocked again right after
 * a read of its port by the CPU or the DMA: `*last`). Else 4000h-401Fh is open on the
 * external bus. */
static uint8_t dma_read(NesMachine *m, uint16_t address, bool apu, uint16_t *last)
{
    uint8_t internal = m->cpu.data, value, seen;
    uint16_t reg = (uint16_t)(0x4000u | (address & 0x1Fu));
    bool here = (address & 0xFFE0u) == 0x4000u;
    value = here ? open_bus(m) : bus_read(m, address);   /* the registers: below */
    m->cpu.data = internal;
    seen = value;
    if (apu && reg == 0x4000u + REG_STATUS) {
        seen = nes_apu_read_status(&m->apu, nes_machine_cycle(m), value);   /* bit 5: the bus's */
        follow_apu(m);
    } else if (apu && (reg == 0x4000u + REG_PAD1 || reg == 0x4000u + REG_PAD2)) {
        bool again = *last == reg && !m->model->famicom;
        value = seen = again ? open_bus(m) : read_pad(m, reg & 1u, value);
    }
    *last = apu ? reg : address;
    external_only(m, value);
    return seen;
}

/* RDY: the DMAs (nes_machine.h). The halted cycle repeats the CPU's read; then each cycle
 * a get or a put: the DMC's read on a get once its dummy cycle is done, else OAM's read,
 * OAM's write on a put after its read, else the CPU's read again (an alignment, the DMC's
 * dummy). A DMC request that comes during OAM DMA takes OAM's cycles as its halt and
 * dummy. The DMC stopped (4015h) before the halted cycle drops its DMA; as that cycle
 * starts, the DMA ends after it; later, after the cycle that follows (Mesen's). */
static void on_halt(void *user, M6502 *c, uint16_t address)
{
    NesMachine *m = (NesMachine *)user;
    uint64_t now = nes_machine_cycle(m), stop = nes_apu_dmc_stop_at(&m->apu);
    bool oam = m->oam_at <= now, dmc = nes_apu_dma_at(&m->apu) <= now && !(stop < now);
    bool dmc_halt = false, dmc_dummy = dmc, again = address != 0x4016u && address != 0x4017u;
    bool apu = (address & 0xFFE0u) == 0x4000u;
    uint16_t last = address;
    unsigned count = 0;
    uint8_t value = 0;
    if (!oam && !dmc) {
        follow_apu(m);
        return;
    }
    m->oam_at = NEVER;
    bus_read(m, address);
    c->t++;
    dmc = dmc && stop != now;
    while (dmc || oam) {
        bool get, stopped;
        now = nes_machine_cycle(m);
        get = (now & 1u) != 0;
        stop = nes_apu_dmc_stop_at(&m->apu);
        stopped = dmc && stop < now;
        if (!dmc && nes_apu_dma_at(&m->apu) <= now) {
            dmc = dmc_halt = dmc_dummy = true;
        }
        if (get && dmc && !dmc_halt && !dmc_dummy) {
            uint8_t byte = dma_read(m, nes_apu_dma_address(&m->apu), apu, &last);
            c->t++;
            nes_apu_dma_done(&m->apu, now, byte);
            dmc = false;
            continue;
        }
        dmc = dmc && !stopped;
        if (dmc_halt) {
            dmc_halt = false;
        } else {
            dmc_dummy = false;
        }
        if (get && oam) {
            value = dma_read(m, (uint16_t)(m->dma_page << 8 | count >> 1), apu, &last);
            count++;
        } else if (!get && oam && (count & 1u)) {
            ppu_write(m, REG_OAMDATA, value);
            external_only(m, value);
            oam = ++count < 512u;
        } else if (again) {
            bus_read(m, address);
        }
        c->t++;
    }
    follow_apu(m);
    follow_a12(m);
}

static M6502MarkResult on_mark(void *user, M6502 *c)
{
    return nes_machine_breakpoint((const NesMachine *)user, c->r.pc) ? M6502_MARK_STOP
                                                                      : M6502_MARK_RUN;
}

/* ---- The map ---------------------------------------------------------------------- */

/* Page `page`'s sides given to the CPU, but where watched memory is (the bus then). */
static void map_page(NesMachine *m, unsigned page, const uint8_t *read, uint8_t *write)
{
    bool watched = (m->watch.pages >> page) & 1u;
    m->page_read[page] = read;
    m->page_write[page] = write;
    m6502_map(&m->cpu, page, watched ? NULL : read, watched ? NULL : write);
}

/* The map given to the CPU again (the watched pages changed). */
static void map_again(NesMachine *m)
{
    unsigned page;
    for (page = 0; page < M6502_PAGE_COUNT; page++) {
        map_page(m, page, m->page_read[page], m->page_write[page]);
    }
}

/* The cartridge's banks and mirroring into the CPU's and PPU's maps. */
static void remap(NesMachine *m)
{
    NesCart *cart = &m->cart;
    const uint8_t *latches[2][2], *sprites[8];
    unsigned page;
    bool latched;
    for (page = LOW_PAGE; page < ROM_PAGE; page++) {
        uint32_t at = cart->low_bank + (page - LOW_PAGE) * M6502_PAGE_SIZE;
        uint8_t *ram = cart->ram != NULL && cart->ram_on ? cart->ram + (at & cart->ram_mask)
                                                          : NULL;
        bool locked = (cart->low_locked >> ((page - LOW_PAGE) * M6502_PAGE_SIZE / 0x800u)) & 1u;
        if (cart->low_rom) {
            map_page(m, page, cart->prg != NULL ? cart->prg + (at & cart->prg_mask) : NULL, NULL);
        } else {
            map_page(m, page, ram, cart->ram_writable && !locked ? ram : NULL);
        }
    }
    for (page = ROM_PAGE; page < M6502_PAGE_COUNT; page++) {
        unsigned slot = (page - ROM_PAGE) / PAGES_SLOT;
        bool ram = cart->prg != NULL && ((cart->prg_ram >> slot) & 1u);
        uint8_t *at = cart->prg != NULL && (!ram || cart->ram_on)
                          ? nes_cart_prg(cart, slot) +
                                ((page - ROM_PAGE) % PAGES_SLOT) * M6502_PAGE_SIZE
                          : NULL;
        map_page(m, page, at, ram && cart->ram_writable ? at : NULL);
    }
    latched = cart->prg != NULL && cart->chr_latched;
    for (page = 0; page < 4; page++) {
        latches[page >> 1][page & 1u] =
            latched ? cart->chr + cart->chr_latch[page >> 1][page & 1u] : NULL;
    }
    nes_ppu_latch_chr(&m->ppu, latched ? latches : NULL, cart->latch_rows);
    for (page = 0; page < 8 && cart->prg != NULL && cart->spr_split; page++) {
        sprites[page] = cart->chr + cart->spr_bank[page];
    }
    nes_ppu_map_sprite_chr(&m->ppu, cart->prg != NULL && cart->spr_split ? sprites : NULL);
    nes_ppu_ex_attributes(&m->ppu, cart->prg != NULL && cart->ex_attr ? cart->chip_ram : NULL,
                          cart->chr + cart->ex_chr, cart->chr_mask & EX_CHR_MASK);
    for (page = 0; page < 8 && !latched; page++) {
        uint8_t *chr = cart->prg != NULL ? nes_cart_chr(cart, page) : NULL;
        if (cart->prg != NULL && ((cart->chr_vram >> page) & 1u)) {
            chr = m->ppu.vram + ((cart->chr_vram_b >> page) & 1u) * 0x400u;
            nes_ppu_map_chr(&m->ppu, page, chr, chr);
        } else {
            nes_ppu_map_chr(&m->ppu, page, chr, cart->chr_ram ? chr : NULL);
        }
    }
    for (page = 0; page < 4; page++) {
        NesMirroring mirroring = cart->prg != NULL ? cart->mirroring : NES_MIRROR_VERTICAL;
        if (mirroring == NES_MIRROR_MAPPED) {
            const NesNtPage *nt = &cart->nt[page];
            uint8_t *at = nt->memory != NULL ? nt->memory : m->ppu.vram + nt->vram * 0x400u;
            nes_ppu_map_nt(&m->ppu, page, at, nt->memory == NULL || nt->writable ? at : NULL);
        } else {
            unsigned which = QUARTERS[mirroring][page];
            uint8_t *at = which < 2 ? m->ppu.vram + which * 0x400u
                                    : cart->four + (which - 2u) * 0x400u;
            nes_ppu_map_nt(&m->ppu, page, at, at);
        }
    }
    nes_ppu_watch_a12(&m->ppu, cart->prg != NULL && cart->mapper->a12_rise != NULL
                                   ? on_a12_rise : NULL, m);
    nes_ppu_watch_lines(&m->ppu, cart->prg != NULL && cart->mapper->ppu_line != NULL
                                     ? on_line : NULL, m);
}

/* ---- The scheduler's clock --------------------------------------------------------- */

static EmuTime sched_now(void *user)
{
    return nes_machine_now((const NesMachine *)user);
}

static void sched_sooner(void *user, EmuTime when)
{
    stop_by((NesMachine *)user, when);
}

/* ---- API ------------------------------------------------------------------------- */

NesMachine *nes_machine_create(const NesModel *model)
{
    NesMachine *m = CORE_NEW(NesMachine);
    M6502Bus bus;
    uint32_t ram_at[M6502_PAGE_COUNT];
    unsigned page, half = model->cpu_div / 2u;
    m->model = model;
    /* Mesen's: a read ticks the PPU to the cycle's half less 2, a write to its half, the
     * NMI line is sampled at its end less 1; a dot runs if it ends by then. */
    m->timing.read = (uint8_t)(half - 1u - model->ppu_div);
    m->timing.write = (uint8_t)(half + 1u);
    m->timing.nmi = (uint8_t)(model->cpu_div - 1u - model->ppu_div);
    memset(&bus, 0, sizeof bus);
    bus.user = m;
    bus.read = on_read;
    bus.write = on_write;
    bus.halt = on_halt;
    bus.mark = on_mark;
    bus.catch_up = on_catch_up;
    m6502_init(&m->cpu, model->cpu, &bus);
    m6502_watches_init(&m->watch, &m->cpu);
    for (page = 0; page < M6502_PAGE_COUNT; page++) {
        ram_at[page] = page < RAM_PAGES ? 0u : EMU_NO_RAM;
    }
    emu_watches_map(&m->watch, ram_at);
    m->watch.ram_mask = NES_RAM_SIZE - 1u;   /* the 2 KB seen four times */
    for (page = 0; page < RAM_PAGES; page++) {
        map_page(m, page, m->ram, m->ram);
    }
    nes_ppu_init(&m->ppu, model->ppu, model->ppu_div);
    emu_sched_init(&m->sched, sched_now, sched_sooner, m);
    m->nmi_event = emu_sched_add(&m->sched, "nmi", on_nmi_event, m);
    m->cart_event = emu_sched_add(&m->sched, "mapper", on_cart_event, m);
    emu_sound_init(&m->sound, &m->sched, model->master_hz);
    nes_apu_init(&m->apu, model->apu, &m->sound, model->cpu_div);
    ay_init(&m->psg, &m->sound, nes_model_cpu_hz(model) / 2u, model->master_hz, 1);
    ay_set_chip(&m->psg, 0, AY_CHIP_YM2149);
    m->oam_at = NEVER;
    m->bus_at = NEVER;
    remap(m);
    nes_machine_power_on(m);
    return m;
}

void nes_machine_destroy(NesMachine *m)
{
    if (m == NULL) {
        return;
    }
    nes_cart_close(&m->cart);
    emu_sound_fini(&m->sound);
    emu_watches_fini(&m->watch);
    core_free(m);
}

void nes_machine_reset(NesMachine *m)
{
    m6502_reset(&m->cpu);
    m->oam_at = NEVER;
    nes_apu_reset(&m->apu, nes_machine_cycle(m), RESET_WRITE);
    follow_apu(m);
    nes_ppu_reset(&m->ppu, nes_machine_now(m));
    if (m->cart.prg != NULL) {
        nes_cart_reset(&m->cart);
    }
    m->strobe = false;
    m->strobe_at = NEVER;
    remap(m);
    follow_ppu(m, 0);
    follow_cart(m);
}

void nes_machine_power_on(NesMachine *m)
{
    memset(m->ram, 0, sizeof m->ram);
    memset(m->shift, 0, sizeof m->shift);
    memset(m->io_written, 0, sizeof m->io_written);
    if (m->cart.ram != NULL && !m->cart.battery) {
        memset(m->cart.ram, 0, m->cart.ram_mask + 1u);
    }
    if (m->cart.chip_ram != NULL && !m->cart.battery) {
        memset(m->cart.chip_ram, 0, m->cart.mapper->chip_ram);
    }
    if (m->cart.trainer) {
        memcpy(m->cart.ram + (0x1000u & m->cart.ram_mask), m->cart.trainer_data,
               NES_TRAINER_SIZE);
    }
    if (m->cart.chr_ram) {
        memset(m->cart.chr, 0, m->cart.chr_mask + 1u);
    }
    nes_ppu_power_on(&m->ppu, nes_machine_now(m));
    nes_apu_power_on(&m->apu, nes_machine_cycle(m), RESET_WRITE);
    ay_reset(&m->psg, nes_machine_now(m));
    m->cpu.r.a = m->cpu.r.x = m->cpu.r.y = 0;
    m->cpu.r.s = 0;   /* the reset sequence takes 3 from it: FDh */
    m->cpu.r.p = M6502_FLAG_U;
    nes_machine_reset(m);
}

/* The CPU's cycles rebased once a slice is past, so they never wrap; the last REBASE_KEEP
 * kept, so the times the CPU compares with the next edges (the last instruction's poll, an
 * edge sampled during it or a DMA) stay exact. */
static void rebase(NesMachine *m)
{
    uint32_t done = m->cpu.t;
    if (done < SLICE_CYCLES) {
        return;
    }
    done -= REBASE_KEEP;
    m6502_rebase(&m->cpu, done);
    m->slice_start += done;
}

NesStop nes_machine_run(NesMachine *m, EmuTime until)
{
    NesStop stop = NES_STOP_TIME;
    uint32_t div = m->model->cpu_div;
    emu_watches_rearm(&m->watch);
    while (nes_machine_now(m) < until) {
        EmuTime end;
        uint64_t cycle;
        M6502Stop why;
        emu_sched_run_due(&m->sched, nes_machine_now(m));
        end = CORE_MIN(until, emu_sched_next(&m->sched));   /* later than now */
        cycle = CORE_MIN((end + div - 1u) / div, m->slice_start + 2u * SLICE_CYCLES);
        why = m6502_run(&m->cpu, (uint32_t)(cycle - m->slice_start));
        if (why != M6502_STOP_LIMIT) {
            stop = why == M6502_STOP_MARK ? NES_STOP_BREAK
                   : m->watch.hit         ? NES_STOP_WATCH : NES_STOP_REQUEST;
            break;
        }
        rebase(m);
    }
    nes_ppu_sync(&m->ppu, nes_machine_now(m));
    follow_ppu(m, 0);
    emu_sound_flush(&m->sound);
    return stop;
}

void nes_machine_start(NesMachine *m)
{
    if (m->cpu.reset_pending) {
        nes_machine_run(m, nes_machine_now(m) + 1u);   /* the sequence alone: past it */
    }
}

NesStop nes_machine_run_frame(NesMachine *m)
{
    return nes_machine_run(m, nes_machine_now(m) + nes_machine_frame_ticks(m));
}

void nes_machine_request_stop(NesMachine *m)
{
    m6502_request_stop(&m->cpu);
}

void nes_machine_set_pad(NesMachine *m, unsigned port, uint8_t held)
{
    m->pad[port % NES_PADS] = held;
}

void nes_machine_set_microphone(NesMachine *m, bool blowing)
{
    m->microphone = blowing;
}

/* The cartridge's sound chip taken from the APU (its sound up to now first), or given. */
static void sound_off(NesMachine *m)
{
    nes_apu_sync(&m->apu, nes_machine_cycle(m));
    nes_apu_set_sound(&m->apu, NULL, NULL);
}

static void sound_on(NesMachine *m)
{
    if (m->cart.prg != NULL && m->cart.mapper->sound != NULL) {
        nes_apu_set_sound(&m->apu, m->cart.mapper->sound, &m->cart);
    }
}

/* The cartridge's PSG written now. */
static void on_psg_write(void *user, uint64_t cycle, unsigned reg, uint8_t value)
{
    NesMachine *m = (NesMachine *)user;
    CORE_UNUSED(cycle);
    ay_set_reg(&m->psg, nes_machine_now(m), reg, value);
}

void nes_machine_insert(NesMachine *m, NesCart *cart)
{
    sound_off(m);
    nes_cart_close(&m->cart);
    m->cart = *cart;
    memset(cart, 0, sizeof *cart);
    m->cart.psg_write = on_psg_write;
    m->cart.psg_user = m;
    ay_reset(&m->psg, nes_machine_now(m));
    remap(m);
    follow_cart(m);
    sound_on(m);
}

void nes_machine_insert_side(NesMachine *m, int side)
{
    if (m->cart.disk.raw != NULL) {
        nes_fds_insert(&m->cart, side, nes_machine_cycle(m));
        follow_cart(m);
    }
}

void nes_machine_eject(NesMachine *m)
{
    sound_off(m);
    nes_cart_close(&m->cart);
    remap(m);
    follow_cart(m);
}

/* ---- Memory without effects ------------------------------------------------------- */

uint8_t nes_machine_peek(const NesMachine *m, uint16_t address)
{
    const uint8_t *page = m->page_read[address >> M6502_PAGE_SHIFT];
    if (page != NULL) {
        return page[address & M6502_PAGE_MASK];
    }
    if (PAGE_AREA[address >> M6502_PAGE_SHIFT] == AREA_PPU) {
        return nes_ppu_peek(&m->ppu, address & 7u);
    }
    if (address == 0x4000u + REG_PAD1 || address == 0x4000u + REG_PAD2) {
        return (uint8_t)((m->cpu.data & 0xE0u) | (m->shift[address & 1u] & 1u));
    }
    return m->cpu.data;
}

void nes_machine_poke(NesMachine *m, uint16_t address, uint8_t value)
{
    uint8_t *page = m->page_write[address >> M6502_PAGE_SHIFT];
    if (page != NULL) {
        page[address & M6502_PAGE_MASK] = value;
    }
}

void nes_machine_write(NesMachine *m, uint16_t address, uint8_t value)
{
    uint8_t *page = m->page_write[address >> M6502_PAGE_SHIFT];
    if (page != NULL) {
        page[address & M6502_PAGE_MASK] = value;
    } else {
        area_write(m, &m->cpu, address, value);
    }
}

/* ---- Breakpoints --------------------------------------------------------------------- */

void nes_machine_set_breakpoint(NesMachine *m, uint16_t address, bool on)
{
    uint8_t bit = (uint8_t)(1u << (address & 7u));
    if (on) {
        m->breaks[address >> 3] |= bit;
    } else {
        m->breaks[address >> 3] &= (uint8_t)~bit;
    }
    m6502_set_mark(&m->cpu, address, on);
}

bool nes_machine_breakpoint(const NesMachine *m, uint16_t address)
{
    return (m->breaks[address >> 3] >> (address & 7u)) & 1u;
}

/* ---- Watches ------------------------------------------------------------------------ */

void nes_machine_set_watches(NesMachine *m, const EmuWatch *watches, unsigned count)
{
    emu_watches_set(&m->watch, watches, count);
    m->cpu.bus.interrupt = m->watch.interrupts ? on_interrupt : NULL;   /* nothing without */
    map_again(m);
}

bool nes_machine_watch_hit(const NesMachine *m, unsigned *index)
{
    return emu_watches_hit(&m->watch, index);
}
