/*
 * emu/atari/atari_gtia.c - GTIA (see atari_gtia.h).
 */
#include "emu/atari/atari_gtia.h"

#include <string.h>

/* The color registers' indexes and the layers' bits in the priority table's index. */
enum { C_P0 = 0, C_PF0 = 4, C_BAK = 8 };
#define L_PF(n) (1u << (n))          /* PF0-PF3: bits 0-3 */
#define L_P(n)  (1u << (4u + (n)))   /* P0-P3: bits 4-7 */
#define L_M(n)  (1u << (8u + (n)))   /* M0-M3: bits 8-11 */
#define OBJ_MISSILES 0xF0u           /* objects 4-7 */
#define PRIOR_FIFTH  0x10u
#define PRIOR_MULTI  0x20u
#define GRACTL_MISSILES 0x01u
#define GRACTL_PLAYERS  0x02u
#define GRACTL_LATCH    0x04u

/* ---- The priority logic (22 §4: the hardware's equations) -------------------------- */

/* The color registers (bits: 0-3 P0-P3, 4-7 PF0-PF3, 8 BAK) shown for layers `layers` with
 * PRIOR's bits 0-5 `prior`. */
static uint16_t priority(unsigned layers, unsigned prior)
{
    bool pri0 = prior & 1u, pri1 = prior & 2u, pri2 = prior & 4u, pri3 = prior & 8u;
    bool multi = (prior & PRIOR_MULTI) != 0;
    bool pf0 = layers & L_PF(0), pf1 = layers & L_PF(1), pf2 = layers & L_PF(2);
    bool pf3 = layers & L_PF(3);
    bool p0 = layers & (L_P(0) | L_M(0)), p1 = layers & (L_P(1) | L_M(1));
    bool p2 = layers & (L_P(2) | L_M(2)), p3 = layers & (L_P(3) | L_M(3));
    bool pri01, pri12, pri23, pri03, pf01, pf23, p01, p23;
    bool sp0, sp1, sp2, sp3, sf0, sf1, sf2, sf3, sb;
    uint16_t out = 0;
    if (prior & PRIOR_FIFTH) {               /* the missiles are PF3's layer */
        pf3 = pf3 || (layers & 0xF00u) != 0;
        p0 = layers & L_P(0);
        p1 = layers & L_P(1);
        p2 = layers & L_P(2);
        p3 = layers & L_P(3);
    }
    pri01 = pri0 || pri1;
    pri12 = pri1 || pri2;
    pri23 = pri2 || pri3;
    pri03 = pri0 || pri3;
    pf01 = pf0 || pf1;
    pf23 = pf2 || pf3;
    p01 = p0 || p1;
    p23 = p2 || p3;
    sp0 = p0 && !(pf01 && pri23) && !(pri2 && pf23);
    sp1 = p1 && !(pf01 && pri23) && !(pri2 && pf23) && (!p0 || multi);
    sp2 = p2 && !p01 && !(pf23 && pri12) && !(pf01 && !pri0);
    sp3 = p3 && !p01 && !(pf23 && pri12) && !(pf01 && !pri0) && (!p2 || multi);
    sf3 = pf3 && !(p23 && pri03) && !(p01 && !pri2);
    sf0 = pf0 && !(p23 && pri0) && !(p01 && pri01) && !sf3;
    sf1 = pf1 && !(p23 && pri0) && !(p01 && pri01) && !sf3;
    sf2 = pf2 && !(p23 && pri03) && !(p01 && !pri2) && !sf3;
    sb = !p01 && !p23 && !pf01 && !pf23;
    out |= sp0 ? 1u << C_P0 : 0u;
    out |= sp1 ? 1u << (C_P0 + 1) : 0u;
    out |= sp2 ? 1u << (C_P0 + 2) : 0u;
    out |= sp3 ? 1u << (C_P0 + 3) : 0u;
    out |= sf0 ? 1u << C_PF0 : 0u;
    out |= sf1 ? 1u << (C_PF0 + 1) : 0u;
    out |= sf2 ? 1u << (C_PF0 + 2) : 0u;
    out |= sf3 ? 1u << (C_PF0 + 3) : 0u;
    out |= sb ? 1u << C_BAK : 0u;
    return out;
}

