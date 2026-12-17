/*
 * emu/sdsp/sdsp.c - The S-DSP (sdsp.h).
 *
 * Each step does the voices' and the echo's work the real chip does in
 * that SPC700 cycle of the sample: voice v's parts V1-V9 are spread over
 * the sample, the next voice two steps behind (step()'s schedule). Values
 * the chip latches between steps are the t_ fields.
 */
#include "emu/sdsp/sdsp.h"

#include <string.h>

enum { RELEASE, ATTACK, DECAY, SUSTAIN };

/* Global registers. */
enum {
    R_MVOLL = 0x0C, R_MVOLR = 0x1C, R_EVOLL = 0x2C, R_EVOLR = 0x3C, R_KON = 0x4C,
    R_KOFF = 0x5C, R_FLG = 0x6C, R_ENDX = 0x7C, R_EFB = 0x0D, R_PMON = 0x2D, R_NON = 0x3D,
    R_EON = 0x4D, R_DIR = 0x5D, R_ESA = 0x6D, R_EDL = 0x7D
};

/* The interpolation's table, the chip's ROM (512 entries, a half of the curve twice). */
static const int16_t GAUSS[512] = {
       0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
       1,    1,    1,    1,    1,    1,    1,    1,    1,    1,    1,    2,    2,    2,    2,    2,
       2,    2,    3,    3,    3,    3,    3,    4,    4,    4,    4,    4,    5,    5,    5,    5,
       6,    6,    6,    6,    7,    7,    7,    8,    8,    8,    9,    9,    9,   10,   10,   10,
      11,   11,   11,   12,   12,   13,   13,   14,   14,   15,   15,   15,   16,   16,   17,   17,
      18,   19,   19,   20,   20,   21,   21,   22,   23,   23,   24,   24,   25,   26,   27,   27,
      28,   29,   29,   30,   31,   32,   32,   33,   34,   35,   36,   36,   37,   38,   39,   40,
      41,   42,   43,   44,   45,   46,   47,   48,   49,   50,   51,   52,   53,   54,   55,   56,
      58,   59,   60,   61,   62,   64,   65,   66,   67,   69,   70,   71,   73,   74,   76,   77,
      78,   80,   81,   83,   84,   86,   87,   89,   90,   92,   94,   95,   97,   99,  100,  102,
     104,  106,  107,  109,  111,  113,  115,  117,  118,  120,  122,  124,  126,  128,  130,  132,
     134,  137,  139,  141,  143,  145,  147,  150,  152,  154,  156,  159,  161,  163,  166,  168,
     171,  173,  175,  178,  180,  183,  186,  188,  191,  193,  196,  199,  201,  204,  207,  210,
     212,  215,  218,  221,  224,  227,  230,  233,  236,  239,  242,  245,  248,  251,  254,  257,
     260,  263,  267,  270,  273,  276,  280,  283,  286,  290,  293,  297,  300,  304,  307,  311,
     314,  318,  321,  325,  328,  332,  336,  339,  343,  347,  351,  354,  358,  362,  366,  370,
     374,  378,  381,  385,  389,  393,  397,  401,  405,  410,  414,  418,  422,  426,  430,  434,
     439,  443,  447,  451,  456,  460,  464,  469,  473,  477,  482,  486,  491,  495,  499,  504,
     508,  513,  517,  522,  527,  531,  536,  540,  545,  550,  554,  559,  563,  568,  573,  577,
     582,  587,  592,  596,  601,  606,  611,  615,  620,  625,  630,  635,  640,  644,  649,  654,
     659,  664,  669,  674,  678,  683,  688,  693,  698,  703,  708,  713,  718,  723,  728,  732,
     737,  742,  747,  752,  757,  762,  767,  772,  777,  782,  787,  792,  797,  802,  806,  811,
     816,  821,  826,  831,  836,  841,  846,  851,  855,  860,  865,  870,  875,  880,  884,  889,
     894,  899,  904,  908,  913,  918,  923,  927,  932,  937,  941,  946,  951,  955,  960,  965,
     969,  974,  978,  983,  988,  992,  997, 1001, 1005, 1010, 1014, 1019, 1023, 1027, 1032, 1036,
    1040, 1045, 1049, 1053, 1057, 1061, 1066, 1070, 1074, 1078, 1082, 1086, 1090, 1094, 1098, 1102,
    1106, 1109, 1113, 1117, 1121, 1125, 1128, 1132, 1136, 1139, 1143, 1146, 1150, 1153, 1157, 1160,
    1164, 1167, 1170, 1174, 1177, 1180, 1183, 1186, 1190, 1193, 1196, 1199, 1202, 1205, 1207, 1210,
    1213, 1216, 1219, 1221, 1224, 1227, 1229, 1232, 1234, 1237, 1239, 1241, 1244, 1246, 1248, 1251,
    1253, 1255, 1257, 1259, 1261, 1263, 1265, 1267, 1269, 1270, 1272, 1274, 1275, 1277, 1279, 1280,
    1282, 1283, 1284, 1286, 1287, 1288, 1290, 1291, 1292, 1293, 1294, 1295, 1296, 1297, 1297, 1298,
    1299, 1300, 1300, 1301, 1302, 1302, 1303, 1303, 1303, 1304, 1304, 1304, 1304, 1304, 1305, 1305
};

