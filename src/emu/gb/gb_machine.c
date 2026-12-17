/*
 * emu/gb/gb_machine.c - The Game Boy (see gb_machine.h).
 */
#include "emu/gb/gb_machine.h"

#include "core/alloc.h"

#include <string.h>

#define SLICE_DOTS  0x100000u     /* the CPU's time is rebased this often */
#define CYCLE       4u            /* a machine cycle's dots (2 in the Color's double speed) */
#define ROM_PAGES   8u            /* 0000h-7FFFh */
#define VRAM_PAGE   8u
#define CRAM_PAGE   0xAu          /* the cartridge's RAM, A000h-BFFFh */
#define WRAM_PAGE   0xCu
#define ECHO_PAGE   0xEu
#define HIGH_PAGE   0xFu
#define OAM_START   0xFE00u
#define OAM_END     0xFEA0u
#define IO_START    0xFF00u
#define HRAM_START  0xFF80u
#define IE_ADDRESS  0xFFFFu
#define ECHO_START  0xE000u
#define VRAM_MASK   0x1FFFu
#define WRAM_BANK   0x1000u
#define DMA_DELAY   2u            /* cycles: a copy's first byte after its write's */
#define HEADER_CGB  0x143u        /* the header's byte: bit 7 a Color's cartridge */
#define KEY0_DMG    0x04u         /* the Color's DMG mode, as its boot ROM writes KEY0 */
#define KEY1_PREPARE 0x01u
#define KEY1_FAST   0x80u
#define SPEED_SWITCH_DOTS (2050u * CYCLE)   /* the CPU held (Pan Docs) */
#define HDMA_BLOCK  16u
#define HDMA_BLOCK_DOTS 32u       /* a block's: 8 machine cycles, 16 in double speed */
#define HDMA_IDLE   0x80u         /* HDMA5's bit 7: no HBlank copy running */
#define BOOT_LCDC   0x91u
#define BOOT_BGP    0xFCu
#define BOOT_SP     0xFFFEu
#define BOOT_PC     0x0100u
#define POWER_ON_COUNTER 8u       /* the boot ROMs reach 0100h with DIV's ABCCh (boot_div) */

/* ---- Time ----------------------------------------------------------------------- */

/* A time as the CPU's `t` (0 if already past its slice's start). */
static uint32_t cpu_time(const GbMachine *m, EmuTime when)
{
    if (when == EMU_TIME_NEVER) {
        return SM83_NEVER;
    }
    return when > m->slice_start ? (uint32_t)(when - m->slice_start) : 0u;
}

/* The CPU's run ends by `when` (its limit lowered). */
static void stop_by(GbMachine *m, EmuTime when)
{
    uint32_t limit = cpu_time(m, when);
    if (limit < m->cpu.limit) {
        m->cpu.limit = limit;
    }
}

/* Source `source`'s next time `when` given to the CPU, the scheduler woken there to ask
 * for the one after (the joypad's are now: never asked). */
static void raise_at(GbMachine *m, unsigned source, EmuTime when)
{
    sm83_raise_at(&m->cpu, source, cpu_time(m, when));
    if (source == SM83_INT_JOYPAD) {
        return;
    }
    if (when == EMU_TIME_NEVER) {
        emu_sched_cancel(&m->sched, m->irq_event[source]);
    } else {
        emu_sched_at(&m->sched, m->irq_event[source], when);
    }
}

static void dma_sync(GbMachine *m, EmuTime now);
static bool dma_running(const GbMachine *m);

/* OAM brought up to `now` before the PPU is (it reads the sprites from there). */
static void ppu_time(GbMachine *m, EmuTime now)
{
    if (dma_running(m)) {
        dma_sync(m, now);
    }
}

/* Each lazy source's next time asked again at `now`. */
static void follow(GbMachine *m, unsigned source, EmuTime now)
{
    if (source < SM83_INT_TIMER) {
        ppu_time(m, now);
    }
    switch (source) {
    case SM83_INT_VBLANK: raise_at(m, source, gb_ppu_vblank_at(&m->ppu, now)); break;
    case SM83_INT_STAT: raise_at(m, source, gb_ppu_stat_at(&m->ppu, now)); break;
    case SM83_INT_TIMER: raise_at(m, source, gb_timer_irq_at(&m->timer, now)); break;
    case SM83_INT_SERIAL: raise_at(m, source, gb_serial_irq_at(&m->serial, now)); break;
    default: break;
    }
}

static void follow_all(GbMachine *m, EmuTime now)
{
    unsigned source;
    for (source = 0; source < SM83_INT_JOYPAD; source++) {
        follow(m, source, now);
    }
}

/* A source's time passed: the next asked. */
#define IRQ_EVENT(name, source) \
    static void name(void *user, EmuTime when) \
    { \
        CORE_UNUSED(when); \
        follow((GbMachine *)user, source, gb_machine_now((GbMachine *)user)); \
    }
IRQ_EVENT(on_vblank_event, SM83_INT_VBLANK)
IRQ_EVENT(on_stat_event, SM83_INT_STAT)
IRQ_EVENT(on_timer_event, SM83_INT_TIMER)
IRQ_EVENT(on_serial_event, SM83_INT_SERIAL)
#undef IRQ_EVENT

/* ---- Memory --------------------------------------------------------------------- */

/* VRAM's byte at `address` in the bank VBK chooses. */
static uint8_t *vram_at(GbMachine *m, uint16_t address)
{
    return m->vram + (unsigned)m->vbk * GB_VRAM_BANK + (address & VRAM_MASK);
}

/* The work RAM's bank at D000h: SVBK's (0 as 1) in the Color's mode, else 1. */
static uint8_t *wram_bank(GbMachine *m)
{
    unsigned bank = m->cgb_mode ? m->svbk & 7u : 1u;
    return m->wram + (bank != 0 ? bank : 1u) * WRAM_BANK;
}

/* Work RAM's byte at `address` (C000h-FDFFh: the echo of C000h-DDFFh above E000h). */
static uint8_t *wram_at(GbMachine *m, uint16_t address)
{
    unsigned offset = (address - WRAM_PAGE * SM83_PAGE_SIZE) & 0x1FFFu;
    return offset < WRAM_BANK ? m->wram + offset : wram_bank(m) + offset - WRAM_BANK;
}

