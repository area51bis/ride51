/*
 * emu/atari/atari_antic.c - ANTIC (see atari_antic.h).
 */
#include "emu/atari/atari_antic.h"

#include <string.h>

#define PAGE_SHIFT 11u
#define PAGE_MASK  0x7FFu
#define VIRTUAL_AT 106u     /* fetches from this cycle on take the data bus */
#define WSYNC_END  105u     /* WSYNC lets the CPU go on this cycle ... */
#define WSYNC_LATE 104u     /* ... of the next line if written from this one */
#define REFRESH_FIRST 25u
#define REFRESH_LAST  57u
#define ROW_STOP_AT   6u    /* the line's last row (VSCROL's) and DLI decided */
#define NMI_STATUS_AT 7u
#define NMI_AT        8u
#define CHBASE_DELAY  2u
#define VCOUNT_STEP   111u

#define DMACTL_WIDTH    0x03u
#define DMACTL_MISSILES 0x04u
#define DMACTL_PLAYERS  0x08u
#define DMACTL_PM_LINE  0x10u
#define DMACTL_DL       0x20u
#define CHACTL_BLANK    0x01u
#define CHACTL_INVERT   0x02u
#define CHACTL_REFLECT  0x04u
#define IR_DLI   0x80u
#define IR_LMS   0x40u
#define IR_VS    0x20u
#define IR_HS    0x10u
#define MODE_JUMP 1u

/* What a cycle does. */
enum {
    A_NONE, A_MISSILE, A_PLAYER, A_DL, A_ADDR_LO, A_ADDR_HI, A_REFRESH,
    A_PF,         /* a name or a bitmap from memory into the line buffer */
    A_PF_BUS,     /* the same from the data bus, the CPU's byte this cycle (past 105) */
    A_PF_AGAIN,   /* a bitmap from the line buffer (no DMA) */
    A_CHR,        /* a name's row of the font from memory */
    A_CHR_BUS,    /* the same from the data bus */
    A_COUNT
};
static const bool TAKES_BUS[A_COUNT] = {
    false, true, true, true, true, true, true, true, false, false, true, false,
};
static const bool READS_BUS[A_COUNT] = {     /* the CPU's byte on it, finished a cycle on */
    false, false, false, false, false, false, false, false, true, false, false, true,
};

/* The playfield modes 2-F (0-1 none). */
typedef struct Mode {
    uint8_t height;       /* lines */
    uint8_t rate;         /* cycles between fetches (0: no playfield) */
    uint8_t bpp;          /* bits a pixel: 1, 2; 0 hires (bit pairs on half color clocks) */
    uint8_t width;        /* color clocks a pixel */
    uint8_t row_shift;    /* the font's row: the row counter >> this (modes 5 and 7) */
    bool    chr;          /* a character mode */
    bool    font_512;     /* 64 characters (modes 6-7) */
} Mode;
static const Mode MODES[16] = {
    { 1, 0, 0, 0, 0, false, false }, { 1, 0, 0, 0, 0, false, false },
    { 8, 2, 0, 0, 0, true, false },  { 10, 2, 0, 0, 0, true, false },
    { 8, 2, 2, 1, 0, true, false },  { 16, 2, 2, 1, 1, true, false },
    { 8, 4, 1, 1, 0, true, true },   { 16, 4, 1, 1, 1, true, true },
    { 8, 8, 2, 4, 0, false, false }, { 4, 8, 1, 2, 0, false, false },
    { 4, 4, 2, 2, 0, false, false }, { 2, 4, 1, 1, 0, false, false },
    { 1, 4, 1, 1, 0, false, false }, { 2, 2, 2, 1, 0, false, false },
    { 1, 2, 2, 1, 0, false, false }, { 1, 2, 0, 0, 0, false, false },
};

/* By fetch width (1 narrow, 2 normal, 3 wide): its cycles, the first name's and bitmap's
 * cycle, the playfield's first color clock and the one past it. */
static const uint8_t WINDOW[4] = { 0, 64, 80, 96 };
static const uint8_t NAME_START[4] = { 0, 26, 18, 10 };
static const uint8_t MAP_START[4] = { 0, 28, 20, 12 };
static const uint8_t PF_LEFT[4] = { 0, 0x40, 0x30, 0x20 };
static const uint8_t PF_RIGHT[4] = { 0, 0xC0, 0xD0, 0xE0 };

