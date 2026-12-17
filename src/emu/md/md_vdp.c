/*
 * emu/md/md_vdp.c - The VDP (see md_vdp.h).
 */
#include "emu/md/md_machine.h"

#include <string.h>

#define NEVER EMU_TIME_NEVER

/* The registers' bits. */
#define R0_LEFT_BLANK  0x20u
#define R0_HINT        0x10u
#define R0_HV_LATCH    0x02u
#define R1_VRAM128     0x80u
#define R1_DISPLAY     0x40u
#define R1_VINT        0x20u
#define R1_DMA         0x10u
#define R1_V30         0x08u
#define R1_MODE5       0x04u
#define R12_H40        0x01u
#define R12_SHADOW     0x08u

/* The codes' targets (CD3-CD0) and DMA's request (CD5). */
#define CODE_VRAM_READ   0x0u
#define CODE_VRAM_WRITE  0x1u
#define CODE_CRAM_WRITE  0x3u
#define CODE_VSRAM_READ  0x4u
#define CODE_VSRAM_WRITE 0x5u
#define CODE_CRAM_READ   0x8u
#define CODE_DMA         0x20u
#define ADDRESS_MASK     0x1FFFFu

/* A dot's bits: its color, its shadow (1) or highlight (2) above. */
#define DOT_NORMAL    0u
#define DOT_SHADOW    1u
#define DOT_HIGHLIGHT 2u
#define PIXEL_PRIORITY 0x80u
#define HIGHLIGHT_OP   0x3Eu      /* palette 3's colors 14 and 15 in a sprite */
#define SHADOW_OP      0x3Fu

/* ---- The line's timing (md_vdp.h) ---------------------------------------------------- */

typedef struct HMode {
    uint16_t width;          /* the picture's pixels */
    uint16_t origin;         /* the H counter as the line starts (the V counter steps) */
    uint16_t last, resume;   /* the H counter's jump: after `last`, `resume` */
    uint8_t  clock;          /* master cycles a pixel ... */
    uint8_t  slow_first;     /* ... but these, from the line's start, 10 */
    uint8_t  slow_count;
    uint16_t hblank_on, hblank_off;   /* the status's HBLANK from, to (H counter) */
    uint8_t  slots_active, slots_blank;   /* DMA's access slots a line */
    uint8_t  sprites, sprite_line, sprite_cells;   /* the list's, a line's, a line's cells */
} HMode;

static const HMode H_MODES[2] = {
    { 256, 0x10A, 0x127, 0x1D2, 10, 0, 0, 0x126, 0x00A, 16, 167, 64, 16, 32 },
    { 320, 0x14A, 0x16C, 0x1C9, 8, 14, 30, 0x166, 0x00C, 18, 205, 80, 20, 40 },
};

/* The V counter's jump: after `last`, `resume` (by the standard and mode 4, V28 or V30). */
static const uint16_t V_JUMPS[2][3][2] = {
    { { 0x0DA, 0x1D5 }, { 0x0EA, 0x1E5 }, { 0x1FF, 0x200 } },   /* NTSC (V30: no jump) */
    { { 0x0F2, 0x1BA }, { 0x102, 0x1CA }, { 0x10A, 0x1D2 } },   /* PAL */
};

static bool mode4(const MdVdp *v)
{
    return !(v->reg[1] & R1_MODE5);
}

static const HMode *h_mode(const MdVdp *v)
{
    return &H_MODES[v->reg[12] & R12_H40];
}

/* The master cycles from the line's start to its pixel `k` (from the start), and back. */
static unsigned pixel_offset(const HMode *h, unsigned k)
{
    unsigned slow = k > h->slow_first ? CORE_MIN(k - h->slow_first, (unsigned)h->slow_count) : 0;
    return k * h->clock + slow * (10u - h->clock);
}

static unsigned pixel_at(const HMode *h, unsigned offset)
{
    unsigned a = h->slow_first * h->clock, b = a + h->slow_count * 10u;
    if (offset < a) {
        return offset / h->clock;
    }
    if (offset < b) {
        return h->slow_first + (offset - a) / 10u;
    }
    return h->slow_first + h->slow_count + (offset - b) / h->clock;
}

/* The H counter of the line's pixel `k`, and the pixel of an H counter. */
static unsigned h_counter(const HMode *h, unsigned k)
{
    unsigned c = h->origin + k;
    if (c > h->last) {
        c += h->resume - h->last - 1u;
    }
    return c & 0x1FFu;
}

static unsigned pixel_of(const HMode *h, unsigned c)
{
    unsigned first = h->last - h->origin + 1u;
    if (c >= h->origin && c <= h->last) {
        return c - h->origin;
    }
    if (c >= h->resume) {
        return first + c - h->resume;
    }
    return first + (0x200u - h->resume) + c;
}

/* The frame's line at `now` and the master cycles into it. */
static unsigned line_at(const MdMachine *m, EmuTime now, unsigned *offset)
{
    EmuTime into = now > m->frame_start ? now - m->frame_start : 0;
    unsigned line = (unsigned)(into / MD_LINE), last = m->model->lines - 1u;
    unsigned in = (unsigned)(into % MD_LINE);
    if (line > last) {                                /* an instruction past the frame's end */
        in = MD_LINE - 1u;
        line = last;
    }
    *offset = in;
    return line;
}

static EmuTime line_start(const MdMachine *m, unsigned line)
{
    return m->frame_start + (EmuTime)line * MD_LINE;
}

/* When line `line`'s first pixel (H counter 0) is due. */
static EmuTime first_pixel(const MdMachine *m, unsigned line)
{
    const HMode *h = h_mode(&m->vdp);
    return line_start(m, line) + pixel_offset(h, pixel_of(h, 0));
}

static bool interlace2(const MdVdp *v)
{
    return (v->reg[12] & 0x06u) == 0x06u;
}

/* ---- Interrupts ---------------------------------------------------------------------- */

static void update_ipl(MdMachine *m, EmuTime at)
{
    const MdVdp *v = &m->vdp;
    unsigned level = (v->sticky & MD_STATUS_VINT) && (v->reg[1] & R1_VINT) ? 6u
                     : v->hint_pending && (v->reg[0] & R0_HINT) ? 4u : 0u;
    m68k_set_ipl(&m->cpu, level, md_machine_cpu_time(m, at));
}