/* ---- Holding the CPU ------------------------------------------------------------ */

/* The CPU held (stopped) till `until`, or longer if it already is. */
static void hold(GbMachine *m, EmuTime until)
{
    if (until > m->hold_until) {
        m->hold_until = until;
        emu_sched_at(&m->sched, m->hold_event, until);
    }
    sm83_set_stopped(&m->cpu, true);
}

/* The hold's end: the CPU goes on, unless STOP stopped it. */
static void on_hold_event(void *user, EmuTime when)
{
    GbMachine *m = (GbMachine *)user;
    CORE_UNUSED(when);
    if (!m->stop_mode) {
        sm83_set_stopped(&m->cpu, false);
    }
}

/* ---- The I/O registers ---------------------------------------------------------- */

typedef struct IoReg {
    uint8_t (*read)(GbMachine *m, unsigned address, EmuTime now);
    void    (*write)(GbMachine *m, unsigned address, uint8_t value, EmuTime now);
} IoReg;

static uint8_t read_none(GbMachine *m, unsigned address, EmuTime now)
{
    CORE_UNUSED(m);
    CORE_UNUSED(address);
    CORE_UNUSED(now);
    return 0xFF;
}

static void write_none(GbMachine *m, unsigned address, uint8_t value, EmuTime now)
{
    CORE_UNUSED(m);
    CORE_UNUSED(address);
    CORE_UNUSED(value);
    CORE_UNUSED(now);
}

static uint8_t read_p1(GbMachine *m, unsigned address, EmuTime now)
{
    CORE_UNUSED(address);
    CORE_UNUSED(now);
    return gb_pad_read(&m->pad);
}

static void write_p1(GbMachine *m, unsigned address, uint8_t value, EmuTime now)
{
    CORE_UNUSED(address);
    if (gb_pad_write(&m->pad, value)) {
        raise_at(m, SM83_INT_JOYPAD, now);
    }
}

static uint8_t read_serial(GbMachine *m, unsigned address, EmuTime now)
{
    return gb_serial_read(&m->serial, address - 0x01u, now);
}

static void write_serial(GbMachine *m, unsigned address, uint8_t value, EmuTime now)
{
    gb_serial_write(&m->serial, &m->timer, address - 0x01u, value, now);
    follow(m, SM83_INT_SERIAL, now);
}

static uint8_t read_timer(GbMachine *m, unsigned address, EmuTime now)
{
    return gb_timer_read(&m->timer, address - 0x04u, now);
}

static void write_timer(GbMachine *m, unsigned address, uint8_t value, EmuTime now)
{
    if (address == 0x04u) {                      /* DIV: the serial port's, the APU's clock */
        gb_apu_div_write(&m->apu, now);
        gb_serial_write_div(&m->serial, &m->timer, value, now);
        follow(m, SM83_INT_SERIAL, now);
    } else {
        gb_timer_write(&m->timer, address - 0x04u, value, now);
    }
    follow(m, SM83_INT_TIMER, now);
}

static uint8_t read_apu(GbMachine *m, unsigned address, EmuTime now)
{
    return gb_apu_read(&m->apu, address - 0x10u, now);
}

static void write_apu(GbMachine *m, unsigned address, uint8_t value, EmuTime now)
{
    gb_apu_write(&m->apu, address - 0x10u, value, now);
}

static uint8_t read_if(GbMachine *m, unsigned address, EmuTime now)
{
    CORE_UNUSED(address);
    CORE_UNUSED(now);
    return (uint8_t)(0xE0u | sm83_if(&m->cpu));
}

static void write_if(GbMachine *m, unsigned address, uint8_t value, EmuTime now)
{
    CORE_UNUSED(address);
    CORE_UNUSED(now);
    sm83_set_if(&m->cpu, value);
}

static uint8_t read_ppu(GbMachine *m, unsigned address, EmuTime now)
{
    ppu_time(m, now);
    return gb_ppu_read(&m->ppu, address - 0x40u, now);
}

/* The PPU's registers that move its interrupts: LCDC (both), STAT, LYC; SCX, WX, WY (mode
 * 0's start). */
#define PPU_TIMING (1u << GB_LCDC | 1u << GB_STAT | 1u << GB_SCX | 1u << GB_LYC | \
                    1u << GB_WX | 1u << GB_WY)

static void write_ppu(GbMachine *m, unsigned address, uint8_t value, EmuTime now)
{
    unsigned reg = address - 0x40u;
    bool before;
    ppu_time(m, now);
    if (!(PPU_TIMING >> reg & 1u)) {
        gb_ppu_write(&m->ppu, reg, value, now);
        return;
    }
    before = gb_ppu_stat_line(&m->ppu, now);
    gb_ppu_write(&m->ppu, reg, value, now);
    if (!before && gb_ppu_stat_line(&m->ppu, now)) {
        raise_at(m, SM83_INT_STAT, now);
    }
    if (reg == GB_LCDC) {
        follow(m, SM83_INT_VBLANK, now);
    }
    follow(m, SM83_INT_STAT, now);
}

static void dma_start(GbMachine *m, uint8_t value, EmuTime now);
static void remap(GbMachine *m);

/* The Color's mode set (its own or the DMG's) at `now`. */
static void set_mode(GbMachine *m, bool cgb_mode, EmuTime now)
{
    m->cgb_mode = cgb_mode;
    gb_ppu_set_color(&m->ppu, m->model->cgb, cgb_mode, now);
    gb_serial_set_fast(&m->serial, cgb_mode);
    if (!cgb_mode) {
        m->vbk = 0;
        m->svbk = 0;
    }
}

/* FF50h: the boot ROM unmapped for good; the Color's mode as its KEY0 says. */
static void write_boot(GbMachine *m, unsigned address, uint8_t value, EmuTime now)
{
    CORE_UNUSED(address);
    if ((value & 1u) && m->boot_on) {
        m->boot_on = false;
        if (m->model->cgb) {
            set_mode(m, !(m->key0 & KEY0_DMG), now);
        }
        remap(m);
    }
}

/* ---- The Color's registers ---- */

/* A register of the Color's own mode: its read (`value`, read 1s around it) or FFh. */
static uint8_t in_mode(const GbMachine *m, unsigned value)
{
    return m->cgb_mode ? (uint8_t)value : 0xFFu;
}

