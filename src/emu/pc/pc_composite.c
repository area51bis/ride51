/*
 * emu/pc/pc_composite.c - The CGA's composite signal and its decoding.
 */
#include "emu/pc/pc_composite.h"

#include "core/assert.h"

#include <math.h>
#include <string.h>

/* Each RGB color's chroma at the carrier's four phases (reenigne's
 * measurements: black and white flat, color 6 the burst's phase). */
static const uint8_t CHROMA[8][4] = {
    { 2, 2, 2, 2 },         { 111, 250, 118, 4 }, { 33, 1, 210, 254 }, { 3, 107, 249, 117 },
    { 248, 117, 4, 98 },    { 205, 253, 32, 1 },  { 118, 4, 88, 249 }, { 251, 252, 252, 252 },
};

/* A luma input off and on, in the same units. */
#define LUMA_OFF 77.175381
#define LUMA_ON  174.228438

#define PI 3.14159265358979323846

/* The new card's chroma is weaker beside its luma: a set's color control
 * turned up half again (as reenigne's decoder does for it). */
#define NEW_SATURATION 1.5

static double luma(unsigned color, unsigned bit)
{
    return (color & bit) ? LUMA_ON : LUMA_OFF;
}

/* The signal of `color` at carrier phase `p`: the old card adds the
 * intensity to the chroma; the new one weighs chroma, I, R, G and B. */
static double signal(unsigned color, unsigned p, bool new_cga)
{
    double chroma = CHROMA[color & 7][p];
    if (!new_cga) {
        return chroma + luma(color, 8);
    }
    return chroma * (0.29 / 0.72) + luma(color, 8) * (0.32 / 0.28) +
           luma(color, 4) * (0.10 / 0.28) + luma(color, 2) * (0.22 / 0.28) +
           luma(color, 1) * (0.07 / 0.28);
}

static double mean(unsigned color, bool new_cga)
{
    unsigned p;
    double sum = 0;
    for (p = 0; p < 4; p++) {
        sum += signal(color, p, new_cga);
    }
    return sum / 4;
}

/* The demodulated carrier (u x cos, v x sin, summed over the taps' 8
 * weights) to R, G and B: a phase later than the burst is a hue
 * lower; the burst is at 180 degrees from U (B-Y). U = c u + s v,
 * V = s u - c v, times 2/8 and the set's saturation. */
static void chroma_matrix(double burst, double saturation, double matrix[3][2])
{
    double c = cos(PI + burst) * 0.25 * saturation, s = sin(PI + burst) * 0.25 * saturation;
    matrix[0][0] = 1.140 * s;
    matrix[0][1] = -1.140 * c;
    matrix[1][0] = -0.395 * c - 0.581 * s;
    matrix[1][1] = -0.395 * s + 0.581 * c;
    matrix[2][0] = 2.032 * c;
    matrix[2][1] = 2.032 * s;
}

static int32_t fixed(double value)
{
    return (int32_t)floor(value * 4096.0 * 255.0 + 0.5);
}

void pc_composite_init(PcComposite *cp, bool new_cga)
{
    static const int WEIGHT[5] = { 1, 2, 2, 2, 1 };   /* a carrier's cycle */
    static const int COS[4] = { 1, 0, -1, 0 }, SIN[4] = { 0, 1, 0, -1 };
    double black = mean(0, new_cga), white = mean(15, new_cga), matrix[3][2];
    unsigned k, p, color;
    chroma_matrix(atan2(signal(6, 1, new_cga) - signal(6, 3, new_cga),
                        signal(6, 0, new_cga) - signal(6, 2, new_cga)),   /* color 6's phase */
                  new_cga ? NEW_SATURATION : 1.0, matrix);
    for (k = 0; k < 5; k++) {
        for (p = 0; p < 4; p++) {
            for (color = 0; color < 16; color++) {
                double v = (signal(color, p, new_cga) - black) / (white - black) * WEIGHT[k];
                double y = v / 8, u = v * COS[p], w = v * SIN[p];
                PcCompositeTap *luma = &cp->taps[0][k][p][color];
                PcCompositeTap *full = &cp->taps[1][k][p][color];
                luma->r = luma->g = luma->b = fixed(y);
                full->r = fixed(y + matrix[0][0] * u + matrix[0][1] * w);
                full->g = fixed(y + matrix[1][0] * u + matrix[1][1] * w);
                full->b = fixed(y + matrix[2][0] * u + matrix[2][1] * w);
                luma->unused = full->unused = 0;
            }
        }
    }
}

static uint32_t clamp8(int32_t value)
{
    value >>= 12;
    return value < 0 ? 0u : value > 255 ? 255u : (uint32_t)value;
}

void pc_composite_line(PcComposite *cp, const uint8_t *dots, int count, bool burst,
                       uint32_t *out)
{
    PcCompositeTap (*taps)[4][16] = cp->taps[burst];
    uint8_t *line = cp->dots + 2;
    int n;
    if (count <= 0) {
        return;
    }
    CORE_ASSERT(count <= PC_COMPOSITE_MAX_DOTS);
    memcpy(line, dots, (size_t)count);
    line[-2] = line[-1] = dots[0];
    line[count] = line[count + 1] = dots[count - 1];
    for (n = 0; n < count; n++) {
        const PcCompositeTap *t0 = &taps[0][(n - 2) & 3][line[n - 2] & 15];
        const PcCompositeTap *t1 = &taps[1][(n - 1) & 3][line[n - 1] & 15];
        const PcCompositeTap *t2 = &taps[2][n & 3][line[n] & 15];
        const PcCompositeTap *t3 = &taps[3][(n + 1) & 3][line[n + 1] & 15];
        const PcCompositeTap *t4 = &taps[4][(n + 2) & 3][line[n + 2] & 15];
        int32_t r = t0->r + t1->r + t2->r + t3->r + t4->r;
        int32_t g = t0->g + t1->g + t2->g + t3->g + t4->g;
        int32_t b = t0->b + t1->b + t2->b + t3->b + t4->b;
        out[n] = clamp8(r) << 16 | clamp8(g) << 8 | clamp8(b);
    }
}