/* ---- Colors ------------------------------------------------------------------------- */

/* A CRAM color (BBB0GGG0RRR0) in its three intensities: a level of 7 in 14 steps. */
static void set_color(MdVdp *v, unsigned index, uint16_t value)
{
    /* The DAC's 15 levels (BlastEm's, measured on a console): a component c is level 2c,
     * shadowed c, highlighted c + 7. */
    static const uint8_t LEVELS[15] = {
        0, 27, 49, 71, 87, 103, 119, 130, 146, 157, 174, 190, 206, 228, 255
    };
    static const uint8_t BASE[3] = { 0, 0, 7 };
    static const uint8_t SCALE[3] = { 2, 1, 1 };
    unsigned r = (value >> 1) & 7u, g = (value >> 5) & 7u, b = (value >> 9) & 7u, i;
    v->cram[index] = (uint16_t)(value & 0x0EEEu);
    for (i = 0; i < 3; i++) {
        unsigned rr = LEVELS[BASE[i] + r * SCALE[i]];
        unsigned gg = LEVELS[BASE[i] + g * SCALE[i]];
        unsigned bb = LEVELS[BASE[i] + b * SCALE[i]];
        v->colors[i][index] = (uint32_t)(rr << 16 | gg << 8 | bb);
    }
}

/* The shown line's dots due by `upto` put in the picture with CRAM as it is. */
static void flush_dots(MdMachine *m, EmuTime upto)
{
    MdVdp *v = &m->vdp;
    const HMode *h = &H_MODES[v->dot_h40];
    unsigned first = pixel_of(h, 0), due;
    uint32_t *row;
    if (v->dot_done >= v->dot_width || upto < v->dot_at) {
        return;
    }
    due = upto == NEVER ? v->dot_width
                        : pixel_at(h, (unsigned)CORE_MIN(upto - v->dot_at + pixel_offset(h, first),
                                                         (EmuTime)MD_LINE - 1u)) - first + 1u;
    due = CORE_MIN(due, v->dot_width);
    row = v->picture + v->dot_row * MD_PICTURE_WIDTH;
    for (; v->dot_done < due; v->dot_done++) {
        uint8_t dot = v->dots[v->dot_done];
        row[v->dot_done] = v->colors[dot >> 6][dot & 0x3Fu];
    }
}

/* ---- Memory -------------------------------------------------------------------------- */

static unsigned sat_base(const MdVdp *v)
{
    return (unsigned)(v->reg[5] & (v->reg[12] & R12_H40 ? 0x7Eu : 0x7Fu)) << 9;
}

/* A VRAM byte; the sprites' y, size and link kept as their table's are written. */
static void vram_write(MdVdp *v, unsigned address, uint8_t value)
{
    unsigned at = (address & 0xFFFFu) - sat_base(v);
    v->vram[address & 0xFFFFu] = value;
    v->m4_stale = true;
    if (at < MD_SPRITES * 8u && (at & 7u) < 4u) {
        v->sat[(at >> 3) * 4u + (at & 3u)] = value;
    }
}

/* ---- Mode 4's memory -------------------------------------------------------------------- */

/* VRAM's byte of mode 4's byte `a`: its word by the address lines as mode 4 orders them, an
 * even byte the word's low one. */
static unsigned m4_physical(unsigned a)
{
    return ((a & 0x1FEu) << 1) | ((a >> 8) & 2u) | (a & 0x3C00u) | (~a & 1u);
}

/* Mode 4's view of VRAM made again when it has changed. */
static const uint8_t *m4_vram(MdVdp *v)
{
    unsigned a;
    if (v->m4_stale) {
        for (a = 0; a < TMS_VRAM_SIZE; a++) {
            v->m4_vram[a] = v->vram[m4_physical(a)];
        }
        v->m4_stale = false;
    }
    return v->m4_vram;
}

/* Mode 4's CRAM word: BBGGRR in its low bits, each level of 3 one of 7. */
static uint16_t m4_color(uint16_t value)
{
    unsigned r = value & 3u, g = (value >> 2) & 3u, b = (value >> 4) & 3u;
    return (uint16_t)(((b << 1 | b >> 1) << 9) | ((g << 1 | g >> 1) << 5) | (r << 1 | r >> 1) << 1);
}

static void m4_write(MdMachine *m, unsigned code, unsigned address, uint16_t value,
                     EmuTime now)
{
    MdVdp *v = &m->vdp;
    unsigned a = address & (TMS_VRAM_SIZE - 1u), even = a & ~1u;
    if ((code & 3u) == 3u) {
        flush_dots(m, now);
        set_color(v, a & 0x1Fu, m4_color(value));
    } else {
        unsigned word = m4_physical(even) & ~1u;
        bool stale = v->m4_stale;
        if (a & 1u) {                                 /* bit 0 swaps the bytes */
            value = (uint16_t)(value << 8 | value >> 8);
        }
        vram_write(v, word, (uint8_t)(value >> 8));
        vram_write(v, word | 1u, (uint8_t)value);
        v->m4_stale = stale;
        v->m4_vram[even] = (uint8_t)value;
        v->m4_vram[even | 1u] = (uint8_t)(value >> 8);
    }
}

static uint16_t m4_read(MdVdp *v)
{
    unsigned word = m4_physical(v->address & (TMS_VRAM_SIZE - 2u)) & ~1u;
    return (uint16_t)(v->vram[word] << 8 | v->vram[word | 1u]);
}

/* The 128 KB mode on 64 KB: VRAM's byte of address `a`. */
static unsigned vram128_byte(unsigned a)
{
    return ((a & 0x3FCu) | ((a >> 1) & 0xFC01u) | ((a >> 9) & 2u)) ^ 1u;
}

static bool vram128(const MdVdp *v)
{
    return (v->reg[1] & R1_VRAM128) != 0;
}