/* The samples between a rate's events (rate 0: never), and its events' offset from the
 * counter's zero. */
static const uint16_t RATE[32] = {
       0, 2048, 1536, 1280, 1024,  768,  640,  512,  384,  320,  256,  192,  160,  128,
      96,   80,   64,   48,   40,   32,   24,   20,   16,   12,   10,    8,    6,    5,
       4,    3,    2,    1
};

static const uint16_t RATE_OFFSET[32] = {
       0,    0, 1040,  536,    0, 1040,  536,    0, 1040,  536,    0, 1040,  536,    0,
    1040,  536,    0, 1040,  536,    0, 1040,  536,    0, 1040,  536,    0, 1040,  536,
       0, 1040,    0,    0
};

#define COUNTER_RANGE 30720u   /* 2048 * 5 * 3: every rate divides it */

static int clamp16(int v)
{
    return v < -32768 ? -32768 : v > 32767 ? 32767 : v;
}

static bool rate_due(const Sdsp *d, unsigned rate)
{
    return d->rate_left[rate] == 0;
}

/* The counter down by one: each rate's remainder too (every rate divides its range). */
static void count_down(Sdsp *d)
{
    unsigned r;
    d->counter = (d->counter == 0 ? COUNTER_RANGE : d->counter) - 1u;
    for (r = 1; r < 32u; r++) {
        unsigned left = d->rate_left[r];
        d->rate_left[r] = (uint16_t)(left != 0 ? left - 1u : RATE[r] - 1u);
    }
}

static uint8_t ram(const Sdsp *d, unsigned address)
{
    return d->ram[address & 0xFFFFu];
}

/* ---- Voices -------------------------------------------------------------------- */

static int interpolate(const SdspVoice *v)
{
    unsigned offset = (v->interp >> 4) & 0xFFu;
    const int16_t *forward = GAUSS + 255 - offset, *reverse = GAUSS + offset;
    const int16_t *in = v->buffer + v->buffer_offset + (v->interp >> 12);
    int out = (forward[0] * in[0]) >> 11;
    out += (forward[256] * in[1]) >> 11;
    out += (reverse[256] * in[2]) >> 11;
    out = (int16_t)out;
    out += (reverse[0] * in[3]) >> 11;
    return clamp16(out) & ~1;
}