static void make_priority(AtariGtia *g)
{
    unsigned prior = g->prior & 0x3Fu, layers;
    if (g->pri_for == prior) {
        return;
    }
    for (layers = 0; layers < 4096u; layers++) {
        g->pri[layers] = priority(layers, prior);
    }
    g->pri_for = (uint8_t)prior;
}

/* Each set of color registers ORed (black for none), made again after a color changes. */
static void make_colors(AtariGtia *g)
{
    unsigned set;
    g->or_color[0] = 0;
    for (set = 1; set < 512u; set++) {
        unsigned low = set & (0u - set), reg = 0;
        while ((1u << reg) != low) {
            reg++;
        }
        g->or_color[set] = (uint8_t)(g->or_color[set & (set - 1u)] | g->color[reg]);
    }
    g->or_dirty = false;
}

/* The color clock where a line's hires mode is decided, by the GTIA modes in PRIOR then
 * (ANTIC's cycle 16, Altirra's; Acid800's pseudo mode E). */
#define HIRES_AT 32u

/* ---- The objects ------------------------------------------------------------------ */

static void make_triggers(AtariGtia *g)
{
    unsigned o;
    memset(g->trigger_at, 0, sizeof g->trigger_at);
    for (o = 0; o < 8; o++) {
        g->trigger_at[g->hpos[o]] |= (uint8_t)(1u << o);
    }
}

/* An object's next state by its size (1x, 2x, 1x again, 4x) and state: the register shifts on
 * entering state 0. Size 2 entered at state 1 or 2 locks the register until the next load. */
static const uint8_t SIZE_STEP[4][4] = {
    { 0, 0, 0, 0 }, { 1, 0, 1, 0 }, { 0, 2, 2, 0 }, { 1, 2, 3, 0 },
};

/* One shift of object `o`'s register. */
static void shift_object(AtariGtia *g, unsigned o)
{
    g->shift[o] = (uint8_t)(g->shift[o] << 1);
    if (o >= 4) {
        g->shift[o] &= 3u;
    }
}

/* The objects at one color clock: those positioned there load their graphics, a pixel under
 * way ending at once (one shift; Altirra's, Acid800's player overlap); each one's bit out
 * (bits: 0-3 players, 4-7 missiles); then the state machines step. */
static uint8_t objects_step(AtariGtia *g, unsigned x)
{
    uint8_t load = g->trigger_at[x], out = 0;
    unsigned o;
    for (o = 0; o < 8; o++) {
        if (load & (1u << o)) {
            if (g->state[o] != 0) {
                shift_object(g, o);
                g->state[o] = 0;
            }
            g->shift[o] |= g->graf[o];
        }
        if (g->shift[o] == 0) {
            continue;
        }
        out |= (uint8_t)(((g->shift[o] >> (o < 4 ? 7 : 1)) & 1u) << o);
        g->state[o] = SIZE_STEP[g->size[o]][g->state[o]];
        if (g->state[o] == 0) {
            shift_object(g, o);
        }
    }
    return out;
}

static bool objects_idle(const AtariGtia *g, unsigned x)
{
    return g->trigger_at[x] == 0 && (g->shift[0] | g->shift[1] | g->shift[2] | g->shift[3]
                                     | g->shift[4] | g->shift[5] | g->shift[6] | g->shift[7]) == 0;
}

/* Collisions of objects `obj` (bits 0-3 players, 4-7 missiles) with playfield `pf` (bits). */
static void collide(AtariGtia *g, uint8_t obj, unsigned pf)
{
    unsigned o, players = obj & 0x0Fu;
    for (o = 0; o < 4; o++) {
        if (obj & (0x10u << o)) {
            g->coll[o] |= (uint8_t)pf;                  /* MnPF */
            g->coll[8 + o] |= (uint8_t)players;         /* MnPL */
        }
        if (obj & (1u << o)) {
            g->coll[4 + o] |= (uint8_t)pf;              /* PnPF */
            g->coll[12 + o] |= (uint8_t)(players & ~(1u << o));   /* PnPL */
        }
    }
}

/* ---- Writes ------------------------------------------------------------------------ */