/* A word written where `code` says, at `now`. */
static void land(MdMachine *m, unsigned code, unsigned a, uint16_t value, EmuTime now)
{
    MdVdp *v = &m->vdp;
    unsigned index = (a >> 1) & 0x3Fu;
    if (mode4(v)) {
        m4_write(m, code, a, value, now);
        return;
    }
    switch (code & 0x0Fu) {
    case CODE_VRAM_WRITE:                             /* an odd address swaps the bytes */
        if (vram128(v)) {
            vram_write(v, vram128_byte(a), (uint8_t)value);
            break;
        }
        vram_write(v, a & ~1u, (uint8_t)(a & 1u ? value : value >> 8));
        vram_write(v, a | 1u, (uint8_t)(a & 1u ? value >> 8 : value));
        break;
    case CODE_CRAM_WRITE:
        flush_dots(m, now);
        set_color(v, index, value);
        break;
    case CODE_VSRAM_WRITE:
        if (index < MD_VSRAM_WORDS) {
            v->vsram[index] = (uint16_t)(value & 0x7FFu);
        }
        break;
    default:
        break;
    }
}

/* The address after a data port's access: register 15 (mode 4's plus 1). */
static void step_address(MdVdp *v)
{
    v->address = (v->address + v->reg[15] + (mode4(v) ? 1u : 0u)) & ADDRESS_MASK;
}

/* A word written at the address, at `now`; the address stepped (DMA's units). */
static void write_data(MdMachine *m, uint16_t value, EmuTime now)
{
    MdVdp *v = &m->vdp;
    land(m, v->code, v->address, value, now);
    step_address(v);
}

static uint16_t read_data(MdMachine *m, uint32_t address, unsigned flags)
{
    MdVdp *v = &m->vdp;
    unsigned a = v->address, index = (a >> 1) & 0x3Fu;
    uint16_t word = m->cpu.r.irc;
    if (mode4(v)) {
        word = m4_read(v);
    }
    switch (mode4(v) ? 0xFFu : v->code & 0x0Fu) {
    case CODE_VRAM_READ:
        word = (uint16_t)(v->vram[a & 0xFFFEu] << 8 | v->vram[a | 1u]);
        break;
    case CODE_VSRAM_READ:
        word = (uint16_t)((word & 0xF800u) | v->vsram[index < MD_VSRAM_WORDS ? index : 0]);
        break;
    case CODE_CRAM_READ:
        word = (uint16_t)((word & 0xF111u) | v->cram[index]);
        break;
    default:
        break;
    }
    step_address(v);
    if (flags & M68K_ACCESS_BYTE) {
        return (uint16_t)(address & 1u ? word & 0xFFu : word >> 8);
    }
    return word;
}

/* ---- DMA ------------------------------------------------------------------------------- */

/* The picture's lines' access slots by their H counter's 8 bits (BlastEm's, from the VDP's
 * documented slot map): H32's 16, H40's 18. */
static const uint8_t ACTIVE_SLOTS[2][MD_ACTIVE_SLOTS] = {
    { 2, 10, 18, 34, 42, 50, 66, 74, 82, 98, 106, 114, 129, 130, 145, 243 },
    { 2, 10, 18, 34, 42, 50, 66, 74, 82, 98, 106, 114, 130, 138, 146, 161, 162, 232 },
};

/* The slots' master cycles from the line's start, in order (once, at power on). */
static void make_slot_offsets(MdVdp *v)
{
    unsigned mode, i, j;
    for (mode = 0; mode < 2u; mode++) {
        const HMode *h = &H_MODES[mode];
        uint16_t *o = v->slot_offset[mode];
        for (i = 0; i < h->slots_active; i++) {
            uint16_t at = (uint16_t)pixel_offset(h, pixel_of(h, ACTIVE_SLOTS[mode][i] * 2u));
            for (j = i; j > 0 && o[j - 1u] > at; j--) {
                o[j] = o[j - 1u];
            }
            o[j] = at;
        }
    }
}

/* The access slot at or after `at`: the picture's lines' by the slot map, the others'
 * (the border, the display off) spread evenly. `at` may be in an earlier frame: DMA's units
 * are run late, after the frame's start has moved on. */
static EmuTime slot_at(const MdMachine *m, EmuTime at)
{
    const MdVdp *v = &m->vdp;
    const HMode *h = h_mode(v);
    const uint16_t *o = v->slot_offset[(v->reg[12] & R12_H40) != 0];
    EmuTime frame = (EmuTime)m->model->lines * MD_LINE;
    EmuTime base = m->frame_start, into;
    unsigned spacing = (MD_LINE + h->slots_blank - 1u) / h->slots_blank, i;
    while (at < base) {
        base -= frame;
    }
    into = at - base;
    for (;;) {
        EmuTime n = into / MD_LINE, start = base + n * MD_LINE;
        unsigned line = (unsigned)(n % m->model->lines), offset = (unsigned)(into % MD_LINE);
        if (line < v->vdisp && (v->reg[1] & R1_DISPLAY)) {
            for (i = 0; i < h->slots_active; i++) {
                if (o[i] >= offset) {
                    return start + o[i];
                }
            }
        } else if ((offset + spacing - 1u) / spacing * spacing < MD_LINE) {
            return start + (offset + spacing - 1u) / spacing * spacing;
        }
        into = (n + 1u) * MD_LINE;
    }
}

/* `n` slots taken from `at` on: the last one's time. */
static EmuTime take_slots(const MdMachine *m, EmuTime at, unsigned n)
{
    for (;;) {
        at = slot_at(m, at);
        if (--n == 0) {
            return at;
        }
        at++;
    }
}

/* A unit's slots: a VRAM word from the 68000 or a copied byte two. */
static unsigned unit_slots(const MdVdp *v)
{
    if (v->dma == MD_DMA_COPY) {
        return 2;
    }
    return v->dma == MD_DMA_68K && (v->code & 0x0Fu) == CODE_VRAM_WRITE && !vram128(v) ? 2u
                                                                                    : 1u;
}

/* ---- The FIFO -------------------------------------------------------------------------- */

/* The FIFO's writes landed by `upto`. */
static void run_fifo(MdMachine *m, EmuTime upto)
{
    MdVdp *v = &m->vdp;
    while (v->fifo_count != 0 && v->fifo[v->fifo_head].at <= upto) {
        const MdFifoEntry *e = &v->fifo[v->fifo_head];
        land(m, e->code, e->address, e->value, e->at);
        v->fifo_head = (v->fifo_head + 1u) % MD_FIFO;
        v->fifo_count--;
    }
}