static void run_envelope(Sdsp *d, SdspVoice *v)
{
    int env = v->envelope, rate;
    unsigned data = v->adsr1;
    if (v->mode == RELEASE) {
        env -= 8;
        v->envelope = env < 0 ? 0 : env;
        return;
    }
    if (d->t_adsr0 & 0x80u) {   /* ADSR */
        if (v->mode >= DECAY) {
            env--;
            env -= env >> 8;
            rate = (int)(data & 0x1Fu);
            if (v->mode == DECAY) {
                rate = (int)((d->t_adsr0 >> 4) & 7u) * 2 + 16;
            }
        } else {
            rate = (int)(d->t_adsr0 & 15u) * 2 + 1;
            env += rate < 31 ? 0x20 : 0x400;
        }
    } else {                    /* GAIN */
        unsigned mode;
        data = v->gain;
        mode = data >> 5;
        if (mode < 4u) {        /* direct */
            env = (int)(data << 4);
            rate = 31;
        } else {
            rate = (int)(data & 0x1Fu);
            if (mode == 4u) {           /* linear decrease */
                env -= 0x20;
            } else if (mode == 5u) {    /* exponential decrease */
                env--;
                env -= env >> 8;
            } else {                    /* linear increase, mode 7 bent at 600h */
                env += 0x20;
                if (mode == 7u && (unsigned)v->hidden >= 0x600u) {
                    env += 0x8 - 0x20;
                }
            }
        }
    }
    if ((env >> 8) == (int)(data >> 5) && v->mode == DECAY) {
        v->mode = SUSTAIN;   /* the sustain level */
    }
    v->hidden = env;
    if ((unsigned)env > 0x7FFu) {   /* a linear decrease's underflow too */
        env = env < 0 ? 0 : 0x7FF;
        if (v->mode == ATTACK) {
            v->mode = DECAY;
        }
    }
    if (rate_due(d, (unsigned)rate)) {
        v->envelope = env;
    }
}

/* Four samples of the current BRR block into the voice's buffer. */
static void decode_brr(Sdsp *d, SdspVoice *v)
{
    int nybbles = (int)(d->t_byte << 8 | ram(d, v->brr_address + v->brr_offset + 1u));
    int filter = (int)((d->t_header >> 2) & 3u), scale = (int)(d->t_header >> 4), i;
    for (i = 0; i < 4; i++) {
        int s = (int16_t)nybbles >> 12;
        unsigned pos = v->buffer_offset + 12u;
        int p1 = v->buffer[pos - 1u], p2 = v->buffer[pos - 2u] >> 1;
        nybbles <<= 4;
        if (scale <= 12) {
            s = (s << scale) >> 1;
        } else {
            s &= ~0x7FF;
        }
        switch (filter) {
        case 1: s += p1 >> 1; s += (-p1) >> 5; break;
        case 2: s += p1; s -= p2; s += p2 >> 4; s += (p1 * -3) >> 6; break;
        case 3: s += p1; s -= p2; s += (p1 * -13) >> 7; s += (p2 * 3) >> 4; break;
        default: break;
        }
        s = (int16_t)(clamp16(s) << 1);
        v->buffer[v->buffer_offset] = v->buffer[v->buffer_offset + 12u] = (int16_t)s;
        v->buffer_offset = v->buffer_offset == 11u ? 0u : v->buffer_offset + 1u;
    }
}

static void voice_output(Sdsp *d, const SdspVoice *v, unsigned side)
{
    int amp = (d->t_output * v->volume[side]) >> 7;
    d->main_output[side] = clamp16(d->main_output[side] + amp);
    if (d->t_eon & v->bit) {
        d->echo_output[side] = clamp16(d->echo_output[side] + amp);
    }
}

static void v1(Sdsp *d, SdspVoice *v)
{
    d->t_brr_address = (d->t_dir << 8) + (d->t_source << 2);
    d->t_source = v->source;
}