/* ---- Memory ------------------------------------------------------------------------ */

static uint8_t mem(const AtariAntic *a, uint16_t address)
{
    const uint8_t *page;
    if (a->bank != NULL && (address & 0xC000u) == 0x4000u) {
        return a->bank[address - 0x4000u];
    }
    page = a->read[address >> PAGE_SHIFT];
    return page != NULL ? page[address & PAGE_MASK] : 0xFFu;
}

/* The display list's next byte: its counter wraps within 1 KB. */
/* A DMA read: its byte on the data bus. */
static uint8_t dma(AtariAntic *a, uint16_t address)
{
    a->dma_byte = mem(a, address);
    a->dma_at = a->now;
    return a->dma_byte;
}

/* The data bus's byte from the cycle before this one, as phantom DMA takes it before the
 * CPU's access: a DMA's then, else the CPU's. */
static uint8_t bus_byte(const AtariAntic *a)
{
    return a->dma_at + 1u == a->now ? a->dma_byte : *a->bus.data;
}

static uint8_t dl_byte(AtariAntic *a)
{
    uint8_t value = dma(a, a->dlist);
    a->dlist = (uint16_t)((a->dlist & 0xFC00u) | ((a->dlist + 1u) & 0x03FFu));
    return value;
}

/* The playfield's next byte: its counter wraps within 4 KB. */
static void memscan_step(AtariAntic *a)
{
    a->memscan = (uint16_t)((a->memscan & 0xF000u) | ((a->memscan + 1u) & 0x0FFFu));
}

/* ---- The line's cycles ------------------------------------------------------------- */

static bool in_display(const AtariAntic *a)
{
    return a->line >= ATARI_DISPLAY_TOP && a->line < ATARI_VBLANK_LINE;
}

static void place(AtariAntic *a, unsigned cycle, uint8_t action, unsigned index)
{
    if (cycle < ATARI_LINE_CYCLES) {
        a->action[cycle] = action;
        a->fetch[cycle] = (uint8_t)index;
    }
}

/* The chains of the busy cycles, the stops and the cycles with something to do (an action,
 * a virtual fetch finished, phantom DMA, the row decided, NMIST set), after the table
 * changed. */
static void chain_busy(AtariAntic *a, const bool *busy)
{
    unsigned c = ATARI_LINE_CYCLES, phantom_end = a->phantom_at != 0 ? a->phantom_at + 4u : 0u;
    uint8_t busy_next = (uint8_t)c, stop_next = (uint8_t)c, act_next = (uint8_t)c;
    a->next_busy[c] = a->next_stop[c] = a->next_act[c] = (uint8_t)c;
    while (c-- > 0) {
        bool phantom = c >= a->phantom_at && c < phantom_end;
        bool reads = c > 0 && READS_BUS[a->action[c - 1u]];
        if (busy[c]) {
            busy_next = (uint8_t)c;
        }
        if (busy[c] || reads || phantom) {
            stop_next = (uint8_t)c;
        }
        if (a->action[c] != A_NONE || reads || phantom || c == ROW_STOP_AT
            || c == NMI_STATUS_AT) {
            act_next = (uint8_t)c;
        }
        a->next_busy[c] = busy_next;
        a->next_stop[c] = stop_next;
        a->next_act[c] = act_next;
    }
}

/* The playfield DMA's start and end cycles as DMACTL and HSCROL have them now (end: past the
 * last fetch's cycle; 0, 0: none). */
static void dma_edges(const AtariAntic *a, unsigned *start, unsigned *end)
{
    const Mode *m = &MODES[a->mode];
    unsigned width = a->dmactl & DMACTL_WIDTH;
    *start = *end = 0;
    if (m->rate != 0 && width != 0) {
        bool hs = (a->ir & IR_HS) != 0;
        unsigned fw = hs && width < 3u ? width + 1u : width;
        unsigned scroll = hs ? a->hscrol : 0u;
        *start = (m->chr ? NAME_START[fw] : MAP_START[fw]) + (scroll >> 1);
        *end = *start + WINDOW[fw];
    }
}