static void set_hpos(AtariGtia *g, uint8_t reg, uint8_t value)
{
    g->hpos[reg] = value;
    make_triggers(g);
}

static void set_sizep(AtariGtia *g, uint8_t reg, uint8_t value)
{
    g->size[reg - ATARI_SIZEP0] = value & 3u;
}

static void set_sizem(AtariGtia *g, uint8_t reg, uint8_t value)
{
    unsigned m;
    CORE_UNUSED(reg);
    for (m = 0; m < 4; m++) {
        g->size[4 + m] = (uint8_t)((value >> (2u * m)) & 3u);
    }
}

static void set_grafp(AtariGtia *g, uint8_t reg, uint8_t value)
{
    g->graf[reg - ATARI_GRAFP0] = value;
}

static void set_grafm(AtariGtia *g, uint8_t reg, uint8_t value)
{
    unsigned m;
    CORE_UNUSED(reg);
    for (m = 0; m < 4; m++) {
        g->graf[4 + m] = (uint8_t)((value >> (2u * m)) & 3u);
    }
}

static void set_color(AtariGtia *g, uint8_t reg, uint8_t value)
{
    g->color[reg - ATARI_COLPM0] = value & 0xFEu;
    g->or_dirty = true;
}

static void set_prior(AtariGtia *g, uint8_t reg, uint8_t value)
{
    CORE_UNUSED(reg);
    g->prior = value;
    if (value & 0xC0u) {
        g->hires_off = true;
    }
}

/* The queued registers' writes, by register (VDELAY, GRACTL, HITCLR, CONSOL at once). */
typedef void (*GtiaSet)(AtariGtia *g, uint8_t reg, uint8_t value);
static const GtiaSet SET[ATARI_VDELAY] = {
    set_hpos,  set_hpos,  set_hpos,  set_hpos,  set_hpos,  set_hpos,  set_hpos,  set_hpos,
    set_sizep, set_sizep, set_sizep, set_sizep, set_sizem, set_grafp, set_grafp, set_grafp,
    set_grafp, set_grafm, set_color, set_color, set_color, set_color, set_color, set_color,
    set_color, set_color, set_color, set_prior,
};

static void apply(AtariGtia *g, uint8_t reg, uint8_t value)
{
    SET[reg](g, reg, value);
}

void atari_gtia_write(AtariGtia *g, uint8_t reg, uint8_t value, uint32_t at)
{
    unsigned i;
    reg &= 0x1Fu;
    if (reg >= ATARI_VDELAY) {
        atari_gtia_draw(g, at);                  /* the picture before it, as it was */
    }
    switch (reg) {
    case ATARI_VDELAY:
        g->vdelay = value;
        return;
    case ATARI_GRACTL:
        g->gractl = value;
        if (!(value & GRACTL_LATCH)) {
            memset(g->trig_latched, 1, sizeof g->trig_latched);
        }
        return;
    case ATARI_HITCLR:
        memset(g->coll, 0, sizeof g->coll);
        return;
    case ATARI_CONSOL:
        g->consol_out = value & 0x0Fu;
        return;
    default:
        break;
    }
    if (g->queued == ATARI_GTIA_QUEUE) {                     /* full: the oldest now */
        atari_gtia_draw(g, g->queue[0].at);
    }
    for (i = g->queued; i > 0 && g->queue[i - 1].at > at; i--) {
        g->queue[i] = g->queue[i - 1];
    }
    g->queue[i].at = at;
    g->queue[i].reg = reg;
    g->queue[i].value = value;
    g->queued++;
}

static void apply_due(AtariGtia *g, uint32_t at)
{
    unsigned n = 0;
    while (n < g->queued && g->queue[n].at <= at) {
        apply(g, g->queue[n].reg, g->queue[n].value);
        n++;
    }
    if (n != 0) {
        memmove(g->queue, g->queue + n, (g->queued - n) * sizeof g->queue[0]);
        g->queued -= n;
    }
}

/* ---- Drawing ----------------------------------------------------------------------- */

/* The playfield's layer (a bit 0-3, 0 the background) at x for the priority logic, its layer
 * for collisions (`coll`: in hires PF2 where a pixel is on) and in hires its pixel pair. */