static void v2(Sdsp *d, SdspVoice *v)
{
    unsigned a = d->t_brr_address + (v->keyon_delay == 0 ? 2u : 0u);
    d->t_next_address = ram(d, a) | (unsigned)ram(d, a + 1u) << 8;
    d->t_adsr0 = v->adsr0;
    d->t_pitch = v->pitch & 0xFFu;   /* the pitch read over two steps */
}

static void v3a(Sdsp *d, SdspVoice *v)
{
    d->t_pitch |= v->pitch & ~0xFFu;
}

static void v3b(Sdsp *d, SdspVoice *v)
{
    d->t_byte = ram(d, v->brr_address + v->brr_offset);
    d->t_header = ram(d, v->brr_address);
}

static void v3c(Sdsp *d, SdspVoice *v)
{
    int out;
    if (d->t_pmon & v->bit) {   /* by the previous voice's output */
        d->t_pitch += (unsigned)((((d->t_output >> 5) * (int)d->t_pitch)) >> 10);
    }
    if (v->keyon_delay != 0) {
        if (v->keyon_delay == 5u) {   /* BRR from the next sample */
            v->brr_address = d->t_next_address;
            v->brr_offset = 1;
            v->buffer_offset = 0;
            d->t_header = 0;          /* ignored this sample */
        }
        v->envelope = 0;              /* no envelope during KON */
        v->hidden = 0;
        v->interp = 0;                /* decoding the last three samples only */
        v->keyon_delay--;
        if (v->keyon_delay & 3u) {
            v->interp = 0x4000;
        }
        d->t_pitch = 0;               /* nor pitch */
    }
    out = interpolate(v);
    if (d->t_non & v->bit) {
        out = (int16_t)(d->lfsr << 1);
    }
    d->t_output = ((out * v->envelope) >> 11) & ~1;
    v->envx = (unsigned)v->envelope >> 4;
    if (d->soft_reset || (d->t_header & 3u) == 1u) {   /* the sample's end, or FLG's reset */
        v->mode = RELEASE;
        v->envelope = 0;
    }
    if (d->sample_odd) {
        if (d->t_koff & v->bit) {
            v->mode = RELEASE;
        }
        if (d->t_kon & v->bit) {
            v->keyon_delay = 5;
            v->mode = ATTACK;
        }
    }
    if (v->keyon_delay == 0) {
        run_envelope(d, v);
    }
}

static void v3(Sdsp *d, SdspVoice *v)
{
    v3a(d, v);
    v3b(d, v);
    v3c(d, v);
}

static void v4(Sdsp *d, SdspVoice *v)
{
    v->t_looped = false;
    if (v->interp >= 0x4000u) {
        decode_brr(d, v);
        v->brr_offset += 2u;
        if (v->brr_offset >= 9u) {    /* the next block */
            v->brr_address = (v->brr_address + 9u) & 0xFFFFu;
            if (d->t_header & 1u) {
                v->brr_address = d->t_next_address;
                v->t_looped = true;
            }
            v->brr_offset = 1;
        }
    }
    v->interp = (v->interp & 0x3FFFu) + d->t_pitch;
    if (v->interp > 0x7FFFu) {        /* not too far ahead (pitch modulation) */
        v->interp = 0x7FFF;
    }
    voice_output(d, v, 0);
}

static void v5(Sdsp *d, SdspVoice *v)
{
    voice_output(d, v, 1);
    if (v->t_looped) {
        d->t_endx |= v->bit;
    }
    if (v->keyon_delay == 5u) {       /* KON clears its ENDX bit */
        d->t_endx &= ~v->bit;
    }
}

static void v6(Sdsp *d, SdspVoice *v)
{
    CORE_UNUSED(v);
    d->t_outx = (unsigned)(d->t_output >> 8) & 0xFFu;
}

static void v7(Sdsp *d, SdspVoice *v)
{
    d->regs[R_ENDX] = (uint8_t)d->t_endx;
    d->t_envx = v->envx;
}

