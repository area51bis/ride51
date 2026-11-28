/*
 * emu/pc/pc_opl.c - The YM3812 (OPL2) and the YMF262 (OPL3).
 */
#include "emu/pc/pc_opl.h"

#include <string.h>

enum { ATTACK, DECAY, SUSTAIN, RELEASE };
enum { KEY_CHANNEL = 1, KEY_RHYTHM = 2, KEY_CSM = 4 };
enum { BD_MOD = 12, BD_CAR = 13, HH = 14, SD = 15, TOM = 16, TC = 17 };   /* rhythm slots */

#define FRAME_DEN  ((uint32_t)PC_OPL_CLOCKS_PER_SAMPLE * EMU_SOUND_RATE)
#define GAIN       2      /* a channel at full level near the speaker's level */
#define SILENT_ATT 384    /* from this attenuation on an operator outputs 0 */
#define PHASE_MASK 0x7FFFFu

/* -log2(sin) of the first quarter of the sine, in 1/256 (4.8 fixed point). */
static const uint16_t LOGSIN[256] = {
    2137, 1731, 1543, 1419, 1326, 1252, 1190, 1137, 1091, 1050, 1013,  979,  949,  920,  894,  869,
     846,  825,  804,  785,  767,  749,  732,  717,  701,  687,  672,  659,  646,  633,  621,  609,
     598,  587,  576,  566,  556,  546,  536,  527,  518,  509,  501,  492,  484,  476,  468,  461,
     453,  446,  439,  432,  425,  418,  411,  405,  399,  392,  386,  380,  375,  369,  363,  358,
     352,  347,  341,  336,  331,  326,  321,  316,  311,  307,  302,  297,  293,  289,  284,  280,
     276,  271,  267,  263,  259,  255,  251,  248,  244,  240,  236,  233,  229,  226,  222,  219,
     215,  212,  209,  205,  202,  199,  196,  193,  190,  187,  184,  181,  178,  175,  172,  169,
     167,  164,  161,  159,  156,  153,  151,  148,  146,  143,  141,  138,  136,  134,  131,  129,
     127,  125,  122,  120,  118,  116,  114,  112,  110,  108,  106,  104,  102,  100,   98,   96,
      94,   92,   91,   89,   87,   85,   83,   82,   80,   78,   77,   75,   74,   72,   70,   69,
      67,   66,   64,   63,   62,   60,   59,   57,   56,   55,   53,   52,   51,   49,   48,   47,
      46,   45,   43,   42,   41,   40,   39,   38,   37,   36,   35,   34,   33,   32,   31,   30,
      29,   28,   27,   26,   25,   24,   23,   23,   22,   21,   20,   20,   19,   18,   17,   17,
      16,   15,   15,   14,   13,   13,   12,   12,   11,   10,   10,    9,    9,    8,    8,    7,
       7,    7,    6,    6,    5,    5,    5,    4,    4,    4,    3,    3,    3,    2,    2,    2,
       2,    1,    1,    1,    1,    1,    1,    1,    0,    0,    0,    0,    0,    0,    0,    0,
};

/* 2^(-x / 256) for the fraction x of an attenuation, in 1/2048 (11 bits). */
static const uint16_t EXP[256] = {
    2042, 2037, 2031, 2026, 2020, 2015, 2010, 2004, 1999, 1993, 1988, 1983, 1977, 1972, 1966, 1961,
    1956, 1951, 1945, 1940, 1935, 1930, 1924, 1919, 1914, 1909, 1904, 1898, 1893, 1888, 1883, 1878,
    1873, 1868, 1863, 1858, 1853, 1848, 1843, 1838, 1833, 1828, 1823, 1818, 1813, 1808, 1803, 1798,
    1794, 1789, 1784, 1779, 1774, 1769, 1765, 1760, 1755, 1750, 1746, 1741, 1736, 1732, 1727, 1722,
    1717, 1713, 1708, 1704, 1699, 1694, 1690, 1685, 1681, 1676, 1672, 1667, 1663, 1658, 1654, 1649,
    1645, 1640, 1636, 1631, 1627, 1623, 1618, 1614, 1609, 1605, 1601, 1596, 1592, 1588, 1584, 1579,
    1575, 1571, 1566, 1562, 1558, 1554, 1550, 1545, 1541, 1537, 1533, 1529, 1525, 1520, 1516, 1512,
    1508, 1504, 1500, 1496, 1492, 1488, 1484, 1480, 1476, 1472, 1468, 1464, 1460, 1456, 1452, 1448,
    1444, 1440, 1436, 1433, 1429, 1425, 1421, 1417, 1413, 1409, 1406, 1402, 1398, 1394, 1391, 1387,
    1383, 1379, 1376, 1372, 1368, 1364, 1361, 1357, 1353, 1350, 1346, 1342, 1339, 1335, 1332, 1328,
    1324, 1321, 1317, 1314, 1310, 1307, 1303, 1300, 1296, 1292, 1289, 1286, 1282, 1279, 1275, 1272,
    1268, 1265, 1261, 1258, 1255, 1251, 1248, 1244, 1241, 1238, 1234, 1231, 1228, 1224, 1221, 1218,
    1214, 1211, 1208, 1205, 1201, 1198, 1195, 1192, 1188, 1185, 1182, 1179, 1176, 1172, 1169, 1166,
    1163, 1160, 1157, 1154, 1150, 1147, 1144, 1141, 1138, 1135, 1132, 1129, 1126, 1123, 1120, 1117,
    1114, 1111, 1108, 1105, 1102, 1099, 1096, 1093, 1090, 1087, 1084, 1081, 1078, 1075, 1072, 1069,
    1066, 1064, 1061, 1058, 1055, 1052, 1049, 1046, 1044, 1041, 1038, 1035, 1032, 1030, 1027, 1024,
};