/* FF4Ch: written by the boot ROM only. */
static void write_key0(GbMachine *m, unsigned address, uint8_t value, EmuTime now)
{
    CORE_UNUSED(address);
    CORE_UNUSED(now);
    if (m->boot_on) {
        m->key0 = value;
    }
}

static uint8_t read_key1(GbMachine *m, unsigned address, EmuTime now)
{
    CORE_UNUSED(address);
    CORE_UNUSED(now);
    return in_mode(m, 0x7Eu | m->key1);
}

static void write_key1(GbMachine *m, unsigned address, uint8_t value, EmuTime now)
{
    CORE_UNUSED(address);
    CORE_UNUSED(now);
    if (m->cgb_mode) {
        m->key1 = (uint8_t)((m->key1 & KEY1_FAST) | (value & KEY1_PREPARE));
    }
}

static uint8_t read_vbk(GbMachine *m, unsigned address, EmuTime now)
{
    CORE_UNUSED(address);
    CORE_UNUSED(now);
    return (uint8_t)(0xFEu | m->vbk);           /* in the DMG mode too (bank 0) */
}

static void write_vbk(GbMachine *m, unsigned address, uint8_t value, EmuTime now)
{
    CORE_UNUSED(address);
    CORE_UNUSED(now);
    if (m->cgb_mode) {
        m->vbk = value & 1u;
    }
}

static uint8_t read_svbk(GbMachine *m, unsigned address, EmuTime now)
{
    CORE_UNUSED(address);
    CORE_UNUSED(now);
    return in_mode(m, 0xF8u | m->svbk);
}

static void write_svbk(GbMachine *m, unsigned address, uint8_t value, EmuTime now)
{
    CORE_UNUSED(address);
    CORE_UNUSED(now);
    if (m->cgb_mode) {
        m->svbk = value & 7u;
        remap(m);
    }
}

/* FF56h: the infrared port: its enable bits; no light seen (bit 1 high). */
static uint8_t read_rp(GbMachine *m, unsigned address, EmuTime now)
{
    CORE_UNUSED(address);
    CORE_UNUSED(now);
    return in_mode(m, 0x3Eu | m->rp);
}

static void write_rp(GbMachine *m, unsigned address, uint8_t value, EmuTime now)
{
    CORE_UNUSED(address);
    CORE_UNUSED(now);
    if (m->cgb_mode) {
        m->rp = value & 0xC1u;
    }
}

/* BCPS and OCPS read in the DMG mode too, as its boot ROM left them; their data not. */
static uint8_t read_color(GbMachine *m, unsigned address, EmuTime now)
{
    unsigned reg = address - 0x68u;
    return m->cgb_mode || !(reg & 1u) ? gb_ppu_read_color(&m->ppu, reg, now) : 0xFFu;
}

static void write_color(GbMachine *m, unsigned address, uint8_t value, EmuTime now)
{
    if (m->cgb_mode) {
        gb_ppu_write_color(&m->ppu, address - 0x68u, value, now);
    }
}

static uint8_t read_opri(GbMachine *m, unsigned address, EmuTime now)
{
    CORE_UNUSED(address);
    CORE_UNUSED(now);
    return in_mode(m, 0xFEu | m->ppu.opri);
}

static void write_opri(GbMachine *m, unsigned address, uint8_t value, EmuTime now)
{
    CORE_UNUSED(address);
    if (m->cgb_mode) {
        gb_ppu_sync(&m->ppu, now);
        m->ppu.opri = value & 1u;
    }
}

/* FF72h-FF75h: undocumented, FF74h the Color's mode's only, FF75h bits 4-6. */
static const uint8_t EXTRA_BITS[4] = { 0xFF, 0xFF, 0xFF, 0x70 };

static uint8_t read_extra(GbMachine *m, unsigned address, EmuTime now)
{
    unsigned i = address - 0x72u;
    CORE_UNUSED(now);
    if (i == 2u && !m->cgb_mode) {
        return 0xFF;
    }
    return (uint8_t)(m->extra[i] | (uint8_t)~EXTRA_BITS[i]);
}

static void write_extra(GbMachine *m, unsigned address, uint8_t value, EmuTime now)
{
    unsigned i = address - 0x72u;
    CORE_UNUSED(now);
    if (i != 2u || m->cgb_mode) {
        m->extra[i] = value & EXTRA_BITS[i];
    }
}

static uint8_t read_pcm(GbMachine *m, unsigned address, EmuTime now)
{
    return gb_apu_read_pcm(&m->apu, address - 0x76u, now);
}

static void hdma_write(GbMachine *m, unsigned reg, uint8_t value, EmuTime now);

static uint8_t read_hdma(GbMachine *m, unsigned address, EmuTime now)
{
    unsigned left = m->hdma_blocks - 1u;
    CORE_UNUSED(now);
    if (address != 0x55u || m->hdma_blocks == 0) {
        return 0xFF;
    }
    return in_mode(m, (m->hdma_hblank ? 0u : HDMA_IDLE) | (left & 0x7Fu));
}

static void write_hdma(GbMachine *m, unsigned address, uint8_t value, EmuTime now)
{
    if (m->cgb_mode) {
        hdma_write(m, address - 0x51u, value, now);
    }
}

static uint8_t read_dma(GbMachine *m, unsigned address, EmuTime now)
{
    CORE_UNUSED(address);
    CORE_UNUSED(now);
    return m->dma_reg;
}

static void write_dma(GbMachine *m, unsigned address, uint8_t value, EmuTime now)
{
    CORE_UNUSED(address);
    dma_start(m, value, now);
}

#define NONE   { read_none, write_none }
#define P1     { read_p1, write_p1 }
#define SERIAL { read_serial, write_serial }
#define TIMER  { read_timer, write_timer }
#define IF     { read_if, write_if }
#define APU    { read_apu, write_apu }
#define APU8   APU, APU, APU, APU, APU, APU, APU, APU
#define PPU    { read_ppu, write_ppu }
#define DMA    { read_dma, write_dma }
#define BOOT   { read_none, write_boot }
#define KEY0   { read_none, write_key0 }
#define KEY1   { read_key1, write_key1 }
#define VBK    { read_vbk, write_vbk }
#define HDMA   { read_hdma, write_hdma }
#define RP     { read_rp, write_rp }
#define COLOR  { read_color, write_color }
#define OPRI   { read_opri, write_opri }
#define SVBK   { read_svbk, write_svbk }
#define EXTRA  { read_extra, write_extra }
#define PCM    { read_pcm, write_none }
#define NONE8  NONE, NONE, NONE, NONE, NONE, NONE, NONE, NONE
#define NONE16 NONE8, NONE8