static unsigned playfield(const AtariGtia *g, unsigned x, unsigned *coll, unsigned *pair)
{
    uint8_t code = g->an[x];
    *pair = 0;
    *coll = 0;
    if (!(code & 4u)) {
        return 0;                                            /* the background */
    }
    if (g->hires && !g->hires_off) {
        *pair = code & 3u;
        *coll = *pair != 0 ? L_PF(2) : 0u;
        return L_PF(2);
    }
    *coll = L_PF(code & 3u);
    return *coll;
}

/* A playfield layer's color register. */
static const uint8_t PF_REGISTER[9] = { C_BAK, C_PF0, C_PF0 + 1, 0, C_PF0 + 2, 0, 0, 0,
                                        C_PF0 + 3 };

/* A GTIA mode's 4-bit pixel at x: pairs of color clocks' low bits (mode 10 a clock late). */
static unsigned gtia_pixel(const AtariGtia *g, unsigned x, unsigned mode)
{
    unsigned base = mode == 2 ? ((x - 1u) & ~1u) : (x & ~1u);
    return ((g->an[base] & 3u) << 2) | (g->an[base + 1u] & 3u);
}

/* One color clock's color: the GTIA modes' playfield, or the layers through the priority
 * logic; `pf_coll` gets the playfield's layer for collisions, `pair` a hires pixel pair. */
static uint8_t clock_color(AtariGtia *g, unsigned x, uint8_t obj, unsigned *pf_coll,
                           unsigned *pair)
{
    unsigned mode = g->prior >> 6, objects = (obj & 0x0Fu) << 4 | (unsigned)(obj >> 4) << 8;
    unsigned pf, v;
    *pair = 0;
    if (mode == 0) {
        pf = playfield(g, x, pf_coll, pair);
        return objects == 0 ? g->color[PF_REGISTER[pf]] : g->or_color[g->pri[pf | objects]];
    }
    v = gtia_pixel(g, x, mode);
    *pf_coll = 0;
    if (mode == 2) {                                         /* 9 colors from the registers */
        if (v < 4u) {
            return g->or_color[g->pri[objects | L_P(v)]];
        }
        if (v & 4u) {
            pf = L_PF(v & 3u);
            *pf_coll = pf;
            return g->or_color[g->pri[pf | objects]];
        }
        return g->or_color[g->pri[objects]];
    }
    if (objects != 0 && (!(g->prior & PRIOR_FIFTH) || (obj & 0x0Fu))) {
        return g->or_color[g->pri[objects]];                 /* the objects over it */
    }
    if (mode == 1) {                                         /* 16 lumas */
        return (uint8_t)((objects != 0 ? g->color[C_PF0 + 3] : g->color[C_BAK]) | v);
    }
    if (v == 0) {                                            /* 16 hues; 0 luma 0 */
        return (uint8_t)((objects != 0 ? g->color[C_PF0 + 3] : g->color[C_BAK]) & 0xF0u);
    }
    return (uint8_t)((objects != 0 ? g->color[C_PF0 + 3] : g->color[C_BAK]) | (v << 4));
}

