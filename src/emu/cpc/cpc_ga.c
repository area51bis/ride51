/*
 * emu/cpc/cpc_ga.c - The Gate Array (see cpc_ga.h).
 */
#include "emu/cpc/cpc_ga.h"

#include <string.h>

/* The guns' levels of each hardware color: 0, 1 (50%) or 2 (100%), as
 * red, green, blue (the CPC 6128 manual's table by hardware number). */
static const uint8_t LEVELS[CPC_COLORS][3] = {
    { 1, 1, 1 }, { 1, 1, 1 }, { 0, 2, 1 }, { 2, 2, 1 },   /* 40h-43h */
    { 0, 0, 1 }, { 2, 0, 1 }, { 0, 1, 1 }, { 2, 1, 1 },   /* 44h-47h */
    { 2, 0, 1 }, { 2, 2, 1 }, { 2, 2, 0 }, { 2, 2, 2 },   /* 48h-4Bh */
    { 2, 0, 0 }, { 2, 0, 2 }, { 2, 1, 0 }, { 2, 1, 2 },   /* 4Ch-4Fh */
    { 0, 0, 1 }, { 0, 2, 1 }, { 0, 2, 0 }, { 0, 2, 2 },   /* 50h-53h */
    { 0, 0, 0 }, { 0, 0, 2 }, { 0, 1, 0 }, { 0, 1, 2 },   /* 54h-57h */
    { 1, 0, 1 }, { 1, 2, 1 }, { 1, 2, 0 }, { 1, 2, 2 },   /* 58h-5Bh */
    { 1, 0, 0 }, { 1, 0, 2 }, { 1, 1, 0 }, { 1, 1, 2 },   /* 5Ch-5Fh */
};

static const uint8_t GUN[3] = { 0x00, 0x80, 0xFF };

void cpc_ga_reset(CpcGa *ga)
{
    memset(ga, 0, sizeof *ga);
}

CpcGaFunction cpc_ga_write(CpcGa *ga, uint8_t value)
{
    CpcGaFunction function = (CpcGaFunction)(value >> 6);
    switch (function) {
    case CPC_GA_PEN:
        ga->pen = (value & 0x10u) ? CPC_GA_BORDER : (uint8_t)(value & 0x0Fu);
        break;
    case CPC_GA_INK:
        ga->ink[ga->pen] = (uint8_t)(value & 0x1Fu);
        break;
    case CPC_GA_MODE:
        ga->mode_register = (uint8_t)(value & 0x0Fu);
        if (value & CPC_GA_CLEAR_INT) {
            ga->counter = 0;
            ga->interrupt = false;
        }
        break;
    case CPC_GA_RAM:
        break;
    }
    return function;
}

/* The interrupt counter at a HSYNC's end. */
static void interrupt_count(CpcGa *ga)
{
    if (++ga->counter >= 52u) {
        ga->counter = 0;
        ga->interrupt = true;
    }
    if (ga->vsync_wait != 0 && --ga->vsync_wait == 0) {
        if (ga->counter >= 32u) {
            ga->interrupt = true;
        }
        ga->counter = 0;
    }
}

/* Pixels `from` to the µs's end. */
static uint16_t from_pixel(unsigned from)
{
    return (uint16_t)(0xFFFFu << from);
}

/* The mode register's mode taken (9.3.4: from a HSYNC's 3rd µs to its end; a HSYNC of 2 µs
 * takes it as it ends, one of 1 µs never). */
static void take_mode(CpcGa *ga)
{
    ga->mode = (uint8_t)(ga->mode_register & 3u);
}

/* The CRTC's HSYNC ended: the C-HSYNC, the black, the VSYNC's count. */
static void hsync_end(CpcGa *ga, bool vsync, const CpcGaSyncs *syncs, uint16_t *off)
{
    if (ga->h06 >= 1u) {
        take_mode(ga);
    }
    interrupt_count(ga);
    ga->c_hsync = false;
    ga->blank_h = false;
    *off |= from_pixel(syncs->hsync_off);
    if (!ga->vsync_on) {
        return;
    }
    ga->v26++;
    if (ga->v26 == 2) {
        ga->c_vsync = !syncs->asic_vsync || vsync;
    } else if (ga->v26 == 6) {
        ga->c_vsync = false;
    } else if (ga->v26 == 26) {
        ga->blank_v = false;
        ga->vsync_on = false;
    }
}

