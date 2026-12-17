/*
 * emu/snes/snes_machine.c - The machine (see snes_machine.h).
 */
#include "emu/snes/snes_machine.h"

#include "emu/w65816/w65816_watch.h"

#include "core/alloc.h"

#include <string.h>

#define NEVER         EMU_TIME_NEVER
#define SLICE_CYCLES  0x400000u    /* the CPU's time is rebased this often ... */
#define REBASE_KEEP   0x1000u      /* ... keeping this much behind */
#define PAGE_SHIFT    W65816_PAGE_SHIFT
#define PAGE_SIZE     W65816_PAGE_SIZE

#define REFRESH_H      530u       /* + 8 - (the line's start mod 8) */
#define REFRESH_CYCLES 40u
#define HDMA_SETUP_H   12u        /* + (the line's start mod 8) */
#define HDMA_LINE_H    1104u
#define NMI_H          2u         /* RDNMI's flag; the CPU's edge HOLD later */
#define VIRQ_H         10u        /* the V timer's place in its line */
#define HIRQ_DELAY     14u        /* the H timer's: HTIME x 4 + this */
#define HOLD           4u         /* a flag to the CPU's line */
#define HBLANK_START   1096u
#define HBLANK_END     4u
#define CPU_VERSION    2u         /* the 5A22's revision, in RDNMI */
#define WRAM_POWER_ON  0x55u      /* bsnes's */

/* NMITIMEN's bits. */
#define NMI_ENABLE  0x80u
#define VIRQ_ENABLE 0x20u
#define HIRQ_ENABLE 0x10u
#define AUTO_READ   0x01u

#define AUTO_READ_FROM 130u       /* the auto-read's start: its edge's window in the line */
#define AUTO_READ_TO   384u

/* ---- Time and the frame ------------------------------------------------------------- */

static uint32_t cpu_time(const SnesMachine *m, EmuTime when)
{
    if (when == NEVER) {
        return W65816_NEVER;
    }
    if (when <= m->slice_start) {
        return 0;
    }
    if (when - m->slice_start >= W65816_NEVER) {
        return W65816_NEVER - 1u;
    }
    return (uint32_t)(when - m->slice_start);
}

/* A field's lines; line `v`'s length and start (from the frame's start). */
static unsigned frame_lines(const SnesMachine *m, bool field)
{
    return m->model->lines + (m->interlace && !field ? 1u : 0u);
}

static bool short_line(const SnesMachine *m, bool field)
{
    return !m->model->pal && !m->interlace && field;
}

static unsigned line_length(const SnesMachine *m, bool field, unsigned v)
{
    if (v == 240u && short_line(m, field)) {
        return SNES_LINE - 4u;
    }
    if (v == 311u && m->model->pal && m->interlace && field) {
        return SNES_LINE + 4u;
    }
    return SNES_LINE;
}

static EmuTime line_start(const SnesMachine *m, bool field, unsigned v)
{
    return (EmuTime)v * SNES_LINE - (v > 240u && short_line(m, field) ? 4u : 0u);
}

static EmuTime frame_length(const SnesMachine *m, bool field)
{
    unsigned last = frame_lines(m, field) - 1u;
    return line_start(m, field, last) + line_length(m, field, last);
}

/* A walk over the lines from the current frame on: line `v` of the frame starting at
 * `start`, its field `field`. */
typedef struct LineCursor {
    EmuTime  start;
    bool     field;
    unsigned v;
} LineCursor;

static LineCursor cursor_at(const SnesMachine *m, EmuTime when)
{
    LineCursor c;
    c.start = m->frame_start;
    c.field = m->field;
    c.v = 0;
    if (when < c.start) {
        when = c.start;
    }
    while (when >= c.start + frame_length(m, c.field)) {
        c.start += frame_length(m, c.field);
        c.field = !c.field;
    }
    c.v = (unsigned)((when - c.start) / SNES_LINE);
    if (c.v >= frame_lines(m, c.field)) {
        c.v = frame_lines(m, c.field) - 1u;
    }
    while (c.v > 0 && c.start + line_start(m, c.field, c.v) > when) {
        c.v--;
    }
    return c;
}

static EmuTime cursor_line(const SnesMachine *m, const LineCursor *c)
{
    return c->start + line_start(m, c->field, c->v);
}

static void cursor_next(const SnesMachine *m, LineCursor *c)
{
    if (++c->v == frame_lines(m, c->field)) {
        c->start += frame_length(m, c->field);
        c->field = !c->field;
        c->v = 0;
    }
}

void snes_machine_position(const SnesMachine *m, EmuTime when, unsigned *v, unsigned *h)
{
    LineCursor c = cursor_at(m, when);
    *v = c.v;
    *h = (unsigned)(when - cursor_line(m, &c));
}

/* ---- Interrupts ------------------------------------------------------------------- */

static EmuTime vblank_at(const SnesMachine *m, EmuTime frame_start, bool field)
{
    return frame_start + line_start(m, field, m->vdisp) + NMI_H;
}

static bool rdnmi_flag(const SnesMachine *m, EmuTime now)
{
    EmuTime at = vblank_at(m, m->frame_start, m->field);
    return now >= at && m->rdnmi_read_at < at;
}

/* The CPU's NMI edge: this frame's, or the next's if past; none while disabled. */
static void follow_nmi(SnesMachine *m)
{
    EmuTime now = snes_machine_now(m);
    EmuTime at = vblank_at(m, m->frame_start, m->field) + HOLD;
    if (!(m->nmitimen & NMI_ENABLE)) {
        w65816_nmi(&m->cpu, W65816_NEVER);
        return;
    }
    if (at < now) {
        EmuTime next = m->frame_start + frame_length(m, m->field);
        at = vblank_at(m, next, !m->field) + HOLD;
    }
    w65816_nmi(&m->cpu, cpu_time(m, at));
}

/* The H/V timer's first place at or after `from`, or NEVER. */
static EmuTime next_timer(const SnesMachine *m, EmuTime from)
{
    bool h = (m->nmitimen & HIRQ_ENABLE) != 0, v = (m->nmitimen & VIRQ_ENABLE) != 0;
    LineCursor c;
    unsigned lines;
    if (!h && !v) {
        return NEVER;
    }
    if (h && m->htime > 339u) {
        return NEVER;
    }
    c = cursor_at(m, from >= 2u * SNES_LINE ? from - 2u * SNES_LINE : 0);
    for (lines = 0; lines < 2u * 314u; lines++, cursor_next(m, &c)) {
        unsigned place = h ? m->htime * 4u + HIRQ_DELAY : VIRQ_H;
        EmuTime at;
        if (v && c.v != m->vtime) {
            continue;
        }
        if (h && m->htime * 4u + 4u >= line_length(m, c.field, c.v)) {
            continue;
        }
        at = cursor_line(m, &c) + place;
        if (at >= from) {
            return at;
        }
    }
    return NEVER;
}

/* /IRQ: TIMEUP's or the cartridge's. */
static void follow_irq(SnesMachine *m)
{
    EmuTime at = m->timeup_at == NEVER ? NEVER : m->timeup_at + HOLD;
    w65816_set_irq(&m->cpu, cpu_time(m, CORE_MIN(at, m->chip_irq_at)));
}

/* TIMEUP cleared at `now`: up again at the timer's next place. */
static void clear_timeup(SnesMachine *m, EmuTime now)
{
    m->timeup_at = next_timer(m, now + 1u);
    follow_irq(m);
}

/* ---- The CPU's halts: refresh, DMA, HDMA -------------------------------------------- */

static EmuTime refresh_in(const SnesMachine *m, const LineCursor *c)
{
    EmuTime start = cursor_line(m, c);
    return start + REFRESH_H + 8u - (start & 7u);
}

static EmuTime next_refresh(const SnesMachine *m, EmuTime from)
{
    LineCursor c = cursor_at(m, from);
    EmuTime at = refresh_in(m, &c);
    if (at < from) {
        cursor_next(m, &c);
        at = refresh_in(m, &c);
    }
    return at;
}

/* The next HDMA time at or after `from`: the frame's setup or a line's. */
static void next_hdma(SnesMachine *m, EmuTime from)
{
    LineCursor c = cursor_at(m, from);
    unsigned lines;
    for (lines = 0; lines < 2u * 314u; lines++, cursor_next(m, &c)) {
        EmuTime start = cursor_line(m, &c);
        if (c.v == 0 && start + HDMA_SETUP_H + (start & 7u) >= from) {
            m->hdma_at = start + HDMA_SETUP_H + (start & 7u);
            m->hdma_setup = true;
            return;
        }
        if (c.v < m->vdisp && start + HDMA_LINE_H >= from) {
            m->hdma_at = start + HDMA_LINE_H;
            m->hdma_setup = false;
            return;
        }
    }
    m->hdma_at = NEVER;
}