/* The FIFO's writes not landed by `now`. */
static unsigned fifo_waiting(const MdVdp *v, EmuTime now)
{
    unsigned i, n = 0;
    for (i = 0; i < v->fifo_count; i++) {
        n += v->fifo[(v->fifo_head + i) % MD_FIFO].at > now;
    }
    return n;
}

/* A data port's write at `now` queued (after waiting for a place: the time returned), to
 * land in the access slots after those before it. */
static EmuTime push_fifo(MdMachine *m, uint16_t value, EmuTime now)
{
    MdVdp *v = &m->vdp;
    MdFifoEntry *e;
    EmuTime from, wait = 0;
    bool vram = !mode4(v) && (v->code & 0x0Fu) == CODE_VRAM_WRITE && !vram128(v);
    if (v->fifo_count == MD_FIFO) {
        wait = v->fifo[v->fifo_head].at - now;
        now += wait;
        run_fifo(m, now);
    }
    from = CORE_MAX(now, v->fifo_free + 1u);
    e = &v->fifo[(v->fifo_head + v->fifo_count++) % MD_FIFO];
    e->code = v->code;
    e->address = v->address;
    e->value = value;
    e->at = take_slots(m, from, vram ? 2u : 1u);
    v->fifo_free = e->at;
    step_address(v);
    return wait;
}

/* A read waits for the FIFO to empty: the time it waited. */
static EmuTime drain_fifo(MdMachine *m, EmuTime now)
{
    MdVdp *v = &m->vdp;
    EmuTime wait = v->fifo_count != 0 && v->fifo_free > now ? v->fifo_free - now : 0;
    run_fifo(m, now + wait);
    return wait;
}

static void dma_unit(MdMachine *m, EmuTime when)
{
    MdVdp *v = &m->vdp;
    switch (v->dma) {
    case MD_DMA_68K: {
        uint16_t word = (uint16_t)(md_machine_peek(m, v->dma_source) << 8
                                   | md_machine_peek(m, v->dma_source + 1u));
        v->dma_source = (v->dma_source & ~0x1FFFFu) | ((v->dma_source + 2u) & 0x1FFFFu);
        write_data(m, word, when);
        break;
    }
    case MD_DMA_FILL:
        if ((v->code & 0x0Fu) == CODE_VRAM_WRITE) {
            if (vram128(v)) {
                vram_write(v, vram128_byte(v->address), (uint8_t)v->fill);
            } else {
                vram_write(v, v->address ^ 1u, (uint8_t)(v->fill >> 8));
            }
            step_address(v);
        } else {
            write_data(m, v->fill, when);
        }
        break;
    case MD_DMA_COPY:
        vram_write(v, v->address, v->vram[v->dma_source & 0xFFFFu]);
        v->dma_source = (v->dma_source + 1u) & 0xFFFFu;
        step_address(v);
        break;
    default:
        break;
    }
}

static void dma_end(MdVdp *v)
{
    uint32_t source = v->dma == MD_DMA_68K ? v->dma_source >> 1 : v->dma_source;
    v->reg[19] = 0;
    v->reg[20] = 0;
    v->reg[21] = (uint8_t)source;
    v->reg[22] = (uint8_t)(source >> 8);
    v->dma = MD_DMA_NONE;
}

/* DMA's units due by `upto`. */
static void run_dma(MdMachine *m, EmuTime upto)
{
    MdVdp *v = &m->vdp;
    while ((v->dma == MD_DMA_68K || v->dma == MD_DMA_FILL || v->dma == MD_DMA_COPY)
           && v->dma_at <= upto) {
        EmuTime when = v->dma_at;
        dma_unit(m, when);
        v->dma_at = take_slots(m, when + 1u, unit_slots(v));
        if (--v->dma_left == 0) {
            dma_end(v);
        }
    }
}

EmuTime md_vdp_dma_end(const MdMachine *m)
{
    const MdVdp *v = &m->vdp;
    EmuTime at = v->dma_at;
    uint32_t left;
    if (v->dma != MD_DMA_68K) {
        return at;
    }
    for (left = v->dma_left; left > 1u; left--) {
        at = take_slots(m, at + 1u, unit_slots(v));
    }
    return at + 1u;
}

static uint32_t dma_length(const MdVdp *v)
{
    uint32_t n = (uint32_t)v->reg[19] | (uint32_t)v->reg[20] << 8;
    return n == 0 ? 0x10000u : n;
}

/* The control port's second word asked for DMA (CD5, register 1's M1). */
static void start_dma(MdMachine *m, EmuTime now)
{
    MdVdp *v = &m->vdp;
    v->dma_left = dma_length(v);
    switch (v->reg[23] >> 6) {
    case 2:
        v->dma = MD_DMA_FILL_WAIT;
        v->dma_source = (uint32_t)v->reg[21] | (uint32_t)v->reg[22] << 8;
        break;
    case 3:
        v->dma = MD_DMA_COPY;
        v->dma_source = (uint32_t)v->reg[21] | (uint32_t)v->reg[22] << 8;
        break;
    default:                                          /* the 68000 held on the bus */
        v->dma = MD_DMA_68K;
        v->dma_source = ((uint32_t)(v->reg[23] & 0x7Fu) << 17 | (uint32_t)v->reg[22] << 9
                         | (uint32_t)v->reg[21] << 1);
        m->cpu.halt_at = m->cpu.t + 1u;
        break;
    }
    v->dma_at = take_slots(m, CORE_MAX(now, v->fifo_free + 1u), unit_slots(v));   /* after the
                                                                    FIFO's writes */
}

/* ---- Drawing --------------------------------------------------------------------------- */

static const uint8_t PLANE_CELLS[4] = { 32, 64, 32, 128 };   /* 2: invalid, as 32 */

typedef struct Plane {
    unsigned base;          /* its name table */
    unsigned width, height; /* cells */
    unsigned hscroll;
    int      vscroll;       /* VSRAM's word (0 A, 1 B), or -1: none (the window) */
} Plane;

static uint16_t vram_word(const MdVdp *v, unsigned address)
{
    address &= 0xFFFEu;
    return (uint16_t)(v->vram[address] << 8 | v->vram[address + 1u]);
}

