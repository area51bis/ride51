/*
 * emu/c64/c64_vic.c - The VIC-II (see c64_vic.h).
 */
#include "emu/c64/c64_vic.h"

#include "core/alloc.h"

#include <string.h>

#define REG_X_MSB     0x10u
#define REG_CTRL1     0x11u
#define REG_RASTER    0x12u
#define REG_ENABLE    0x15u
#define REG_CTRL2     0x16u
#define REG_Y_EXPAND  0x17u
#define REG_MEMORY    0x18u
#define REG_IRQ       0x19u
#define REG_IRQ_MASK  0x1Au
#define REG_PRIORITY  0x1Bu
#define REG_MULTI     0x1Cu
#define REG_X_EXPAND  0x1Du
#define REG_SS        0x1Eu
#define REG_SD        0x1Fu
#define REG_BORDER    0x20u
#define REG_BG0       0x21u
#define REG_SPRITE_M0 0x25u
#define REG_SPRITE_M1 0x26u
#define REG_SPRITE0   0x27u

#define CTRL1_YSCROLL 0x07u
#define CTRL1_RSEL    0x08u
#define CTRL1_DEN     0x10u
#define CTRL1_BMM     0x20u
#define CTRL1_ECM     0x40u
#define CTRL1_RST8    0x80u
#define CTRL2_XSCROLL 0x07u
#define CTRL2_CSEL    0x08u
#define CTRL2_MCM     0x10u

#define FIRST_BADLINE 0x30u
#define LAST_BADLINE  0xF7u
#define BA_FROM       12u     /* a badline's BA */
#define BA_TO         54u
#define C_FROM        15u     /* its c-accesses */
#define G_FROM        16u     /* the g-accesses */
#define REFRESH_FROM  11u
#define DISPLAY_X     24      /* column 0's X with XSCROLL 0 */
#define RULE_55       0x01u   /* the sprites' rules a cycle applies (Bauer's cycle numbers) */
#define RULE_56       0x02u
#define RULE_58       0x04u
#define RULE_15       0x08u
#define RULE_16       0x10u

/* What each register reads as, its bits that are not there set. */
static const uint8_t UNUSED_BITS[C64_VIC_REGISTERS] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,                         /* 00-0F */
    0, 0, 0, 0, 0, 0, 0xC0, 0, 0x01, 0x70, 0xF0, 0, 0, 0, 0, 0,             /* 10-1F */
    0xF0, 0xF0, 0xF0, 0xF0, 0xF0, 0xF0, 0xF0, 0xF0,                         /* 20-27 */
    0xF0, 0xF0, 0xF0, 0xF0, 0xF0, 0xF0, 0xF0, 0xFF,                         /* 28-2F */
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,                         /* 30-37 */
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,                         /* 38-3F */
};

const C64VicChip c64_vic_6569 = { "6569", 312, 63, 0x194, 0x1F8, 0, 16, 272, 0x1F0 };
const C64VicChip c64_vic_6567r8 = { "6567R8", 263, 65, 0x19C, 0x200, 63, 41, 235, 0x1F8 };

/* ---- Memory ---------------------------------------------------------------------- */

/* A byte of the VIC-II's 16 KB: the characters' ROM at 1000h-1FFFh of banks 0 and 2; in
 * Ultimax the cartridge's ROMH at 3000h-3FFFh instead. */
static uint8_t memory(const C64Vic *v, unsigned address)
{
    address &= 0x3FFFu;
    if (v->ultimax != NULL) {
        return (address & 0x3000u) == 0x3000u ? v->ultimax[address & 0x1FFFu]
                                              : v->ram[v->bank | address];
    }
    if ((v->bank & 0x4000u) == 0 && (address & 0x3000u) == 0x1000u) {
        return v->chargen[address & 0x0FFFu];
    }
    return v->ram[v->bank | address];
}