static const uint8_t MULT2[16] = { 1, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 20, 24, 24, 30, 30 };
static const uint8_t KSL_ROM[16] = {
    0, 32, 40, 45, 48, 51, 53, 55, 56, 58, 59, 60, 61, 62, 63, 64
};
static const uint8_t KSL_SHIFT[4] = { 8, 1, 2, 0 };   /* off, 3, 1.5, 6 dB per octave */
static const uint8_t INCSTEP[4][4] = { { 0, 0, 0, 0 }, { 1, 0, 0, 0 }, { 1, 0, 1, 0 },
                                       { 1, 1, 1, 0 } };

/* The OPL2's waveforms, by the bits of the phase: where they are silent,
 * where negative, and where they read the quarter backwards. */
static const uint16_t SILENT_MASK[4]   = { 0x000, 0x200, 0x000, 0x100 };
static const uint16_t NEGATIVE_MASK[4] = { 0x200, 0x000, 0x000, 0x000 };
static const uint16_t MIRROR_MASK[4]   = { 0x100, 0x100, 0x100, 0x000 };

/* A waveform at a 10-bit phase: false where it is silent, else its level
 * as -log2 in 1/256 (before the attenuation) and its sign. */
typedef bool (*Wave)(unsigned phase, unsigned *log, bool *negative);

static bool wave_opl2(unsigned w, unsigned phase, unsigned *log, bool *negative)
{
    if (phase & SILENT_MASK[w]) {
        return false;
    }
    *log = LOGSIN[phase & MIRROR_MASK[w] ? ~phase & 0xFF : phase & 0xFF];
    *negative = (phase & NEGATIVE_MASK[w]) != 0;
    return true;
}

static bool wave_sine(unsigned p, unsigned *l, bool *n) { return wave_opl2(0, p, l, n); }
static bool wave_half(unsigned p, unsigned *l, bool *n) { return wave_opl2(1, p, l, n); }
static bool wave_abs(unsigned p, unsigned *l, bool *n) { return wave_opl2(2, p, l, n); }
static bool wave_quarter(unsigned p, unsigned *l, bool *n) { return wave_opl2(3, p, l, n); }

/* The OPL3's: a sine at twice the rate in the first half (4), its absolute
 * value (5), the square (6), the logarithmic saw (7). */
static bool wave_double(unsigned phase, unsigned *log, bool *negative, bool sign)
{
    if (phase & 0x200) {
        return false;
    }
    *log = LOGSIN[(phase & 0x80 ? ~phase << 1 : phase << 1) & 0xFF];
    *negative = sign && (phase & 0x100);
    return true;
}

static bool wave_alternating(unsigned p, unsigned *l, bool *n)
{
    return wave_double(p, l, n, true);
}

static bool wave_camel(unsigned p, unsigned *l, bool *n)
{
    return wave_double(p, l, n, false);
}

static bool wave_square(unsigned phase, unsigned *log, bool *negative)
{
    *log = 0;
    *negative = (phase & 0x200) != 0;
    return true;
}

static bool wave_saw(unsigned phase, unsigned *log, bool *negative)
{
    *negative = (phase & 0x200) != 0;
    *log = (*negative ? (phase & 0x1FF) ^ 0x1FF : phase & 0x1FF) << 3;
    return true;
}

static const Wave WAVES[8] = {
    wave_sine, wave_half, wave_abs, wave_quarter, wave_alternating, wave_camel, wave_square,
    wave_saw,
};

/* The slot of each register offset (the low 5 bits), -1 for none. */
static const int8_t SLOT_OF[32] = {
     0,  2,  4,  1,  3,  5, -1, -1,  6,  8, 10,  7,  9, 11, -1, -1,
    12, 14, 16, 13, 15, 17, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1
};

static const struct { uint8_t bit, slot; } RHYTHM_KEYS[] = {
    { 0x10, BD_MOD }, { 0x10, BD_CAR }, { 0x08, SD }, { 0x04, TOM }, { 0x02, TC }, { 0x01, HH }
};