/* A plane's pixels from x0 to x1 on picture row `row` (a field's line twice in interlace
 * mode 2): bit 7 its priority, its color (0 in the low nibble: transparent). */
/* The vertical scroll at `x` and where its column ends: the plane's (whole), or its 2-cell
 * column's; the columns follow the plane's horizontal scroll, the partial one at the left
 * scrolled by VSRAM's last column's two words ANDed in H40, not at all in H32 (Genesis Plus
 * GX's, measured on a PAL Mega Drive 2). */
static unsigned plane_vscroll(const MdVdp *v, const Plane *p, unsigned x, unsigned *end)
{
    unsigned which = (unsigned)p->vscroll, shift = p->hscroll & 15u, column;
    if (p->vscroll < 0) {
        return 0;
    }
    if (!(v->reg[11] & 0x04u)) {
        return v->vsram[which];
    }
    if (x < shift) {
        *end = CORE_MIN(*end, shift);
        return v->reg[12] & R12_H40 ? v->vsram[38] & v->vsram[39] : 0u;
    }
    column = (x - shift) >> 4;
    *end = CORE_MIN(*end, shift + ((column + 1u) << 4));
    column = column << 1 | which;
    return v->vsram[column < MD_VSRAM_WORDS ? column : which];
}

static void draw_plane(const MdVdp *v, const Plane *p, unsigned row, unsigned x0, unsigned x1,
                       uint8_t *out)
{
    bool im2 = interlace2(v);
    unsigned tile_h = im2 ? 16u : 8u, tile_shift = im2 ? 6u : 5u;
    unsigned width_mask = p->width * 8u - 1u, height_mask = p->height * tile_h - 1u;
    unsigned x = x0;
    while (x < x1) {                                  /* a tile's run at a time */
        unsigned vs, py, px, ty, end, prio, pal, address;
        uint16_t entry;
        px = (x - p->hscroll) & width_mask;
        end = CORE_MIN(x1, x + 8u - (px & 7u));
        vs = plane_vscroll(v, p, x, &end);
        py = (row + vs) & height_mask;
        entry = vram_word(v, p->base + ((py / tile_h) * p->width + (px >> 3)) * 2u);
        ty = py & (tile_h - 1u);
        if (entry & 0x1000u) {
            ty = tile_h - 1u - ty;
        }
        address = ((entry & 0x7FFu) << tile_shift) + ty * 4u;
        prio = entry >> 8 & PIXEL_PRIORITY;
        pal = entry >> 9 & 0x30u;
        for (; x < end; x++, px++) {
            unsigned tx = entry & 0x0800u ? 7u - (px & 7u) : px & 7u;
            unsigned byte = v->vram[(address + (tx >> 1)) & 0xFFFFu];
            unsigned c = tx & 1u ? byte & 0x0Fu : byte >> 4;
            out[x] = (uint8_t)(prio | (c != 0 ? pal | c : 0u));
        }
    }
}

/* The planes' scroll for field line `line`: A's and B's. */
static void hscroll_of(const MdVdp *v, unsigned line, unsigned *a, unsigned *b)
{
    static const unsigned LINE_MASK[4] = { 0u, 7u, ~7u, ~0u };
    unsigned base = (unsigned)(v->reg[13] & 0x3Fu) << 10;
    unsigned at = base + (line & LINE_MASK[v->reg[11] & 3u]) * 4u;
    *a = vram_word(v, at) & 0x3FFu;
    *b = vram_word(v, at + 2u) & 0x3FFu;
}

/* The sprites on picture row `row`, the list's order in front. */
static void draw_sprites(MdVdp *v, const HMode *h, unsigned row, uint8_t *out)
{
    bool im2 = interlace2(v);
    unsigned tile_h = im2 ? 16u : 8u, tile_shift = im2 ? 6u : 5u;
    unsigned base = sat_base(v), n = 0, count = 0, cells = 0, i;
    unsigned found[20];
    bool seen_x = false, masked = false;
    memset(out, 0, h->width);
    for (i = 0; n < h->sprites; n++) {               /* the list, by its links */
        const uint8_t *s = v->sat + i * 4u;
        unsigned y = (unsigned)(s[0] << 8 | s[1]) & (im2 ? 0x3FFu : 0x1FFu);
        unsigned high = ((s[2] & 3u) + 1u) * tile_h, link = s[3] & 0x7Fu;
        unsigned top = row + (im2 ? 256u : 128u);
        if (top >= y && top < y + high) {
            if (count == h->sprite_line) {
                v->sticky |= MD_STATUS_OVERFLOW;
                break;
            }
            found[count++] = i;
        }
        if (link == 0 || link >= h->sprites) {
            break;
        }
        i = link;
    }
    for (n = 0; n < count && cells < h->sprite_cells; n++) {
        const uint8_t *s = v->sat + found[n] * 4u;
        unsigned at = base + found[n] * 8u;
        uint16_t entry = vram_word(v, at + 4u);
        unsigned raw_x = vram_word(v, at + 6u) & 0x1FFu;
        unsigned y = (unsigned)(s[0] << 8 | s[1]) & (im2 ? 0x3FFu : 0x1FFu);
        unsigned wide = ((s[2] >> 2) & 3u) + 1u, tall = (s[2] & 3u) + 1u;
        unsigned sy = row + (im2 ? 256u : 128u) - y, cx;
        int sx = (int)raw_x - 128;
        if (raw_x == 0 && (seen_x || v->overflowed)) {
            masked = true;                           /* the rest hidden, their cells taken */
        }
        seen_x = seen_x || raw_x != 0;
        if (entry & 0x1000u) {
            sy = tall * tile_h - 1u - sy;
        }
        for (cx = 0; cx < wide; cx++) {
            unsigned col = entry & 0x0800u ? wide - 1u - cx : cx, p;
            unsigned tile = ((entry & 0x7FFu) + col * tall + sy / tile_h) & 0x7FFu;
            unsigned pattern = (tile << tile_shift) + (sy % tile_h) * 4u;
            if (++cells > h->sprite_cells) {
                v->sticky |= MD_STATUS_OVERFLOW;
                break;
            }
            for (p = 0; p < 8u && !masked; p++) {
                int x = sx + (int)(cx * 8u + p);
                unsigned tx = entry & 0x0800u ? 7u - p : p, byte, c;
                if (x < 0 || x >= (int)h->width) {
                    continue;
                }
                byte = v->vram[(pattern + (tx >> 1)) & 0xFFFFu];
                c = tx & 1u ? byte & 0x0Fu : byte >> 4;
                if (c == 0) {
                    continue;
                }
                if (out[x] != 0) {
                    v->sticky |= MD_STATUS_COLLISION;
                } else {
                    out[x] = (uint8_t)((entry >> 8 & PIXEL_PRIORITY) | (entry >> 9 & 0x30u) | c);
                }
            }
        }
    }
    v->overflowed = cells >= h->sprite_cells;
}

