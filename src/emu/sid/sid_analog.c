/*
 * emu/sid/sid_analog.c - The SID's analog side (see sid_analog.h).
 */
#include "emu/sid/sid_analog.h"

#include <math.h>
#include <string.h>

#define BOLTZMANN   1.380649e-23
#define CHARGE      1.602176634e-19
#define UT          (BOLTZMANN * (27.0 + 273.15) / CHARGE)   /* thermal voltage at 27 °C */
#define LEAK_6581   0.0075       /* an off switch's share of its bit, the DACs */
#define LEAK_8580   0.0035
#define ZERO_6581   0x380u       /* the 6581's waveform level that is silence (measured) */
#define BOARD_R     10e3         /* the C64's output: 10 kOhm into 1 nF, then 10 uF */
#define BOARD_C_LP  1e-9
#define BOARD_C_HP  10e-6
#define SETTLE      4000u        /* cycles the filter runs to settle at reset */

typedef struct Point {
    double x, y;
} Point;

/* A model's measured and designed values. */
typedef struct Chip {
    const Point *opamp;          /* the op-amp's transfer curve: input, output (V) */
    unsigned     opamp_points;
    double       vdd, vth, ucox, capacitor;
    double       voice_range, mixer_gain;
    double       mixer_ratio;    /* the mixer's feedback over an input's resistance */
    double       volume_div;     /* the volume's: register / this */
    double       two_r;          /* the DACs' 2R / R */
    bool         terminated;
    double       leak;
} Chip;

/* The 6581's op-amp, measured on a 6581R4AR 0687 14 (outputs within 0.81-10.31 V). */
static const Point OPAMP_6581[] = {
    { 0.81, 10.31 }, { 2.40, 10.31 }, { 2.60, 10.30 }, { 2.70, 10.29 }, { 2.80, 10.26 },
    { 2.90, 10.17 }, { 3.00, 10.04 }, { 3.10, 9.83 }, { 3.20, 9.58 }, { 3.30, 9.32 },
    { 3.50, 8.69 }, { 3.70, 8.00 }, { 4.00, 6.89 }, { 4.40, 5.21 }, { 4.54, 4.54 },
    { 4.60, 4.19 }, { 4.80, 3.00 }, { 4.90, 2.30 }, { 4.95, 2.03 }, { 5.00, 1.88 },
    { 5.05, 1.77 }, { 5.10, 1.69 }, { 5.20, 1.58 }, { 5.40, 1.44 }, { 5.60, 1.33 },
    { 5.80, 1.26 }, { 6.00, 1.21 }, { 6.40, 1.12 }, { 7.00, 1.02 }, { 7.50, 0.97 },
    { 8.50, 0.89 }, { 10.00, 0.81 }, { 10.31, 0.81 },
};

/* The 8580's, measured on an 8580R5 1690 25. */
static const Point OPAMP_8580[] = {
    { 1.30, 8.91 }, { 4.76, 8.91 }, { 4.77, 8.90 }, { 4.78, 8.88 }, { 4.785, 8.86 },
    { 4.79, 8.80 }, { 4.795, 8.60 }, { 4.80, 8.25 }, { 4.805, 7.50 }, { 4.81, 6.10 },
    { 4.815, 4.05 }, { 4.82, 2.27 }, { 4.825, 1.65 }, { 4.83, 1.55 }, { 4.84, 1.47 },
    { 4.85, 1.43 }, { 4.87, 1.37 }, { 4.90, 1.34 }, { 5.00, 1.30 }, { 5.10, 1.30 },
    { 8.91, 1.30 },
};

static const Chip CHIPS[2] = {
    { OPAMP_8580, sizeof OPAMP_8580 / sizeof OPAMP_8580[0], 9.0 * 1.01, 0.80, 100e-6, 22e-9,
      0.24, 1.0, 8.0 / 5.0, 16.0, 2.00, true, LEAK_8580 },
    { OPAMP_6581, sizeof OPAMP_6581 / sizeof OPAMP_6581[0], 12.0 * 1.015, 1.31, 20e-6,
      470e-12, 1.5, 1.07, 8.0 / (6.0 * 1.07), 12.0, 2.20, false, LEAK_6581 },
};