/* The edges the line has passed by `cycle` (a name fetch's a cycle before, a bitmap's three)
 * latched, before DMACTL or HSCROL changes them (Altirra's; Acid800's playfield timing). */
static void latch_edges(AtariAntic *a, unsigned cycle)
{
    unsigned start, end, lead = MODES[a->mode].chr ? 1u : 3u;
    dma_edges(a, &start, &end);
    if (start != 0 && start - lead - a->edges_seen <= cycle - a->edges_seen) {
        a->start_latched = (uint8_t)start;
    }
    if (end != 0 && end - lead - a->edges_seen <= cycle - a->edges_seen) {
        a->end_latched = (uint8_t)end;
    }
    a->edges_seen = (uint8_t)cycle;
}

/* The line's fetches from `start` to `end`, its refreshes and its chains. */
static void make_pattern(AtariAntic *a, unsigned start, unsigned end, unsigned width)
{
    const Mode *m = &MODES[a->mode];
    unsigned c, k;
    bool busy[ATARI_LINE_CYCLES], pending = false;
    memset(a->action + 8, A_NONE, ATARI_LINE_CYCLES - 8u);
    for (k = 0, c = start; c < end; k++, c += m->rate) {
        if (a->first) {
            place(a, c, c < VIRTUAL_AT && width != 0 ? A_PF : A_PF_BUS, k);
        } else if (!m->chr) {
            place(a, c, A_PF_AGAIN, k);
        }
        if (m->chr) {
            place(a, c + 3u, c + 3u < VIRTUAL_AT && width != 0 ? A_CHR : A_CHR_BUS, k);
        }
    }
    for (c = 0; c < ATARI_LINE_CYCLES; c++) {
        busy[c] = TAKES_BUS[a->action[c]];
    }
    for (c = REFRESH_FIRST; c < ATARI_LINE_CYCLES; c++) {
        if (c <= REFRESH_LAST && (c - REFRESH_FIRST) % 4u == 0) {
            pending = true;                      /* one blocked waits; more are lost */
        }
        if (pending && !busy[c]) {
            busy[c] = true;
            pending = false;
            if (a->action[c] == A_NONE) {
                a->action[c] = A_REFRESH;
            }
        }
    }
    chain_busy(a, busy);
}

/* The line's pattern made, or copied from the one kept with the same key. */
static void line_pattern(AtariAntic *a, unsigned start, unsigned end, unsigned width)
{
    uint8_t key[ATARI_ANTIC_KEY];
    unsigned i, h = 0;
    AtariAnticPattern *p;
    key[0] = a->mode;
    key[1] = a->first;
    key[2] = (uint8_t)width;
    key[3] = (uint8_t)start;
    key[4] = (uint8_t)end;
    key[5] = a->phantom_at;
    key[6] = 0;
    key[7] = 0;
    memcpy(key + 8, a->action, 8);
    for (i = 0; i < ATARI_ANTIC_KEY; i++) {
        h = h * 31u + key[i];
    }
    p = &a->patterns[h % ATARI_ANTIC_PATTERNS];
    if (p->valid && memcmp(p->key, key, sizeof key) == 0) {
        memcpy(a->action + 8, p->action, sizeof p->action);
        memcpy(a->fetch + 8, p->fetch, sizeof p->fetch);
        memcpy(a->next_busy, p->next_busy, sizeof p->next_busy);
        memcpy(a->next_stop, p->next_stop, sizeof p->next_stop);
        memcpy(a->next_act, p->next_act, sizeof p->next_act);
        return;
    }
    make_pattern(a, start, end, width);
    p->valid = true;
    memcpy(p->key, key, sizeof key);
    memcpy(p->action, a->action + 8, sizeof p->action);
    memcpy(p->fetch, a->fetch + 8, sizeof p->fetch);
    memcpy(p->next_busy, a->next_busy, sizeof p->next_busy);
    memcpy(p->next_stop, a->next_stop, sizeof p->next_stop);
    memcpy(p->next_act, a->next_act, sizeof p->next_act);
}