/* An HDMA at its time has work: channels to set up, or active ones. */
static bool hdma_due(const SnesMachine *m)
{
    return m->hdma_setup ? m->hdmaen != 0 : snes_dma_hdma_active(m);
}

static void update_halt(SnesMachine *m)
{
    EmuTime at = m->refresh_at;
    uint32_t t;
    if (m->dma_state == SNES_DMA_PENDING && m->dma_at < at) {
        at = m->dma_at;
    }
    if (m->hdma_state == SNES_DMA_PENDING && m->hdmaen != 0 && m->hdma_at < at) {
        at = m->hdma_at;   /* without channels HDMA never halts the CPU */
    }
    t = cpu_time(m, at);
    if (m->dma_state == SNES_DMA_ARMED || m->hdma_state == SNES_DMA_ARMED) {
        t = m->cpu.t + 1u;   /* the next CPU cycle */
    }
    m->cpu.halt_at = t;
}

static void refresh(SnesMachine *m)
{
    m->cpu.t += REFRESH_CYCLES;
    m->refresh_at = next_refresh(m, snes_machine_now(m));
}

static void run_hdma(SnesMachine *m)
{
    if (m->hdma_setup) {
        snes_dma_hdma_setup(m);
    } else {
        snes_dma_hdma_line(m);
    }
    next_hdma(m, m->hdma_at + 1u);
    m->hdma_state = SNES_DMA_PENDING;
}

void snes_machine_dma_service(SnesMachine *m)
{
    EmuTime now = snes_machine_now(m);
    if (emu_sched_next(&m->sched) <= now) {   /* a DMA longer than to the frame's events */
        emu_sched_run_due(&m->sched, now);
    }
    if (m->refresh_at <= now) {
        refresh(m);
        now = snes_machine_now(m);
    }
    if (m->hdmaen != 0 && m->hdma_at <= now) {
        if (hdma_due(m)) {
            run_hdma(m);
        } else {
            next_hdma(m, now + 1u);
        }
    }
}

static void on_halt(void *user, W65816 *c, unsigned length)
{
    SnesMachine *m = (SnesMachine *)user;
    EmuTime now = snes_machine_now(m);
    bool run_dma = m->dma_state == SNES_DMA_ARMED, hdma = m->hdma_state == SNES_DMA_ARMED;
    if (m->refresh_at <= now) {
        refresh(m);
        now = snes_machine_now(m);
    }
    if (run_dma || hdma) {
        EmuTime start = now, spent;
        c->t += 8u - (unsigned)(now & 7u);
        if (hdma) {
            run_hdma(m);
        }
        if (run_dma) {
            m->dma_state = SNES_DMA_IDLE;
            snes_dma_run(m);
        }
        spent = snes_machine_now(m) - start;
        c->t += length - (unsigned)(spent % length);
        now = snes_machine_now(m);
    }
    if (m->dma_state == SNES_DMA_PENDING && m->dma_at <= now) {
        m->dma_state = SNES_DMA_ARMED;
    }
    while (m->hdma_state == SNES_DMA_PENDING && m->hdmaen != 0 && m->hdma_at <= now) {
        if (hdma_due(m)) {
            m->hdma_state = SNES_DMA_ARMED;
        } else {
            next_hdma(m, m->hdma_at + 1u);
        }
    }
    update_halt(m);
}

/* ---- The multiplier and divider ------------------------------------------------------ */

static void alu_catch_up(SnesMachine *m)
{
    uint32_t elapsed = m->cpu.cycles - m->alu_cycle;
    while (m->alu_steps != 0 && elapsed != 0) {
        if (m->alu_divide) {
            m->rddiv = (uint16_t)(m->rddiv << 1);
            m->alu_shift >>= 1;
            if (m->rdmpy >= m->alu_shift) {
                m->rdmpy = (uint16_t)(m->rdmpy - m->alu_shift);
                m->rddiv |= 1u;
            }
        } else {
            if (m->rddiv & 1u) {
                m->rdmpy = (uint16_t)(m->rdmpy + m->alu_shift);
            }
            m->rddiv >>= 1;
            m->alu_shift <<= 1;
        }
        m->alu_steps--;
        elapsed--;
        m->alu_cycle++;
    }
    m->alu_cycle = m->cpu.cycles;
}

static void alu_start(SnesMachine *m, bool divide)
{
    m->alu_divide = divide;
    m->alu_cycle = m->cpu.cycles;
    if (divide) {
        m->alu_steps = 16;
        m->alu_shift = (uint32_t)m->wrdivb << 16;
    } else {
        m->alu_steps = 8;
        m->rddiv = (uint16_t)(m->wrmpyb << 8 | m->wrmpya);
        m->alu_shift = m->wrmpyb;
    }
}

/* ---- The B bus ------------------------------------------------------------------------ */

static uint8_t bus_open(SnesMachine *m, uint8_t address, EmuTime now)
{
    CORE_UNUSED(address);
    CORE_UNUSED(now);
    return m->cpu.data;
}

static uint8_t apu_port_read(SnesMachine *m, uint8_t address, EmuTime now)
{
    return snes_apu_port_read(&m->apu, address, now);
}

static void apu_port_write(SnesMachine *m, uint8_t address, uint8_t value, EmuTime now)
{
    snes_apu_port_write(&m->apu, address, value, now);
}

static void bus_none(SnesMachine *m, uint8_t address, uint8_t value, EmuTime now)
{
    CORE_UNUSED(m);
    CORE_UNUSED(address);
    CORE_UNUSED(value);
    CORE_UNUSED(now);
}

static uint8_t wram_port_read(SnesMachine *m, uint8_t address, EmuTime now)
{
    uint8_t v = m->wram[m->wram_address];
    CORE_UNUSED(address);
    CORE_UNUSED(now);
    m->wram_address = (m->wram_address + 1u) & (SNES_WRAM_SIZE - 1u);
    return v;
}

static void wram_port_write(SnesMachine *m, uint8_t address, uint8_t value, EmuTime now)
{
    CORE_UNUSED(now);
    switch (address) {
    case 0x80:
        m->wram[m->wram_address] = value;
        m->wram_address = (m->wram_address + 1u) & (SNES_WRAM_SIZE - 1u);
        break;
    case 0x81: m->wram_address = (m->wram_address & 0x1FF00u) | value; break;
    case 0x82: m->wram_address = (m->wram_address & 0x100FFu) | (uint32_t)value << 8; break;
    case 0x83: m->wram_address = (m->wram_address & 0x0FFFFu) | (uint32_t)(value & 1u) << 16;
        break;
    default: break;
    }
}

/* ---- The 5A22's registers ------------------------------------------------------------ */

static uint8_t cpu_register_read(SnesMachine *m, unsigned address, EmuTime now)
{
    uint8_t open = m->cpu.data;
    unsigned v, h;
    switch (address) {
    case 0x4210: {
        bool flag = rdnmi_flag(m, now);
        m->rdnmi_read_at = now;
        return (uint8_t)((flag ? 0x80u : 0u) | (open & 0x70u) | CPU_VERSION);
    }
    case 0x4211: {
        bool flag = m->timeup_at <= now;
        if (flag) {
            clear_timeup(m, now);
        }
        return (uint8_t)((flag ? 0x80u : 0u) | (open & 0x7Fu));
    }
    case 0x4212:
        snes_machine_position(m, now, &v, &h);
        snes_pads_run(&m->pads, now);
        return (uint8_t)((v >= m->vdisp ? 0x80u : 0u) |
                         (h >= HBLANK_START || h < HBLANK_END ? 0x40u : 0u) | (open & 0x3Eu) |
                         (snes_pads_busy(&m->pads) ? 1u : 0u));
    case 0x4213: return m->wrio;
    case 0x4214: alu_catch_up(m); return (uint8_t)m->rddiv;
    case 0x4215: alu_catch_up(m); return (uint8_t)(m->rddiv >> 8);
    case 0x4216: alu_catch_up(m); return (uint8_t)m->rdmpy;
    case 0x4217: alu_catch_up(m); return (uint8_t)(m->rdmpy >> 8);
    case 0x4218: case 0x4219: case 0x421A: case 0x421B:
    case 0x421C: case 0x421D: case 0x421E: case 0x421F:
        snes_pads_run(&m->pads, now);
        return (uint8_t)(m->pads.joy[(address - 0x4218u) >> 1] >> ((address & 1u) * 8u));
    default:
        return open;
    }
}