/* FF00h-FF7Fh: the monochrome models' ... */
static const IoReg IO[0x80] = {
    P1, SERIAL, SERIAL, NONE, TIMER, TIMER, TIMER, TIMER,             /* FF00h */
    NONE, NONE, NONE, NONE, NONE, NONE, NONE, IF,
    APU8, APU8, APU8, APU8, APU8, APU8,                                /* FF10h-FF3Fh */
    PPU, PPU, PPU, PPU, PPU, PPU, DMA, PPU, PPU, PPU, PPU, PPU,        /* FF40h */
    NONE, NONE, NONE, NONE,
    BOOT, NONE, NONE, NONE, NONE, NONE, NONE, NONE, NONE8,             /* FF50h */
    NONE16, NONE16,                                                    /* FF60h-FF7Fh */
};

/* ... and the Color's. */
static const IoReg IO_CGB[0x80] = {
    P1, SERIAL, SERIAL, NONE, TIMER, TIMER, TIMER, TIMER,             /* FF00h */
    NONE, NONE, NONE, NONE, NONE, NONE, NONE, IF,
    APU8, APU8, APU8, APU8, APU8, APU8,                                /* FF10h-FF3Fh */
    PPU, PPU, PPU, PPU, PPU, PPU, DMA, PPU, PPU, PPU, PPU, PPU,        /* FF40h */
    KEY0, KEY1, NONE, VBK,
    BOOT, HDMA, HDMA, HDMA, HDMA, HDMA, RP, NONE, NONE8,               /* FF50h */
    NONE8, COLOR, COLOR, COLOR, COLOR, OPRI, NONE, NONE, NONE,         /* FF60h */
    SVBK, NONE, EXTRA, EXTRA, EXTRA, EXTRA, PCM, PCM, NONE8,           /* FF70h */
};

static const IoReg *const IO_TABLES[2] = { IO, IO_CGB };

/* ---- The map -------------------------------------------------------------------- */

static uint8_t high_read(GbMachine *m, uint16_t address, EmuTime now)
{
    if (address < OAM_START) {
        return *wram_at(m, address);
    }
    if (address < OAM_END) {
        ppu_time(m, now);
        if (m->dma_done < GB_OAM_SIZE || gb_ppu_oam_locked(&m->ppu, false, now)) {
            return 0xFF;
        }
        return m->oam[address - OAM_START];
    }
    if (address < IO_START) {                    /* unusable: the DMG's 00h, the Color's ... */
        unsigned nibble = (address >> 4) & 0x0Fu;
        return m->model->cgb ? (uint8_t)(nibble << 4 | nibble) : 0x00u;   /* ... its E's */
    }
    if (address < HRAM_START) {
        return IO_TABLES[m->model->cgb][address & 0x7Fu].read(m, address & 0x7Fu, now);
    }
    return address == IE_ADDRESS ? m->cpu.ie : m->hram[address - HRAM_START];
}

static void high_write(GbMachine *m, uint16_t address, uint8_t value, EmuTime now)
{
    if (address < OAM_START) {
        *wram_at(m, address) = value;
    } else if (address < OAM_END) {
        ppu_time(m, now);
        if (m->dma_done >= GB_OAM_SIZE && !gb_ppu_oam_locked(&m->ppu, true, now)) {
            m->oam[address - OAM_START] = value;
            follow(m, SM83_INT_STAT, now);       /* the sprites: mode 0's start */
        }
    } else if (address < IO_START) {
        return;
    } else if (address < HRAM_START) {
        IO_TABLES[m->model->cgb][address & 0x7Fu].write(m, address & 0x7Fu, value, now);
    } else if (address == IE_ADDRESS) {
        sm83_set_ie(&m->cpu, value);
    } else {
        m->hram[address - HRAM_START] = value;
    }
}

/* A read as the map has it (no DMA): the page's memory or its handler. */
static uint8_t map_read(GbMachine *m, uint16_t address, EmuTime now)
{
    unsigned page = address >> SM83_PAGE_SHIFT;
    if (m->page_read[page] != NULL) {
        return m->page_read[page][address & SM83_PAGE_MASK];
    }
    if (page == HIGH_PAGE) {
        return high_read(m, address, now);
    }
    if (page < CRAM_PAGE && page >= VRAM_PAGE) {
        ppu_time(m, now);
        return gb_ppu_vram_locked(&m->ppu, false, now) ? 0xFFu : *vram_at(m, address);
    }
    if (page == 0 && m->boot_on &&
        (address < 0x100u || (address >= 0x200u && address < m->model->boot_size))) {
        return m->boot[address];
    }
    if (m->cart.rom == NULL) {
        return 0xFF;
    }
    if (page < ROM_PAGES) {
        return m->cart.rom[m->cart.rom0 + address];  /* page 0 under the boot ROM */
    }
    return m->cart.mbc->ram_read(&m->cart, address, now);   /* A000h-BFFFh */
}

static void map_write(GbMachine *m, uint16_t address, uint8_t value, EmuTime now)
{
    unsigned page = address >> SM83_PAGE_SHIFT;
    if (m->page_write[page] != NULL) {
        m->page_write[page][address & SM83_PAGE_MASK] = value;
    } else if (page == HIGH_PAGE) {
        high_write(m, address, value, now);
    } else if (page < CRAM_PAGE && page >= VRAM_PAGE) {
        ppu_time(m, now);
        if (!gb_ppu_vram_locked(&m->ppu, true, now)) {
            *vram_at(m, address) = value;
        }
    } else if (m->cart.rom == NULL) {
        return;
    } else if (page < ROM_PAGES) {
        gb_cart_write(&m->cart, address, value, now);
        remap(m);
    } else {
        m->cart.mbc->ram_write(&m->cart, address, value, now);
    }
}

/* A page's sides given to the CPU, but through the handlers while a DMA runs or waits
 * (its bus conflicts) and where watched memory is. */
static void give_page(GbMachine *m, unsigned page)
{
    bool taken = dma_running(m) || emu_watches_watched(&m->watch, page);
    sm83_map(&m->cpu, page, taken ? NULL : m->page_read[page], taken ? NULL : m->page_write[page]);
}