/* A slot's register offset, with its array in bit 8. */
static unsigned offset_of(unsigned slot)
{
    unsigned local = slot % 18, ch = local / 2;
    return (slot / 18) << 8 | ((ch / 3) * 8 + ch % 3 + (local & 1) * 3);
}

/* A channel's register offset (to add to A0h, B0h, C0h), with its array. */
static unsigned channel_reg(unsigned ch)
{
    return (ch / 9) << 8 | ch % 9;
}

/* The channels the chip has. */
static unsigned channels(const PcOpl *o)
{
    return o->model == PC_OPL_OPL3 ? PC_OPL_CHANNELS : 9u;
}

/* Floor of v / 2^n. */
static int32_t asr(int32_t v, unsigned n)
{
    return v >= 0 ? v >> n : -((-v - 1) >> n) - 1;
}

static uint32_t phase_step(unsigned fnum, unsigned block, unsigned mult2)
{
    return ((((uint32_t)fnum << block) >> 1) * mult2) >> 1;
}

/* ---- Registers ------------------------------------------------------------- */

/* A slot's working values from the registers. */
static void refresh_slot(PcOpl *o, unsigned s)
{
    PcOplSlot *sl = &o->slot[s];
    unsigned ch = s / 2, off = offset_of(s);
    unsigned tuned = o->pair[ch] == 2 ? ch - 3 : ch;   /* a pair plays the first's note */
    unsigned r20 = o->regs[0x20 + off], r40 = o->regs[0x40 + off];
    unsigned r60 = o->regs[0x60 + off], r80 = o->regs[0x80 + off];
    unsigned b0 = o->regs[0xB0 + channel_reg(tuned)];
    unsigned fnum = o->regs[0xA0 + channel_reg(tuned)] | (b0 & 3) << 8, block = (b0 >> 2) & 7;
    unsigned ksv = block << 1 | ((fnum >> (o->regs[0x08] & 0x40 ? 8 : 9)) & 1);
    int ksl = KSL_ROM[fnum >> 6] * 4 - (int)((8 - block) << 5);
    sl->am = (uint8_t)(r20 >> 7);
    sl->vib = (uint8_t)((r20 >> 6) & 1);
    sl->hold = (uint8_t)((r20 >> 5) & 1);
    sl->ks = (uint8_t)(r20 & 0x10 ? ksv : ksv >> 2);
    sl->mult = MULT2[r20 & 15];
    ksl = ksl > 0 ? ksl >> KSL_SHIFT[r40 >> 6] : 0;
    sl->base_att = (uint16_t)((r40 & 63) * 4 + (unsigned)ksl);
    sl->ar = (uint8_t)(r60 >> 4);
    sl->dr = (uint8_t)(r60 & 15);
    sl->sl = (uint8_t)((r80 >> 4) == 15 ? 31 : r80 >> 4);
    sl->rr = (uint8_t)(r80 & 15);
    if (o->opl3_new) {
        sl->wave = (uint8_t)(o->regs[0xE0 + off] & 7);
    } else {
        sl->wave = (uint8_t)(o->regs[0x01] & 0x20 ? o->regs[0xE0 + off] & 3 : 0);
    }
    sl->fnum = (uint16_t)fnum;
    sl->block = (uint8_t)block;
    sl->step = phase_step(fnum, block, sl->mult);
    sl->key = (uint8_t)((sl->key & ~KEY_CHANNEL) | (b0 & 0x20 ? KEY_CHANNEL : 0));
}

static void refresh_all(PcOpl *o)
{
    unsigned s;
    for (s = 0; s < PC_OPL_SLOTS; s++) {
        refresh_slot(o, s);
    }
}

/* ---- Timers ---------------------------------------------------------------- */

static const uint8_t TIMER_SAMPLES[2] = { 4, 16 };   /* 80 and 320 us per count */
static const uint8_t TIMER_MASK[2] = { 0x40, 0x20 }, TIMER_START[2] = { 0x01, 0x02 };
static const uint8_t TIMER_FLAG[2] = { 0x40, 0x20 };

static EmuTime timer_period(const PcOpl *o, unsigned i)
{
    uint64_t clocks = (uint64_t)(256 - o->timer[i].value) * TIMER_SAMPLES[i] *
                      PC_OPL_CLOCKS_PER_SAMPLE;
    EmuTime t = emu_muldiv(clocks, o->master_hz, PC_OPL_HZ_NUM, false);
    return t > 0 ? t : 1;
}

/* CSM mode: timer 1's overflow keys every channel for a sample. */
static void csm_pulse(PcOpl *o)
{
    unsigned s;
    pc_opl_update(o);
    for (s = 0; s < PC_OPL_SLOTS; s++) {
        o->slot[s].key |= KEY_CSM;
    }
    o->csm_pulse = true;
}