static void v8(Sdsp *d, SdspVoice *v)
{
    d->regs[v->index | 9u] = (uint8_t)d->t_outx;
}

static void v9(Sdsp *d, SdspVoice *v)
{
    d->regs[v->index | 8u] = (uint8_t)d->t_envx;
}

/* ---- Echo and the rest ---------------------------------------------------------- */

static int fir_tap(const Sdsp *d, unsigned side, unsigned index)
{
    return (d->history[side][(d->history_offset + index + 1u) & 7u] * d->fir[index]) >> 6;
}

static int16_t echo_mix(const Sdsp *d, unsigned side)
{
    int16_t direct = (int16_t)((d->main_output[side] * d->main_volume[side]) >> 7);
    int16_t echo = (int16_t)((d->echo_input[side] * d->echo_volume[side]) >> 7);
    return (int16_t)clamp16(direct + echo);
}

static void echo_read(Sdsp *d, unsigned side)
{
    unsigned a = d->echo_address + side * 2u;
    int s = (int16_t)(ram(d, a) | ram(d, a + 1u) << 8);
    d->history[side][d->history_offset] = (int16_t)(s >> 1);
}

static void echo_write(Sdsp *d, unsigned side)
{
    if (!d->t_echo_readonly) {
        unsigned a = d->echo_address + side * 2u;
        d->ram[a & 0xFFFFu] = (uint8_t)d->echo_output[side];
        d->ram[(a + 1u) & 0xFFFFu] = (uint8_t)(d->echo_output[side] >> 8);
    }
    d->echo_output[side] = 0;
}

static void e22(Sdsp *d)
{
    d->history_offset = (d->history_offset + 1u) & 7u;
    d->echo_address = ((d->t_echo_page << 8) + d->echo_offset) & 0xFFFFu;
    echo_read(d, 0);
    d->echo_input[0] = fir_tap(d, 0, 0);
    d->echo_input[1] = fir_tap(d, 1, 0);
}

static void e23(Sdsp *d)
{
    d->echo_input[0] += fir_tap(d, 0, 1) + fir_tap(d, 0, 2);
    d->echo_input[1] += fir_tap(d, 1, 1) + fir_tap(d, 1, 2);
    echo_read(d, 1);
}

static void e24(Sdsp *d)
{
    d->echo_input[0] += fir_tap(d, 0, 3) + fir_tap(d, 0, 4) + fir_tap(d, 0, 5);
    d->echo_input[1] += fir_tap(d, 1, 3) + fir_tap(d, 1, 4) + fir_tap(d, 1, 5);
}

static void e25(Sdsp *d)
{
    unsigned side;
    for (side = 0; side < 2u; side++) {
        int s = (int16_t)(d->echo_input[side] + fir_tap(d, side, 6));
        s += (int16_t)fir_tap(d, side, 7);
        d->echo_input[side] = clamp16(s) & ~1;
    }
}

static void e26(Sdsp *d)
{
    unsigned side;
    d->main_output[0] = echo_mix(d, 0);   /* kept for the next step */
    for (side = 0; side < 2u; side++) {
        int s = d->echo_output[side] +
                (int16_t)((d->echo_input[side] * d->echo_feedback) >> 7);
        d->echo_output[side] = clamp16(s) & ~1;
    }
}

static void e27(Sdsp *d)
{
    int left = d->main_output[0], right = echo_mix(d, 1);
    d->main_output[0] = 0;
    d->main_output[1] = 0;
    if (d->mute) {
        left = 0;
        right = 0;
    }
    d->samples++;
    if (d->output != NULL) {
        d->output(d->user, (int16_t)left, (int16_t)right);
    }
}

static void e28(Sdsp *d)
{
    d->t_echo_readonly = d->echo_readonly;
}