static bool opaque(uint8_t pixel)
{
    return (pixel & 0x0Fu) != 0;
}

/* The planes' pixel in front (priority first, A over B), or the backdrop. */
static uint8_t plane_front(uint8_t a, uint8_t b, uint8_t backdrop)
{
    if ((a & PIXEL_PRIORITY) && opaque(a)) {
        return a & 0x3Fu;
    }
    if ((b & PIXEL_PRIORITY) && opaque(b)) {
        return b & 0x3Fu;
    }
    return opaque(a) ? a & 0x3Fu : opaque(b) ? b & 0x3Fu : backdrop;
}

/* A pixel's dot: the layers by priority; shadow and highlight. */
static uint8_t compose(uint8_t a, uint8_t b, uint8_t s, uint8_t backdrop, bool shadow)
{
    bool sprite = opaque(s) && ((s & PIXEL_PRIORITY)
                                || !(((a & PIXEL_PRIORITY) && opaque(a))
                                     || ((b & PIXEL_PRIORITY) && opaque(b))));
    unsigned intensity;
    uint8_t color = (uint8_t)(s & 0x3Fu);
    if (!shadow) {
        return sprite ? color : plane_front(a, b, backdrop);
    }
    intensity = (a | b) & PIXEL_PRIORITY ? DOT_NORMAL : DOT_SHADOW;
    if (!sprite) {
        return (uint8_t)(plane_front(a, b, backdrop) | intensity << 6);
    }
    if (color == HIGHLIGHT_OP) {
        intensity = intensity == DOT_SHADOW ? DOT_NORMAL : DOT_HIGHLIGHT;
        return (uint8_t)(plane_front(a, b, backdrop) | intensity << 6);
    }
    if (color == SHADOW_OP) {
        return (uint8_t)(plane_front(a, b, backdrop) | DOT_SHADOW << 6);
    }
    if ((s & PIXEL_PRIORITY) || (color & 0x0Fu) == 0x0Eu) {
        intensity = DOT_NORMAL;
    }
    return (uint8_t)(color | intensity << 6);
}

/* The window's part of field line `line`: [*x0, *x1). */
static void window_span(const MdVdp *v, unsigned line, unsigned width, unsigned *x0, unsigned *x1)
{
    unsigned vp = (v->reg[18] & 0x1Fu) * 8u, hp = (v->reg[17] & 0x1Fu) * 16u;
    bool down = (v->reg[18] & 0x80u) != 0, right = (v->reg[17] & 0x80u) != 0;
    if (down ? line >= vp : line < vp) {
        *x0 = 0;
        *x1 = width;
    } else if (right) {
        *x0 = CORE_MIN(hp, width);
        *x1 = width;
    } else {
        *x0 = 0;
        *x1 = CORE_MIN(hp, width);
    }
}

/* Mode 4's line `line` (256 pixels, any others the backdrop): its sprites' collision and
 * overflow in the status. */
static void draw_m4_line(MdVdp *v, unsigned line, unsigned width, uint8_t backdrop)
{
    uint8_t p[256], hit[256];
    unsigned x;
    v->m4.vram = m4_vram(v);
    v->m4.reg = v->reg;
    v->m4.masks = false;                              /* the 315-5246's */
    v->m4.tall = false;
    v->m4.hscroll = v->reg[8];
    memset(hit, 0, sizeof hit);
    if (tms_mode4_line(&v->m4, line, false, p, hit)) {
        v->sticky |= MD_STATUS_OVERFLOW;
    }
    for (x = 0; x < 256u; x++) {
        v->dots[x] = (uint8_t)(p[x] & 0x1Fu);
        if (hit[x]) {
            v->sticky |= MD_STATUS_COLLISION;
        }
    }
    memset(v->dots + 256, backdrop, width - 256u);
}

/* Field line `line`'s dots, made when its first pixel is due. */
static void draw_line(MdMachine *m, unsigned line, EmuTime at)
{
    MdVdp *v = &m->vdp;
    const HMode *h = h_mode(v);
    bool im2 = interlace2(v), h40 = (v->reg[12] & R12_H40) != 0;
    unsigned row = im2 ? line * 2u + v->odd : line, x, wx0, wx1;
    uint8_t backdrop = (uint8_t)(mode4(v) ? 0x10u | (v->reg[7] & 0x0Fu) : v->reg[7] & 0x3Fu);
    flush_dots(m, NEVER);
    v->dot_width = h->width;
    v->dot_done = 0;
    v->dot_row = row;
    v->dot_h40 = h40;
    v->dot_at = at;
    v->row_width[row] = h->width;
    if (!(v->reg[1] & R1_DISPLAY)) {
        memset(v->dots, backdrop, h->width);
        v->overflowed = false;
    } else if (mode4(v)) {
        draw_m4_line(v, line, h->width, backdrop);
    } else {
        uint8_t a[MD_PICTURE_WIDTH], b[MD_PICTURE_WIDTH], s[MD_PICTURE_WIDTH];
        unsigned size = v->reg[16];
        Plane plane;
        bool shadow = (v->reg[12] & R12_SHADOW) != 0;
        plane.width = PLANE_CELLS[size & 3u];
        plane.height = PLANE_CELLS[(size >> 4) & 3u];
        hscroll_of(v, line, &plane.hscroll, &wx0);
        plane.base = (unsigned)(v->reg[2] & 0x38u) << 10;
        plane.vscroll = 0;
        draw_plane(v, &plane, row, 0, h->width, a);
        plane.base = (unsigned)(v->reg[4] & 0x07u) << 13;
        plane.hscroll = wx0;
        plane.vscroll = 1;
        draw_plane(v, &plane, row, 0, h->width, b);
        window_span(v, line, h->width, &wx0, &wx1);
        if (wx0 < wx1) {
            plane.base = (unsigned)(v->reg[3] & (h40 ? 0x3Cu : 0x3Eu)) << 10;
            plane.width = h40 ? 64u : 32u;
            plane.height = 32u;
            plane.hscroll = 0;
            plane.vscroll = -1;
            draw_plane(v, &plane, row, wx0, wx1, a);
        }
        draw_sprites(v, h, row, s);
        for (x = 0; x < h->width; x++) {
            v->dots[x] = compose(a[x], b[x], s[x], backdrop, shadow);
        }
        if (v->reg[0] & R0_LEFT_BLANK) {
            memset(v->dots, backdrop, 8);
        }
    }
}