static void remap(SnesMachine *m);

static void cpu_register_write(SnesMachine *m, unsigned address, uint8_t value, EmuTime now)
{
    switch (address) {
    case 0x4200: {
        bool was = (m->nmitimen & NMI_ENABLE) != 0;
        snes_pads_run(&m->pads, now);
        snes_pads_set_poll(&m->pads, (value & AUTO_READ) != 0);
        m->nmitimen = value;
        if (!(value & (VIRQ_ENABLE | HIRQ_ENABLE))) {
            m->timeup_at = NEVER;
            follow_irq(m);
        } else if (m->timeup_at > now) {
            clear_timeup(m, now);
        }
        follow_nmi(m);
        if (!was && (value & NMI_ENABLE) && rdnmi_flag(m, now)) {
            w65816_nmi(&m->cpu, cpu_time(m, now));
        }
        break;
    }
    case 0x4201:
        if ((m->wrio & ~value) & 0x80u) {
            snes_ppu_latch_counters(m, now);   /* bit 7 falling */
        }
        m->wrio = value;
        break;
    case 0x4202: m->wrmpya = value; break;
    case 0x4203:
        alu_catch_up(m);
        m->rdmpy = 0;
        if (m->alu_steps == 0) {
            m->wrmpyb = value;
            alu_start(m, false);
        }
        break;
    case 0x4204: m->wrdiva = (uint16_t)((m->wrdiva & 0xFF00u) | value); break;
    case 0x4205: m->wrdiva = (uint16_t)((m->wrdiva & 0x00FFu) | value << 8); break;
    case 0x4206:
        alu_catch_up(m);
        m->rdmpy = m->wrdiva;
        if (m->alu_steps == 0) {
            m->wrdivb = value;
            alu_start(m, true);
        }
        break;
    case 0x4207: m->htime = (uint16_t)((m->htime & 0x100u) | value); break;
    case 0x4208: m->htime = (uint16_t)((m->htime & 0x0FFu) | (value & 1u) << 8); break;
    case 0x4209: m->vtime = (uint16_t)((m->vtime & 0x100u) | value); break;
    case 0x420A: m->vtime = (uint16_t)((m->vtime & 0x0FFu) | (value & 1u) << 8); break;
    case 0x420B:
        m->mdmaen = value;
        if (value != 0 && m->dma_state == SNES_DMA_IDLE) {
            m->dma_state = SNES_DMA_PENDING;
            m->dma_at = now;   /* the write's cycle's end: the next cycle arms it */
            update_halt(m);
        }
        break;
    case 0x420C:
        if (m->hdmaen == 0 && value != 0 && m->hdma_state == SNES_DMA_PENDING) {
            next_hdma(m, now);   /* its time not followed while it had no channels */
        }
        m->hdmaen = value;
        update_halt(m);
        break;
    case 0x420D:
        if ((m->memsel ^ value) & 1u) {
            m->memsel = value & 1u;
            remap(m);
        }
        break;
    default:
        break;
    }
    if (address >= 0x4207 && address <= 0x420A && m->timeup_at > now) {
        clear_timeup(m, now);
    }
}

/* ---- The A bus ------------------------------------------------------------------------ */

/* The system's half: banks 00h-3Fh and 80h-BFh below 8000h. */
static bool system_area(uint32_t address)
{
    return (address & 0x408000u) == 0;
}

/* ---- The coprocessors, by the cartridge's chip ---------------------------------------- */

static uint8_t speed_of(uint32_t address, bool fast);

/* Page `page`'s sides given to the CPU, but where watched memory is (the bus then). */
static void map_page(SnesMachine *m, unsigned page, const uint8_t *read, uint8_t *write,
                     uint8_t speed)
{
    bool watched = emu_watches_watched(&m->watch, page);
    m->page_read[page] = read;
    m->page_write[page] = write;
    w65816_map(&m->cpu, page, watched ? NULL : read, watched ? NULL : write, speed);
}

typedef struct ChipOps {
    void    (*init)(SnesMachine *m);
    void    (*reset)(SnesMachine *m, EmuTime now);
    void    (*catch_up)(SnesMachine *m, EmuTime now);
    uint8_t (*read)(SnesMachine *m, SnesCartArea area, uint32_t offset, EmuTime now);
    void    (*write)(SnesMachine *m, SnesCartArea area, uint32_t offset, uint8_t value,
                     EmuTime now);
    uint8_t (*rom)(SnesMachine *m, uint32_t address, uint32_t offset, EmuTime now);   /* lent */
    void    (*map)(SnesMachine *m);   /* its pages, after the map's */
    uint8_t (*vector)(SnesMachine *m, uint16_t address, uint8_t value);   /* the CPU's */
    size_t  (*clock_size)(const SnesMachine *m);   /* its clock's bytes as kept (0: none) */
    void    (*clock_save)(SnesMachine *m, uint8_t *out, int64_t host);
    void    (*clock_load)(SnesMachine *m, const uint8_t *in, int64_t host);
} ChipOps;

static void no_chip_init(SnesMachine *m) { CORE_UNUSED(m); }
static void no_chip_time(SnesMachine *m, EmuTime now) { CORE_UNUSED(m); CORE_UNUSED(now); }

static uint8_t no_chip_read(SnesMachine *m, SnesCartArea area, uint32_t offset, EmuTime now)
{
    CORE_UNUSED(area);
    CORE_UNUSED(offset);
    CORE_UNUSED(now);
    return m->cpu.data;
}

static void no_chip_write(SnesMachine *m, SnesCartArea area, uint32_t offset, uint8_t value,
                          EmuTime now)
{
    CORE_UNUSED(m);
    CORE_UNUSED(area);
    CORE_UNUSED(offset);
    CORE_UNUSED(value);
    CORE_UNUSED(now);
}

static uint8_t own_rom(SnesMachine *m, uint32_t address, uint32_t offset, EmuTime now)
{
    CORE_UNUSED(address);
    CORE_UNUSED(now);
    return m->cart.rom[offset];
}

static void own_map(SnesMachine *m)
{
    CORE_UNUSED(m);
}

static uint8_t own_vector(SnesMachine *m, uint16_t address, uint8_t value)
{
    CORE_UNUSED(m);
    CORE_UNUSED(address);
    return value;
}

static size_t no_clock_size(const SnesMachine *m)
{
    CORE_UNUSED(m);
    return 0;
}

static void no_clock_save(SnesMachine *m, uint8_t *out, int64_t host)
{
    CORE_UNUSED(m);
    CORE_UNUSED(out);
    CORE_UNUSED(host);
}

static void no_clock_load(SnesMachine *m, const uint8_t *in, int64_t host)
{
    CORE_UNUSED(m);
    CORE_UNUSED(in);
    CORE_UNUSED(host);
}

static void necdsp_init(SnesMachine *m)
{
    SnesCart *cart = &m->cart;
    snes_necdsp_init(&m->necdsp, cart->firmware, cart->firmware_data,
                     cart->firmware->variant == UPD7725_REV_96050 ? cart->sram : NULL,
                     m->model->master_hz);
}

static void necdsp_reset(SnesMachine *m, EmuTime now)
{
    snes_necdsp_reset(&m->necdsp, now);
}

static void necdsp_catch_up(SnesMachine *m, EmuTime now)
{
    snes_necdsp_catch_up(&m->necdsp, now);
}

static uint8_t necdsp_read(SnesMachine *m, SnesCartArea area, uint32_t offset, EmuTime now)
{
    return area == SNES_CART_CHIP ? snes_necdsp_read(&m->necdsp, offset, now)
                                  : snes_necdsp_read_ram(&m->necdsp, offset, now);
}

static void necdsp_write(SnesMachine *m, SnesCartArea area, uint32_t offset, uint8_t value,
                         EmuTime now)
{
    if (area == SNES_CART_CHIP) {
        snes_necdsp_write(&m->necdsp, offset, value, now);
    } else {
        snes_necdsp_write_ram(&m->necdsp, offset, value, now);
    }
}