/* The overflows of timer `i` up to `now`: the flag is computed when it is
 * looked at, so it needs no events. */
static void timer_catch_up(PcOpl *o, unsigned i, EmuTime now)
{
    PcOplTimer *t = &o->timer[i];
    if (!t->running || now < t->next) {
        return;
    }
    t->next += t->period;   /* the first overflow, at the count it was loaded with */
    t->period = timer_period(o, i);   /* then the count written since */
    if (now >= t->next) {
        t->next += ((now - t->next) / t->period + 1) * t->period;
    }
    if (!t->masked) {
        t->flag = true;
    }
    if (i == 0 && o->csm) {
        csm_pulse(o);
    }
}

static void timers_catch_up(PcOpl *o)
{
    EmuTime now = emu_sched_now(o->sched);
    timer_catch_up(o, 0, now);
    timer_catch_up(o, 1, now);
}

static void csm_schedule(PcOpl *o)
{
    if (o->csm && o->timer[0].running) {
        emu_sched_at(o->sched, o->csm_event, o->timer[0].next);
    } else {
        emu_sched_cancel(o->sched, o->csm_event);
    }
}

static void csm_fired(void *user, EmuTime when)
{
    PcOpl *o = (PcOpl *)user;
    timer_catch_up(o, 0, when);
    csm_schedule(o);
}

static void timer_control(PcOpl *o, uint8_t v)
{
    EmuTime now = emu_sched_now(o->sched);
    unsigned i;
    timers_catch_up(o);
    for (i = 0; i < 2; i++) {
        PcOplTimer *t = &o->timer[i];
        if (v & 0x80) {   /* reset the flags; the rest of the byte is ignored */
            t->flag = false;
            continue;
        }
        t->masked = (v & TIMER_MASK[i]) != 0;
        t->flag = t->flag && !t->masked;
        if ((v & TIMER_START[i]) && !t->running) {
            t->running = true;
            t->period = timer_period(o, i);
            t->next = now + t->period;
        } else if (!(v & TIMER_START[i])) {
            t->running = false;
        }
    }
    csm_schedule(o);
}

static uint8_t status(PcOpl *o)
{
    uint8_t v = o->model == PC_OPL_OPL2 ? 0x06 : 0x00;   /* the YM3812's unused bits: 06h */
    unsigned i;
    timers_catch_up(o);
    for (i = 0; i < 2; i++) {
        v |= o->timer[i].flag ? (uint8_t)(TIMER_FLAG[i] | 0x80) : 0;
    }
    return v;
}

/* ---- Register writes, by group (the address's top 3 bits) ------------------ */

/* A channel's sides: an OPL2's pan; the OPL3's by C0h bits 4 and 5 with
 * NEW set, else both. */
static void refresh_sides(PcOpl *o, unsigned ch)
{
    unsigned c0 = o->regs[0xC0 + channel_reg(ch)];
    if (o->model == PC_OPL_OPL2) {
        o->sides[ch] = (uint8_t)o->pan;
    } else {
        o->sides[ch] = (uint8_t)(o->opl3_new ? (c0 >> 4) & 3 : PC_OPL_BOTH);
    }
}

/* The OPL3's 4-operator pairs (array 1's 04h, with NEW set). */
static void refresh_pairs(PcOpl *o)
{
    unsigned i, ch;
    memset(o->pair, 0, sizeof(o->pair));
    for (i = 0; i < 6 && o->opl3_new; i++) {
        if (o->regs[0x104] & (1u << i)) {
            ch = (i / 3) * 9 + i % 3;
            o->pair[ch] = 1;
            o->pair[ch + 3] = 2;
        }
    }
    for (ch = 0; ch < PC_OPL_CHANNELS; ch++) {
        refresh_sides(o, ch);
    }
    refresh_all(o);
}

static void write_misc(PcOpl *o, unsigned reg)
{
    uint8_t v = o->regs[reg];
    switch (reg) {
    case 0x01: refresh_all(o); break;   /* waveform select enable */
    case 0x02: o->timer[0].value = v; break;
    case 0x03: o->timer[1].value = v; break;
    case 0x04: timer_control(o, v); break;
    case 0x08:   /* CSM, note select */
        timers_catch_up(o);
        o->csm = (v & 0x80) != 0;
        csm_schedule(o);
        refresh_all(o);
        break;
    case 0x104:  /* the OPL3's 4-operator pairs */
        refresh_pairs(o);
        break;
    case 0x105:  /* NEW */
        o->opl3_new = o->model == PC_OPL_OPL3 && (v & 1);
        refresh_pairs(o);
        break;
    default: break;
    }
}

static void write_slot(PcOpl *o, unsigned reg)
{
    int s = SLOT_OF[reg & 0x1F];
    if (s >= 0) {
        refresh_slot(o, (unsigned)s + (reg >> 8) * 18u);
    }
}