/* A φ1 read: what the data bus keeps. */
static uint8_t fetch(C64Vic *v, unsigned address)
{
    v->bus = memory(v, address);
    return v->bus;
}

static unsigned matrix_base(const C64Vic *v)
{
    return (unsigned)(v->reg[REG_MEMORY] & 0xF0u) << 6;
}

/* ---- Cycles ---------------------------------------------------------------------- */

/* A cycle's number moved by the chip's extra cycles (the sprites' rules of 55-58). */
static unsigned late(const C64VicChip *chip, unsigned cycle)
{
    return cycle + chip->cycles - 63u;
}

/* The tables of each cycle (C64Vic.x_of ... rules). Sprite n's pointer is read in cycle
 * cycles - 5 + 2n (past the line's end, the next's), its last data in the cycle after; its BA
 * from three cycles before the pointer through that. */
static void make_tables(C64Vic *v)
{
    const C64VicChip *chip = v->chip;
    unsigned c, n, k;
    for (c = 1; c <= chip->cycles; c++) {
        unsigned x = chip->first_x + 8u * (c - 1u)
                     - (chip->repeat != 0 && c >= chip->repeat ? 8u : 0u);
        v->x_of[c] = (uint16_t)(x % chip->x_wrap);
        v->p_sprite[c] = v->s_sprite[c] = -1;
        v->ba_sprites[c] = 0;
        v->rules[c] = 0;
    }
    for (n = 0; n < C64_VIC_SPRITES; n++) {
        unsigned p = (chip->cycles - 5u + 2u * n - 1u) % chip->cycles + 1u;
        v->p_sprite[p] = (int8_t)n;
        v->s_sprite[p % chip->cycles + 1u] = (int8_t)n;
        for (k = 0; k < 5u; k++) {
            unsigned at = (p - 1u + chip->cycles * 2u - 3u + k) % chip->cycles + 1u;
            v->ba_sprites[at] |= (uint8_t)(1u << n);
        }
    }
    v->rules[late(chip, 55)] |= RULE_55;
    v->rules[late(chip, 56)] |= RULE_56;
    v->rules[late(chip, 58)] |= RULE_58;
    v->rules[15] |= RULE_15;
    v->rules[16] |= RULE_16;
}

/* The sprites' rules of cycle `rules` (Bauer's 3.8.1). */
static void sprites_rules(C64Vic *v, unsigned rules)
{
    unsigned n;
    uint8_t raster = (uint8_t)v->line, expand = v->reg[REG_Y_EXPAND];
    for (n = 0; n < C64_VIC_SPRITES; n++) {
        C64VicSprite *s = &v->sprite[n];
        uint8_t bit = (uint8_t)(1u << n);
        bool y_match = v->reg[2u * n + 1u] == raster;
        if ((expand & bit) == 0) {
            s->expand = true;                                  /* rule 1 */
        } else if ((rules & RULE_55) != 0) {
            s->expand = !s->expand;                            /* rule 2 */
        }
        if ((rules & (RULE_55 | RULE_56)) != 0 && (v->reg[REG_ENABLE] & bit) != 0 && y_match
            && (v->dma & bit) == 0) {
            v->dma |= bit;                                     /* rule 3 */
            s->mcbase = 0;
            if ((expand & bit) != 0) {
                s->expand = false;
            }
        }
        if ((rules & RULE_58) != 0) {
            s->mc = s->mcbase;                                 /* rule 4 */
            if ((v->dma & bit) != 0 && y_match) {
                s->display = true;
            }
        }
        if ((rules & RULE_15) != 0 && s->expand) {
            s->mcbase = (uint8_t)(s->mcbase + 2u);             /* rule 7 */
        }
        if ((rules & RULE_16) != 0) {
            if (s->expand) {
                s->mcbase = (uint8_t)(s->mcbase + 1u);         /* rule 8 */
            }
            if (s->mcbase == 63u) {
                v->dma &= (uint8_t)~bit;
                s->display = false;
            }
        }
    }
}