/* A chip that borrows the ROM, after the CPU's accesses and its catch-ups: its IRQ at
 * `irq_at` followed, the ROM's pages lent or taken back, the next catch-up `check` later
 * while it runs. */
static void follow_lender(SnesMachine *m, EmuTime now, EmuTime irq_at, bool lent, bool running,
                          EmuTime check)
{
    m->chip_irq_at = irq_at;
    follow_irq(m);
    if (lent != m->rom_lent) {
        m->rom_lent = lent;
        remap(m);
    }
    if (running) {
        emu_sched_at(&m->sched, m->chip_event, now + check);
    }
}

/* The Super FX: the ROM lent while SCMR gives it the ROM. */
static void superfx_follow(SnesMachine *m, EmuTime now)
{
    follow_lender(m, now, snes_superfx_irq_at(&m->superfx), snes_superfx_has_rom(&m->superfx),
                  snes_superfx_running(&m->superfx), SNES_SUPERFX_CHECK);
}

static void superfx_init(SnesMachine *m)
{
    snes_superfx_init(&m->superfx, m->cart.rom, m->cart.rom_size, m->cart.sram,
                      m->cart.sram_size, m->model->master_hz);
}

static void superfx_reset(SnesMachine *m, EmuTime now)
{
    snes_superfx_reset(&m->superfx, now);
    superfx_follow(m, now);
}

static void superfx_catch_up(SnesMachine *m, EmuTime now)
{
    snes_superfx_catch_up(&m->superfx, now);
    superfx_follow(m, now);
}

static uint8_t superfx_read(SnesMachine *m, SnesCartArea area, uint32_t offset, EmuTime now)
{
    uint8_t value = area == SNES_CART_CHIP
                        ? snes_superfx_read(&m->superfx, offset, now)
                        : snes_superfx_read_ram(&m->superfx, offset, m->cpu.data, now);
    superfx_follow(m, now);
    return value;
}

static void superfx_write(SnesMachine *m, SnesCartArea area, uint32_t offset, uint8_t value,
                          EmuTime now)
{
    if (area == SNES_CART_CHIP) {
        snes_superfx_write(&m->superfx, offset, value, now);
    } else {
        snes_superfx_write_ram(&m->superfx, offset, value, now);
    }
    superfx_follow(m, now);
}

static uint8_t superfx_rom(SnesMachine *m, uint32_t address, uint32_t offset, EmuTime now)
{
    uint8_t value = snes_superfx_read_rom(&m->superfx, address, offset, now);
    superfx_follow(m, now);
    return value;
}

/* The SA-1: after the CPU's accesses and its catch-ups, its IRQ to the CPU followed, the
 * ROM's pages remapped when the MMC changed, the next catch-up while it runs. */
static void sa1_follow(SnesMachine *m, EmuTime now)
{
    m->chip_irq_at = m->sa1.cpu_irq_at;
    follow_irq(m);
    if (m->sa1.map_changed) {
        m->sa1.map_changed = false;
        remap(m);
    }
    if (snes_sa1_running(&m->sa1)) {
        emu_sched_at(&m->sched, m->chip_event, now + SNES_SA1_CHECK);
    }
}

static void sa1_init(SnesMachine *m)
{
    snes_sa1_init(&m->sa1, m->cart.rom, m->cart.rom_size, m->cart.sram, m->cart.sram_size,
                  m->model->pal ? 312u : 262u);
}

static void sa1_reset(SnesMachine *m, EmuTime now)
{
    snes_sa1_reset(&m->sa1, now);
    sa1_follow(m, now);
}

static void sa1_catch_up(SnesMachine *m, EmuTime now)
{
    snes_sa1_catch_up(&m->sa1, now);
    sa1_follow(m, now);
}

static uint8_t sa1_read(SnesMachine *m, SnesCartArea area, uint32_t offset, EmuTime now)
{
    uint8_t value = area == SNES_CART_CHIP
                        ? snes_sa1_read(&m->sa1, offset, m->cpu.data, now)
                        : snes_sa1_read_bwram(&m->sa1, offset, now);
    sa1_follow(m, now);
    return value;
}

static void sa1_write(SnesMachine *m, SnesCartArea area, uint32_t offset, uint8_t value,
                      EmuTime now)
{
    if (area == SNES_CART_CHIP) {
        snes_sa1_write(&m->sa1, offset, value, now);
    } else {
        snes_sa1_write_bwram(&m->sa1, offset, value, now);
    }
    sa1_follow(m, now);
}

/* The ROM's pages through the MMC. */
static void sa1_map(SnesMachine *m)
{
    bool fast = (m->memsel & 1u) != 0;
    unsigned page;
    for (page = 0; page < W65816_PAGE_COUNT; page++) {
        uint32_t address = (uint32_t)page << PAGE_SHIFT;
        if ((address & 0x408000u) == 0x008000u || address >= 0xC00000u) {
            map_page(m, page, snes_sa1_rom_page(&m->sa1, address), NULL,
                     speed_of(address, fast));
        }
    }
}

static uint8_t sa1_vector(SnesMachine *m, uint16_t address, uint8_t value)
{
    return snes_sa1_cpu_vector(&m->sa1, address, value, snes_machine_now(m));
}

/* The Cx4: the ROM lent while it runs, each CPU read then checking whether it has the bus. */
static void cx4_follow(SnesMachine *m, EmuTime now)
{
    bool running = snes_cx4_running(&m->cx4);
    follow_lender(m, now, snes_cx4_irq_at(&m->cx4), running, running, SNES_CX4_CHECK);
}

static void cx4_init(SnesMachine *m)
{
    snes_cx4_init(&m->cx4, m->cart.rom, m->cart.rom_size, m->cart.sram, m->cart.sram_size,
                  m->cart.firmware_data, m->model->master_hz);
}

static void cx4_reset(SnesMachine *m, EmuTime now)
{
    snes_cx4_reset(&m->cx4, now);
    cx4_follow(m, now);
}

static void cx4_catch_up(SnesMachine *m, EmuTime now)
{
    snes_cx4_catch_up(&m->cx4, now);
    cx4_follow(m, now);
}

static uint8_t cx4_read(SnesMachine *m, SnesCartArea area, uint32_t offset, EmuTime now)
{
    uint8_t value = snes_cx4_read(&m->cx4, offset, m->cpu.data, now);
    CORE_UNUSED(area);
    cx4_follow(m, now);
    return value;
}

static void cx4_write(SnesMachine *m, SnesCartArea area, uint32_t offset, uint8_t value,
                      EmuTime now)
{
    CORE_UNUSED(area);
    snes_cx4_write(&m->cx4, offset, value, now);
    cx4_follow(m, now);
}

static uint8_t cx4_rom(SnesMachine *m, uint32_t address, uint32_t offset, EmuTime now)
{
    uint8_t value;
    CORE_UNUSED(address);
    snes_cx4_catch_up(&m->cx4, now);
    value = snes_cx4_busy(&m->cx4) ? snes_cx4_read_rom(&m->cx4, offset, m->cpu.data)
                                   : m->cart.rom[offset];
    cx4_follow(m, now);
    return value;
}

/* The ST018: caught up when the CPU reaches its bridge. */
static void st018_init(SnesMachine *m)
{
    snes_st018_init(&m->st018, m->cart.firmware_data, m->model->master_hz);
}

static void st018_reset(SnesMachine *m, EmuTime now)
{
    snes_st018_reset(&m->st018, now);
}

static void st018_catch_up(SnesMachine *m, EmuTime now)
{
    snes_st018_catch_up(&m->st018, now);
}

static uint8_t st018_read(SnesMachine *m, SnesCartArea area, uint32_t offset, EmuTime now)
{
    CORE_UNUSED(area);
    return snes_st018_read(&m->st018, offset, now);
}

static void st018_write(SnesMachine *m, SnesCartArea area, uint32_t offset, uint8_t value,
                        EmuTime now)
{
    CORE_UNUSED(area);
    snes_st018_write(&m->st018, offset, value, now);
}

/* The OBC1: its RAM through it. */
static void obc1_init(SnesMachine *m)
{
    snes_obc1_init(&m->obc1, m->cart.sram);
}

static void obc1_reset(SnesMachine *m, EmuTime now)
{
    CORE_UNUSED(now);
    snes_obc1_reset(&m->obc1);
}

static uint8_t obc1_read(SnesMachine *m, SnesCartArea area, uint32_t offset, EmuTime now)
{
    CORE_UNUSED(area);
    CORE_UNUSED(now);
    return snes_obc1_read(&m->obc1, offset);
}