/* The playfield's fetches and the refreshes, from cycle 8 on, built on `cycle` (22 §4): from
 * the start (none if passed unlatched) to the end, each mode's rate apart. With the width off
 * after the start the fetches go on without DMA to the end (or the line's), taking the bus:
 * the line buffer and the memory counter move on (Altirra's; Acid800's line buffering). */
static void build_playfield(AtariAntic *a, unsigned cycle)
{
    const Mode *m = &MODES[a->mode];
    unsigned width = a->dmactl & DMACTL_WIDTH, start, end;
    a->win_lo = a->win_hi = 0;
    dma_edges(a, &start, &end);
    if (width == 0 && a->start_latched != 0) {
        end = ATARI_LINE_CYCLES;
    }
    start = a->start_latched != 0 ? a->start_latched : start;
    end = a->end_latched != 0 ? a->end_latched : end;
    if (start != 0 && a->start_latched == 0 && cycle > CORE_MAX(10u, start - (m->chr ? 2u : 4u))) {
        start = end = 0;                                    /* the start missed */
    }
    if (in_display(a) && start != 0 && !a->waiting) {
        bool hs = (a->ir & IR_HS) != 0;
        a->pf_x = 2u * start + (m->chr ? 12u : 8u) + (hs ? a->hscrol & 1u : 0u);
        a->win_lo = PF_LEFT[width];
        a->win_hi = PF_RIGHT[width];
    } else {
        start = end = 0;
    }
    line_pattern(a, start, end, width);
    a->gtia->hires = in_display(a) && m->rate != 0 && m->bpp == 0 && a->win_hi != 0;
}

/* Phantom player DMA (Altirra's; Acid800's): with GTIA's players on and no player DMA,
 * GTIA takes for players 0-3 the data bus's byte of the cycle before 4 cycles from 3 (missile
 * DMA without players) or from 4 (a display list fetched without missiles or players: the
 * fetch's byte to the missiles too, the line before in the display). */
#define PHANTOM_MISSILE 3u
#define PHANTOM_DL      4u

/* This line of the mode line: its cycles; its last row and DLI come on cycle 6. */
static void line_of_mode(AtariAntic *a)
{
    a->deciding = true;
    build_playfield(a, (unsigned)(a->now - a->line_start));
}

/* Cycle 6: whether this line is the mode line's last (VSCROL's row where a scrolled region
 * ends, as VSCROL is then: Altirra's), its DLI. */
static void decide_row(AtariAntic *a)
{
    unsigned end = a->ends_scroll ? a->vscrol : a->end_row;
    a->deciding = false;
    a->last = a->row == end;
    if (a->last && (a->ir & IR_DLI)) {
        a->nmi_due = ATARI_NMI_DLI;
        if (a->nmien & ATARI_NMI_DLI) {
            a->bus.nmi(a->bus.user, a->line_start + NMI_AT);
        }
    }
}

/* A mode line starts with instruction `ir` (`fetched`: by DMA, its address bytes follow). */
static void start_mode(AtariAntic *a, bool fetched)
{
    const Mode *m;
    unsigned height;
    a->mode = a->ir & 0x0Fu;
    m = &MODES[a->mode];
    a->hires_mode = m->rate != 0 && m->bpp == 0;
    a->vs = a->mode > MODE_JUMP && (a->ir & IR_VS);
    height = a->mode == 0 ? ((a->ir >> 4) & 7u) + 1u : m->height;
    a->row = a->vs && !a->vs_prev ? a->vscrol : 0u;
    a->ends_scroll = !a->vs && a->vs_prev;
    a->end_row = (uint8_t)((height - 1u) & 0x0Fu);
    a->vs_prev = a->vs;
    a->first = true;
    a->new_line = false;
    if (fetched && (a->mode == MODE_JUMP || (a->mode > MODE_JUMP && (a->ir & IR_LMS)))) {
        place(a, 6, A_ADDR_LO, 0);
        place(a, 7, A_ADDR_HI, 0);
    }
    line_of_mode(a);
}