/* The cycle's control: the raster, the badline, the counters, the sprites' rules, BA. */
static void control(C64Vic *v)
{
    unsigned c = v->cycle;
    unsigned compare = v->reg[REG_RASTER] | (unsigned)(v->reg[REG_CTRL1] & CTRL1_RST8) << 1;
    if (c == (v->line == 0 ? 2u : 1u) && v->line == compare) {
        v->irq |= C64_VIC_IRQ_RASTER;
    }
    if (c == 1u) {
        if (v->line == FIRST_BADLINE) {
            v->den_seen = false;
        }
        if (v->line == 0) {
            v->vcbase = 0;
            v->refresh = 0xFF;
        }
        v->badline_from = 0;
    }
    if (v->line == FIRST_BADLINE && (v->reg[REG_CTRL1] & CTRL1_DEN) != 0) {
        v->den_seen = true;
    }
    v->badline = v->line >= FIRST_BADLINE && v->line <= LAST_BADLINE
                 && (v->line & 7u) == (v->reg[REG_CTRL1] & CTRL1_YSCROLL) && v->den_seen;
    if (v->badline) {
        v->display = true;
        if (v->badline_from == 0) {
            v->badline_from = c < BA_FROM ? BA_FROM : c;
        }
    }
    if (v->rules[c] != 0) {
        sprites_rules(v, v->rules[c]);
    }
    if (c == 14u) {
        v->vc = v->vcbase;
        v->vmli = 0;
        if (v->badline) {
            v->rc = 0;
        }
    }
    if ((v->rules[c] & RULE_58) != 0) {
        if (v->rc == 7u) {
            v->vcbase = v->vc;
            if (!v->badline) {
                v->display = false;
            }
        }
        if (v->display) {
            v->rc = (v->rc + 1u) & 7u;
        }
    }
    v->ba = (v->badline && c >= BA_FROM && c <= BA_TO) || (v->dma & v->ba_sprites[c]) != 0;
    if (c == v->chip->cycles) {
        unsigned top = (v->reg[REG_CTRL1] & CTRL1_RSEL) != 0 ? 51u : 55u;
        unsigned bottom = (v->reg[REG_CTRL1] & CTRL1_RSEL) != 0 ? 251u : 247u;
        if (v->line == bottom) {
            v->vertical_border = true;
        } else if (v->line == top && (v->reg[REG_CTRL1] & CTRL1_DEN) != 0) {
            v->vertical_border = false;
        }
    }
}

/* The g-access of column `col` (cycle 16 + col). */
static void g_access(C64Vic *v, unsigned col)
{
    uint8_t ctrl = v->reg[REG_CTRL1];
    unsigned address;
    if (!v->display) {
        v->gfx[col] = fetch(v, (ctrl & CTRL1_ECM) != 0 ? 0x39FFu : 0x3FFFu);
        v->gchar[col] = 0;
        v->gcolor[col] = 0;
        return;
    }
    v->gchar[col] = v->matrix[v->vmli];
    v->gcolor[col] = v->colors[v->vmli];
    if ((ctrl & CTRL1_BMM) != 0) {
        address = (unsigned)(v->reg[REG_MEMORY] & 0x08u) << 10 | (v->vc & 0x3FFu) << 3 | v->rc;
    } else {
        unsigned code = (ctrl & CTRL1_ECM) != 0 ? v->gchar[col] & 0x3Fu : v->gchar[col];
        address = (unsigned)(v->reg[REG_MEMORY] & 0x0Eu) << 10 | code << 3 | v->rc;
    }
    if ((ctrl & CTRL1_ECM) != 0) {
        address &= 0x39FFu;
    }
    v->gfx[col] = fetch(v, address);
    v->vc = (v->vc + 1u) & 0x3FFu;
    v->vmli++;
}