void cpc_ga_character(CpcGa *ga, bool hsync, bool vsync, const CpcGaSyncs *syncs)
{
    bool h_before = ga->blank_h, v_before = ga->blank_v;
    uint16_t h_on = 0, v_on = 0, off = 0, h, v;
    if (vsync && !ga->vsync) {
        ga->v26 = 0;
        ga->vsync_on = true;
        ga->blank_v = true;
        ga->vsync_wait = 2;
        v_on = from_pixel(syncs->vsync_on);
    }
    if (syncs->asic_vsync && !vsync) {
        ga->c_vsync = false;
    }
    if (hsync && !ga->hsync) {
        ga->h06 = 0;
        ga->blank_h = true;
        h_on = from_pixel(syncs->hsync_on);
    } else if (hsync) {
        if (ga->h06 < 0xFFu) {
            ga->h06++;
        }
        if (ga->h06 >= 2u) {
            take_mode(ga);
        }
        if (ga->h06 == 2) {
            ga->c_hsync = true;
        } else if (ga->h06 == 6) {
            ga->c_hsync = false;
        }
    } else if (ga->hsync) {
        hsync_end(ga, vsync, syncs, &off);
    }
    /* the black of each sync through the µs: as it was, from where it started, to where it ended */
    h = (uint16_t)((h_before ? 0xFFFFu : h_on) & (ga->blank_h ? 0xFFFFu : (uint16_t)~off));
    v = (uint16_t)((v_before ? 0xFFFFu : v_on) & (ga->blank_v ? 0xFFFFu : (uint16_t)~off));
    ga->blank_mask = (uint16_t)(h | v);
    ga->hsync = hsync;
    ga->vsync = vsync;
}

void cpc_ga_acknowledge(CpcGa *ga)
{
    ga->counter &= 0x1Fu;
    ga->interrupt = false;
}

#define BIT(b, n) (((unsigned)(b) >> (n)) & 1u)

static unsigned mode0_pen(uint8_t b, unsigned pixel)
{
    return pixel == 0 ? BIT(b, 7) | BIT(b, 3) << 1 | BIT(b, 5) << 2 | BIT(b, 1) << 3
                      : BIT(b, 6) | BIT(b, 2) << 1 | BIT(b, 4) << 2 | BIT(b, 0) << 3;
}

unsigned cpc_ga_pens(unsigned mode, uint8_t b, uint8_t pens[8])
{
    unsigned i;
    switch (mode & 3u) {
    case 0:
    case 3: {
        unsigned mask = (mode & 3u) == 0 ? 0x0Fu : 0x03u;
        pens[0] = (uint8_t)(mode0_pen(b, 0) & mask);
        pens[1] = (uint8_t)(mode0_pen(b, 1) & mask);
        return 2;
    }
    case 1:
        for (i = 0; i < 4; i++) {
            pens[i] = (uint8_t)(BIT(b, 7 - i) | BIT(b, 3 - i) << 1);
        }
        return 4;
    default:
        for (i = 0; i < 8; i++) {
            pens[i] = (uint8_t)BIT(b, 7 - i);
        }
        return 8;
    }
}

static void draw_byte(const CpcGa *ga, uint8_t *out, uint8_t b)
{
    uint8_t pens[8];
    unsigned count = cpc_ga_pens(ga->mode, b, pens), width = 8u / count, i;
    for (i = 0; i < count; i++) {
        memset(out + i * width, ga->ink[pens[i]], width);
    }
}

void cpc_ga_draw(const CpcGa *ga, uint8_t *pixels, uint8_t first, uint8_t second)
{
    draw_byte(ga, pixels, first);
    draw_byte(ga, pixels + 8, second);
}

void cpc_ga_fill(uint8_t *pixels, uint8_t color)
{
    memset(pixels, color, 16);
}

const uint8_t cpc_firmware_colors[27] = {
    0x14, 0x04, 0x15, 0x1C, 0x18, 0x1D, 0x0C, 0x05, 0x0D, 0x16, 0x06, 0x17, 0x1E, 0x00,
    0x1F, 0x0E, 0x07, 0x0F, 0x12, 0x02, 0x13, 0x1A, 0x19, 0x1B, 0x0A, 0x03, 0x0B
};

uint32_t cpc_color_rgb(unsigned color)
{
    const uint8_t *l = LEVELS[color % CPC_COLORS];
    return (uint32_t)GUN[l[0]] << 16 | (uint32_t)GUN[l[1]] << 8 | GUN[l[2]];
}

uint32_t cpc_color_green(unsigned color)
{
    const uint8_t *l = LEVELS[color % CPC_COLORS];
    /* the luminance, 0.30 R + 0.59 G + 0.11 B, of levels 0-2 */
    unsigned y = (30u * l[0] + 59u * l[1] + 11u * l[2]) * 255u / 200u;
    return (uint32_t)y << 8;
}