/* ---- Time ----------------------------------------------------------------------------- */

void md_vdp_catch_up(MdMachine *m, EmuTime now)
{
    MdVdp *v = &m->vdp;
    while (v->drawn < v->vdisp) {
        EmuTime due = first_pixel(m, v->drawn);
        if (due > now) {
            break;
        }
        run_fifo(m, due);
        run_dma(m, due);
        draw_line(m, v->drawn++, due);
    }
    run_fifo(m, now);
    run_dma(m, now);
    flush_dots(m, now);
}

void md_vdp_line(MdMachine *m, unsigned line, EmuTime now)
{
    MdVdp *v = &m->vdp;
    md_vdp_catch_up(m, now);
    if (line == 0) {                                  /* a new field */
        flush_dots(m, NEVER);
        v->drawn = 0;
        v->vdisp = mode4(v) ? 192u : v->reg[1] & R1_V30 ? 240u : 224u;
        v->m4.vscroll = v->reg[9];
        v->odd = (v->reg[12] & 0x02u) ? !v->odd : false;
    }
    if (line >= 1u && line <= v->vdisp) {
        if (v->hint_counter-- == 0) {
            v->hint_counter = v->reg[10];
            v->hint_pending = true;
            update_ipl(m, now);
        }
    } else {
        v->hint_counter = v->reg[10];
    }
}

EmuTime md_vdp_vint_offset(const MdMachine *m)
{
    const HMode *h = h_mode(&m->vdp);
    return (EmuTime)m->vdp.vdisp * MD_LINE + pixel_offset(h, pixel_of(h, 2));
}

/* The picture's end: complete; F and VINT. */
void md_vdp_vint(MdMachine *m, EmuTime now)
{
    MdVdp *v = &m->vdp;
    md_vdp_catch_up(m, now);
    flush_dots(m, NEVER);
    v->picture_height = interlace2(v) ? v->vdisp * 2u : v->vdisp;
    v->pictures++;
    v->picture_at = now;
    v->sticky |= MD_STATUS_VINT;
    update_ipl(m, now);
}

void md_vdp_acknowledge(MdMachine *m, unsigned level, EmuTime now)
{
    MdVdp *v = &m->vdp;
    if (mode4(v)) {                                   /* the status read clears them */
        return;
    }
    if (level == 6u) {
        v->sticky &= (uint16_t)~MD_STATUS_VINT;
    } else if (level == 4u) {
        v->hint_pending = false;
    }
    update_ipl(m, now);
}

/* ---- The ports ------------------------------------------------------------------------ */

uint16_t md_vdp_status(const MdMachine *m, EmuTime now)
{
    const MdVdp *v = &m->vdp;
    const HMode *h = h_mode(v);
    unsigned offset, line = line_at(m, now, &offset), k = pixel_at(h, offset);
    unsigned waiting = fifo_waiting(v, now);
    uint16_t s = (uint16_t)(v->sticky | (waiting == 0 ? MD_STATUS_FIFO_EMPTY : 0u)
                            | (waiting == MD_FIFO ? MD_STATUS_FIFO_FULL : 0u));
    if (m->model->pal) {
        s |= MD_STATUS_PAL;
    }
    if (v->odd) {
        s |= MD_STATUS_ODD;
    }
    if (!(v->reg[1] & R1_DISPLAY) || (line >= v->vdisp && line != m->model->lines - 1u)) {
        s |= MD_STATUS_VBLANK;
    }
    if (k >= pixel_of(h, h->hblank_on) && k < pixel_of(h, h->hblank_off)) {
        s |= MD_STATUS_HBLANK;
    }
    if (v->dma == MD_DMA_68K || v->dma == MD_DMA_FILL || v->dma == MD_DMA_COPY) {
        s |= MD_STATUS_DMA;
    }
    return s;
}

uint16_t md_vdp_hv(const MdMachine *m, EmuTime now)
{
    const MdVdp *v = &m->vdp;
    const HMode *h = h_mode(v);
    unsigned offset, line = line_at(m, now, &offset);
    const uint16_t *jump = V_JUMPS[m->model->pal][mode4(v) ? 0 : 1 + ((v->reg[1] & R1_V30) != 0)];
    unsigned vc = line <= jump[0] ? line : line - jump[0] - 1u + jump[1];
    unsigned hc = h_counter(h, pixel_at(h, offset)) >> 1;
    if (interlace2(v)) {
        vc = vc << 1 | v->odd;
    }
    if (v->reg[12] & 0x02u) {                         /* interlace: bit 8 in bit 0 */
        vc = (vc & 0xFEu) | ((vc >> 8) & 1u);
    }
    if (v->reg[0] & R0_HV_LATCH) {
        return v->hv_latched;
    }
    return (uint16_t)((vc & 0xFFu) << 8 | (hc & 0xFFu));
}

/* The picture's lines by the mode (192 in mode 4; V30's 240 from the next frame), changed
 * before the picture's end: VINT moved. */
static void change_mode(MdMachine *m, EmuTime now)
{
    MdVdp *v = &m->vdp;
    unsigned offset, line = line_at(m, now, &offset);
    unsigned vdisp = mode4(v)             ? 192u
                     : v->vdisp != 192u    ? v->vdisp
                     : v->reg[1] & R1_V30 ? 240u
                                          : 224u;
    if (vdisp != v->vdisp && line < CORE_MIN(vdisp, v->vdisp)) {
        v->vdisp = vdisp;
        emu_sched_at(&m->sched, m->vint_event, m->frame_start + md_vdp_vint_offset(m));
    }
}