/* The cycle's memory accesses, φ1 and φ2. */
static void accesses(C64Vic *v)
{
    unsigned c = v->cycle;
    bool phi1 = false;
    int n = v->p_sprite[c];
    if (n >= 0) {                                              /* p, and s in φ2 */
        C64VicSprite *s = &v->sprite[n];
        s->pointer = fetch(v, matrix_base(v) | 0x3F8u | (unsigned)n);
        phi1 = true;
        if ((v->dma & (1u << n)) != 0) {
            s->data = (uint32_t)fetch(v, (unsigned)s->pointer << 6 | s->mc) << 16;
            s->mc = (uint8_t)((s->mc + 1u) & 63u);
        }
    }
    n = v->s_sprite[c];
    if (n >= 0 && (v->dma & (1u << n)) != 0) {                 /* s in φ1 and φ2 */
        C64VicSprite *s = &v->sprite[n];
        unsigned base = (unsigned)s->pointer << 6;
        s->data |= (uint32_t)fetch(v, base | s->mc) << 8;
        s->mc = (uint8_t)((s->mc + 1u) & 63u);
        s->data |= fetch(v, base | s->mc);
        s->mc = (uint8_t)((s->mc + 1u) & 63u);
        phi1 = true;
    }
    if (!phi1 && c >= REFRESH_FROM && c < REFRESH_FROM + 5u) {
        fetch(v, 0x3F00u | v->refresh);
        v->refresh--;
        phi1 = true;
    }
    if (!phi1 && c >= G_FROM && c < G_FROM + C64_VIC_COLUMNS) {
        g_access(v, c - G_FROM);
        phi1 = true;
    }
    if (!phi1) {
        fetch(v, 0x3FFFu);
    }
    /* φ2: the matrix, after φ1's g-access moved VC and VMLI on */
    if (v->badline && c >= C_FROM && c < C_FROM + C64_VIC_COLUMNS) {
        if (c < v->badline_from + 3u) {   /* BA not low three cycles yet: the CPU's $FF */
            v->matrix[v->vmli] = 0xFF;
            v->colors[v->vmli] = 0x0F;
        } else {
            unsigned vc = v->vc & 0x3FFu;
            v->matrix[v->vmli] = memory(v, matrix_base(v) | vc);
            v->colors[v->vmli] = (uint8_t)(v->color[vc] & 0x0Fu);
        }
    }
}

/* ---- Pixels ---------------------------------------------------------------------- */

/* What a cycle's pixels read of the registers, taken once a cycle. */
typedef struct Look {
    unsigned mode;               /* ECM, BMM, MCM */
    int      origin;             /* column 0's X: 24 + XSCROLL */
    uint8_t  bg[4];
} Look;

static void look_at(const C64Vic *v, Look *look)
{
    uint8_t ctrl = v->reg[REG_CTRL1], ctrl2 = v->reg[REG_CTRL2];
    unsigned i;
    look->mode = (ctrl & (CTRL1_ECM | CTRL1_BMM)) >> 4 | (ctrl2 & CTRL2_MCM) >> 4;
    look->origin = DISPLAY_X + (int)(ctrl2 & CTRL2_XSCROLL);
    for (i = 0; i < 4u; i++) {
        look->bg[i] = (uint8_t)(v->reg[REG_BG0 + i] & 0x0Fu);
    }
}