static void give_pages(GbMachine *m)
{
    unsigned page;
    for (page = 0; page < SM83_PAGE_COUNT; page++) {
        give_page(m, page);
    }
}

static void map_page(GbMachine *m, unsigned page, const uint8_t *read, uint8_t *write)
{
    m->page_read[page] = read;
    m->page_write[page] = write;
    give_page(m, page);
}

/* Where the work RAM is on the CPU's pages, for watches by its bytes. */
static void map_watches(GbMachine *m)
{
    uint32_t ram_at[SM83_PAGE_COUNT];
    uint32_t bank = (uint32_t)(wram_bank(m) - m->wram);
    unsigned page;
    for (page = 0; page < SM83_PAGE_COUNT; page++) {
        ram_at[page] = EMU_NO_RAM;
    }
    ram_at[WRAM_PAGE] = ram_at[ECHO_PAGE] = 0;
    ram_at[WRAM_PAGE + 1u] = ram_at[HIGH_PAGE] = bank;
    emu_watches_map(&m->watch, ram_at);
}

/* The pages as the cartridge's banks and the RAM are now. */
static void remap(GbMachine *m)
{
    const GbCart *c = &m->cart;
    unsigned page;
    for (page = 0; page < ROM_PAGES; page++) {
        const uint8_t *rom = NULL;
        if (c->rom != NULL) {
            rom = c->rom + (page < 4u ? c->rom0 : c->romx) + (page & 3u) * SM83_PAGE_SIZE;
        }
        map_page(m, page, page == 0 && m->boot_on ? NULL : rom, NULL);
    }
    for (page = 0; page < 2u; page++) {
        uint8_t *ram = c->rom != NULL && c->ram_plain
                           ? c->ram + c->ramx + page * SM83_PAGE_SIZE : NULL;
        map_page(m, CRAM_PAGE + page, ram, ram);
        map_page(m, VRAM_PAGE + page, NULL, NULL);   /* the PPU locks it */
    }
    map_page(m, WRAM_PAGE, m->wram, m->wram);
    map_page(m, WRAM_PAGE + 1u, wram_bank(m), wram_bank(m));
    map_page(m, ECHO_PAGE, m->wram, m->wram);
    map_page(m, HIGH_PAGE, NULL, NULL);
    map_watches(m);
}

/* ---- OAM DMA -------------------------------------------------------------------- */

/* The bus an address is on: 1 VRAM's, 2 the external (the cartridge, work RAM), 0 none. */
static unsigned bus_of(uint16_t address)
{
    if (address >= VRAM_PAGE * SM83_PAGE_SIZE && address < CRAM_PAGE * SM83_PAGE_SIZE) {
        return 1u;
    }
    return address < OAM_START ? 2u : 0u;
}

/* A byte the DMA reads: VRAM whatever the PPU does, else as the map has it. */
static uint8_t dma_read(GbMachine *m, uint16_t address, EmuTime now)
{
    return bus_of(address) == 1u ? *vram_at(m, address) : map_read(m, address, now);
}

/* The copies brought up to `now`: the bytes whose cycles ended by then (one in its cycle
 * holds the bus); a copy written meanwhile takes over from its first cycle. */
static void dma_sync(GbMachine *m, EmuTime now)
{
    for (;;) {
        EmuTime next = m->dma_done < GB_OAM_SIZE ? m->dma_at + (EmuTime)m->dma_done * m->cycle
                                                 : EMU_TIME_NEVER;
        if (m->dma_next_at <= now && m->dma_next_at <= next) {
            m->dma_source = m->dma_next_source;
            m->dma_at = m->dma_next_at;
            m->dma_done = 0;
            m->dma_next_at = EMU_TIME_NEVER;
            continue;
        }
        if (next >= now) {
            return;
        }
        m->oam[m->dma_done] = dma_read(m, (uint16_t)(m->dma_source + m->dma_done), now);
        m->dma_done++;
    }
}

static bool dma_running(const GbMachine *m)
{
    return m->dma_done < GB_OAM_SIZE || m->dma_next_at != EMU_TIME_NEVER;
}

static void dma_start(GbMachine *m, uint8_t value, EmuTime now)
{
    uint16_t source = (uint16_t)(value << 8);
    dma_sync(m, now);
    m->dma_reg = value;
    if (source >= ECHO_START) {
        source = (uint16_t)(source - 0x2000u);   /* E000h-FFFFh read the work RAM */
    }
    m->dma_next_source = source;
    m->dma_next_at = now + DMA_DELAY * m->cycle;
    if (m->dma_done >= GB_OAM_SIZE) {
        m->dma_done = GB_OAM_SIZE;               /* none running: none blocks till it starts */
    }
    give_pages(m);
    emu_sched_at(&m->sched, m->dma_event, m->dma_next_at + GB_OAM_SIZE * m->cycle);
}

static void on_dma_event(void *user, EmuTime when)
{
    GbMachine *m = (GbMachine *)user;
    dma_sync(m, when);
    if (!dma_running(m)) {
        give_pages(m);
    }
    follow(m, SM83_INT_STAT, when);              /* the sprites: mode 0's start */
}

/* ---- The Color's HDMA ----------------------------------------------------------- */

/* A block copied to VRAM (the bank VBK chooses) at `now`. */
static void hdma_block(GbMachine *m, EmuTime now)
{
    unsigned i;
    for (i = 0; i < HDMA_BLOCK; i++) {
        uint8_t byte = map_read(m, (uint16_t)(m->hdma_source + i), now);
        m->vram[(unsigned)m->vbk * GB_VRAM_BANK + ((m->hdma_dest + i) & VRAM_MASK)] = byte;
    }
    m->hdma_source = (uint16_t)(m->hdma_source + HDMA_BLOCK);
    m->hdma_dest = (uint16_t)((m->hdma_dest + HDMA_BLOCK) & VRAM_MASK);
    m->hdma_blocks--;
}

/* The next HBlank's copy after `after`, if one runs. */
static void hdma_next(GbMachine *m, EmuTime after)
{
    EmuTime at = m->hdma_hblank ? gb_ppu_hblank_at(&m->ppu, after) : EMU_TIME_NEVER;
    if (at == EMU_TIME_NEVER) {
        emu_sched_cancel(&m->sched, m->hdma_event);
    } else {
        emu_sched_at(&m->sched, m->hdma_event, at);
    }
}