static void write_register(MdMachine *m, unsigned index, uint8_t value, EmuTime now)
{
    MdVdp *v = &m->vdp;
    if (index >= MD_VDP_REGISTERS || (!(v->reg[1] & R1_MODE5) && index > 10u)) {
        return;
    }
    if (index == 0 && (value & R0_HV_LATCH) && !(v->reg[0] & R0_HV_LATCH)) {
        v->hv_latched = md_vdp_hv(m, now);
    }
    v->reg[index] = value;
    if (index == 1u) {
        change_mode(m, now);
    }
    if (index <= 1u) {
        update_ipl(m, now);
    }
}

void md_vdp_set_register(MdMachine *m, unsigned index, uint8_t value, EmuTime now)
{
    md_vdp_catch_up(m, now);
    write_register(m, index, value, now);
}

/* Word `words[a >> 1]` with byte `a` (high first) set. */
static uint16_t with_byte(uint16_t word, uint32_t a, uint8_t value)
{
    return (uint16_t)((a & 1u) ? ((word & 0xFF00u) | value) : ((word & 0x00FFu) | value << 8));
}

void md_vdp_poke(MdMachine *m, MdVdpMemory memory, uint32_t a, uint8_t value, EmuTime now)
{
    MdVdp *v = &m->vdp;
    md_vdp_catch_up(m, now);
    switch (memory) {
    case MD_VDP_VRAM: vram_write(v, a, value); break;
    case MD_VDP_CRAM: set_color(v, a >> 1, with_byte(v->cram[a >> 1], a, value)); break;
    default:
        v->vsram[a >> 1] = (uint16_t)(with_byte(v->vsram[a >> 1], a, value) & 0x7FFu);
        break;
    }
}

static void write_control(MdMachine *m, uint16_t value, EmuTime now)
{
    MdVdp *v = &m->vdp;
    if (!v->second) {
        if ((value & 0xC000u) == 0x8000u) {
            write_register(m, (value >> 8) & 0x1Fu, (uint8_t)value, now);
            return;
        }
        v->code = (uint8_t)((v->code & 0x3Cu) | value >> 14);
        v->address = (v->address & ~0x3FFFu) | (value & 0x3FFFu);
        v->second = !mode4(v);                        /* mode 4's commands are one word */
        return;
    }
    v->second = false;
    v->code = (uint8_t)((v->code & 0x03u) | ((value >> 2) & 0x3Cu));
    v->address = (v->address & 0x3FFFu) | (uint32_t)(value & 7u) << 14;
    if ((v->code & CODE_DMA) && (v->reg[1] & R1_DMA) && v->dma == MD_DMA_NONE) {
        start_dma(m, now);
    }
}

uint16_t md_vdp_read(MdMachine *m, uint32_t address, unsigned flags, EmuTime now,
                     EmuTime *wait)
{
    MdVdp *v = &m->vdp;
    unsigned port = address & 0x1Fu;
    uint16_t word;
    *wait = 0;
    md_vdp_catch_up(m, now);
    if (port < 4u) {
        v->second = false;
        *wait = drain_fifo(m, now);
        md_vdp_catch_up(m, now + *wait);
        return read_data(m, address, flags);
    }
    if (port < 8u) {
        word = (uint16_t)((m->cpu.r.irc & 0xFC00u) | md_vdp_status(m, now));
        v->second = false;
        v->sticky &= (uint16_t)~(MD_STATUS_COLLISION | MD_STATUS_OVERFLOW);
        if (mode4(v)) {
            v->sticky &= (uint16_t)~MD_STATUS_VINT;
            v->hint_pending = false;
            update_ipl(m, now);
        }
    } else if (port < 16u) {
        word = md_vdp_hv(m, now);
    } else {
        word = m->cpu.r.irc;
    }
    if (flags & M68K_ACCESS_BYTE) {
        return (uint16_t)(address & 1u ? word & 0xFFu : word >> 8);
    }
    return word;
}

void md_vdp_write(MdMachine *m, uint32_t address, uint16_t value, unsigned flags,
                  EmuTime now, EmuTime *wait)
{
    MdVdp *v = &m->vdp;
    unsigned port = address & 0x1Fu;
    *wait = 0;
    if (flags & M68K_ACCESS_BYTE) {
        value = (uint16_t)((value & 0xFFu) * 0x101u);
    }
    md_vdp_catch_up(m, now);
    if (port < 4u) {
        v->second = false;
        *wait = push_fifo(m, value, now);
        if (v->dma == MD_DMA_FILL_WAIT) {
            v->fill = value;
            v->dma = MD_DMA_FILL;
            v->dma_at = take_slots(m, v->fifo_free + 1u, 1);   /* after its write lands */
        }
    } else if (port < 8u) {
        write_control(m, value, now);
    } else if (port >= 16u && port < 24u) {            /* the PSG, on the low byte */
        sn_write(&m->psg, now, (uint8_t)value);
    }
}

void md_vdp_reset(MdMachine *m)
{
    MdVdp *v = &m->vdp;
    memset(v->reg, 0, sizeof v->reg);
    v->second = false;
    v->code = 0;
    v->address = 0;
    v->sticky = 0;
    v->hint_pending = false;
    v->hint_counter = 0;
    v->dma = MD_DMA_NONE;
    v->fifo_head = 0;
    v->fifo_count = 0;
    v->fifo_free = 0;
    v->drawn = 0;
    v->vdisp = 224;
    v->overflowed = false;
    v->dot_width = 0;
    v->dot_done = 0;
}

void md_vdp_power_on(MdMachine *m)
{
    MdVdp *v = &m->vdp;
    unsigned i;
    memset(v->vram, 0, sizeof v->vram);
    v->m4_stale = true;
    memset(v->vsram, 0, sizeof v->vsram);
    memset(v->sat, 0, sizeof v->sat);
    memset(v->picture, 0, sizeof v->picture);
    memset(v->row_width, 0, sizeof v->row_width);
    for (i = 0; i < MD_CRAM_COLORS; i++) {
        set_color(v, i, 0);
    }
    v->odd = false;
    v->picture_height = 224;
    make_slot_offsets(v);
    md_vdp_reset(m);
}