static void e29(Sdsp *d)
{
    d->t_echo_page = d->echo_page;
    if (d->echo_offset == 0) {
        d->echo_length = d->echo_delay << 11;
    }
    d->echo_offset += 4u;
    if (d->echo_offset >= d->echo_length) {
        d->echo_offset = 0;
    }
    echo_write(d, 0);
    d->t_echo_readonly = d->echo_readonly;
}

static void e30(Sdsp *d)
{
    echo_write(d, 1);
}

static void m27(Sdsp *d)
{
    d->t_pmon = d->regs[R_PMON] & 0xFEu;   /* not voice 0 */
}

static void m28(Sdsp *d)
{
    d->t_non = d->regs[R_NON];
    d->t_eon = d->regs[R_EON];
    d->t_dir = d->dir;
}

static void m29(Sdsp *d)
{
    d->sample_odd = !d->sample_odd;
    if (d->sample_odd) {   /* KON cleared 63 steps after it was last read */
        d->kon_latch &= ~d->t_kon;
    }
}

static void m30(Sdsp *d)
{
    if (d->sample_odd) {
        d->t_kon = d->kon_latch;
        d->t_koff = d->regs[R_KOFF];
    }
    count_down(d);
    if (rate_due(d, d->noise_rate)) {
        unsigned feedback = d->lfsr << 13 ^ d->lfsr << 14;
        d->lfsr = (feedback & 0x4000u) | d->lfsr >> 1;
    }
}

/* One step of the sample: the chip's schedule. */
static void step(Sdsp *d, unsigned s)
{
    SdspVoice *v = d->voice;
    switch (s) {
    case 0:  v5(d, &v[0]); v2(d, &v[1]); break;
    case 1:  v6(d, &v[0]); v3(d, &v[1]); break;
    case 2:  v7(d, &v[0]); v4(d, &v[1]); v1(d, &v[3]); break;
    case 3:  v8(d, &v[0]); v5(d, &v[1]); v2(d, &v[2]); break;
    case 4:  v9(d, &v[0]); v6(d, &v[1]); v3(d, &v[2]); break;
    case 5:  v7(d, &v[1]); v4(d, &v[2]); v1(d, &v[4]); break;
    case 6:  v8(d, &v[1]); v5(d, &v[2]); v2(d, &v[3]); break;
    case 7:  v9(d, &v[1]); v6(d, &v[2]); v3(d, &v[3]); break;
    case 8:  v7(d, &v[2]); v4(d, &v[3]); v1(d, &v[5]); break;
    case 9:  v8(d, &v[2]); v5(d, &v[3]); v2(d, &v[4]); break;
    case 10: v9(d, &v[2]); v6(d, &v[3]); v3(d, &v[4]); break;
    case 11: v7(d, &v[3]); v4(d, &v[4]); v1(d, &v[6]); break;
    case 12: v8(d, &v[3]); v5(d, &v[4]); v2(d, &v[5]); break;
    case 13: v9(d, &v[3]); v6(d, &v[4]); v3(d, &v[5]); break;
    case 14: v7(d, &v[4]); v4(d, &v[5]); v1(d, &v[7]); break;
    case 15: v8(d, &v[4]); v5(d, &v[5]); v2(d, &v[6]); break;
    case 16: v9(d, &v[4]); v6(d, &v[5]); v3(d, &v[6]); break;
    case 17: v1(d, &v[0]); v7(d, &v[5]); v4(d, &v[6]); break;
    case 18: v8(d, &v[5]); v5(d, &v[6]); v2(d, &v[7]); break;
    case 19: v9(d, &v[5]); v6(d, &v[6]); v3(d, &v[7]); break;
    case 20: v1(d, &v[1]); v7(d, &v[6]); v4(d, &v[7]); break;
    case 21: v8(d, &v[6]); v5(d, &v[7]); v2(d, &v[0]); break;
    case 22: v3a(d, &v[0]); v9(d, &v[6]); v6(d, &v[7]); e22(d); break;
    case 23: v7(d, &v[7]); e23(d); break;
    case 24: v8(d, &v[7]); e24(d); break;
    case 25: v3b(d, &v[0]); v9(d, &v[7]); e25(d); break;
    case 26: e26(d); break;
    case 27: m27(d); e27(d); break;
    case 28: m28(d); e28(d); break;
    case 29: m29(d); e29(d); break;
    case 30: m30(d); v3c(d, &v[0]); e30(d); break;
    default: v4(d, &v[0]); v1(d, &v[2]); break;
    }
}