static void obc1_write(SnesMachine *m, SnesCartArea area, uint32_t offset, uint8_t value,
                       EmuTime now)
{
    CORE_UNUSED(area);
    CORE_UNUSED(now);
    snes_obc1_write(&m->obc1, offset, value);
}

/* The S-DD1: its registers (offsets below 10h) and C0h-FFh (the address); the ROM's pages
 * through its windows, C0h-FFh's through the bus while a transfer may be decompressed. */
static void sdd1_init(SnesMachine *m)
{
    snes_sdd1_init(&m->sdd1, m->cart.rom, m->cart.rom_size);
}

static void sdd1_reset(SnesMachine *m, EmuTime now)
{
    CORE_UNUSED(now);
    snes_sdd1_reset(&m->sdd1);
}

/* The DMA channel enabled in both registers whose transfer reads `address` (-1: none). */
static int sdd1_channel(const SnesMachine *m, uint32_t address)
{
    uint8_t armed = (uint8_t)(m->sdd1.enable & m->sdd1.transfer);
    int n;
    for (n = 0; n < (int)SNES_DMA_CHANNELS; n++) {
        const SnesDmaChannel *ch = &m->dma[n];
        if ((armed >> n & 1u) && ((uint32_t)ch->a_bank << 16 | ch->a_address) == address) {
            return n;
        }
    }
    return -1;
}

static uint8_t sdd1_read(SnesMachine *m, SnesCartArea area, uint32_t offset, EmuTime now)
{
    int channel;
    uint8_t value;
    CORE_UNUSED(area);
    CORE_UNUSED(now);
    if (offset < 0x10u) {
        return snes_sdd1_read_register(&m->sdd1, offset);
    }
    channel = sdd1_channel(m, offset);
    value = snes_sdd1_read(&m->sdd1, offset, channel,
                           channel < 0 ? 0 : m->dma[channel].count);
    if (!snes_sdd1_armed(&m->sdd1)) {
        remap(m);
    }
    return value;
}

static void sdd1_write(SnesMachine *m, SnesCartArea area, uint32_t offset, uint8_t value,
                       EmuTime now)
{
    CORE_UNUSED(area);
    CORE_UNUSED(now);
    if (offset < 0x10u) {
        snes_sdd1_write_register(&m->sdd1, offset, value);
        remap(m);
    }
}

static void sdd1_map(SnesMachine *m)
{
    bool fast = (m->memsel & 1u) != 0, armed = snes_sdd1_armed(&m->sdd1);
    unsigned page;
    for (page = 0; page < W65816_PAGE_COUNT; page++) {
        uint32_t address = (uint32_t)page << PAGE_SHIFT;
        bool high = address >= 0xC00000u;
        if ((address & 0x408000u) == 0x008000u || (high && !armed)) {
            map_page(m, page, m->cart.rom + snes_sdd1_rom_offset(&m->sdd1, address), NULL,
                     speed_of(address, fast));
        } else if (high) {
            map_page(m, page, NULL, NULL, speed_of(address, fast));
        }
    }
}

/* Sharp's clock: from the time given when inserted, kept by the front end. */
static void srtc_init(SnesMachine *m)
{
    snes_srtc_init(&m->srtc, m->model->master_hz);
    snes_srtc_set(&m->srtc, m->clock_start, snes_machine_now(m));
}

static void srtc_reset(SnesMachine *m, EmuTime now)
{
    snes_srtc_reset(&m->srtc, now);
}

static uint8_t srtc_read(SnesMachine *m, SnesCartArea area, uint32_t offset, EmuTime now)
{
    CORE_UNUSED(area);
    return snes_srtc_read(&m->srtc, offset, m->cpu.data, now);
}

static void srtc_write(SnesMachine *m, SnesCartArea area, uint32_t offset, uint8_t value,
                       EmuTime now)
{
    CORE_UNUSED(area);
    snes_srtc_write(&m->srtc, offset, value, now);
}

static size_t srtc_clock_size(const SnesMachine *m)
{
    CORE_UNUSED(m);
    return SNES_SRTC_SAVE;
}

static void srtc_save(SnesMachine *m, uint8_t *out, int64_t host)
{
    snes_srtc_save(&m->srtc, out, host, snes_machine_now(m));
}

static void srtc_load(SnesMachine *m, const uint8_t *in, int64_t host)
{
    snes_srtc_load(&m->srtc, in, host, snes_machine_now(m));
}

/* The SPC7110: its registers (offsets below 40h), Epson's clock (40h-42h), the RAM, the ROM
 * through its banks (the address; their pages remapped when 4830h-4834h change) and the 7 MB
 * board's expansion at 40h-4Fh. */
#define SPC7110_EXPANDED  0x700000u   /* the fan translation's 7 MB: 5 MB of data, 1 MB more */
#define SPC7110_EXPANSION 0x600000u

static bool spc7110_expanded(const SnesMachine *m)
{
    return m->cart.rom_size == SPC7110_EXPANDED;
}

static void spc7110_init(SnesMachine *m)
{
    uint32_t data = spc7110_expanded(m) ? SPC7110_EXPANSION - SNES_SPC7110_PROGRAM
                                        : m->cart.rom_size - SNES_SPC7110_PROGRAM;
    snes_spc7110_init(&m->spc7110, m->cart.rom, data, m->cart.sram, m->cart.sram_size);
    snes_ertc_init(&m->ertc, m->model->master_hz);
    snes_ertc_set(&m->ertc, m->clock_start);
}

static void spc7110_reset(SnesMachine *m, EmuTime now)
{
    snes_spc7110_reset(&m->spc7110);
    snes_ertc_reset(&m->ertc, now);
}

static void spc7110_follow(SnesMachine *m)
{
    if (m->spc7110.map_changed) {
        m->spc7110.map_changed = false;
        remap(m);
    }
}

static uint8_t spc7110_read(SnesMachine *m, SnesCartArea area, uint32_t offset, EmuTime now)
{
    if (area == SNES_CART_CHIP_RAM) {
        return snes_spc7110_read_ram(&m->spc7110, offset);
    }
    if (offset < 0x40u) {
        return snes_spc7110_read(&m->spc7110, offset, m->cpu.data, now);
    }
    if (offset < 0x43u) {
        return m->cart.clock ? snes_ertc_read(&m->ertc, offset - 0x40u, m->cpu.data, now)
                             : m->cpu.data;
    }
    if ((offset & 0xF00000u) == 0x400000u) {
        return spc7110_expanded(m) ? m->cart.rom[SPC7110_EXPANSION + (offset & 0xFFFFFu)]
                                   : m->cpu.data;
    }
    return snes_spc7110_read_rom(&m->spc7110, offset);
}

static void spc7110_write(SnesMachine *m, SnesCartArea area, uint32_t offset, uint8_t value,
                          EmuTime now)
{
    if (area == SNES_CART_CHIP_RAM) {
        snes_spc7110_write_ram(&m->spc7110, offset, value);
    } else if (offset < 0x40u) {
        snes_spc7110_write(&m->spc7110, offset, value, now);
        spc7110_follow(m);
    } else if (offset < 0x43u && m->cart.clock) {
        snes_ertc_write(&m->ertc, offset - 0x40u, value, now);
    }
}

static void spc7110_map(SnesMachine *m)
{
    bool fast = (m->memsel & 1u) != 0, expanded = spc7110_expanded(m);
    unsigned page;
    for (page = 0; page < W65816_PAGE_COUNT; page++) {
        uint32_t address = (uint32_t)page << PAGE_SHIFT;
        const uint8_t *read;
        if ((address & 0x408000u) == 0x008000u || address >= 0xC00000u) {
            read = snes_spc7110_rom_page(&m->spc7110, address);
        } else if ((address & 0xF00000u) == 0x400000u && expanded) {
            read = m->cart.rom + SPC7110_EXPANSION + (address & 0xFFFFFu);
        } else {
            continue;
        }
        map_page(m, page, read, NULL, speed_of(address, fast));
    }
}

static size_t spc7110_clock_size(const SnesMachine *m)
{
    return m->cart.clock ? SNES_ERTC_SAVE : 0;
}

static void spc7110_clock_save(SnesMachine *m, uint8_t *out, int64_t host)
{
    snes_ertc_save(&m->ertc, out, host, snes_machine_now(m));
}

static void spc7110_clock_load(SnesMachine *m, const uint8_t *in, int64_t host)
{
    snes_ertc_load(&m->ertc, in, host, snes_machine_now(m));
}