/* An HBlank's start, as it was told: its block, the CPU held meanwhile (or the HBlank
 * moved later: waited for). */
static void on_hdma_event(void *user, EmuTime when)
{
    GbMachine *m = (GbMachine *)user;
    EmuTime now = gb_machine_now(m), at;
    ppu_time(m, now);
    at = m->hdma_hblank ? gb_ppu_hblank_at(&m->ppu, when - 1u) : EMU_TIME_NEVER;
    if (at > now) {
        hdma_next(m, when - 1u);
        return;
    }
    hdma_block(m, now);
    hold(m, now + HDMA_BLOCK_DOTS);
    if (m->hdma_blocks == 0) {
        m->hdma_hblank = false;
    }
    hdma_next(m, at);
}

/* FF51h-FF55h by offset: the source and the destination (16-byte aligned, the destination in
 * VRAM), HDMA5's length and mode: a copy at once, one each HBlank, or that one stopped. */
static void hdma_write(GbMachine *m, unsigned reg, uint8_t value, EmuTime now)
{
    switch (reg) {
    case 0: m->hdma_source = (uint16_t)((m->hdma_source & 0x00F0u) | value << 8); return;
    case 1: m->hdma_source = (uint16_t)((m->hdma_source & 0xFF00u) | (value & 0xF0u)); return;
    case 2: m->hdma_dest = (uint16_t)((m->hdma_dest & 0x00F0u) | (value & 0x1Fu) << 8); return;
    case 3: m->hdma_dest = (uint16_t)((m->hdma_dest & 0x1F00u) | (value & 0xF0u)); return;
    default: break;
    }
    if (m->hdma_hblank && !(value & HDMA_IDLE)) {
        m->hdma_hblank = false;                   /* stopped: HDMA5 reads what was left */
        hdma_next(m, now);
        return;
    }
    m->hdma_blocks = (uint8_t)((value & 0x7Fu) + 1u);
    if (value & HDMA_IDLE) {
        m->hdma_hblank = true;
        hdma_next(m, now);
        return;
    }
    hold(m, now + (EmuTime)m->hdma_blocks * HDMA_BLOCK_DOTS);
    while (m->hdma_blocks > 0) {
        hdma_block(m, now);
    }
}

/* ---- STOP and the Color's speeds ---------------------------------------------------- */

static void clear_div(GbMachine *m, EmuTime now)
{
    write_timer(m, 0x04u, 0, now);
}

/* The Color's double speed (`fast`) or not from `now`. */
static void set_speed(GbMachine *m, bool fast, EmuTime now)
{
    m->cycle = fast ? CYCLE / 2u : CYCLE;
    m->cpu.unit = m->cycle;
    gb_timer_set_rate(&m->timer, fast ? 2u : 1u, now);
    gb_apu_set_double(&m->apu, fast, now);
    follow(m, SM83_INT_TIMER, now);
    follow(m, SM83_INT_SERIAL, now);
}

/* STOP: the Color's speed switched if KEY1 asks, else the CPU stopped till a key; DIV
 * cleared. */
static void on_stop(void *user, Sm83 *c)
{
    GbMachine *m = (GbMachine *)user;
    EmuTime now = gb_machine_now(m);
    clear_div(m, now);
    if (m->cgb_mode && (m->key1 & KEY1_PREPARE)) {
        bool fast = !(m->key1 & KEY1_FAST);
        m->key1 = fast ? KEY1_FAST : 0u;
        set_speed(m, fast, now);
        hold(m, now + SPEED_SWITCH_DOTS);
        return;
    }
    m->stop_mode = true;
    sm83_set_stopped(c, true);
}

/* ---- The CPU's bus -------------------------------------------------------------- */

/* The byte the DMA reads now, if `address` is on its bus. */
static bool dma_conflict(GbMachine *m, uint16_t address, EmuTime now, uint8_t *byte)
{
    unsigned bus = bus_of(address);
    dma_sync(m, now);
    if (m->dma_done >= GB_OAM_SIZE || bus == 0 || bus != bus_of(m->dma_source)) {
        return false;
    }
    *byte = dma_read(m, (uint16_t)(m->dma_source + m->dma_done), now);
    return true;
}

/* Whether `address` is not the work RAM's byte (watches by its bytes). */
static bool not_wram(uint16_t address)
{
    return address < WRAM_PAGE * SM83_PAGE_SIZE || address >= OAM_START;
}

static uint8_t on_read(void *user, Sm83 *c, uint16_t address)
{
    GbMachine *m = (GbMachine *)user;
    EmuTime now = m->slice_start + c->t;
    uint8_t byte;
    if (CORE_UNLIKELY(emu_watches_page(&m->watch, address))) {
        sm83_watches_access(&m->watch, c, address, EMU_WATCH_READ, not_wram(address));
    }
    if (dma_running(m) && dma_conflict(m, address, now, &byte)) {
        return byte;
    }
    return map_read(m, address, now);
}

static void on_write(void *user, Sm83 *c, uint16_t address, uint8_t value)
{
    GbMachine *m = (GbMachine *)user;
    EmuTime now = m->slice_start + c->t;
    uint8_t byte;
    if (CORE_UNLIKELY(emu_watches_page(&m->watch, address))) {
        sm83_watches_access(&m->watch, c, address, EMU_WATCH_WRITE, not_wram(address));
    }
    if (dma_running(m) && dma_conflict(m, address, now, &byte)) {
        return;
    }
    map_write(m, address, value, now);
}

/* ---- The debugger's ------------------------------------------------------------- */

static bool breakpoint_at(const GbMachine *m, uint16_t address)
{
    return (m->breaks[address >> 3] >> (address & 7u)) & 1u;
}

static Sm83MarkResult on_mark(void *user, Sm83 *c)
{
    return breakpoint_at((const GbMachine *)user, c->r.pc) ? SM83_MARK_STOP : SM83_MARK_RUN;
}

/* An interrupt taken, watched by its vector. */
static void on_interrupt(void *user, Sm83 *c, uint16_t vector)
{
    CORE_UNUSED(c);
    emu_watches_vector(&((GbMachine *)user)->watch, vector);
}