/* The 6581's filter: its VCR and snake transistors' W/L, its cutoff DAC's range (V). */
#define WL_VCR_6581   9.0
#define WL_SNAKE_6581 (1.0 / 115.0)
#define VW_ZERO_6581  7.15
#define VW_SCALE_6581 2.63
/* The 8580's: the cutoff DAC's smallest transistor's W/L, the gate's reference (V). */
#define WL_DAC_8580   0.00615
#define VREF_8580     (4.75 * 1.01)
#define VGATE_8580    1.5        /* the gate at this times the reference */

/* The combined waveforms' parameters, fitted to samples of a 6581R3 0486S and an 8580R5
 * 1088: how the distance weighs (0 exponential, 1 linear, 2 quadratic), the threshold, the top
 * bit's strength, the pulse's, the weights' falls below and above. */
typedef struct Pulldown {
    uint8_t distance;
    float   threshold, top, pulse, below, above;
} Pulldown;

static const Pulldown PULLDOWNS[2][SID_CW_COUNT] = {
    {   /* 8580 */
        { 0, 0.853578329f, 1.09615636f, 0.0f, 1.8819375f, 6.80794907f },
        { 0, 0.929835618f, 1.0f, 1.12836814f, 1.10453653f, 1.48065746f },
        { 2, 0.911938608f, 0.996440411f, 1.2278074f, 0.000117214302f, 0.18948476f },
        { 0, 0.938004673f, 1.04827631f, 1.21178246f, 0.915959001f, 1.42698038f },
        { 0, 0.95f, 1.0f, 1.15f, 1.0f, 1.45f },
    },
    {   /* 6581 */
        { 0, 0.79111582f, 1.06053483f, 0.0f, 1.97922957f, 2.67848182f },
        { 1, 0.941692829f, 1.0f, 1.80072665f, 0.033124879f, 0.232303441f },
        { 1, 1.09394681f, 1.42332006f, 3.44251633f, 0.0797301158f, 0.102444135f },
        { 1, 1.53609717f, 0.0391017497f, 1.67601228f, 1.44580793f, 1.42448807f },
        { 0, 0.96f, 1.0f, 2.5f, 1.1f, 1.2f },
    },
};

static SidAnalog g_models[2];
static bool g_built[2];

/* ---- DACs ---- */

/* Each bit's share of an R-2R ladder's output (open), the ladder solved by its nodes. */
static void ladder(const Chip *chip, unsigned bits, double *share)
{
    double g_r = 1.0, g_2r = 1.0 / chip->two_r, total = 0;
    unsigned k, i;
    for (k = 0; k < bits; k++) {
        double diag[12], upper[12], rhs[12];
        for (i = 0; i < bits; i++) {                 /* node i: its 2R, R to each side */
            diag[i] = g_2r + (i > 0 ? g_r : 0) + (i + 1 < bits ? g_r : 0)
                      + (i == 0 && chip->terminated ? g_2r : 0);
            upper[i] = -g_r;
            rhs[i] = i == k ? g_2r : 0;
        }
        for (i = 1; i < bits; i++) {                 /* the tridiagonal system, forward */
            double m = -g_r / diag[i - 1];
            diag[i] -= m * upper[i - 1];
            rhs[i] -= m * rhs[i - 1];
        }
        share[k] = rhs[bits - 1] / diag[bits - 1];   /* the last node: the output */
        total += share[k];
    }
    for (k = 0; k < bits; k++) {
        share[k] /= total;
    }
}