/* A line's start: its DMA for players and the display list, its mode line. */
static void setup_line(AtariAntic *a)
{
    memset(a->an, 0, sizeof a->an);
    memset(a->action, A_NONE, sizeof a->action);
    atari_gtia_line(a->gtia, a->an, false);
    a->nmi_due = 0;
    a->dl_fetch = false;
    a->deciding = false;
    a->phantom_at = 0;
    a->start_latched = a->end_latched = a->edges_seen = 0;
    if (a->line == ATARI_VBLANK_LINE) {
        atari_gtia_complete(a->gtia);
        a->pictures++;
        a->picture_at = a->line_start;
        a->nmi_due = ATARI_NMI_VBI;
        if (a->nmien & ATARI_NMI_VBI) {
            a->bus.nmi(a->bus.user, a->line_start + NMI_AT);
        }
    }
    /* ANTIC's hires bug: a hires mode line last, with a playfield's DMA, GTIA is not blanked */
    a->gtia->unblanked = !in_display(a) && a->hires_mode && (a->dmactl & DMACTL_WIDTH) != 0;
    if (!in_display(a)) {
        a->mode = 0;
        build_playfield(a, 0);
        return;
    }
    if (a->dmactl & (DMACTL_MISSILES | DMACTL_PLAYERS)) {
        place(a, 0, A_MISSILE, 0);
        if (!(a->dmactl & DMACTL_PLAYERS)) {
            a->phantom_at = PHANTOM_MISSILE;
        }
    }
    if (a->dmactl & DMACTL_PLAYERS) {
        unsigned p;
        for (p = 0; p < 4; p++) {
            place(a, 2u + p, A_PLAYER, p);
        }
    }
    if (a->line == ATARI_DISPLAY_TOP) {
        a->new_line = true;
        a->waiting = false;
        a->ir &= (uint8_t)~IR_LMS;
    }
    if (!a->new_line) {
        line_of_mode(a);
    } else if ((a->dmactl & DMACTL_DL) && !a->waiting) {
        a->dl_fetch = true;
        place(a, 1, A_DL, 0);
        if (!(a->dmactl & (DMACTL_MISSILES | DMACTL_PLAYERS)) && a->line > ATARI_DISPLAY_TOP) {
            a->phantom_at = PHANTOM_DL;
        }
        build_playfield(a, 0);                  /* until the instruction comes */
    } else {
        start_mode(a, false);                   /* the instruction again */
    }
}

/* The line ends: GTIA draws it; the next starts. */
static void next_line(AtariAntic *a)
{
    atari_gtia_draw(a->gtia, (a->line + 1u) * ATARI_GTIA_CLOCKS);
    if (in_display(a) && !a->new_line) {
        a->new_line = a->last;
        a->row = (uint8_t)((a->row + 1u) & 0x0Fu);
        a->first = false;
    }
    a->line_start += ATARI_LINE_CYCLES;
    if (++a->line == a->lines) {
        a->line = 0;
        a->frames++;
        atari_gtia_frame(a->gtia);
    }
    setup_line(a);
}

/* ---- The pixels -------------------------------------------------------------------- */

static void put(AtariAntic *a, unsigned x, uint8_t code)
{
    if (x - a->win_lo < a->win_hi - a->win_lo) {
        a->an[x] = code;
    }
}

/* Fetch `k`'s byte `data` as pixels (`name` its character's, for the colors). */
static void draw_byte(AtariAntic *a, unsigned k, uint8_t data, uint8_t name)
{
    const Mode *m = &MODES[a->mode];
    unsigned x = a->pf_x + k * 2u * m->rate, i, j;
    if (m->bpp == 0) {
        for (i = 0; i < 4; i++) {
            put(a, x + i, (uint8_t)(4u | ((data >> (6u - 2u * i)) & 3u)));
        }
    } else if (m->bpp == 2) {
        for (i = 0; i < 4; i++) {
            unsigned v = (data >> (6u - 2u * i)) & 3u;
            uint8_t code = v == 0 ? 0u : (uint8_t)(3u + v);
            if (v == 3u && m->chr && (name & 0x80u)) {
                code = 7u;                      /* modes 4-5: PF3 */
            }
            for (j = 0; j < m->width; j++) {
                put(a, x + i * m->width + j, code);
            }
        }
    } else {
        uint8_t fg = m->chr ? (uint8_t)(4u | (name >> 6)) : 4u;
        for (i = 0; i < 8; i++) {
            uint8_t code = (data & (0x80u >> i)) ? fg : 0u;
            for (j = 0; j < m->width; j++) {
                put(a, x + i * m->width + j, code);
            }
        }
    }
}