static void write_rhythm(PcOpl *o, uint8_t v)
{
    size_t i;
    o->deep_am = (v & 0x80) != 0;
    o->deep_vib = (v & 0x40) != 0;
    o->rhythm = (v & 0x20) != 0;
    for (i = 0; i < CORE_ARRAY_COUNT(RHYTHM_KEYS); i++) {
        PcOplSlot *sl = &o->slot[RHYTHM_KEYS[i].slot];
        bool on = o->rhythm && (v & RHYTHM_KEYS[i].bit);
        sl->key = (uint8_t)((sl->key & ~KEY_RHYTHM) | (on ? KEY_RHYTHM : 0));
    }
}

static void refresh_channel(PcOpl *o, unsigned ch)
{
    refresh_slot(o, ch * 2);
    refresh_slot(o, ch * 2 + 1);
}

static void write_frequency(PcOpl *o, unsigned reg)
{
    unsigned ch = (reg & 0x0F) + (reg >> 8) * 9u;
    if (reg == 0xBD) {
        write_rhythm(o, o->regs[reg]);
    } else if ((reg & 0x0F) < 9) {
        refresh_channel(o, ch);
        if (o->pair[ch] == 1) {
            refresh_channel(o, ch + 3);   /* the pair's second plays the same note */
        }
    }
}

static void write_connection(PcOpl *o, unsigned reg)
{
    unsigned ch = (reg & 0x1F) + (reg >> 8) * 9u;
    if ((reg & 0x1F) < 9) {
        o->feedback[ch] = (uint8_t)((o->regs[reg] >> 1) & 7);
        o->additive[ch] = (uint8_t)(o->regs[reg] & 1);
        refresh_sides(o, ch);
    }
}

typedef void (*RegisterWrite)(PcOpl *o, unsigned reg);

static const RegisterWrite GROUP[8] = {
    write_misc, write_slot, write_slot, write_slot, write_slot, write_frequency,
    write_connection, write_slot
};

/* ---- Synthesis ------------------------------------------------------------- */

/* The chip's counters at the current sample. */
typedef struct Clock {
    unsigned trem;     /* tremolo's attenuation */
    unsigned vibpos;   /* vibrato's eighth of a cycle */
    unsigned low;      /* the envelope counter's low 2 bits */
    unsigned add;      /* the envelope counter's slow rates: 1 + trailing zeros, or 0 */
    bool     odd;      /* the envelope ticks on odd samples */
} Clock;

static void clock_at(const PcOpl *o, Clock *k)
{
    uint64_t n = o->sample, c = n >> 1;
    unsigned pos = (unsigned)((n >> 6) % 210), z = 0;
    k->trem = (pos < 105 ? pos : 210 - pos) >> (o->deep_am ? 2 : 4);
    k->vibpos = (unsigned)(n >> 10) & 7;
    k->odd = (n & 1) != 0;
    k->low = (unsigned)c & 3;
    k->add = 0;
    if (k->odd && c != 0) {
        while (z <= 12 && !(c & 1)) {
            c >>= 1;
            z++;
        }
        k->add = z <= 12 ? z + 1 : 0;
    }
}

static unsigned stage_rate(const PcOplSlot *s)
{
    switch (s->stage) {
    case ATTACK:  return s->ar;
    case DECAY:   return s->dr;
    case SUSTAIN: return s->hold ? 0 : s->rr;
    default:      return s->rr;
    }
}

/* How much the envelope moves this sample, as a shift (0: not at all). */
static unsigned envelope_shift(unsigned reg, unsigned hi, unsigned lo, const Clock *k)
{
    unsigned shift;
    if (reg == 0) {
        return 0;
    }
    if (hi < 12) {   /* slow rates: when the counter's trailing zeros say so */
        unsigned e = hi + k->add;
        if (!k->odd) {
            return 0;
        }
        return e == 12 ? 1 : e == 13 ? (lo >> 1) & 1 : e == 14 ? lo & 1 : 0;
    }
    shift = (hi & 3) + INCSTEP[lo][k->low];
    shift = shift & 4 ? 3 : shift;
    return shift != 0 ? shift : k->odd;
}