/* The graphics' pixel at X: its color, and whether it is foreground (collisions, priority). */
static uint8_t graphics(const C64Vic *v, const Look *look, int x, bool *fg)
{
    int rel = x - look->origin;
    unsigned col, bit, pair;
    uint8_t g, ch, color;
    *fg = false;
    if (v->vertical_border || rel < 0 || rel >= (int)(8u * C64_VIC_COLUMNS)) {
        return look->bg[0];
    }
    col = (unsigned)rel >> 3;
    bit = 7u - ((unsigned)rel & 7u);
    pair = (unsigned)(6u - ((unsigned)rel & 6u));
    g = v->gfx[col];
    ch = v->gchar[col];
    color = v->gcolor[col];
    switch (look->mode) {
    case 0:                                                    /* standard text */
        *fg = ((g >> bit) & 1u) != 0;
        return *fg ? color : look->bg[0];
    case 1:                                                    /* multicolor text */
        if ((color & 0x08u) == 0) {
            *fg = ((g >> bit) & 1u) != 0;
            return *fg ? (uint8_t)(color & 7u) : look->bg[0];
        }
        pair = (g >> pair) & 3u;
        *fg = pair >= 2u;
        return pair == 3u ? (uint8_t)(color & 7u) : look->bg[pair];
    case 2:                                                    /* standard bitmap */
        *fg = ((g >> bit) & 1u) != 0;
        return *fg ? (uint8_t)(ch >> 4) : (uint8_t)(ch & 0x0Fu);
    case 3:                                                    /* multicolor bitmap */
        pair = (g >> pair) & 3u;
        *fg = pair >= 2u;
        return pair == 0 ? look->bg[0] : pair == 1u ? (uint8_t)(ch >> 4)
               : pair == 2u ? (uint8_t)(ch & 0x0Fu) : color;
    case 4:                                                    /* extended color text */
        *fg = ((g >> bit) & 1u) != 0;
        return *fg ? color : look->bg[ch >> 6];
    case 5:                                                    /* the invalid modes: black */
        *fg = (color & 0x08u) == 0 ? ((g >> bit) & 1u) != 0 : ((g >> pair) & 3u) >= 2u;
        return 0;
    case 7:
        *fg = ((g >> pair) & 3u) >= 2u;
        return 0;
    default:
        *fg = ((g >> bit) & 1u) != 0;
        return 0;
    }
}

/* Sprite n's pixel at X (-1: transparent), its shift going on. */
static int sprite_pixel(C64Vic *v, unsigned n, unsigned x)
{
    C64VicSprite *s = &v->sprite[n];
    uint8_t bit = (uint8_t)(1u << n);
    unsigned idx, pair;
    if ((v->shifting & bit) == 0) {
        unsigned sx = v->reg[2u * n] | ((v->reg[REG_X_MSB] & bit) != 0 ? 0x100u : 0u);
        if (!s->display || x != sx) {
            return -1;
        }
        v->shifting |= bit;
        s->pos = 0;
        s->shift = s->data;
    }
    idx = (v->reg[REG_X_EXPAND] & bit) != 0 ? (unsigned)s->pos >> 1 : (unsigned)s->pos;
    if (idx >= 24u) {
        v->shifting &= (uint8_t)~bit;
        s->pos = -1;
        return -1;
    }
    s->pos++;
    if ((v->reg[REG_MULTI] & bit) != 0) {
        pair = (s->shift >> (22u - (idx & ~1u))) & 3u;
        return pair == 0 ? -1 : pair == 1u ? v->reg[REG_SPRITE_M0] & 0x0F
               : pair == 2u ? v->reg[REG_SPRITE0 + n] & 0x0F : v->reg[REG_SPRITE_M1] & 0x0F;
    }
    return ((s->shift >> (23u - idx)) & 1u) != 0 ? v->reg[REG_SPRITE0 + n] & 0x0F : -1;
}

static void collide(C64Vic *v, uint8_t *reg, uint8_t bits, uint8_t flag)
{
    if (*reg == 0) {
        v->irq |= flag;
    }
    *reg |= bits;
}