/* Character `name`'s row on this line: its font's address, or -1 for a blank row (mode 3). */
static long font_address(AtariAntic *a, uint8_t name)
{
    const Mode *m = &MODES[a->mode];
    unsigned row = a->row >> m->row_shift;
    if (a->mode == 3u && ((name & 0x60u) == 0x60u ? row < 2u : row >= 8u)) {
        return -1;
    }
    row &= 7u;
    if (a->chactl & CHACTL_REFLECT) {
        row = 7u - row;
    }
    if (m->font_512) {
        return (long)(((unsigned)(a->chbase & 0xFEu) << 8) | ((name & 0x3Fu) << 3) | row);
    }
    return (long)(((unsigned)(a->chbase & 0xFCu) << 8) | ((name & 0x7Fu) << 3) | row);
}

static void draw_char(AtariAntic *a, unsigned k, bool from_bus)
{
    uint8_t name = a->buffer[k], data;
    long address = font_address(a, name);
    if (from_bus) {
        data = *a->bus.data;
    } else {
        data = address >= 0 ? dma(a, (uint16_t)address) : 0u;
    }
    if (address < 0) {
        data = 0;
    }
    if (MODES[a->mode].bpp == 0 && (name & 0x80u)) {       /* modes 2-3 */
        if (a->chactl & CHACTL_BLANK) {
            data = 0;
        }
        if (a->chactl & CHACTL_INVERT) {
            data ^= 0xFFu;
        }
    }
    draw_byte(a, k, data, name);
}

/* ---- Running ----------------------------------------------------------------------- */

static uint16_t pm_address(const AtariAntic *a, unsigned offset_1, unsigned offset_2)
{
    if (a->dmactl & DMACTL_PM_LINE) {
        return (uint16_t)(((unsigned)(a->pmbase & 0xF8u) << 8) + offset_1 + a->line);
    }
    return (uint16_t)(((unsigned)(a->pmbase & 0xFCu) << 8) + offset_2 + (a->line >> 1));
}

static void pf_fetch(AtariAntic *a, unsigned k, uint8_t value)
{
    a->buffer[k] = value;
    memscan_step(a);
    if (!MODES[a->mode].chr) {
        draw_byte(a, k, value, 0);
    }
}

static void do_cycle(AtariAntic *a, unsigned cycle)
{
    unsigned k = a->fetch[cycle];
    switch (a->action[cycle]) {
    case A_MISSILE:
        atari_gtia_dma_missiles(a->gtia, dma(a, pm_address(a, 0x300u, 0x180u)), a->line);
        break;
    case A_PLAYER:
        atari_gtia_dma_player(a->gtia, k, dma(a, pm_address(a, 0x400u + k * 0x100u,
                                                            0x200u + k * 0x80u)), a->line);
        break;
    case A_DL:
        a->ir = dl_byte(a);
        if (a->phantom_at == PHANTOM_DL) {                  /* GTIA's missiles take it */
            atari_gtia_dma_missiles(a->gtia, a->ir, a->line);
        }
        start_mode(a, true);
        break;
    case A_ADDR_LO:
        a->fetch[7] = dl_byte(a);
        break;
    case A_ADDR_HI: {
        uint16_t address = (uint16_t)(dl_byte(a) << 8 | k);
        if (a->mode == MODE_JUMP) {
            a->dlist = address;
            a->waiting = (a->ir & IR_LMS) != 0;
        } else {
            a->memscan = address;
        }
        break;
    }
    case A_PF:
        pf_fetch(a, k, dma(a, a->memscan));
        break;
    case A_PF_BUS:
        a->bus_read = A_PF_BUS;
        a->bus_read_k = (uint8_t)k;
        break;
    case A_PF_AGAIN:
        draw_byte(a, k, a->buffer[k], 0);
        break;
    case A_CHR:
    case A_CHR_BUS:
        if (a->now >= a->chbase_at) {
            a->chbase = a->chbase_next;
        }
        if (a->action[cycle] == A_CHR_BUS) {
            a->bus_read = A_CHR_BUS;
            a->bus_read_k = (uint8_t)k;
        } else {
            draw_char(a, k, false);
        }
        break;
    default:
        break;
    }
}