#define NO_CLOCK no_clock_size, no_clock_save, no_clock_load
static const ChipOps CHIPS[SNES_CHIPS] = {
    { no_chip_init, no_chip_time, no_chip_time, no_chip_read, no_chip_write, own_rom, own_map,
      own_vector, NO_CLOCK },
    { necdsp_init, necdsp_reset, necdsp_catch_up, necdsp_read, necdsp_write, own_rom, own_map,
      own_vector, NO_CLOCK },
    { superfx_init, superfx_reset, superfx_catch_up, superfx_read, superfx_write, superfx_rom,
      own_map, own_vector, NO_CLOCK },
    { sa1_init, sa1_reset, sa1_catch_up, sa1_read, sa1_write, own_rom, sa1_map, sa1_vector,
      NO_CLOCK },
    { obc1_init, obc1_reset, no_chip_time, obc1_read, obc1_write, own_rom, own_map, own_vector,
      NO_CLOCK },
    { sdd1_init, sdd1_reset, no_chip_time, sdd1_read, sdd1_write, own_rom, sdd1_map, own_vector,
      NO_CLOCK },
    { srtc_init, srtc_reset, no_chip_time, srtc_read, srtc_write, own_rom, own_map, own_vector,
      srtc_clock_size, srtc_save, srtc_load },
    { spc7110_init, spc7110_reset, no_chip_time, spc7110_read, spc7110_write, own_rom,
      spc7110_map, own_vector, spc7110_clock_size, spc7110_clock_save, spc7110_clock_load },
    { cx4_init, cx4_reset, cx4_catch_up, cx4_read, cx4_write, cx4_rom, own_map, own_vector,
      NO_CLOCK },
    { st018_init, st018_reset, st018_catch_up, st018_read, st018_write, own_rom, own_map,
      own_vector, NO_CLOCK },
};

static uint8_t on_vector(void *user, W65816 *c, uint16_t address, uint8_t value)
{
    SnesMachine *m = (SnesMachine *)user;
    CORE_UNUSED(c);
    return CHIPS[m->cart.chip].vector(m, address, value);
}

static void on_chip(void *user, EmuTime when)
{
    SnesMachine *m = (SnesMachine *)user;
    CHIPS[m->cart.chip].catch_up(m, when);
}

/* The cartridge's bytes as they are, without effects (the debugger's, the remap's). */
static uint8_t cart_peek(const SnesMachine *m, uint32_t address)
{
    uint32_t offset;
    switch (snes_cart_decode(&m->cart, address, &offset)) {
    case SNES_CART_ROM: return m->cart.rom[offset];
    case SNES_CART_SRAM: return m->cart.sram[offset];
    case SNES_CART_CHIP_RAM: return m->cart.sram[offset];
    default: return m->cpu.data;
    }
}

static uint8_t cart_read(SnesMachine *m, uint32_t address, EmuTime now)
{
    uint32_t offset;
    SnesCartArea area = snes_cart_decode(&m->cart, address, &offset);
    switch (area) {
    case SNES_CART_ROM: return CHIPS[m->cart.chip].rom(m, address, offset, now);   /* lent */
    case SNES_CART_SRAM: return m->cart.sram[offset];
    case SNES_CART_CHIP: case SNES_CART_CHIP_RAM:
        return CHIPS[m->cart.chip].read(m, area, offset, now);
    default: return m->cpu.data;
    }
}

static void cart_write(SnesMachine *m, uint32_t address, uint8_t value, EmuTime now)
{
    uint32_t offset;
    SnesCartArea area = snes_cart_decode(&m->cart, address, &offset);
    switch (area) {
    case SNES_CART_SRAM: m->cart.sram[offset] = value; break;
    case SNES_CART_CHIP: case SNES_CART_CHIP_RAM:
        CHIPS[m->cart.chip].write(m, area, offset, value, now);
        break;
    default: break;
    }
}

/* A read at `now`, with its effects. */
static uint8_t read_at(SnesMachine *m, uint32_t address, EmuTime now)
{
    unsigned offset = address & 0xFFFFu;
    if ((address & 0xFE0000u) == 0x7E0000u) {
        return m->wram[address & (SNES_WRAM_SIZE - 1u)];
    }
    if (!system_area(address)) {
        return cart_read(m, address, now);
    }
    switch (offset >> 12) {
    case 0x0: case 0x1:
        return m->wram[offset];
    case 0x2: case 0x3:
        return (offset & 0xFF00u) == 0x2100u ? snes_machine_bus_read(m, (uint8_t)offset, now)
                                              : cart_read(m, address, now);
    case 0x4: case 0x5:
        if ((offset & 0xFFE0u) == 0x4200u) {
            return cpu_register_read(m, offset, now);
        }
        if ((offset & 0xFF80u) == 0x4300u) {
            return snes_dma_read(m, offset & 0xFFu, m->cpu.data);
        }
        if (offset == 0x4016u || offset == 0x4017u) {   /* 4017h's bits 2-4 grounded */
            snes_pads_run(&m->pads, now);
            return (uint8_t)((m->cpu.data & (offset == 0x4016u ? 0xFCu : 0xE0u)) |
                             (offset == 0x4016u ? 0u : 0x1Cu) |
                             snes_pads_read(&m->pads, offset & 1u));
        }
        return cart_read(m, address, now);
    default:
        return cart_read(m, address, now);
    }
}

static void write_at(SnesMachine *m, uint32_t address, uint8_t value, EmuTime now)
{
    unsigned offset = address & 0xFFFFu;
    if ((address & 0xFE0000u) == 0x7E0000u) {
        m->wram[address & (SNES_WRAM_SIZE - 1u)] = value;
        return;
    }
    if (!system_area(address)) {
        cart_write(m, address, value, now);
        return;
    }
    switch (offset >> 12) {
    case 0x0: case 0x1:
        m->wram[offset] = value;
        break;
    case 0x2: case 0x3:
        if ((offset & 0xFF00u) == 0x2100u) {
            snes_machine_bus_write(m, (uint8_t)offset, value, now);
        } else {
            cart_write(m, address, value, now);
        }
        break;
    case 0x4: case 0x5:
        if ((offset & 0xFFE0u) == 0x4200u) {
            cpu_register_write(m, offset, value, now);
        } else if ((offset & 0xFF80u) == 0x4300u) {
            snes_dma_write(m, offset & 0xFFu, value);
        } else if (offset == 0x4016u) {
            snes_pads_run(&m->pads, now);
            snes_pads_write_latch(&m->pads, value);
        } else {
            cart_write(m, address, value, now);
        }
        break;
    default:
        cart_write(m, address, value, now);
        break;
    }
}

uint8_t snes_machine_read(SnesMachine *m, uint32_t address)
{
    const uint8_t *page = m->page_read[address >> PAGE_SHIFT];
    if (page != NULL) {
        return page[address & (PAGE_SIZE - 1u)];
    }
    return read_at(m, address, snes_machine_now(m));
}

void snes_machine_write(SnesMachine *m, uint32_t address, uint8_t value)
{
    uint8_t *page = m->page_write[address >> PAGE_SHIFT];
    if (page != NULL) {
        page[address & (PAGE_SIZE - 1u)] = value;
        return;
    }
    write_at(m, address, value, snes_machine_now(m));
}

/* The CPU's accesses through the bus: 4000h-41FFh last 12 cycles (their page 6); a
 * register is read 4 cycles before its cycle ends, written as it ends. */
static unsigned slow_extra(uint32_t address)
{
    return system_area(address) && (address & 0xFE00u) == 0x4000u ? 6u : 0u;
}

/* A page holding watched memory: the access watched, then made as the map has it (false:
 * the page has no memory, the bus makes it). */
static CORE_NOINLINE bool watched_read(SnesMachine *m, W65816 *c, uint32_t address,
                                       uint8_t *value)
{
    const uint8_t *page = m->page_read[address >> PAGE_SHIFT];
    w65816_watches_access(&m->watch, c, address, EMU_WATCH_READ, false);
    if (page != NULL) {
        *value = page[address & (PAGE_SIZE - 1u)];
    }
    return page != NULL;
}

static CORE_NOINLINE bool watched_write(SnesMachine *m, W65816 *c, uint32_t address,
                                        uint8_t value)
{
    uint8_t *page = m->page_write[address >> PAGE_SHIFT];
    w65816_watches_access(&m->watch, c, address, EMU_WATCH_WRITE, false);
    if (page != NULL) {
        page[address & (PAGE_SIZE - 1u)] = value;
    }
    return page != NULL;
}