/* The sprites' pixel at X over the graphics' `color` (foreground `fg`), their collisions. */
static uint8_t sprites_over(C64Vic *v, unsigned x, uint8_t color, bool fg)
{
    uint8_t hit = 0, busy = (uint8_t)(v->dma | v->shifting);
    int shown = -1;
    unsigned owner = 0, n;
    for (n = 0; busy != 0; n++, busy >>= 1) {
        int p;
        if ((busy & 1u) == 0) {
            continue;
        }
        p = sprite_pixel(v, n, x);
        if (p >= 0) {
            hit |= (uint8_t)(1u << n);
            if (shown < 0) {
                shown = p;
                owner = n;
            }
        }
    }
    if ((hit & (hit - 1u)) != 0) {
        collide(v, &v->collide_ss, hit, C64_VIC_IRQ_MMC);
    }
    if (hit != 0 && fg) {
        collide(v, &v->collide_sd, hit, C64_VIC_IRQ_MBC);
    }
    return shown >= 0 && !(fg && (v->reg[REG_PRIORITY] & (1u << owner)) != 0) ? (uint8_t)shown
                                                                             : color;
}

/* Whether X `at` is among the eight from `x`. */
static bool within(const C64Vic *v, unsigned at, unsigned x)
{
    unsigned d = at >= x ? at - x : at + v->chip->x_wrap - x;
    return d < 8u;
}

/* The eight pixels of cycle `cycle` of line `line`: but where a border's X or a sprite is among
 * them, with nothing to do for those not seen. */
static void draw(C64Vic *v, unsigned line, unsigned cycle)
{
    const C64VicChip *chip = v->chip;
    unsigned row = (line + chip->lines - chip->top) % chip->lines, k;
    bool csel = (v->reg[REG_CTRL2] & CTRL2_CSEL) != 0;
    bool sprites = (v->dma | v->shifting) != 0;
    unsigned left = csel ? 24u : 31u, right = csel ? 344u : 335u;
    unsigned top = (v->reg[REG_CTRL1] & CTRL1_RSEL) != 0 ? 51u : 55u;
    unsigned bottom = (v->reg[REG_CTRL1] & CTRL1_RSEL) != 0 ? 251u : 247u;
    uint8_t border = (uint8_t)(v->reg[REG_BORDER] & 0x0Fu);
    uint8_t *out = row < chip->picture_lines ? v->frame + row * C64_PICTURE_WIDTH : NULL;
    unsigned x = v->x_of[cycle];
    unsigned column = (x + chip->x_wrap - chip->left) % chip->x_wrap;   /* the picture's */
    Look look;
    look_at(v, &look);
    if (!sprites && !within(v, left, x) && !within(v, right, x)) {   /* nothing changes */
        if (out == NULL) {
            return;
        }
        for (k = 0; k < 8u; k++, x++, column++) {
            bool fg;
            if (x >= chip->x_wrap) {
                x -= chip->x_wrap;
            }
            if (column >= chip->x_wrap) {
                column -= chip->x_wrap;
            }
            if (column < C64_PICTURE_WIDTH) {
                out[column] = v->main_border ? border : graphics(v, &look, (int)x, &fg);
            }
        }
        return;
    }
    for (k = 0; k < 8u; k++, x++, column++) {
        bool fg;
        uint8_t color;
        if (x >= chip->x_wrap) {
            x -= chip->x_wrap;
        }
        if (column >= chip->x_wrap) {
            column -= chip->x_wrap;
        }
        if (x == right) {
            v->main_border = true;
        } else if (x == left) {
            if (line == bottom) {
                v->vertical_border = true;
            } else if (line == top && (v->reg[REG_CTRL1] & CTRL1_DEN) != 0) {
                v->vertical_border = false;
            }
            if (!v->vertical_border) {
                v->main_border = false;
            }
        }
        if (sprites) {                                         /* collisions: every pixel */
            color = graphics(v, &look, (int)x, &fg);
            color = sprites_over(v, x, color, fg);
        } else {
            color = v->main_border ? border : graphics(v, &look, (int)x, &fg);
        }
        if (v->main_border) {
            color = border;
        }
        if (out != NULL && column < C64_PICTURE_WIDTH) {
            out[column] = color;
        }
    }
}