static double dac_output(const Chip *chip, const double *share, unsigned bits, unsigned value)
{
    double v = 0;
    unsigned i;
    for (i = 0; i < bits; i++) {
        v += (value & (1u << i)) != 0 ? share[i] : share[i] * chip->leak;
    }
    return v;
}

/* The 6581's waveform DAC through its buffers: a cubic saturation. */
static double saturate(double v)
{
    return 1.1 * v - 0.1 * 1.1 * v * v * v;
}

/* ---- Combined waveforms ---- */

static float weight(uint8_t distance, float fall, int i)
{
    switch (distance) {
    case 0: return powf(fall, (float)-i);
    case 1: return 1.0f / (1.0f + (float)i * fall);
    default: return 1.0f / (1.0f + (float)(i * i) * fall);
    }
}

/* Each 1 bit of `wave` kept if what pulls it down (the others' zeros, by distance, less the
 * pulse's strength) leaves it over the threshold. */
static uint16_t pulled(const Pulldown *p, const float *weights, unsigned wave)
{
    float bit[12];
    unsigned i, j;
    uint16_t out = 0;
    for (i = 0; i < 12u; i++) {
        bit[i] = (wave >> i & 1u) != 0 ? 1.0f : 0.0f;
    }
    bit[11] *= p->top;
    for (i = 0; i < 12u; i++) {
        float pull = 0, sum = 0;
        if (bit[i] <= 0) {
            continue;
        }
        for (j = 0; j < 12u; j++) {
            if (j != i) {
                float w = weights[(int)i - (int)j + 12];
                pull += (1.0f - bit[j]) * w;
                sum += w;
            }
        }
        if (1.0f - (pull - p->pulse) / sum > p->threshold) {
            out = (uint16_t)(out | 1u << i);
        }
    }
    return out;
}

static void build_combined(SidAnalog *a, unsigned model)
{
    unsigned cw, v;
    int i;
    for (cw = 0; cw < SID_CW_COUNT; cw++) {
        const Pulldown *p = &PULLDOWNS[model][cw];
        float weights[25];
        weights[12] = 1.0f;
        for (i = 1; i <= 12; i++) {
            weights[12 - i] = weight(p->distance, p->below, i);
            weights[12 + i] = weight(p->distance, p->above, i);
        }
        for (v = 0; v < 4096u; v++) {
            a->combined[cw][v] = pulled(p, weights, v);
        }
    }
}

/* ---- Op-amps ---- */

/* A monotone cubic through the measured points (Fritsch and Carlson's slopes). */
typedef struct Curve {
    const Point *p;
    unsigned     n;
    unsigned     at;             /* the segment last used */
    double       slope[40];
} Curve;

static void curve_init(Curve *c, const Point *p, unsigned n)
{
    double d[40] = { 0 };
    unsigned i;
    c->p = p;
    c->n = n;
    c->at = 0;
    for (i = 0; i + 1 < n; i++) {
        d[i] = (p[i + 1].y - p[i].y) / (p[i + 1].x - p[i].x);
    }
    c->slope[0] = d[0];
    c->slope[n - 1] = d[n - 2];
    for (i = 1; i + 1 < n; i++) {
        double h0 = p[i].x - p[i - 1].x, h1 = p[i + 1].x - p[i].x;
        c->slope[i] = d[i - 1] * d[i] <= 0 ? 0
                      : 3.0 * (h0 + h1) / ((2.0 * h1 + h0) / d[i - 1] + (h1 + 2.0 * h0) / d[i]);
    }
}