static uint8_t on_read(void *user, W65816 *c, uint32_t address)
{
    SnesMachine *m = (SnesMachine *)user;
    unsigned extra = slow_extra(address);
    EmuTime now = snes_machine_now(m) + c->speed[address >> PAGE_SHIFT] + extra - 4u;
    uint8_t value;
    if (CORE_UNLIKELY(emu_watches_page(&m->watch, address)) &&
        watched_read(m, c, address, &value)) {
        return value;
    }
    c->t += extra;
    return read_at(m, address, now);
}

static void on_write(void *user, W65816 *c, uint32_t address, uint8_t value)
{
    SnesMachine *m = (SnesMachine *)user;
    unsigned extra = slow_extra(address);
    EmuTime now = snes_machine_now(m) + c->speed[address >> PAGE_SHIFT] + extra;
    if (CORE_UNLIKELY(emu_watches_page(&m->watch, address)) &&
        watched_write(m, c, address, value)) {
        return;
    }
    c->t += extra;
    write_at(m, address, value, now);
}

/* An interrupt sequence's vector, watched. */
static void on_interrupt(void *user, W65816 *c, uint16_t address)
{
    CORE_UNUSED(c);
    emu_watches_vector(&((SnesMachine *)user)->watch, address);
}

/* ---- The map ----------------------------------------------------------------------------- */

/* The pages showing the work RAM: its byte at each page's start. */
static void map_watched_ram(SnesMachine *m)
{
    uint32_t ram_at[W65816_PAGE_COUNT];
    unsigned page;
    for (page = 0; page < W65816_PAGE_COUNT; page++) {
        uint32_t address = (uint32_t)page << PAGE_SHIFT;
        ram_at[page] = (address & 0xFE0000u) == 0x7E0000u ? address & (SNES_WRAM_SIZE - 1u)
                       : system_area(address) && (address & 0xFFFFu) < 0x2000u
                           ? address & 0x1FFFu
                           : EMU_NO_RAM;
    }
    emu_watches_map(&m->watch, ram_at);
}

static uint8_t speed_of(uint32_t address, bool fast)
{
    unsigned offset = address & 0xFFFFu;
    bool fast_bank = fast && (address & 0x800000u) != 0;
    if ((address & 0x400000u) || (offset & 0x8000u)) {
        return fast_bank ? 6u : 8u;
    }
    if (offset < 0x2000u) {
        return 8;
    }
    if (offset < 0x6000u) {
        return 6;   /* 4000h-41FFh: 12, the bus handler adding 6 */
    }
    return 8;
}

/* Each 4 KB page: its memory (a pointer) or the bus, its time. */
static void remap(SnesMachine *m)
{
    unsigned page;
    bool fast = (m->memsel & 1u) != 0;
    for (page = 0; page < W65816_PAGE_COUNT; page++) {
        uint32_t address = (uint32_t)page << PAGE_SHIFT, offset;
        const uint8_t *read = NULL;
        uint8_t *write = NULL;
        if ((address & 0xFE0000u) == 0x7E0000u) {
            read = write = m->wram + (address & (SNES_WRAM_SIZE - 1u));
        } else if (system_area(address) && (address & 0xFFFFu) < 0x2000u) {
            read = write = m->wram + (address & 0x1FFFu);
        } else if (!system_area(address) || (address & 0xFFFFu) >= 0x6000u) {
            switch (snes_cart_decode(&m->cart, address, &offset)) {
            case SNES_CART_ROM:
                read = m->rom_lent ? NULL : m->cart.rom + offset;
                break;
            case SNES_CART_SRAM:
                if (m->cart.sram_size >= PAGE_SIZE) {
                    read = write = m->cart.sram + offset;
                }
                break;
            default:
                break;
            }
        }
        map_page(m, page, read, write, speed_of(address, fast));
    }
    CHIPS[m->cart.chip].map(m);
}

/* ---- The frame's events ------------------------------------------------------------------- */

static void schedule_vblank(SnesMachine *m)
{
    emu_sched_at(&m->sched, m->vblank_event, m->frame_start + line_start(m, m->field, m->vdisp));
}

/* A frame's start: the field, SETINI's interlace taken. */
static void start_frame(SnesMachine *m)
{
    m->interlace = (m->ppu.setini & 1u) != 0;
    emu_sched_at(&m->sched, m->frame_event, m->frame_start + frame_length(m, m->field));
    schedule_vblank(m);
    snes_ppu_frame(m);
}

static void on_frame(void *user, EmuTime when)
{
    SnesMachine *m = (SnesMachine *)user;
    m->frame_start += frame_length(m, m->field);
    snes_pads_run(&m->pads, m->frame_start);
    m->field = !m->field;
    m->frames++;
    CORE_UNUSED(when);
    start_frame(m);
    follow_nmi(m);
}

/* The vblank's first line: the PPU's end of the picture; the auto-read set to start on the
 * divider's first 256-cycle edge from 130 cycles in, if one comes by 384. */
static void on_vblank(void *user, EmuTime when)
{
    SnesMachine *m = (SnesMachine *)user;
    EmuTime edge = (when + AUTO_READ_FROM + 255u) & ~(EmuTime)255u;
    snes_ppu_vblank(m, when);
    snes_dma_hdma_reset(m);
    if (edge <= when + AUTO_READ_TO) {
        snes_pads_run(&m->pads, when);
        snes_pads_start(&m->pads, edge);
    }
}

EmuTime snes_machine_frame_end(const SnesMachine *m)
{
    return m->frame_start + frame_length(m, m->field);
}

EmuTime snes_machine_frame_ticks(const SnesMachine *m)
{
    return frame_length(m, m->field);
}

void snes_machine_set_vdisp(SnesMachine *m, unsigned vdisp, EmuTime now)
{
    if (vdisp == m->vdisp) {
        return;
    }
    m->vdisp = (uint16_t)vdisp;
    if (m->frame_start + line_start(m, m->field, vdisp) > now) {
        schedule_vblank(m);
    }
    follow_nmi(m);
    if (m->hdma_state == SNES_DMA_PENDING) {
        next_hdma(m, now);
    }
    update_halt(m);
}

static EmuTime sched_now(void *user)
{
    return snes_machine_now((const SnesMachine *)user);
}

static void sched_sooner(void *user, EmuTime when)
{
    SnesMachine *m = (SnesMachine *)user;
    uint32_t limit = cpu_time(m, when);
    if (limit < m->cpu.limit) {
        m->cpu.limit = limit;
    }
}

/* ---- API --------------------------------------------------------------------------------- */

SnesMachine *snes_machine_create(const SnesModel *model)
{
    SnesMachine *m = CORE_NEW(SnesMachine);
    W65816Bus bus;
    unsigned i;
    m->model = model;
    memset(&bus, 0, sizeof bus);
    bus.user = m;
    bus.read = on_read;
    bus.write = on_write;
    bus.halt = on_halt;
    bus.vector = on_vector;
    w65816_init(&m->cpu, &bus);
    m->cpu.io_cycles = 6;
    w65816_watches_init(&m->watch, &m->cpu);
    map_watched_ram(m);
    for (i = 0; i < 256; i++) {
        m->bus_read[i] = bus_open;
        m->bus_write[i] = bus_none;
    }
    for (i = 0x40; i <= 0x7F; i++) {   /* the APU's four ports, mirrored */
        m->bus_read[i] = apu_port_read;
        m->bus_write[i] = apu_port_write;
    }
    m->bus_read[0x80] = wram_port_read;
    for (i = 0x80; i <= 0x83; i++) {
        m->bus_write[i] = wram_port_write;
    }
    snes_ppu_attach(m);
    emu_sched_init(&m->sched, sched_now, sched_sooner, m);
    m->frame_event = emu_sched_add(&m->sched, "frame", on_frame, m);
    m->vblank_event = emu_sched_add(&m->sched, "vblank", on_vblank, m);
    m->chip_event = emu_sched_add(&m->sched, "chip", on_chip, m);
    emu_sound_init(&m->sound, &m->sched, model->master_hz);
    snes_apu_init(&m->apu, &m->sound, model->master_hz);
    snes_pads_init(&m->pads);
    snes_pads_connect(&m->pads, 0, SNES_PORT_PAD);
    snes_pads_connect(&m->pads, 1, SNES_PORT_PAD);
    snes_machine_power_on(m);
    return m;
}