/* A step of the envelope; true when a key on restarts the note. */
static bool envelope(PcOplSlot *s, const Clock *k)
{
    bool restart = s->key != 0 && s->stage == RELEASE;
    bool off = (s->env & 0x1F8) == 0x1F8;
    unsigned reg = restart ? s->ar : stage_rate(s);
    unsigned rate = reg * 4 + s->ks, hi = rate >> 2 > 15 ? 15 : rate >> 2;
    unsigned shift = envelope_shift(reg, hi, rate & 3, k);
    int env = s->env, inc = 0;
    if (restart && hi == 15) {
        env = 0;   /* instant attack */
    } else if (s->stage != ATTACK && !restart && off) {
        env = 511;
    }
    switch (s->stage) {
    case ATTACK:   /* exponential: by a fraction of what is left */
        if (s->env == 0) {
            s->stage = DECAY;
        } else if (s->key && shift > 0 && hi != 15) {
            inc = -(int)((s->env + (1u << (4 - shift))) >> (4 - shift));
        }
        break;
    case DECAY:
        if ((s->env >> 4) == s->sl) {
            s->stage = SUSTAIN;
            break;
        }
        /* fall through */
    default:
        if (!off && !restart && shift > 0) {
            inc = 1 << (shift - 1);
        }
        break;
    }
    s->env = (uint16_t)((unsigned)(env + inc) & 0x1FF);
    if (restart) {
        s->stage = ATTACK;
    }
    if (s->key == 0) {
        s->stage = RELEASE;
    }
    return restart;
}

static uint32_t vibrato_step(const PcOplSlot *s, const Clock *k, bool deep)
{
    unsigned range = (s->fnum >> 7) & 7;
    if (!(k->vibpos & 3)) {
        range = 0;
    } else if (k->vibpos & 1) {
        range >>= 1;
    }
    range >>= deep ? 0 : 1;
    return phase_step(k->vibpos & 4 ? s->fnum - range : s->fnum + range, s->block, s->mult);
}

/* The slot's attenuation and envelope for this sample, and its phase
 * (10 bits) before it moves on. */
CORE_FORCE_INLINE unsigned advance(const PcOpl *o, PcOplSlot *s, const Clock *k)
{
    unsigned att = s->env + s->base_att + (s->am ? k->trem : 0), phase;
    bool restart;
    s->att = (uint16_t)(att > 511 ? 511 : att);
    restart = envelope(s, k);
    phase = (s->phase >> 9) & 0x3FF;
    if (restart) {
        s->phase = 0;
    }
    s->phase = (s->phase + (s->vib ? vibrato_step(s, k, o->deep_vib) : s->step)) & PHASE_MASK;
    return phase;
}

/* The slot's output at `phase` (modulation added). */
CORE_FORCE_INLINE int32_t operate(PcOplSlot *s, unsigned phase)
{
    unsigned log, level;
    bool negative;
    int32_t v;
    s->last = s->out;
    phase &= 0x3FF;
    if (s->att >= SILENT_ATT) {
        s->out = 0;
        return 0;
    }
    if (s->wave < 4) {   /* the OPL2's, inline */
        unsigned w = s->wave;
        if (phase & SILENT_MASK[w]) {
            s->out = 0;
            return 0;
        }
        log = LOGSIN[phase & MIRROR_MASK[w] ? ~phase & 0xFF : phase & 0xFF];
        negative = (phase & NEGATIVE_MASK[w]) != 0;
    } else if (!WAVES[s->wave](phase, &log, &negative)) {
        s->out = 0;
        return 0;
    }
    level = log + ((unsigned)s->att << 3);
    v = level >= 0x1000 ? 0 : (int32_t)(((unsigned)EXP[level & 0xFF] << 1) >> (level >> 8));
    s->out = negative ? -v - 1 : v;
    return s->out;
}

/* The first operator's input: its last two outputs, by the feedback. */
static unsigned feedback(const PcOpl *o, unsigned ch)
{
    const PcOplSlot *m = &o->slot[ch * 2];
    unsigned fb = o->feedback[ch];
    return fb != 0 ? (unsigned)asr(m->last + m->out, 9 - fb) : 0;
}

static bool idle(const PcOplSlot *s)
{
    return s->key == 0 && s->stage == RELEASE && s->env == 511;
}

/* An idle slot sounds nothing and its envelope stays; only its oscillator
 * moves (vibrato aside). */
static void idle_step(PcOplSlot *s)
{
    s->phase = (s->phase + s->step) & PHASE_MASK;
    s->out = s->last = 0;
}

static int32_t channel(PcOpl *o, unsigned ch, const Clock *k)
{
    PcOplSlot *m = &o->slot[ch * 2], *c = m + 1;
    unsigned pm, pc;
    int32_t mo, co;
    if (idle(m) && idle(c)) {
        idle_step(m);
        idle_step(c);
        return 0;
    }
    pm = advance(o, m, k);
    pc = advance(o, c, k);
    mo = operate(m, pm + feedback(o, ch));
    co = operate(c, pc + (o->additive[ch] ? 0 : (unsigned)mo));
    return o->additive[ch] ? mo + co : co;
}

/* An OPL3 pair of channels `ch` and `ch` + 3 as four operators, by their
 * two CNT bits: FM-FM (1 > 2 > 3 > 4), AM-FM (1 + 2 > 3 > 4), FM-AM
 * (1 > 2 + 3 > 4), AM-AM (1 + 2 > 3 + 4). */