/* ---- Running --------------------------------------------------------------------- */

static void step(C64Vic *v)
{
    const C64VicChip *chip = v->chip;
    unsigned prev_line = v->line, prev_cycle = v->cycle - 1u;
    control(v);
    if (v->draw) {
        accesses(v);
        if (prev_cycle == 0) {
            prev_cycle = chip->cycles;
            prev_line = (v->line + chip->lines - 1u) % chip->lines;
        }
        draw(v, prev_line, prev_cycle);
    } else {
        /* Run ahead: the counters the control needs, no memory. */
        if (v->display && v->cycle >= G_FROM && v->cycle < G_FROM + C64_VIC_COLUMNS) {
            v->vc = (v->vc + 1u) & 0x3FFu;
            v->vmli++;
        }
    }
    v->now++;
    if (++v->cycle > chip->cycles) {
        v->cycle = 1;
        if (++v->line == chip->lines) {
            v->line = 0;
        }
        if (v->draw && v->line == (unsigned)(chip->top + chip->picture_lines) % chip->lines) {
            uint8_t *t = v->picture;
            v->picture = v->frame;
            v->frame = t;
            v->pictures++;
            v->picture_at = v->now;
        }
    }
}

void c64_vic_run(C64Vic *v, EmuTime until)
{
    while (v->now < until) {
        step(v);
    }
}

bool c64_vic_init(C64Vic *v, const C64VicChip *chip, const uint8_t *ram,
                  const uint8_t *chargen, const uint8_t *color)
{
    size_t size = C64_PICTURE_WIDTH * C64_PICTURE_LINES;
    memset(v, 0, sizeof *v);
    v->chip = chip;
    v->ram = ram;
    v->chargen = chargen;
    v->color = color;
    v->draw = true;
    v->frame = (uint8_t *)core_alloc_zero(size);
    v->picture = (uint8_t *)core_alloc_zero(size);
    if (v->frame == NULL || v->picture == NULL) {
        c64_vic_fini(v);
        return false;
    }
    make_tables(v);
    c64_vic_reset(v, 0);
    return true;
}

void c64_vic_fini(C64Vic *v)
{
    core_free(v->frame);
    core_free(v->picture);
    v->frame = v->picture = NULL;
}

void c64_vic_reset(C64Vic *v, EmuTime now)
{
    unsigned n;
    memset(v->reg, 0, sizeof v->reg);
    v->now = now;
    v->line = 0;
    v->cycle = 1;
    v->den_seen = v->badline = v->display = v->ba = false;
    v->vc = v->vcbase = v->rc = v->vmli = 0;
    v->irq = 0;
    v->collide_ss = v->collide_sd = 0;
    v->dma = v->shifting = 0;
    v->main_border = v->vertical_border = true;
    for (n = 0; n < C64_VIC_SPRITES; n++) {
        memset(&v->sprite[n], 0, sizeof v->sprite[n]);
        v->sprite[n].pos = -1;
        v->sprite[n].expand = true;
    }
}

void c64_vic_set_bank(C64Vic *v, uint16_t base)
{
    v->bank = base;
}

uint8_t c64_vic_peek(const C64Vic *v, unsigned reg)
{
    reg &= 0x3Fu;
    switch (reg) {
    case REG_CTRL1: {
        unsigned raster = v->cycle == 1u && v->line == 0 ? v->chip->lines - 1u : v->line;
        return (uint8_t)((v->reg[reg] & 0x7Fu) | (raster & 0x100u) >> 1);
    }
    case REG_RASTER:
        return (uint8_t)(v->cycle == 1u && v->line == 0 ? v->chip->lines - 1u : v->line);
    case REG_IRQ:
        return (uint8_t)(v->irq | UNUSED_BITS[reg] | (c64_vic_irq(v) ? 0x80u : 0u));
    case REG_SS:
        return v->collide_ss;
    case REG_SD:
        return v->collide_sd;
    default:
        return (uint8_t)(v->reg[reg] | UNUSED_BITS[reg]);
    }
}