/* A virtual fetch of the cycle before finished: the CPU's byte then (Altirra's order: ANTIC's
 * fetches after the CPU's access; Acid800's virtual DMA). */
static void finish_bus_read(AtariAntic *a)
{
    if (a->bus_read == A_PF_BUS) {
        pf_fetch(a, a->bus_read_k, *a->bus.data);
    } else {
        draw_char(a, a->bus_read_k, true);
    }
    a->bus_read = A_NONE;
}

void atari_antic_run(AtariAntic *a, EmuTime until)
{
    while (a->now < until) {
        unsigned cycle = (unsigned)(a->now - a->line_start);
        if (cycle < ATARI_LINE_CYCLES && a->next_act[cycle] != cycle
            && a->bus_read == A_NONE) {                         /* nothing to do: on */
            a->now = CORE_MIN(until, a->line_start + a->next_act[cycle]);
            continue;
        }
        if (a->bus_read != A_NONE) {
            finish_bus_read(a);
        }
        if (cycle == ATARI_LINE_CYCLES) {
            next_line(a);
            cycle = 0;
            if (a->next_act[0] != 0) {
                continue;
            }
        }
        if (cycle == ROW_STOP_AT && a->deciding) {
            decide_row(a);
        }
        if (cycle == NMI_STATUS_AT && a->nmi_due != 0) {
            a->nmist = (uint8_t)((a->nmist & ATARI_NMI_RESET) | a->nmi_due);
        }
        if (a->phantom_at != 0 && cycle - a->phantom_at < 4u) {   /* the last cycle's byte */
            atari_gtia_dma_player(a->gtia, cycle - a->phantom_at, bus_byte(a), a->line);
        }
        if (a->action[cycle] != A_NONE) {
            do_cycle(a, cycle);
        }
        a->now++;
    }
}

bool atari_antic_holds(const AtariAntic *a, EmuTime at, bool write)
{
    unsigned cycle = (unsigned)(at - a->line_start);
    if (cycle < ATARI_LINE_CYCLES && a->next_busy[cycle] == cycle) {
        return true;
    }
    return !write && at >= a->wsync_from && at < a->wsync_until;
}

EmuTime atari_antic_next_hold(const AtariAntic *a, EmuTime at)
{
    EmuTime next = a->line_start + ATARI_LINE_CYCLES;
    unsigned cycle = (unsigned)(at + 1u - a->line_start);
    if (cycle < ATARI_LINE_CYCLES) {
        next = a->line_start + a->next_stop[cycle];
    }
    if (cycle <= ROW_STOP_AT) {                     /* the DLI decided in time */
        next = CORE_MIN(next, a->line_start + ROW_STOP_AT);
    }
    if (a->wsync_until > at + 1u) {
        EmuTime from = CORE_MAX(a->wsync_from, at + 1u);
        next = CORE_MIN(next, from);
    }
    return next;
}

/* ---- Registers --------------------------------------------------------------------- */

uint32_t atari_antic_clock(const AtariAntic *a, EmuTime at)
{
    return a->line * ATARI_GTIA_CLOCKS + 2u * (uint32_t)(at - a->line_start);
}

uint8_t atari_antic_read(const AtariAntic *a, uint8_t reg, EmuTime at)
{
    switch (reg & 0x0Fu) {
    case 0x0B: {                  /* VCOUNT: the next line's from 111, the frame's 0 from 112 */
        EmuTime cycle = at - a->line_start;
        unsigned line = a->line + (cycle >= VCOUNT_STEP ? 1u : 0u);
        if (cycle > VCOUNT_STEP && line >= a->lines) {
            line = 0;
        }
        return (uint8_t)(line >> 1);
    }
    case 0x0C:                                              /* PENH, PENV */
    case 0x0D:
        return 0;
    case 0x0F:                                              /* NMIST */
        return (uint8_t)(a->nmist | 0x1Fu);
    default:
        return 0xFFu;
    }
}