static int32_t four_operators(PcOpl *o, unsigned ch, const Clock *k)
{
    PcOplSlot *s1 = &o->slot[ch * 2], *s2 = s1 + 1, *s3 = &o->slot[(ch + 3) * 2], *s4 = s3 + 1;
    unsigned p1, p2, p3, p4, algorithm = o->additive[ch] | o->additive[ch + 3] << 1;
    int32_t o1, o2, o3, o4;
    if (idle(s1) && idle(s2) && idle(s3) && idle(s4)) {
        idle_step(s1);
        idle_step(s2);
        idle_step(s3);
        idle_step(s4);
        return 0;
    }
    p1 = advance(o, s1, k);
    p2 = advance(o, s2, k);
    p3 = advance(o, s3, k);
    p4 = advance(o, s4, k);
    o1 = operate(s1, p1 + feedback(o, ch));
    o2 = operate(s2, p2 + (algorithm & 1 ? 0 : (unsigned)o1));
    o3 = operate(s3, p3 + (algorithm == 2 ? 0 : (unsigned)o2));
    o4 = operate(s4, p4 + (algorithm == 3 ? 0 : (unsigned)o3));
    switch (algorithm) {
    case 0:  return o4;
    case 1:  return o1 + o4;
    case 2:  return o2 + o4;
    default: return o1 + o3 + o4;
    }
}

/* Channels 6 to 8 in rhythm mode: the bass drum is channel 6 (only its
 * carrier sounds); the hi-hat, snare and cymbal take their phases from the
 * hi-hat's and the cymbal's oscillators and the noise; the tom is a sine.
 * The rhythm sounds come out at twice a channel's level, each to its
 * channel's sides (bass drum 6; hi-hat and snare 7; tom and cymbal 8). */
static void rhythm(PcOpl *o, const Clock *k, int32_t out[3])
{
    PcOplSlot *s = o->slot;
    unsigned bm = advance(o, &s[BD_MOD], k), bc = advance(o, &s[BD_CAR], k);
    unsigned hh = advance(o, &s[HH], k), sd_unused = advance(o, &s[SD], k);
    unsigned tom = advance(o, &s[TOM], k), tc = advance(o, &s[TC], k);
    unsigned noise = o->noise & 1, b8 = (hh >> 8) & 1;
    unsigned x = (((hh >> 2) ^ (hh >> 7)) | ((hh >> 3) ^ (tc >> 5)) | ((tc >> 3) ^ (tc >> 5))) & 1;
    int32_t mo = operate(&s[BD_MOD], bm + feedback(o, 6));
    CORE_UNUSED(sd_unused);   /* the snare's phase comes from the hi-hat's */
    out[0] = operate(&s[BD_CAR], bc + (o->additive[6] ? 0 : (unsigned)mo)) * 2;
    out[1] = operate(&s[HH], x << 9 | ((x ^ noise) ? 0xD0u : 0x34u)) * 2;
    out[1] += operate(&s[SD], b8 << 9 | (b8 ^ noise) << 8) * 2;
    out[2] = operate(&s[TOM], tom) * 2;
    out[2] += operate(&s[TC], x << 9 | 0x80) * 2;
}

static int32_t clamp16(int32_t v)
{
    return v > 32767 ? 32767 : v < -32768 ? -32768 : v;
}

/* A sample, left and right. */
static void generate(PcOpl *o, int32_t out[2])
{
    Clock k;
    unsigned ch, count = channels(o), bit;
    int32_t left = 0, right = 0;
    clock_at(o, &k);
    for (ch = 0; ch < count; ch++) {
        int32_t v;
        if (o->pair[ch] == 2 || (o->rhythm && ch >= 6 && ch < 9)) {
            continue;   /* played by its pair's first, or a rhythm channel */
        }
        v = o->pair[ch] == 1 ? four_operators(o, ch, &k) : channel(o, ch, &k);
        left += o->sides[ch] & PC_OPL_LEFT ? v : 0;
        right += o->sides[ch] & PC_OPL_RIGHT ? v : 0;
    }
    if (o->rhythm) {
        int32_t drums[3];
        rhythm(o, &k, drums);
        for (ch = 0; ch < 3; ch++) {
            left += o->sides[6 + ch] & PC_OPL_LEFT ? drums[ch] : 0;
            right += o->sides[6 + ch] & PC_OPL_RIGHT ? drums[ch] : 0;
        }
    }
    bit = ((o->noise >> 14) ^ o->noise) & 1;
    o->noise = o->noise >> 1 | bit << 22;
    o->sample++;
    if (o->csm_pulse) {   /* CSM's key on lasts a sample */
        unsigned s;
        for (s = 0; s < PC_OPL_SLOTS; s++) {
            o->slot[s].key &= (uint8_t)~KEY_CSM;
        }
        o->csm_pulse = false;
    }
    out[0] = clamp16((left * GAIN * o->gain[0]) >> 12);
    out[1] = clamp16((right * GAIN * o->gain[1]) >> 12);
}