/* The output at input x, and its slope. */
static double curve_at(Curve *c, double x, double *slope)
{
    unsigned i = c->at;
    double h, t, t2, t3, y0, y1, m0, m1;
    while (i > 0 && x < c->p[i].x) {
        i--;
    }
    while (i + 2 < c->n && x > c->p[i + 1].x) {
        i++;
    }
    c->at = i;
    h = c->p[i + 1].x - c->p[i].x;
    t = (x - c->p[i].x) / h;
    t2 = t * t;
    t3 = t2 * t;
    y0 = c->p[i].y;
    y1 = c->p[i + 1].y;
    m0 = c->slope[i] * h;
    m1 = c->slope[i + 1] * h;
    *slope = ((6 * t2 - 6 * t) * y0 + (3 * t2 - 4 * t + 1) * m0 + (6 * t - 6 * t2) * y1
              + (3 * t2 - 2 * t) * m1) / h;
    return (2 * t3 - 3 * t2 + 1) * y0 + (t3 - 2 * t2 + t) * m0 + (3 * t2 - 2 * t3) * y1
           + (t3 - t2) * m1;
}

/* An inverting stage, input through a transistor n times the feedback's conductance: the
 * output for input vi. Kirchhoff with both in triode mode, K (Vgst^2 - Vgdt^2):
 * f(vx) = (n + 1)(Vddt - vx)^2 - n (Vddt - vi)^2 - (Vddt - vo(vx))^2 = 0, by Newton-Raphson
 * kept inside a bisection. `x` the root before (where to start). */
static double stage(Curve *c, double vddt, double lo, double hi, double n, double vi,
                    double *x)
{
    double a = n + 1.0, b_vi = vddt > vi ? vddt - vi : 0, cterm = n * b_vi * b_vi, slope;
    unsigned k;
    for (k = 0; k < 200u; k++) {
        double xk = *x, dvo, vo = curve_at(c, xk, &dvo);
        double b_vx = vddt > xk ? vddt - xk : 0, b_vo = vddt > vo ? vddt - vo : 0;
        double f = a * b_vx * b_vx - cterm - b_vo * b_vo;
        double df = 2.0 * (b_vo * dvo - a * b_vx);
        *x = df != 0 ? xk - f / df : (lo + hi) * 0.5;
        if (fabs(*x - xk) < 1e-9) {
            break;
        }
        if (f < 0) {
            hi = xk;
        } else {
            lo = xk;
        }
        if (*x <= lo || *x >= hi) {
            *x = (lo + hi) * 0.5;
        }
    }
    return curve_at(c, *x, &slope);
}

/* A level as volts and back. */
static double volts(const SidAnalog *a, double level)
{
    return a->vmin + level / a->n16;
}

static uint16_t level(const SidAnalog *a, double v)
{
    double l = (v - a->vmin) * a->n16;
    return (uint16_t)(l <= 0 ? 0 : l >= 65535.0 ? 65535 : l + 0.5);
}

/* A stage's table: its output for each mean input level. */
static void build_stage(const SidAnalog *a, Curve *c, double vddt, double n, uint16_t *table)
{
    double x = a->vmin;
    unsigned k;
    for (k = 0; k < SID_ANALOG_LEVELS; k++) {
        table[k] = level(a, stage(c, vddt, a->vmin, a->vmax, n, volts(a, k), &x));
    }
}

/* An integrator's op-amp: vx for each (vx - vo) / 2, from vx - vo(vx) sampled finely (it
 * rises with vx). */
static void build_opamp_rev(SidAnalog *a, Curve *c)
{
    enum { FINE = 1 << 20 };
    double span = a->vmax - a->vmin, slope, x_before = a->vmin, g_before;
    unsigned k, i = 1;
    g_before = a->vmin - curve_at(c, a->vmin, &slope);
    for (k = 0; k < SID_ANALOG_LEVELS; k++) {
        double want = 2.0 * ((double)k - 32768.0) / a->n16, x = x_before, g = g_before;
        while (g < want && i <= FINE) {
            x_before = x;
            g_before = g;
            x = a->vmin + span * i / FINE;
            g = x - curve_at(c, x, &slope);
            i++;
        }
        if (g > g_before && g >= want && want >= g_before) {
            x = x_before + (x - x_before) * (want - g_before) / (g - g_before);
        }
        a->opamp_rev[k] = level(a, x);
        x_before = x;
        g_before = x - curve_at(c, x, &slope);
    }
}