void atari_gtia_draw(AtariGtia *g, uint32_t to)
{
    while (g->drawn < to) {
        uint32_t line = g->drawn / ATARI_GTIA_CLOCKS;
        unsigned x = g->drawn % ATARI_GTIA_CLOCKS;
        bool visible = x >= ATARI_GTIA_LEFT && x < ATARI_GTIA_RIGHT;
        bool framed = line >= ATARI_GTIA_TOP && line < ATARI_GTIA_BOTTOM;
        uint8_t obj = 0, color;
        unsigned pf = 0, pair;
        if (!framed && !g->unblanked) {                      /* blanked: skipped */
            uint32_t next = CORE_MIN(to, (line + 1u) * ATARI_GTIA_CLOCKS);
            apply_due(g, next - 1u);
            make_priority(g);
            g->drawn = next;
            continue;
        }
        if (g->queued != 0 && g->queue[0].at <= g->drawn) {
            apply_due(g, g->drawn);
            make_priority(g);
        }
        if (x == HIRES_AT) {
            g->hires_off = (g->prior & 0xC0u) != 0;
        }
        if (g->or_dirty) {
            make_colors(g);
        }
        if (!objects_idle(g, x)) {
            obj = objects_step(g, x);
        }
        if (visible) {
            uint8_t *px;
            color = clock_color(g, x, obj, &pf, &pair);
            if (obj != 0) {
                collide(g, obj, pf);
            }
            if (!framed) {                                   /* unblanked, not in the picture */
                g->drawn++;
                continue;
            }
            px = g->frame + (line - ATARI_GTIA_TOP) * ATARI_GTIA_W + (x - ATARI_GTIA_LEFT) * 2u;
            px[0] = color;
            px[1] = color;
            if (g->hires && !g->hires_off && (g->prior & 0xC0u) == 0 && (g->an[x] & 4u)) {
                uint8_t lum = (uint8_t)((color & 0xF0u) | (g->color[C_PF0 + 1] & 0x0Eu));
                px[0] = (pair & 2u) ? lum : color;
                px[1] = (pair & 1u) ? lum : color;
            }
        }
        g->drawn++;
    }
}

void atari_gtia_line(AtariGtia *g, const uint8_t *an, bool hires)
{
    g->an = an;
    g->hires = hires;
}

void atari_gtia_frame(AtariGtia *g)
{
    apply_due(g, g->drawn);
    for (unsigned i = 0; i < g->queued; i++) {
        g->queue[i].at = g->queue[i].at >= g->drawn ? g->queue[i].at - g->drawn : 0;
    }
    g->drawn = 0;
}

void atari_gtia_complete(AtariGtia *g)
{
    uint8_t *done = g->frame;
    g->frame = g->picture;
    g->picture = done;
}

void atari_gtia_init(AtariGtia *g, bool pal)
{
    static const uint8_t NONE[ATARI_GTIA_CLOCKS + 16] = { 0 };
    memset(g, 0, sizeof *g);
    g->pal = pal;
    g->frame = g->buffers[0];
    g->picture = g->buffers[1];
    g->consol_in = 0x0Fu;
    memset(g->trig, 1, sizeof g->trig);
    memset(g->trig_latched, 1, sizeof g->trig_latched);
    g->pri_for = 0xFFu;
    make_priority(g);
    make_triggers(g);
    g->or_dirty = true;
    g->an = NONE;
}

uint8_t atari_gtia_read(const AtariGtia *g, uint8_t reg)
{
    reg &= 0x1Fu;
    if (reg < 0x10u) {
        return g->coll[reg];
    }
    if (reg < 0x14u) {
        unsigned t = reg - 0x10u;
        return (uint8_t)(g->trig[t] & ((g->gractl & GRACTL_LATCH) ? g->trig_latched[t] : 1u));
    }
    if (reg == 0x14u) {
        return g->pal ? 0x01u : 0x0Fu;
    }
    if (reg == ATARI_CONSOL) {
        return (uint8_t)(g->consol_in & (uint8_t)~g->consol_out & 0x0Fu);
    }
    return 0x0Fu;
}

void atari_gtia_dma_missiles(AtariGtia *g, uint8_t data, unsigned line)
{
    unsigned m;
    if (!(g->gractl & GRACTL_MISSILES)) {
        return;
    }
    for (m = 0; m < 4; m++) {
        if (!(g->vdelay & (1u << m)) || (line & 1u)) {
            g->graf[4 + m] = (uint8_t)((data >> (2u * m)) & 3u);
        }
    }
}

void atari_gtia_dma_player(AtariGtia *g, unsigned player, uint8_t data, unsigned line)
{
    if ((g->gractl & GRACTL_PLAYERS) && (!(g->vdelay & (0x10u << player)) || (line & 1u))) {
        g->graf[player] = data;
    }
}

void atari_gtia_set_trigger(AtariGtia *g, unsigned trigger, bool down)
{
    g->trig[trigger] = down ? 0u : 1u;
    if (down) {
        g->trig_latched[trigger] = 0;
    }
}

void atari_gtia_set_console(AtariGtia *g, uint8_t keys)
{
    g->consol_in = keys & 0x0Fu;
}