static void write_nmien(AtariAntic *a, uint8_t value, EmuTime at)
{
    uint8_t was = a->nmien;
    EmuTime cycle = at - a->line_start;
    a->nmien = value & (ATARI_NMI_DLI | ATARI_NMI_VBI);
    if (a->nmi_due == 0 || ((was ^ a->nmien) & a->nmi_due) == 0) {
        return;
    }
    if ((a->nmien & a->nmi_due) && cycle < NMI_AT) {      /* on 7: a cycle late (Altirra's) */
        a->bus.nmi(a->bus.user, a->line_start + NMI_AT + (cycle == NMI_STATUS_AT ? 1u : 0u));
    } else if (!(a->nmien & a->nmi_due) && cycle < NMI_STATUS_AT) {   /* too late from 7 */
        a->bus.cancel_nmi(a->bus.user);
    }
}

/* WSYNC: the CPU's reads held from two cycles on to cycle 105. A write while that wait is
 * set (a read-modify-write's second, a DMA cycle between them or not) changes nothing, unless
 * it comes on cycle 104 (Altirra's). */
static void write_wsync(AtariAntic *a, EmuTime at)
{
    EmuTime end = a->line_start + WSYNC_END;
    if (at + 1u >= a->wsync_from && at < a->wsync_until
        && at - a->line_start != WSYNC_LATE) {
        return;
    }
    if (at - a->line_start >= WSYNC_LATE) {
        end += ATARI_LINE_CYCLES;
    }
    a->wsync_from = at + 2u;
    a->wsync_until = end;
}

void atari_antic_write(AtariAntic *a, uint8_t reg, uint8_t value, EmuTime at)
{
    switch (reg & 0x0Fu) {
    case 0x00:
        latch_edges(a, (unsigned)(at - a->line_start));
        a->dmactl = value & 0x3Fu;
        if (!a->dl_fetch || at - a->line_start >= 1u) {
            build_playfield(a, (unsigned)(at - a->line_start));
        }
        break;
    case 0x01:
        a->chactl = value & 0x07u;
        break;
    case 0x02:
        a->dlist = (uint16_t)((a->dlist & 0xFF00u) | value);
        break;
    case 0x03:
        a->dlist = (uint16_t)((a->dlist & 0x00FFu) | (value << 8));
        break;
    case 0x04:
        if ((a->ir & IR_HS) && (value & 0x0Fu) != a->hscrol) {   /* the line's fetches move */
            latch_edges(a, (unsigned)(at - a->line_start));
            a->hscrol = value & 0x0Fu;
            if (!a->dl_fetch || at - a->line_start >= 1u) {
                build_playfield(a, (unsigned)(at - a->line_start));
            }
        }
        a->hscrol = value & 0x0Fu;
        break;
    case 0x05:
        a->vscrol = value & 0x0Fu;
        break;
    case 0x07:
        a->pmbase = value;
        break;
    case 0x09:
        a->chbase_next = value;
        a->chbase_at = at + CHBASE_DELAY;
        break;
    case 0x0A:
        write_wsync(a, at);
        break;
    case 0x0E:
        write_nmien(a, value, at);
        break;
    case 0x0F:                                              /* NMIRES */
        /* the status is set on two cycles: the second's survives (Altirra's) */
        a->nmist = at - a->line_start == NMI_STATUS_AT ? a->nmi_due : 0;
        break;
    default:
        break;
    }
}

void atari_antic_reset(AtariAntic *a)
{
    a->nmien = 0;
    a->dmactl = 0;
    build_playfield(a, 0);
}

void atari_antic_reset_key(AtariAntic *a, EmuTime at)
{
    a->nmist |= ATARI_NMI_RESET;
    a->bus.nmi(a->bus.user, at + 1u);
}

void atari_antic_init(AtariAntic *a, AtariGtia *gtia, const AtariAnticBus *bus,
                      const uint8_t *const *read, bool pal, EmuTime now)
{
    memset(a, 0, sizeof *a);
    a->gtia = gtia;
    a->bus = *bus;
    a->read = read;
    a->lines = pal ? ATARI_PAL_LINES : ATARI_NTSC_LINES;
    a->now = a->line_start = now;
    a->new_line = true;
    setup_line(a);
}