static void build(SidAnalog *a, unsigned model)
{
    const Chip *chip = &CHIPS[model];
    double wave_share[12], env_share[8], fc_share[11], offset, vddt = chip->vdd - chip->vth;
    Curve curve;
    unsigned i, n;
    memset(a, 0, sizeof *a);
    a->is6581 = model == 1u;
    ladder(chip, 12, wave_share);
    ladder(chip, 8, env_share);
    ladder(chip, 11, fc_share);
    offset = dac_output(chip, wave_share, 12, a->is6581 ? ZERO_6581 : 0x800u);
    if (a->is6581) {
        offset = saturate(offset);
    }
    for (i = 0; i < 4096u; i++) {
        double v = dac_output(chip, wave_share, 12, i);
        a->wave_dac[i] = (float)((a->is6581 ? saturate(v) : v) - offset);
    }
    for (i = 0; i < 256u; i++) {
        a->env_dac[i] = (float)dac_output(chip, env_share, 8, i);
        a->voice_dc[i] = a->is6581 ? (float)(5.0 * 1.015 + 0.2143 * a->env_dac[i])
                                   : (float)VREF_8580;
    }
    a->voice_range = (float)chip->voice_range;
    a->mixer_gain = (float)chip->mixer_gain;
    build_combined(a, model);
    a->vmin = (float)chip->opamp[0].x;
    a->vmax = (float)CORE_MAX(vddt, chip->opamp[0].y);
    a->n16 = 65535.0f / (a->vmax - a->vmin);
    for (i = 0; i < 256u; i++) {
        a->dc_level[i] = (a->voice_dc[i] - a->vmin) * a->n16;
    }
    curve_init(&curve, chip->opamp, chip->opamp_points);
    for (n = 0; n < 5u; n++) {
        build_stage(a, &curve, vddt, 2.0 + n, a->summer[n]);
    }
    for (n = 0; n < 8u; n++) {
        build_stage(a, &curve, vddt, n * chip->mixer_ratio, a->mixer[n]);
    }
    for (n = 0; n < 16u; n++) {
        build_stage(a, &curve, vddt, n / chip->volume_div, a->volume[n]);
    }
    for (n = 0; n < 16u; n++) {
        /* The 6581's resonance: feedback ~res / 8. The 8580's: Rf (1.4), parallel with R1-R3
         * (15.3, 7.3, 4.7) by bits 0-1, over the input's (1, 1.4, 2, 2.8) by bits 2-3. */
        static const double R_PAR[4] = { 0, 15.3, 7.3, 4.7 }, R_IN[4] = { 1.0, 1.4, 2.0, 2.8 };
        double rf = (n & 3u) == 0 ? 1.4 : 1.4 * R_PAR[n & 3u] / (1.4 + R_PAR[n & 3u]);
        build_stage(a, &curve, vddt, a->is6581 ? (~n & 15u) / 8.0 : rf / R_IN[n >> 2],
                    a->resonance[n]);
    }
    build_opamp_rev(a, &curve);
    a->capacitor = chip->capacitor;
    a->n_vddt = level(a, vddt);
    a->n_vth = (int32_t)(chip->vth * a->n16 + 0.5);
    if (a->is6581) {
        a->k_snake = chip->ucox / 2.0 * WL_SNAKE_6581;
        a->is_vcr = 2.0 * chip->ucox * UT * UT * WL_VCR_6581;
        for (i = 0; i < SID_ANALOG_LEVELS; i++) {
            double y = ((double)i - 32768.0) / a->n16 / (2.0 * UT);
            double l = y > 40.0 ? y : log1p(exp(y));
            double g = a->n_vddt - sqrt((double)i * 65536.0);
            a->ekv[i] = (uint32_t)(l * l * 65536.0 + 0.5);
            a->vcr_gate[i] = (uint16_t)(g <= 0 ? 0 : g + 0.5);
        }
        for (i = 0; i < 2048u; i++) {
            a->vw[i] = level(a, VW_ZERO_6581 + dac_output(chip, fc_share, 11, i)
                                               * VW_SCALE_6581);
        }
    } else {
        a->k_dac = chip->ucox / 2.0;
        a->n_vgt_8580 = level(a, VREF_8580 * VGATE_8580 - chip->vth);
        for (i = 0; i < 2048u; i++) {
            double wl = 0;
            for (n = 0; n < 11u; n++) {
                wl += (i >> n & 1u) != 0 ? WL_DAC_8580 * (double)(1u << n) : 0;
            }
            a->wl[i] = (float)(i == 0 ? WL_DAC_8580 / 2.0 : wl);
        }
    }
}