/* ---- The scheduler's clock ------------------------------------------------------ */

static EmuTime sched_now(void *user)
{
    return gb_machine_now((const GbMachine *)user);
}

static void sched_sooner(void *user, EmuTime when)
{
    stop_by((GbMachine *)user, when);
}

/* ---- API ------------------------------------------------------------------------ */

GbMachine *gb_machine_create(const GbModel *model)
{
    static const char *const NAMES[SM83_INT_JOYPAD] = { "vblank", "stat", "timer", "serial" };
    static const EmuEventFn EVENTS[SM83_INT_JOYPAD] = {
        on_vblank_event, on_stat_event, on_timer_event, on_serial_event
    };
    GbMachine *m = CORE_NEW(GbMachine);
    Sm83Bus bus;
    unsigned source;
    m->model = model;
    m->slice_start = GB_FRAME_DOTS;              /* the boot's frame started before 0100h */
    memset(&bus, 0, sizeof bus);
    bus.user = m;
    bus.read = on_read;
    bus.write = on_write;
    bus.stop = on_stop;
    bus.mark = on_mark;
    sm83_init(&m->cpu, &bus);
    sm83_watches_init(&m->watch, &m->cpu);
    emu_sched_init(&m->sched, sched_now, sched_sooner, m);
    for (source = 0; source < SM83_INT_JOYPAD; source++) {
        m->irq_event[source] = emu_sched_add(&m->sched, NAMES[source], EVENTS[source], m);
    }
    m->dma_event = emu_sched_add(&m->sched, "oam dma", on_dma_event, m);
    m->hdma_event = emu_sched_add(&m->sched, "hdma", on_hdma_event, m);
    m->hold_event = emu_sched_add(&m->sched, "cpu held", on_hold_event, m);
    gb_ppu_init(&m->ppu, m->vram, m->oam);
    emu_sound_init(&m->sound, &m->sched, GB_DOTS_HZ);
    gb_apu_init(&m->apu, &m->sound, &m->timer);
    gb_machine_power_on(m);
    return m;
}

void gb_machine_destroy(GbMachine *m)
{
    if (m == NULL) {
        return;
    }
    emu_watches_fini(&m->watch);
    gb_cart_close(&m->cart);
    emu_sound_fini(&m->sound);
    core_free(m);
}

void gb_machine_set_boot(GbMachine *m, const uint8_t *boot)
{
    m->boot_given = boot != NULL;
    if (boot != NULL) {
        memcpy(m->boot, boot, m->model->boot_size);
    }
}

/* The cartridge's header byte at `address` (FFh without one). */
static uint8_t header(const GbMachine *m, unsigned address)
{
    return m->cart.rom != NULL ? m->cart.rom[address] : 0xFFu;
}

/* The CPU, the timer, the PPU, the APU and P1 as the boot ROM leaves them at 0100h (the
 * model's start, the Color's for the cartridge's mode), or as power on leaves them for the
 * boot ROM (`booted` false: zero, the LCD off, the Color in its own mode). */
static void start_state(GbMachine *m, bool booted, EmuTime now)
{
    const GbModel *model = m->model;
    const GbStart *s;
    Sm83Regs *r = &m->cpu.r;
    bool cgb_mode = model->cgb && (!booted || (header(m, HEADER_CGB) & 0x80u));
    m->pad.select = 0;                           /* both rows: P1 at power on */
    set_mode(m, cgb_mode, now);
    if (!booted) {
        sm83_set_if(&m->cpu, 0);
        gb_timer_power_on(&m->timer, POWER_ON_COUNTER, 1, now);
        gb_ppu_power_on(&m->ppu, 0, 0, now);
        gb_apu_power_on(&m->apu, model->cgb, false, now);
        return;
    }
    s = model->cgb && !cgb_mode ? &model->dmg_start : &model->start;
    r->af.w = s->af;
    r->bc.w = s->bc;
    r->de.w = s->de;
    r->hl.w = s->hl;
    r->sp = BOOT_SP;
    r->pc = BOOT_PC;
    sm83_set_if(&m->cpu, s->iflags);
    gb_timer_power_on(&m->timer, s->counter, 1, now);
    gb_ppu_power_on(&m->ppu, BOOT_LCDC, s->position, now);
    gb_apu_power_on(&m->apu, model->cgb, true, now);
    m->ppu.reg[GB_BGP] = BOOT_BGP;
    m->pad.select = s->select;
    if (s->palettes != NULL) {
        memcpy(m->ppu.cram, s->palettes, sizeof m->ppu.cram);
        memcpy(m->ppu.cps, s->cps, sizeof m->ppu.cps);
    }
    if (model->wave != NULL) {
        memcpy(m->apu.wave, model->wave, sizeof m->apu.wave);
    }
    if (model->cgb && !cgb_mode) {
        m->ppu.opri = 1;                         /* sprites by X */
        m->key0 = KEY0_DMG;
    }
}

void gb_machine_power_on(GbMachine *m)
{
    EmuTime now = gb_machine_now(m);
    memset(m->wram, 0, sizeof m->wram);
    memset(m->vram, 0, sizeof m->vram);
    memset(m->oam, 0, sizeof m->oam);
    memset(m->hram, 0, sizeof m->hram);
    if (m->cart.rom != NULL) {
        if (m->cart.ram != NULL && !m->cart.battery) {
            memset(m->cart.ram, 0, m->cart.ram_size);
        }
        gb_cart_reset(&m->cart);
    }
    m->boot_on = m->boot_given;
    m->cycle = CYCLE;
    m->key0 = m->key1 = m->vbk = m->svbk = m->rp = 0;
    memset(m->extra, 0, sizeof m->extra);
    m->stop_mode = false;
    m->hold_until = 0;
    m->hdma_source = m->hdma_dest = 0;
    m->hdma_blocks = 0;
    m->hdma_hblank = false;
    emu_sched_cancel(&m->sched, m->hold_event);
    emu_sched_cancel(&m->sched, m->hdma_event);
    m->dma_reg = 0xFF;
    m->dma_done = GB_OAM_SIZE;
    m->dma_next_at = EMU_TIME_NEVER;
    emu_sched_cancel(&m->sched, m->dma_event);
    remap(m);
    give_pages(m);
    sm83_reset(&m->cpu);
    m->cpu.unit = CYCLE;
    gb_serial_power_on(&m->serial);
    start_state(m, !m->boot_on, now);
    remap(m);
    follow_all(m, now);
}