static bool silent(const PcOpl *o)
{
    unsigned s;
    for (s = 0; s < PC_OPL_SLOTS; s++) {
        if (!idle(&o->slot[s])) {
            return false;
        }
    }
    return true;
}

/* `n` samples of silence: only the oscillators move on. */
static void skip(PcOpl *o, uint64_t n)
{
    unsigned s;
    for (s = 0; s < PC_OPL_SLOTS; s++) {
        PcOplSlot *sl = &o->slot[s];
        sl->phase = (uint32_t)((sl->phase + n * sl->step) & PHASE_MASK);
        sl->out = sl->last = 0;
    }
    o->sample += n;
}

static void render(void *user, uint64_t to)
{
    PcOpl *o = (PcOpl *)user;
    uint64_t f = o->done > o->sound->base ? o->done : o->sound->base;
    if (!emu_sound_on(o->sound) || f >= to) {
        o->done = to > o->done ? to : o->done;
        return;
    }
    if ((o->a[0] | o->a[1] | o->b[0] | o->b[1]) == 0 && silent(o)) {
        uint64_t total = o->frac + (to - f) * PC_OPL_HZ_NUM;
        skip(o, total / FRAME_DEN);
        o->frac = (uint32_t)(total % FRAME_DEN);
        o->done = to;
        return;
    }
    for (; f < to; f++) {   /* each frame between the two samples around it */
        int32_t *mix, weight;
        unsigned side;
        o->frac += PC_OPL_HZ_NUM;
        while (o->frac >= FRAME_DEN) {
            o->frac -= FRAME_DEN;
            o->a[0] = o->b[0];
            o->a[1] = o->b[1];
            generate(o, o->b);
        }
        mix = emu_sound_at(o->sound, f);
        weight = (int32_t)(((uint64_t)o->frac << 15) / FRAME_DEN);   /* where between a and b */
        for (side = 0; side < 2; side++) {
            mix[side] += o->a[side] + (int32_t)(((o->b[side] - o->a[side]) * weight) >> 15);
        }
    }
    o->done = to;
}

/* ---- Interface ------------------------------------------------------------- */

void pc_opl_init(PcOpl *o, EmuSound *sound, EmuSched *sched, uint64_t master_hz)
{
    memset(o, 0, sizeof(*o));
    o->sound = sound;
    o->sched = sched;
    o->master_hz = master_hz;
    o->model = PC_OPL_OPL2;
    o->pan = PC_OPL_BOTH;
    o->gain[0] = o->gain[1] = 4096;
    o->csm_event = emu_sched_add(sched, "opl csm", csm_fired, o);
    emu_sound_add_source(sound, render, o);
    pc_opl_reset(o);
}

void pc_opl_set_model(PcOpl *o, PcOplModel model, unsigned pan)
{
    pc_opl_update(o);
    o->model = model;
    o->pan = pan;
    pc_opl_reset(o);
}

void pc_opl_set_gain(PcOpl *o, const int32_t gain[2])
{
    if (gain[0] != o->gain[0] || gain[1] != o->gain[1]) {
        pc_opl_update(o);
        o->gain[0] = gain[0];
        o->gain[1] = gain[1];
    }
}

void pc_opl_reset(PcOpl *o)
{
    unsigned s;
    pc_opl_update(o);
    memset(o->regs, 0, sizeof(o->regs));
    memset(o->slot, 0, sizeof(o->slot));
    memset(o->timer, 0, sizeof(o->timer));
    memset(o->feedback, 0, sizeof(o->feedback));
    memset(o->additive, 0, sizeof(o->additive));
    o->address = 0;
    o->rhythm = o->deep_am = o->deep_vib = o->csm = o->csm_pulse = o->opl3_new = false;
    o->noise = 1;
    for (s = 0; s < PC_OPL_SLOTS; s++) {
        o->slot[s].env = 511;
        o->slot[s].stage = RELEASE;
    }
    refresh_pairs(o);
    emu_sched_cancel(o->sched, o->csm_event);
}

uint8_t pc_opl_read(PcOpl *o, unsigned index)
{
    return index == 0 ? status(o) : 0xFF;
}

void pc_opl_write(PcOpl *o, unsigned index, uint8_t value)
{
    unsigned array = o->model == PC_OPL_OPL3 ? (index >> 1) & 1 : 0;   /* an OPL2 sees it twice */
    unsigned reg;
    if (!(index & 1)) {
        o->address = (uint16_t)(array << 8 | value);
        return;
    }
    pc_opl_update(o);
    reg = o->address;
    o->regs[reg] = value;
    GROUP[(reg & 0xFF) >> 5](o, reg);
}

void pc_opl_update(PcOpl *o)
{
    render(o, emu_sound_frame(o->sound));
}