const SidAnalog *sid_analog(bool is6581)
{
    unsigned model = is6581 ? 1u : 0u;
    if (!g_built[model]) {
        build(&g_models[model], model);
        g_built[model] = true;
    }
    return &g_models[model];
}

/* ---- The filter ---- */

/* The mean of `count` levels summing to `sum` (count 0: level 0). */
CORE_INLINE unsigned mean(uint32_t sum, unsigned count)
{
    static const uint32_t RECIPROCAL[8] = {
        0, 65536, 32768, 21846, 16384, 13108, 10923, 9363
    };
    uint32_t m = (uint32_t)(((uint64_t)sum * RECIPROCAL[count]) >> 16);
    return m > 65535u ? 65535u : m;
}

CORE_INLINE int32_t clamp_level(int32_t v)
{
    return v < 0 ? 0 : v > 65535 ? 65535 : v;
}

/* An integrator's cycle: its capacitor charged by the current from vi to vx (Kirchhoff:
 * C dVc = I dt), vx from the op-amp, the output vx - Vc. */
CORE_INLINE int32_t integrate(const SidFilter *f, const SidAnalog *a, SidIntegrator *in,
                              int32_t vi)
{
    int64_t charge;
    if (a->is6581) {
        int64_t vgst = a->n_vddt - in->vx, vgdt = a->n_vddt - vi;
        int32_t gate;
        vgst = vgst > 0 ? vgst : 0;
        vgdt = vgdt > 0 ? vgdt : 0;
        charge = ((vgst * vgst - vgdt * vgdt) * f->k_snake) >> 32;          /* the snake */
        gate = a->vcr_gate[(f->vw_term + (uint32_t)(vgdt * vgdt >> 1)) >> 16] - a->n_vth;
        charge += (((int64_t)a->ekv[clamp_level(gate - in->vx + 32768)]
                    - (int64_t)a->ekv[clamp_level(gate - vi + 32768)]) * f->k_vcr) >> 32;
    } else {
        int64_t vgst = a->n_vgt_8580 - in->vx, vgdt = a->n_vgt_8580 - vi;
        vgst = vgst > 0 ? vgst : 0;
        vgdt = vgdt > 0 ? vgdt : 0;
        charge = ((vgst * vgst - vgdt * vgdt) * f->k_dac) >> 32;
    }
    in->vc += (int32_t)charge;
    in->vx = a->opamp_rev[clamp_level((in->vc >> 15) + 32768)];
    return clamp_level(in->vx - (in->vc >> 14));
}

void sid_filter_set(SidFilter *f, const SidAnalog *a, uint16_t cutoff, uint8_t res_filt,
                    uint8_t mode_vol)
{
    cutoff &= 0x7FFu;
    if (a->is6581) {
        uint32_t d = (uint32_t)(a->n_vddt - a->vw[cutoff]);
        f->vw_term = d * d >> 1;
    } else {
        f->k_dac = (int64_t)(f->k_dac_unit * a->wl[cutoff]);
    }
    f->filt = (uint8_t)(res_filt & 0x0Fu);
    f->res = (uint8_t)(res_filt >> 4);
    f->mode = (uint8_t)(mode_vol & 0xF0u);
    f->vol = (uint8_t)(mode_vol & 0x0Fu);
}

