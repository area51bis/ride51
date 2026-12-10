/*
 * emu/nes/nes_color.c - The PPU's colors, computed (18 §4, D-005).
 *
 * The PPU makes its video as a square wave: for color cccc (1-12) it is at
 * the high level of its luma ll for 6 of the 12 phases of the color
 * subcarrier, the low level for the other 6, the phases shifted by the
 * hue; color 0 is the high level only, 13-15 the low level only (14 and
 * 15 at luma 1: black). An emphasis bit attenuates the signal in the
 * phases of its color (red 12, green 4, blue 8). The levels are the
 * 2C02G's measured ones (NESdev's NTSC video page), black and white
 * normalized to 0 and 1.
 *
 * A TV decodes it: luma the average over the 12 phases, the color
 * components U and V the signal against the subcarrier's cosine and sine
 * (the burst, color 8's phase, at 180 degrees), then YUV to RGB. A PAL
 * chip's colors are the same wave a hue apart (its decoder's phase
 * alternation cancels the rest).
 */
#include "emu/nes/nes_ppu.h"

#include <math.h>

#define PHASES       12
#define ATTENUATION  0.746
#define BLACK        0.312
#define WHITE        1.100
#define BURST_OFFSET 15.0       /* degrees: color 8's wave centered on the burst's 180 */

static const double LOW[4] = { 0.228, 0.312, 0.552, 0.880 };
static const double HIGH[4] = { 0.616, 0.840, 1.100, 1.100 };

/* The emphasis bits' colors (bit 0 red, 1 green, 2 blue). */
static const unsigned EMPHASIS_COLOR[3] = { 12, 4, 8 };

static bool in_phase(unsigned color, unsigned phase)
{
    return (color + phase) % PHASES < PHASES / 2;
}

/* The signal of a 9-bit color at `phase`, normalized. */
static double signal_at(unsigned color9, unsigned phase)
{
    unsigned color = color9 & 0x0Fu, level = (color9 >> 4) & 3u, emphasis = color9 >> 6, i;
    double low, high, s;
    if (color > 13) {
        level = 1;
    }
    low = LOW[level];
    high = HIGH[level];
    if (color == 0) {
        low = high;
    }
    if (color > 12) {
        high = low;
    }
    s = in_phase(color, phase) ? high : low;
    for (i = 0; i < 3; i++) {
        if (((emphasis >> i) & 1u) && in_phase(EMPHASIS_COLOR[i], phase)) {
            s *= ATTENUATION;
            break;
        }
    }
    return (s - BLACK) / (WHITE - BLACK);
}

static unsigned channel(double value)
{
    value = value < 0.0 ? 0.0 : value > 1.0 ? 1.0 : value;
    return (unsigned)(value * 255.0 + 0.5);
}

void nes_color_table(const NesPpuChip *chip, uint32_t rgb[NES_COLORS])
{
    const double pi = 3.14159265358979323846;
    double offset = (BURST_OFFSET + chip->hue) * pi / 180.0;
    unsigned color, phase;
    for (color = 0; color < NES_COLORS; color++) {
        double y = 0.0, u = 0.0, v = 0.0;
        for (phase = 0; phase < PHASES; phase++) {
            double s = signal_at(color, phase), angle = offset - 2.0 * pi * phase / PHASES;
            y += s;
            u += s * cos(angle);
            v += s * sin(angle);
        }
        y /= PHASES;
        u *= 2.0 / PHASES;
        v *= 2.0 / PHASES;
        rgb[color] = (uint32_t)channel(y + 1.140 * v) << 16 |
                     (uint32_t)channel(y - 0.395 * u - 0.581 * v) << 8 |
                     (uint32_t)channel(y + 2.032 * u);
    }
}