/* The CPU's time rebased once a slice is past, so it never wraps. */
static void rebase(GbMachine *m)
{
    uint32_t done = m->cpu.t;
    if (done < SLICE_DOTS) {
        return;
    }
    sm83_rebase(&m->cpu, done);
    m->slice_start += done;
}

EmuStop gb_machine_run(GbMachine *m, EmuTime until)
{
    EmuStop stop = EMU_STOP_TIME;
    emu_watches_rearm(&m->watch);
    while (gb_machine_now(m) < until) {
        EmuTime end;
        Sm83Stop why;
        emu_sched_run_due(&m->sched, gb_machine_now(m));
        end = CORE_MIN(until, emu_sched_next(&m->sched));
        end = CORE_MIN(end, m->slice_start + 2u * SLICE_DOTS);
        why = sm83_run(&m->cpu, (uint32_t)(end - m->slice_start));
        if (why != SM83_STOP_LIMIT) {
            stop = emu_stop_of(why == SM83_STOP_MARK, m->watch.hit);
            break;
        }
        rebase(m);
    }
    ppu_time(m, gb_machine_now(m));
    gb_ppu_sync(&m->ppu, gb_machine_now(m));
    emu_sound_flush(&m->sound);
    return stop;
}

/* A 5-bit level as 8 bits. */
CORE_INLINE uint32_t level8(unsigned level)
{
    return (uint32_t)(level << 3 | level >> 2);
}

/* The Color's 15-bit color as 0x00RRGGBB, scaled (its LCD's curve is the monitor's, D-126). */
static uint32_t color_rgb(unsigned c)
{
    return level8(c & 31u) << 16 | level8(c >> 5 & 31u) << 8 | level8(c >> 10 & 31u);
}

void gb_machine_picture_rgb(const GbMachine *m, uint32_t *pixels, int stride)
{
    const uint16_t (*picture)[GB_SCREEN_W] = gb_ppu_picture(&m->ppu);
    unsigned x, y;
    for (y = 0; y < GB_SCREEN_H; y++) {
        uint32_t *row = pixels + (size_t)y * (size_t)stride;
        if (m->model->cgb) {
            for (x = 0; x < GB_SCREEN_W; x++) {
                row[x] = color_rgb(picture[y][x]);
            }
        } else {
            for (x = 0; x < GB_SCREEN_W; x++) {
                row[x] = m->model->shades[picture[y][x] & 3u];
            }
        }
    }
}

EmuStop gb_machine_run_frame(GbMachine *m)
{
    return gb_machine_run(m, gb_machine_now(m) + GB_FRAME_DOTS);
}

void gb_machine_request_stop(GbMachine *m)
{
    sm83_request_stop(&m->cpu);
}

void gb_machine_set_pad(GbMachine *m, uint8_t held)
{
    EmuTime now = gb_machine_now(m);
    if (gb_pad_set(&m->pad, held)) {
        raise_at(m, SM83_INT_JOYPAD, now);
        if (m->stop_mode) {                      /* STOP left */
            m->stop_mode = false;
            if (now >= m->hold_until) {
                sm83_set_stopped(&m->cpu, false);
            }
        }
    }
}

void gb_machine_insert(GbMachine *m, GbCart *cart)
{
    gb_cart_close(&m->cart);
    m->cart = *cart;
    memset(cart, 0, sizeof *cart);
    remap(m);
}

void gb_machine_eject(GbMachine *m)
{
    gb_cart_close(&m->cart);
    remap(m);
}

void gb_machine_set_breakpoint(GbMachine *m, uint16_t address, bool on)
{
    uint8_t bit = (uint8_t)(1u << (address & 7u));
    m->breaks[address >> 3] = (uint8_t)(on ? m->breaks[address >> 3] | bit
                                           : m->breaks[address >> 3] & ~bit);
    sm83_set_mark(&m->cpu, address, on);
}

bool gb_machine_breakpoint(const GbMachine *m, uint16_t address)
{
    return breakpoint_at(m, address);
}

void gb_machine_set_watches(GbMachine *m, const EmuWatch *watches, unsigned count)
{
    emu_watches_set(&m->watch, watches, count);
    map_watches(m);
    give_pages(m);
    m->cpu.bus.interrupt = m->watch.interrupts ? on_interrupt : NULL;   /* nothing without */
}

bool gb_machine_watch_hit(const GbMachine *m, unsigned *index)
{
    return emu_watches_hit(&m->watch, index);
}

uint8_t *gb_machine_byte_at(GbMachine *m, uint16_t address)
{
    unsigned page = address >> SM83_PAGE_SHIFT;
    const GbCart *c = &m->cart;
    if (page < ROM_PAGES) {
        if (page == 0 && m->boot_on &&
            (address < 0x100u || (address >= 0x200u && address < m->model->boot_size))) {
            return &m->boot[address];
        }
        return c->rom == NULL ? NULL
                              : c->rom + (page < 4u ? c->rom0 : c->romx) + (address & 0x3FFFu);
    }
    if (page < CRAM_PAGE) {
        return vram_at(m, address);
    }
    if (page < WRAM_PAGE) {
        return c->rom != NULL && c->ram_plain ? c->ram + c->ramx + (address - 0xA000u) : NULL;
    }
    if (address < OAM_START) {
        return wram_at(m, address);
    }
    if (address < OAM_END) {
        return &m->oam[address - OAM_START];
    }
    return address >= HRAM_START && address != IE_ADDRESS ? &m->hram[address - HRAM_START]
                                                          : NULL;
}

uint8_t gb_machine_peek(GbMachine *m, uint16_t address)
{
    const uint8_t *byte = gb_machine_byte_at(m, address);
    return byte != NULL ? *byte : map_read(m, address, gb_machine_now(m));
}

void gb_machine_poke(GbMachine *m, uint16_t address, uint8_t value)
{
    uint8_t *byte = gb_machine_byte_at(m, address);
    if (byte != NULL) {
        *byte = value;
    } else {
        map_write(m, address, value, gb_machine_now(m));
    }
}

void gb_machine_watch_serial(GbMachine *m, void (*sent)(void *user, uint8_t byte), void *user)
{
    m->serial.sent = sent;
    m->serial.user = user;
}