void sid_filter_init(SidFilter *f, const SidAnalog *a, uint32_t clock_hz)
{
    /* A current I for a cycle moves Vc by I dt / C volts: in levels * 2^14, * 2^32. The
     * squares are of levels (1 / n16 V each), the EKV terms * 65536. */
    double dt = 1.0 / clock_hz, unit = dt / a->capacitor * 16384.0 * 4294967296.0;
    memset(f, 0, sizeof *f);
    f->k_snake = (int64_t)(a->k_snake * unit / a->n16);
    f->k_vcr = (int64_t)(a->is_vcr * unit * a->n16 / 65536.0);
    f->k_dac_unit = a->k_dac * unit / a->n16;
    f->ext_w_lp = (float)(dt / (BOARD_R * BOARD_C_LP));
    f->ext_w_hp = (float)(dt / (BOARD_R * BOARD_C_HP));
    f->to_filter = a->voice_range * a->n16;
    f->to_mixer = f->to_filter * a->mixer_gain;
    f->ext = (uint32_t)a->dc_level[0];
    f->hp_int.vx = f->bp_int.vx = a->opamp_rev[32768];
    sid_filter_set(f, a, 0, 0, 0);
}

/* A voice as a level: its DAC's value times `scale`, on its steady level. */
CORE_INLINE uint32_t voice_level(const SidAnalog *a, float wave, uint8_t env, float scale)
{
    float l = wave * scale + a->dc_level[env];
    return l <= 0 ? 0u : l >= 65535.0f ? 65535u : (uint32_t)l;
}

float sid_filter_clock(SidFilter *f, const SidAnalog *a, const float wave[3],
                       const uint8_t env[3])
{
    uint32_t sum = (uint32_t)f->vlp + a->resonance[f->res][f->vbp], mix = 0;
    unsigned n, summed = 2, mixed = 0;
    float out;
    for (n = 0; n < 3u; n++) {
        if ((f->filt & (1u << n)) != 0) {
            sum += voice_level(a, wave[n], env[n], f->to_filter);
            summed++;
        } else if (n != 2u || (f->mode & 0x80u) == 0) {
            mix += voice_level(a, wave[n], env[n], f->to_mixer);
            mixed++;
        }
    }
    if ((f->filt & 0x08u) != 0) {
        sum += f->ext;
        summed++;
    } else {
        mix += f->ext;
        mixed++;
    }
    f->vhp = a->summer[summed - 2u][mean(sum, summed)];
    f->vbp = integrate(f, a, &f->hp_int, f->vhp);
    f->vlp = integrate(f, a, &f->bp_int, f->vbp);
    if ((f->mode & 0x10u) != 0) {
        mix += (uint32_t)f->vlp;
        mixed++;
    }
    if ((f->mode & 0x20u) != 0) {
        mix += (uint32_t)f->vbp;
        mixed++;
    }
    if ((f->mode & 0x40u) != 0) {
        mix += (uint32_t)f->vhp;
        mixed++;
    }
    out = (float)a->volume[f->vol][a->mixer[mixed][mean(mix, mixed)]] - 32768.0f;
    f->ext_lp += f->ext_w_lp * (out - f->ext_lp);
    f->ext_hp += f->ext_w_hp * (f->ext_lp - f->ext_hp);
    return f->ext_lp - f->ext_hp;
}

void sid_filter_settle(SidFilter *f, const SidAnalog *a, const uint8_t env[3])
{
    static const float SILENT[3] = { 0, 0, 0 };
    unsigned i;
    for (i = 0; i < SETTLE; i++) {
        sid_filter_clock(f, a, SILENT, env);
    }
    f->ext_hp = f->ext_lp;
}
