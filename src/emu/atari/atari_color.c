/*
 * emu/atari/atari_color.c - GTIA's colors (see atari_color.h).
 */
#include "emu/atari/atari_color.h"

#include <math.h>

#define CHROMA   0.22      /* the chroma's amplitude, luma 0-1 */
#define NTSC_STEP 25.7     /* degrees between NTSC's hues */
#define PI        3.14159265358979323846

/* PAL's hues 1-15: their angle in U-V, degrees. */
static const double PAL_ANGLE[15] = {
    135.0, 112.5, 90.0, 67.5, 45.0, 22.5, 337.5, 315.0, 292.5, 270.0, 225.0, 202.5, 180.0,
    157.5, 135.0,
};

static unsigned channel(double v)
{
    v = v < 0.0 ? 0.0 : v > 1.0 ? 1.0 : v;
    return (unsigned)(v * 255.0 + 0.5);
}

void atari_color_palette(bool pal, uint32_t palette[ATARI_COLORS])
{
    unsigned color;
    for (color = 0; color < ATARI_COLORS; color++) {
        unsigned hue = color >> 4;
        double y = (double)(color & 15u) / 15.0, u = 0.0, v = 0.0;
        if (hue != 0) {
            double angle = pal ? PAL_ANGLE[hue - 1u] : 180.0 - hue * NTSC_STEP;
            u = CHROMA * cos(angle * PI / 180.0);
            v = CHROMA * sin(angle * PI / 180.0);
        }
        palette[color] = (uint32_t)channel(y + 1.140 * v) << 16
                         | (uint32_t)channel(y - 0.395 * u - 0.581 * v) << 8
                         | (uint32_t)channel(y + 2.032 * u);
    }
}