uint8_t c64_vic_read(C64Vic *v, unsigned reg)
{
    uint8_t value = c64_vic_peek(v, reg);
    reg &= 0x3Fu;
    if (reg == REG_SS) {
        v->collide_ss = 0;
    } else if (reg == REG_SD) {
        v->collide_sd = 0;
    }
    return value;
}

void c64_vic_write(C64Vic *v, unsigned reg, uint8_t value)
{
    unsigned before, after, raster;
    reg &= 0x3Fu;
    if (reg == REG_IRQ) {
        v->irq &= (uint8_t)~value;
        return;
    }
    if (reg >= 0x2Fu) {
        return;
    }
    before = v->reg[REG_RASTER] | (unsigned)(v->reg[REG_CTRL1] & CTRL1_RST8) << 1;
    v->reg[reg] = value;
    after = v->reg[REG_RASTER] | (unsigned)(v->reg[REG_CTRL1] & CTRL1_RST8) << 1;
    raster = v->cycle == 1u && v->line == 0 ? v->chip->lines - 1u : v->line;
    if (after != before && after == raster) {   /* the compare met as it is written */
        v->irq |= C64_VIC_IRQ_RASTER;
    }
}

/* The next badline's BA without sprites: the first line from now whose low bits are YSCROLL
 * with DEN seen in line 30h (as DEN is now, for a line 30h to come), at its cycle 12. */
static EmuTime next_badline(const C64Vic *v, unsigned horizon)
{
    const C64VicChip *chip = v->chip;
    unsigned yscroll = v->reg[REG_CTRL1] & CTRL1_YSCROLL, i;
    bool den = (v->reg[REG_CTRL1] & CTRL1_DEN) != 0;
    long ahead = -(long)v->cycle;
    for (i = 0; i <= chip->lines; i++, ahead += chip->cycles) {
        unsigned line = (v->line + i) % chip->lines;
        bool seen = i == 0 || (v->line >= FIRST_BADLINE && v->line + i <= LAST_BADLINE)
                        ? v->den_seen || (line == FIRST_BADLINE && den)
                        : den;
        long at;
        if (line < FIRST_BADLINE || line > LAST_BADLINE || (line & 7u) != yscroll || !seen) {
            continue;
        }
        at = ahead + (long)BA_FROM;
        if (i == 0 && v->cycle > BA_TO) {
            continue;                                         /* this line's is past */
        }
        if (at < 0) {
            at = 0;                                           /* low now */
        }
        return (EmuTime)at <= horizon ? v->now + (EmuTime)at : v->now + horizon;
    }
    return v->now + horizon;
}

EmuTime c64_vic_next_ba(const C64Vic *v, unsigned horizon)
{
    C64Vic ahead;
    unsigned i;
    if (v->dma == 0 && v->reg[REG_ENABLE] == 0) {
        return next_badline(v, horizon);
    }
    ahead = *v;
    ahead.draw = false;
    for (i = 0; i < horizon; i++) {
        EmuTime at = ahead.now;
        step(&ahead);
        if (ahead.ba) {
            return at;
        }
    }
    return v->now + horizon;
}

EmuTime c64_vic_raster_at(const C64Vic *v)
{
    const C64VicChip *chip = v->chip;
    unsigned compare = v->reg[REG_RASTER] | (unsigned)(v->reg[REG_CTRL1] & CTRL1_RST8) << 1;
    long cycles = chip->cycles, frame = (long)chip->lines * cycles, delta;
    if (compare >= chip->lines) {
        return EMU_TIME_NEVER;
    }
    delta = ((long)compare - (long)v->line) * cycles + (long)(compare == 0 ? 2 : 1)
            - (long)v->cycle;
    while (delta < 0) {
        delta += frame;
    }
    return v->now + (EmuTime)delta;
}