/* ---- API ---------------------------------------------------------------------- */

void sdsp_init(Sdsp *d, uint8_t *ram_64k, SdspOutput output, void *user)
{
    unsigned n;
    memset(d, 0, sizeof *d);
    d->ram = ram_64k;
    d->output = output;
    d->user = user;
    d->sample_odd = true;
    d->rate_left[0] = 1;
    for (n = 1; n < 32u; n++) {   /* the counter at 0 */
        d->rate_left[n] = (uint16_t)(RATE_OFFSET[n] % RATE[n]);
    }
    d->lfsr = 0x4000;
    for (n = 0; n < SDSP_VOICES; n++) {
        d->voice[n].index = n << 4;
        d->voice[n].bit = 1u << n;
        d->voice[n].brr_offset = 1;
    }
    sdsp_reset(d);
}

void sdsp_reset(Sdsp *d)
{
    sdsp_write(d, R_FLG, 0xE0);
    d->step = 0;
}

uint8_t sdsp_read(const Sdsp *d, unsigned address)
{
    return d->regs[address & 0x7Fu];
}

void sdsp_write(Sdsp *d, unsigned address, uint8_t value)
{
    SdspVoice *v = &d->voice[(address >> 4) & 7u];
    if (address & 0x80u) {
        return;   /* 80h-FFh: read-only mirrors */
    }
    d->regs[address] = value;
    switch (address & 15u) {
    case 0x0: v->volume[0] = (int8_t)value; break;
    case 0x1: v->volume[1] = (int8_t)value; break;
    case 0x2: v->pitch = (v->pitch & 0x3F00u) | value; break;
    case 0x3: v->pitch = (v->pitch & 0xFFu) | (unsigned)(value & 0x3Fu) << 8; break;
    case 0x4: v->source = value; break;
    case 0x5: v->adsr0 = value; break;
    case 0x6: v->adsr1 = value; break;
    case 0x7: v->gain = value; break;
    case 0x8: d->t_envx = value; break;
    case 0x9: d->t_outx = value; break;
    case 0xF: d->fir[address >> 4] = (int8_t)value; break;
    default: break;
    }
    switch (address) {
    case R_MVOLL: d->main_volume[0] = (int8_t)value; break;
    case R_MVOLR: d->main_volume[1] = (int8_t)value; break;
    case R_EVOLL: d->echo_volume[0] = (int8_t)value; break;
    case R_EVOLR: d->echo_volume[1] = (int8_t)value; break;
    case R_KON: d->kon_latch = value; break;
    case R_FLG:
        d->noise_rate = value & 0x1Fu;
        d->echo_readonly = (value & 0x20u) != 0;
        d->mute = (value & 0x40u) != 0;
        d->soft_reset = (value & 0x80u) != 0;
        break;
    case R_ENDX:   /* cleared whatever is written */
        d->t_endx = 0;
        d->regs[R_ENDX] = 0;
        break;
    case R_EFB: d->echo_feedback = (int8_t)value; break;
    case R_DIR: d->dir = value; break;
    case R_ESA: d->echo_page = value; break;
    case R_EDL: d->echo_delay = value & 15u; break;
    default: break;
    }
}

void sdsp_run(Sdsp *d, unsigned steps)
{
    unsigned s = d->step, i;
    for (i = 0; i < steps; i++) {
        d->ran = i;
        step(d, s);
        s = (s + 1u) & (SDSP_STEPS - 1u);
    }
    d->step = s;
}