void snes_machine_destroy(SnesMachine *m)
{
    if (m == NULL) {
        return;
    }
    snes_cart_free(&m->cart);
    emu_sound_fini(&m->sound);
    emu_watches_fini(&m->watch);
    w65816_clear_marks(&m->cpu);
    core_free(m);
}

CoreStatus snes_machine_insert(SnesMachine *m, const uint8_t *data, size_t size,
                               CoreError *error)
{
    SnesCart cart;
    CoreStatus status = snes_cart_load(&cart, data, size, error);
    if (status == CORE_STATUS_OK && cart.firmware != NULL && cart.firmware_data == NULL) {
        status = core_error_set(error, CORE_STATUS_NOT_FOUND, "the game needs the %s's firmware",
                                cart.firmware->name);
        snes_cart_free(&cart);
    }
    if (status == CORE_STATUS_OK) {
        snes_machine_insert_cart(m, &cart);
    }
    return status;
}

void snes_machine_insert_cart(SnesMachine *m, SnesCart *cart)
{
    snes_cart_free(&m->cart);
    m->cart = *cart;
    memset(cart, 0, sizeof *cart);
    CHIPS[m->cart.chip].init(m);
    snes_machine_power_on(m);
}

void snes_machine_take_cart(SnesMachine *m, SnesMachine *from)
{
    uint8_t clock[SNES_MACHINE_CLOCK_MAX];
    snes_machine_clock_save(from, clock, 0);
    m->clock_start = from->clock_start;
    snes_machine_insert_cart(m, &from->cart);
    snes_machine_clock_load(m, clock, 0);
}

void snes_machine_set_clock(SnesMachine *m, int64_t local)
{
    m->clock_start = local;
}

size_t snes_machine_clock_size(const SnesMachine *m)
{
    return CHIPS[m->cart.chip].clock_size(m);
}

void snes_machine_clock_save(SnesMachine *m, uint8_t *out, int64_t host)
{
    CHIPS[m->cart.chip].clock_save(m, out, host);
}

void snes_machine_clock_load(SnesMachine *m, const uint8_t *in, int64_t host)
{
    CHIPS[m->cart.chip].clock_load(m, in, host);
}

void snes_machine_eject(SnesMachine *m)
{
    snes_cart_free(&m->cart);
    snes_machine_power_on(m);
}

void snes_machine_reset(SnesMachine *m)
{
    EmuTime now = snes_machine_now(m);
    snes_machine_set_vdisp(m, 225, now);   /* SETINI cleared */
    w65816_reset(&m->cpu);
    m->nmitimen = 0;
    m->wrio = 0xFF;
    m->memsel = 0;
    m->mdmaen = 0;
    m->hdmaen = 0;
    m->htime = m->vtime = 0x1FF;
    m->alu_steps = 0;
    m->rdnmi_read_at = now;
    m->timeup_at = NEVER;
    m->chip_irq_at = NEVER;
    m->rom_lent = false;
    emu_sched_cancel(&m->sched, m->chip_event);
    m->wram_address = 0;
    m->dma_state = SNES_DMA_IDLE;
    m->hdma_state = SNES_DMA_PENDING;
    snes_ppu_reset(m);
    snes_apu_reset(&m->apu, now);
    snes_pads_reset(&m->pads);
    CHIPS[m->cart.chip].reset(m, now);
    next_hdma(m, now);
    m->refresh_at = next_refresh(m, now);
    remap(m);
    follow_nmi(m);
    follow_irq(m);
    update_halt(m);
}

void snes_machine_set_pad(SnesMachine *m, unsigned port, uint16_t held)
{
    snes_pads_hold(&m->pads, port, held);
}

void snes_machine_set_ipl(SnesMachine *m, const uint8_t ipl[SNES_APU_IPL_SIZE])
{
    snes_apu_set_ipl(&m->apu, ipl);
    snes_machine_power_on(m);
}

void snes_machine_power_on(SnesMachine *m)
{
    memset(m->wram, WRAM_POWER_ON, sizeof m->wram);
    snes_dma_power_on(m);
    m->wrmpya = 0xFF;
    m->wrmpyb = 0xFF;
    m->wrdiva = 0xFFFF;
    m->wrdivb = 0xFF;
    m->rddiv = 0;
    m->rdmpy = 0;
    m->vdisp = 225;
    snes_ppu_power_on(m);
    snes_apu_power_on(&m->apu, snes_machine_now(m));
    m->frame_start = snes_machine_now(m);
    m->field = false;
    start_frame(m);
    snes_machine_reset(m);
}

/* The CPU's time rebased once a slice is past, so it never wraps. */
static void rebase(SnesMachine *m)
{
    uint32_t done = m->cpu.t;
    if (done < SLICE_CYCLES) {
        return;
    }
    done -= REBASE_KEEP;
    w65816_rebase(&m->cpu, done);
    m->slice_start += done;
}

EmuStop snes_machine_run(SnesMachine *m, EmuTime until)
{
    emu_watches_rearm(&m->watch);
    while (snes_machine_now(m) < until) {
        EmuTime end;
        W65816Stop stop;
        emu_sched_run_due(&m->sched, snes_machine_now(m));
        end = CORE_MIN(until, emu_sched_next(&m->sched));
        end = CORE_MIN(end, m->slice_start + 2u * SLICE_CYCLES);
        stop = w65816_run(&m->cpu, cpu_time(m, end));
        if (stop != W65816_STOP_LIMIT) {
            snes_apu_catch_up(&m->apu, snes_machine_now(m));
            CHIPS[m->cart.chip].catch_up(m, snes_machine_now(m));
            emu_sound_flush(&m->sound);
            return emu_stop_of(stop == W65816_STOP_MARK, m->watch.hit);
        }
        rebase(m);
    }
    emu_sched_run_due(&m->sched, snes_machine_now(m));
    snes_apu_catch_up(&m->apu, snes_machine_now(m));
    CHIPS[m->cart.chip].catch_up(m, snes_machine_now(m));
    emu_sound_flush(&m->sound);
    return EMU_STOP_TIME;
}

EmuStop snes_machine_run_frame(SnesMachine *m)
{
    return snes_machine_run(m, m->frame_start + frame_length(m, m->field));
}

void snes_machine_request_stop(SnesMachine *m)
{
    w65816_request_stop(&m->cpu);
}

void snes_machine_start(SnesMachine *m)
{
    if (m->cpu.reset_pending) {
        snes_machine_run(m, snes_machine_now(m) + 1u);
    }
}

void snes_machine_set_breakpoint(SnesMachine *m, uint32_t address, bool on)
{
    w65816_set_mark(&m->cpu, address, on);
}

void snes_machine_set_watches(SnesMachine *m, const EmuWatch *watches, unsigned count)
{
    emu_watches_set(&m->watch, watches, count);
    m->cpu.bus.interrupt = m->watch.interrupts ? on_interrupt : NULL;   /* nothing without */
    remap(m);
}

bool snes_machine_watch_hit(const SnesMachine *m, unsigned *index)
{
    return emu_watches_hit(&m->watch, index);
}

uint8_t snes_machine_peek(const SnesMachine *m, uint32_t address)
{
    unsigned offset = address & 0xFFFFu;
    if ((address & 0xFE0000u) == 0x7E0000u) {
        return m->wram[address & (SNES_WRAM_SIZE - 1u)];
    }
    if (system_area(address)) {
        return offset < 0x2000u ? m->wram[offset]
                                : offset >= 0x6000u ? cart_peek(m, address) : m->cpu.data;
    }
    return cart_peek(m, address);
}

void snes_machine_poke(SnesMachine *m, uint32_t address, uint8_t value)
{
    unsigned offset = address & 0xFFFFu;
    uint32_t cart_offset;
    if ((address & 0xFE0000u) == 0x7E0000u) {
        m->wram[address & (SNES_WRAM_SIZE - 1u)] = value;
    } else if (system_area(address) && offset < 0x2000u) {
        m->wram[offset] = value;
    } else if (!system_area(address) || offset >= 0x6000u) {
        switch (snes_cart_decode(&m->cart, address, &cart_offset)) {
        case SNES_CART_ROM: m->cart.rom[cart_offset] = value; break;
        case SNES_CART_SRAM: case SNES_CART_CHIP_RAM: m->cart.sram[cart_offset] = value; break;
        default: break;
        }
    }
}
