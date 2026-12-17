/*
 * emu/tms9918/tms9918.c - The TMS9918 family (see tms9918.h): time, the
 * ports, the TMS modes and the V9938's; mode 4 in tms9918_mode4.c.
 *
 * Positions in a line are master ticks from its horizontal sync. The
 * picture's first column is the left border's first pixel (pixel 50);
 * a line is built whole into `line` from the registers and VRAM of the
 * moment and its columns copied as time passes; a register or VRAM byte
 * changed drops the built line, so what follows is built again.
 */
#include "emu/tms9918/tms9918_internal.h"

#include "core/bytes.h"

#include <stddef.h>
#include <string.h>

#define PICTURE_START   200u     /* ticks: the left border's first pixel */
#define GFX_ACTIVE_COL  TMS_GFX_ACTIVE_COL
#define TEXT_ACTIVE_COL 19u
#define V99_TEXT_COL    22u      /* the V9938's text: 3 pixels right of the TMS's (openMSX) */
#define V99_RIGHT_BORDER (PICTURE_START + (GFX_ACTIVE_COL + 256u) * TMS_TICKS_PER_PIXEL)
#define V99_REQUEST_SEEN  29u    /* ticks from a CPU's port access to the V9938 seeing it */
#define V99_LOOKAHEAD     16u    /* then to its first slot */
#define V99_READ_SAMPLE   9u     /* a read sees an access whose slot is this soon after it */
#define V99_DUMMY_FROM    18u    /* a request this many ticks (to 21) before a tight slot it ... */
#define V99_DUMMY_TO      22u    /* ... would have had: the slot spent on a dummy read */
#define V99_TIGHT         6u     /* a slot this soon after the one before it: the CPU's never */
#define V99_PADDING_SPAN  8u     /* ticks a request can come before a late slot and be lost */
#define NO_DUMMY          UINT64_MAX
#define GRID_SWITCH     162u     /* the access table changes at this tick */
#define ACTIVE_PIXEL    62u      /* H counter 00h: pixels from the line's start */
#define SEGA_V_CHANGE   152u     /* ticks: the Sega chips' V counter steps (H counter F4h) */
#define H_JUMP_PIXEL    296u     /* the H counter jumps here (pixels from the active area) ... */
#define H_JUMP_TO       0xE9u    /* ... from 93h to E9h */
#define COLLISION_DELAY 10u      /* pixels: mode 4's collision flag after the pixels meet */

const TmsChipInfo tms_chips[TMS_CHIP_COUNT] = {
    /* name           lines pal sega   masks  tall   v99    gg     lcd */
    { "TMS9918A",      262, 0, false, false, false, false, false, false },
    { "TMS9929A",      313, 1, false, false, false, false, false, false },
    { "315-5124",      262, 0, true,  true,  false, false, false, false },
    { "315-5124 PAL",  313, 1, true,  true,  false, false, false, false },
    { "315-5246",      262, 0, true,  false, true,  false, false, false },
    { "315-5246 PAL",  313, 1, true,  false, true,  false, false, false },
    { "315-5378",      262, 0, true,  false, true,  false, true,  false },
    { "315-5378 SMS",  262, 0, true,  false, true,  false, false, true  },
    { "V9938",         262, 0, false, false, false, true,  false, false },
};

/* The frame's lines by TV system and the mode's lines (192, 224, 240, 212): MacDonald's VDP
 * document §11; the TMS chips' the data manual's (192); the V9938's 212 ten lines more each
 * side (openMSX). NTSC has no 240 lines (the picture rolls): its 262 lines kept, the borders
 * where they fit. */
static const TmsLayout LAYOUTS[2][4] = {
    { { 27, 192, 24, 262 }, { 11, 224, 8, 262 }, { 0, 240, 3, 262 }, { 17, 212, 14, 262 } },
    { { 54, 192, 48, 313 }, { 38, 224, 32, 313 }, { 30, 240, 24, 313 }, { 44, 212, 38, 313 } },
};

/* The V counter's runs from the first active line, by TV system and lines (MacDonald). */
typedef struct VRun {
    uint8_t  first;
    uint16_t count;
} VRun;

static const VRun V_RUNS[2][3][3] = {
    { { { 0x00, 0xDB }, { 0xD5, 0x2B }, { 0, 0 } },
      { { 0x00, 0xEB }, { 0xE5, 0x1B }, { 0, 0 } },
      { { 0x00, 0x100 }, { 0x00, 0x06 }, { 0, 0 } } },
    { { { 0x00, 0xF3 }, { 0xBA, 0x46 }, { 0, 0 } },
      { { 0x00, 0x100 }, { 0x00, 0x03 }, { 0xCA, 0x36 } },
      { { 0x00, 0x100 }, { 0x00, 0x0B }, { 0xD2, 0x2E } } },
};

/* The TMS modes' colors on the Sega chips (SMS Power's table, --BBGGRR). */
static const uint16_t SEGA_TMS_COLORS[16] = {
    0x00, 0x00, 0x08, 0x0C, 0x10, 0x30, 0x01, 0x3C, 0x02, 0x03, 0x05, 0x0F, 0x04, 0x33, 0x15, 0x3F,
};

/* The same on the 315-5378: each 2-bit level times 5, a 4-bit one (BBBBGGGGRRRR). */
static const uint16_t GG_TMS_COLORS[16] = {
    0x000, 0x000, 0x0A0, 0x0F0, 0x500, 0xF00, 0x005, 0xFF0,
    0x00A, 0x00F, 0x055, 0x0FF, 0x050, 0xF0F, 0x555, 0xFFF,
};

/* ---- The CPU's access slots (openMSX's VDPAccessSlots for the TMS99x8) ---- */

/* A V9938 table's timing (openMSX's VDPAccessSlots Timing, measured): the memory cycles that
 * pad its line to 1368 ticks (each ending at tick `at`, `cycles` longer: a delay counted in
 * memory cycles does not see them); the cycle its sprites add to each command engine step;
 * its late slots (all but `plain`, if `late_lead`): they want `late_lead` ticks more of the
 * CPU's lookahead and free its request buffer a tick before their access, not after. */
typedef struct SlotPad {
    uint16_t at;                  /* 0: none */
    uint8_t  cycles;
} SlotPad;

typedef struct SlotTiming {
    SlotPad  pad[3];
    uint8_t  extra;
    uint8_t  late_lead;
    uint16_t plain[2];
} SlotTiming;

typedef struct TmsSlots {
    const uint16_t   *slots;
    unsigned          count;
    const SlotTiming *timing;
} SlotTable;

static const SlotTiming NO_TIMING = { { { 0, 0 }, { 0, 0 }, { 0, 0 } }, 0, 0, { 0, 0 } };

static const uint16_t SLOTS_GFX12[] = {
    4, 12, 20, 28, 116, 124, 132, 140, 220, 348, 476, 604, 732, 860, 988, 1116, 1236,
    1244, 1364,
};
static const uint16_t SLOTS_GFX3[] = {
    4,    12,   20,   28,   116,  124,  132,  140,  220,  228,  260,  292,  324,
    348,  356,  388,  420,  452,  476,  484,  516,  548,  580,  604,  612,  644,
    676,  708,  732,  740,  772,  804,  836,  860,  868,  900,  932,  964,  988,
    996,  1028, 1060, 1092, 1116, 1124, 1156, 1188, 1220, 1236, 1244, 1364,
};
static const uint16_t SLOTS_TEXT[] = {
    4, 12, 20, 28, 36, 44, 52, 60, 68, 76, 84, 92, 100, 108, 116, 124, 132, 140, 148, 156,
    164, 172, 180, 188, 196, 204, 212, 220, 228, 244, 268, 292, 316, 340, 364, 388, 412,
    436, 460, 484, 508, 532, 556, 580, 604, 628, 652, 676, 700, 724, 748, 772, 796, 820,
    844, 868, 892, 916, 940, 964, 988, 1012, 1036, 1060, 1084, 1108, 1132, 1156, 1180, 1196,
    1204, 1212, 1220, 1228, 1236, 1244, 1252, 1260, 1268, 1276, 1284, 1292, 1300, 1308,
    1316, 1324, 1332, 1340, 1348, 1356, 1364,
};
static const uint16_t SLOTS_OFF[] = {
    4, 12, 20, 28, 36, 44, 52, 60, 68, 76, 84, 92, 100, 108, 116, 124, 132, 140, 148, 156,
    164, 172, 180, 188, 196, 204, 220, 236, 252, 268, 284, 300, 316, 332, 348, 364, 380,
    396, 412, 428, 444, 460, 476, 492, 508, 524, 540, 556, 572, 588, 604, 620, 636, 652,
    668, 684, 700, 716, 732, 748, 764, 780, 796, 812, 828, 844, 860, 876, 892, 908, 924,
    940, 956, 972, 988, 1004, 1020, 1036, 1052, 1068, 1084, 1100, 1116, 1132, 1148, 1164,
    1180, 1196, 1212, 1228, 1236, 1244, 1252, 1260, 1268, 1276, 1284, 1292, 1300, 1308,
    1316, 1324, 1332, 1340, 1348, 1356, 1364,
};

/* The V9938's (openMSX's VDPAccessSlots, a line's): the display off (and bitmap modes'
 * borders), bitmap modes with sprites and without, the character modes, text. */
static const uint16_t V99_SLOTS_OFF[] = {
    0,    8,    16,   24,   32,   40,   48,   56,   64,   72,   80,   88,   96,   104,
    112,  120,  164,  172,  180,  188,  196,  204,  212,  220,  228,  236,  244,  252,
    260,  268,  276,  292,  300,  308,  316,  324,  332,  340,  348,  356,  364,  372,
    380,  388,  396,  404,  420,  428,  436,  444,  452,  460,  468,  476,  484,  492,
    500,  508,  516,  524,  532,  548,  556,  564,  572,  580,  588,  596,  604,  612,
    620,  628,  636,  644,  652,  660,  676,  684,  692,  700,  708,  716,  724,  732,
    740,  748,  756,  764,  772,  780,  788,  804,  812,  820,  828,  836,  844,  852,
    860,  868,  876,  884,  892,  900,  908,  916,  932,  940,  948,  956,  964,  972,
    980,  988,  996,  1004, 1012, 1020, 1028, 1036, 1044, 1060, 1068, 1076, 1084, 1092,
    1100, 1108, 1116, 1124, 1132, 1140, 1148, 1156, 1164, 1172, 1188, 1196, 1204, 1212,
    1220, 1228, 1268, 1276, 1284, 1292, 1300, 1308, 1316, 1324, 1334, 1344, 1352, 1360,
};
static const uint16_t V99_SLOTS_SPRITES_OFF[] = {
    6,    14,   22,   30,   38,   46,   54,   62,   70,   78,   86,   94,   102,  110,
    118,  162,  170,  182,  188,  214,  220,  246,  252,  278,  310,  316,  342,  348,
    374,  380,  406,  438,  444,  470,  476,  502,  508,  534,  566,  572,  598,  604,
    630,  636,  662,  694,  700,  726,  732,  758,  764,  790,  822,  828,  854,  860,
    886,  892,  918,  950,  956,  982,  988,  1014, 1020, 1046, 1078, 1084, 1110, 1116,
    1142, 1148, 1174, 1206, 1212, 1266, 1274, 1282, 1290, 1298, 1306, 1314, 1322, 1332,
    1342, 1350, 1358, 1366,
};
static const uint16_t V99_SLOTS_SPRITES_ON[] = {
    28,  92,  162, 170, 188, 220, 252, 316,  348,  380,  444,  476,  508,  572,  604, 636,
    700, 732, 764, 828, 860, 892, 956, 988, 1020, 1084, 1116, 1148, 1212, 1264, 1330,
};
static const uint16_t V99_SLOTS_CHAR[] = {
    32,  96,  166, 174, 188, 220, 252, 316,  348,  380,  444,  476,  508,  572,  604, 636,
    700, 732, 764, 828, 860, 892, 956, 988, 1020, 1084, 1116, 1148, 1212, 1268, 1334,
};
static const uint16_t V99_SLOTS_TEXT[] = {
    2,    10,   18,   26,   34,   42,   50,   58,   66,   166,  174,  182,  190,  198,
    206,  214,  222,  312,  408,  504,  600,  696,  792,  888,  984,  1080, 1176, 1206,
    1214, 1222, 1230, 1238, 1246, 1254, 1262, 1270, 1278, 1286, 1294, 1302, 1310, 1318,
    1326, 1336, 1346, 1354, 1362,
};

/* The mode as an index: M1, M2, M3 as bits 0-2, the V9938's M4, M5 as bits 3-4 (kept in
 * `mode` as the registers change: mode_of). */
static unsigned mode_from_registers(const Tms9918 *t)
{
    unsigned mode = ((t->reg[1] & TMS_R1_M1) ? 1u : 0u) | ((t->reg[1] & TMS_R1_M2) ? 2u : 0u) |
                    ((t->reg[0] & TMS_R0_M3) ? 4u : 0u);
    return t->chip->v99 ? mode | (unsigned)(t->reg[0] & (TMS_R0_M4 | TMS_R0_M5)) << 1 : mode;
}

/* Each mode's kind: graphics 1/2 (and the V9938's 3), text, multicolor, and the undocumented
 * mixes as the TMS chips show them (openMSX's CharacterConverter): M1 + M3 text and M2 + M3
 * multicolor with graphics 2's pattern table in quarters, M1 + M2 (with M3 or not) stripes
 * without VRAM; the V9938's text 2 and bitmap modes, and its blank ones (the mixes). */
typedef enum Kind {
    KIND_GFX, KIND_GFX2, KIND_TEXT, KIND_MULTI, KIND_STRIPES, KIND_TEXT2, KIND_BITMAP, KIND_BLANK
} Kind;

typedef void (*LineFn)(const Tms9918 *t, unsigned y, uint8_t *p);

typedef struct Mode {
    LineFn  line;             /* its active area's pixels */
    uint8_t kind;
    uint8_t sprites;          /* its sprite mode: 0 none (its line from text's column), 1, 2 */
    uint8_t form;             /* how the V9938's line holds it (TmsForm) */
    bool    tp;               /* R8's TP makes its color 0 a color (not text's or multicolor's) */
    bool    planar;           /* VRAM's banks interleaved */
    uint8_t bitmap;           /* graphics 4-7: 1-4 (the command engine's modes), else 0 */
} Mode;

static const Mode *mode_info(const Tms9918 *t);

static unsigned mode_of(const Tms9918 *t)
{
    return t->mode;
}

/* Whether the chip is a TMS: 4K mode's addresses, its slots, a register write's address. */
static bool tms_family(const Tms9918 *t)
{
    return !t->chip->sega && !t->chip->v99;
}

static const SlotTable *v99_slot_table(const Tms9918 *t, bool display)
{
    static const SlotTiming OFF_TIMING = { { { 1334, 2 }, { 1344, 2 }, { 0, 0 } }, 0, 0,
                                           { 0, 0 } };
    static const SlotTiming BARE_TIMING = { { { 1332, 2 }, { 1342, 2 }, { 0, 0 } }, 0, 0,
                                            { 0, 0 } };
    static const SlotTiming SPRITES_TIMING = { { { 1330, 2 }, { 1337, 1 }, { 1348, 1 } }, 1, 2,
                                               { 162, 170 } };
    static const SlotTiming CHAR_TIMING = { { { 0, 0 }, { 0, 0 }, { 0, 0 } }, 0, 2,
                                            { 166, 174 } };
    static const SlotTable OFF = { V99_SLOTS_OFF, CORE_ARRAY_COUNT(V99_SLOTS_OFF),
                                   &OFF_TIMING };
    static const SlotTable BARE = { V99_SLOTS_SPRITES_OFF,
                                    CORE_ARRAY_COUNT(V99_SLOTS_SPRITES_OFF), &BARE_TIMING };
    static const SlotTable SPRITES = { V99_SLOTS_SPRITES_ON,
                                       CORE_ARRAY_COUNT(V99_SLOTS_SPRITES_ON), &SPRITES_TIMING };
    static const SlotTable CHAR = { V99_SLOTS_CHAR, CORE_ARRAY_COUNT(V99_SLOTS_CHAR),
                                    &CHAR_TIMING };
    static const SlotTable TEXT = { V99_SLOTS_TEXT, CORE_ARRAY_COUNT(V99_SLOTS_TEXT),
                                    &NO_TIMING };
    unsigned kind = mode_info(t)->kind;
    if (kind == KIND_TEXT || kind == KIND_TEXT2) {
        return &TEXT;
    }
    if (kind != KIND_BITMAP) {                  /* the display and sprites not counting */
        return &CHAR;
    }
    return !display || !(t->reg[1] & TMS_R1_BLANK) ? &OFF : (t->reg[8] & TMS_R8_SPD) ? &BARE
                                                                                  : &SPRITES;
}

static const SlotTable *slot_table(const Tms9918 *t, bool display)
{
    static const SlotTable GFX12 = { SLOTS_GFX12, CORE_ARRAY_COUNT(SLOTS_GFX12), &NO_TIMING };
    static const SlotTable GFX3 = { SLOTS_GFX3, CORE_ARRAY_COUNT(SLOTS_GFX3), &NO_TIMING };
    static const SlotTable TEXT = { SLOTS_TEXT, CORE_ARRAY_COUNT(SLOTS_TEXT), &NO_TIMING };
    static const SlotTable OFF = { SLOTS_OFF, CORE_ARRAY_COUNT(SLOTS_OFF), &NO_TIMING };
    if (t->chip->v99) {
        return v99_slot_table(t, display);
    }
    if (!display || !(t->reg[1] & TMS_R1_BLANK)) {
        return &OFF;
    }
    switch (mode_info(t)->kind) {
    case KIND_TEXT: return &TEXT;
    case KIND_MULTI: return mode_of(t) == 2u ? &GFX3 : &GFX12;
    default: return &GFX12;
    }
}

/* What follows from the registers, after they change: the mode, the CPU's slot tables (the
 * command engine stopped outside the bitmap modes). */
static void follow_registers(Tms9918 *t)
{
    unsigned display;
    t->mode = (uint8_t)mode_from_registers(t);
    t->planar = mode_info(t)->planar;
    t->bitmap = mode_info(t)->bitmap;
    tms_cmd_mode_changed(t);
    for (display = 0; display < 2; display++) {
        t->slot_table[display] = slot_table(t, display != 0);
    }
}

static uint64_t frame_ticks(const Tms9918 *t)
{
    return (uint64_t)t->layout.lines * TMS_TICKS_PER_LINE;
}

/* The mode's lines as an index: 0 192, 1 224, 2 240 (the 315-5246's mode 4 with R0's M3),
 * 3 212 (the V9938's R9). */
static unsigned lines_index(const Tms9918 *t)
{
    unsigned bits = t->reg[1] & (TMS_R1_224 | TMS_R1_240);
    if (t->chip->v99) {
        return (t->reg[9] & TMS_R9_212) ? 3u : 0u;
    }
    if (!t->chip->tall || !tms_mode4(t) || !(t->reg[0] & TMS_R0_M3)) {
        return 0;
    }
    return bits == TMS_R1_224 ? 1u : bits == TMS_R1_240 ? 2u : 0u;
}

static TmsLayout layout_of(const Tms9918 *t)
{
    unsigned pal = t->chip->v99 ? (t->reg[9] & TMS_R9_PAL) != 0 : t->chip->pal;
    return LAYOUTS[pal][lines_index(t)];
}

/* The frame's lines as an index, as lines_index gave them at its start. */
static unsigned layout_index(const Tms9918 *t)
{
    return t->layout.active == 224u ? 1u : t->layout.active == 240u ? 2u : 0u;
}

/* The active lines' index of frame line `l` (0 the first active line). */
static unsigned active_index(const Tms9918 *t, unsigned l)
{
    return (l + t->layout.lines - t->layout.top) % t->layout.lines;
}

/* The Sega chips' V counter on frame line `l` (after its step). */
static uint8_t v_of_line(const Tms9918 *t, unsigned l)
{
    const VRun *run = V_RUNS[t->chip->pal][layout_index(t)];
    unsigned y = active_index(t, l);
    while (y >= run->count) {
        y -= run->count;
        run++;
    }
    return (uint8_t)(run->first + y);
}

/* Whether the display's table applies at tick `pos` of frame line `l`:
 * from tick 162 of the line before the active area to tick 162 of the
 * line after it. */
static bool display_grid(const Tms9918 *t, unsigned l, unsigned pos)
{
    uint64_t at = (uint64_t)l * TMS_TICKS_PER_LINE + pos;
    uint64_t from = (uint64_t)(t->layout.top - 1u) * TMS_TICKS_PER_LINE + GRID_SWITCH;
    return at >= from && at < from + (uint64_t)(t->layout.active + 1u) * TMS_TICKS_PER_LINE;
}

/* The index of the table's first slot in [from, to), or its count if none (its slots
 * ascend). */
static unsigned first_slot(const SlotTable *table, unsigned from, unsigned to)
{
    unsigned lo = 0, hi = table->count;
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2u;
        if (table->slots[mid] < from) {
            lo = mid + 1u;
        } else {
            hi = mid;
        }
    }
    return lo < table->count && table->slots[lo] < to ? lo : table->count;
}

/* A slot: its tick, its table and its index there. */
typedef struct Slot {
    uint64_t         at;
    const SlotTable *table;
    unsigned         index;
} Slot;

/* Frame line `*l` and tick `*pos` of tick `at`. */
static void line_of(const Tms9918 *t, uint64_t at, unsigned *l, unsigned *pos)
{
    uint64_t rel = at - t->frame_start, frame = frame_ticks(t);
    while (rel >= frame) {
        rel -= frame;
    }
    *l = (unsigned)(rel / TMS_TICKS_PER_LINE);
    *pos = (unsigned)(rel - (uint64_t)*l * TMS_TICKS_PER_LINE);
}

/* The first CPU slot at or after `at` (master ticks, from the frame under way). */
static Slot find_slot(const Tms9918 *t, uint64_t at)
{
    unsigned l, pos;
    uint64_t line_start;
    line_of(t, at, &l, &pos);
    line_start = at - pos;
    for (;;) {
        unsigned half;
        for (half = 0; half < 2; half++) {
            unsigned from = half ? GRID_SWITCH : 0u, to = half ? TMS_TICKS_PER_LINE : GRID_SWITCH;
            const SlotTable *table = t->slot_table[display_grid(t, l, from)];
            unsigned i = first_slot(table, CORE_MAX(from, pos), to);
            if (i < table->count) {
                Slot s;
                s.at = line_start + table->slots[i];
                s.table = table;
                s.index = i;
                return s;
            }
        }
        line_start += TMS_TICKS_PER_LINE;
        l = (l + 1u) % t->layout.lines;
        pos = 0;
    }
}

static uint64_t next_slot(const Tms9918 *t, uint64_t at)
{
    return find_slot(t, at).at;
}

uint64_t tms_next_slot(const Tms9918 *t, uint64_t at)
{
    return next_slot(t, at);
}

/* Whether a slot is a tight one (the V9938's sprites-off table's: V99_TIGHT after the one
 * before), a late one. */
static bool tight(const SlotTable *table, unsigned i)
{
    return i > 0 && table->slots[i - 1u] + V99_TIGHT == table->slots[i];
}

static bool late(Slot s)
{
    const SlotTiming *timing = s.table->timing;
    uint16_t at = s.table->slots[s.index];
    return timing->late_lead != 0 && at != timing->plain[0] && at != timing->plain[1];
}

/* The table in force at tick `at`, and its tick in the line. */
static const SlotTable *table_at(const Tms9918 *t, uint64_t at, unsigned *pos)
{
    unsigned l;
    line_of(t, at, &l, pos);
    return t->slot_table[display_grid(t, l, *pos)];
}

/* The padding cycles of `timing` that end in the `n` ticks after tick `pos` of a line. */
static unsigned padding(const SlotTiming *timing, unsigned pos, uint64_t n)
{
    unsigned i, sum = 0;
    for (i = 0; i < CORE_ARRAY_COUNT(timing->pad); i++) {
        const SlotPad *p = &timing->pad[i];
        uint64_t d = p->at > pos ? p->at - pos : p->at + TMS_TICKS_PER_LINE - pos;
        if (p->at != 0 && d <= n) {
            sum += p->cycles * (unsigned)(1u + (n - d) / TMS_TICKS_PER_LINE);
        }
    }
    return sum;
}

/* How a slot is looked for (openMSX's deltas): the command engine's (its sprites' cycle
 * added, starting a tick on from a tight slot); the CPU's (a late slot's lead added, tight
 * slots skipped unless SLOT_ANY: the one the VDP would give if it could). */
enum { SLOT_CMD = 1, SLOT_CPU = 2, SLOT_ANY = 4 };

/* The first slot at least `delta` memory cycles after tick `from` (the padding of the table
 * in force at `from` not counted). */
static Slot slot_after(const Tms9918 *t, uint64_t from, unsigned delta, unsigned how)
{
    unsigned pos;
    const SlotTable *here = table_at(t, from, &pos);
    const SlotTiming *timing = here->timing;
    Slot s;
    if (how & SLOT_CMD) {
        unsigned i = first_slot(here, pos, pos + 1u);
        delta += timing->extra;
        if (i < here->count && tight(here, i)) {
            from++;
            pos++;
        }
    }
    for (s = find_slot(t, from + delta);; s = find_slot(t, s.at + 1u)) {
        unsigned need = delta + ((how & SLOT_CPU) && late(s) ? s.table->timing->late_lead : 0u);
        uint64_t n = s.at - from;
        if ((how & (SLOT_CPU | SLOT_ANY)) == SLOT_CPU && tight(s.table, s.index)) {
            continue;
        }
        if (n - padding(timing, pos, n) >= need) {
            return s;
        }
    }
}

uint64_t tms_cmd_slot(const Tms9918 *t, uint64_t at, unsigned delta)
{
    return slot_after(t, at, delta, SLOT_CMD).at;
}

/* ---- Building a line ---- */

static uint8_t backdrop(const Tms9918 *t)
{
    return tms_backdrop(t);
}

/* What a pattern's color 0 shows: the backdrop, or color 0 itself (the V9938's R8 TP, in
 * the modes it acts in). */
static uint8_t zero_color(const Tms9918 *t)
{
    return t->chip->v99 && (t->reg[8] & TMS_R8_TP) && mode_info(t)->tp ? 0u : backdrop(t);
}

/* The tables' bases, by the chip's registers and VRAM (the V9938's R10 and R11 the high
 * bits of the color and sprite attribute tables'; R2, R4 and R6 wider). */
static unsigned name_base(const Tms9918 *t)
{
    return ((unsigned)t->reg[2] << 10) & t->vram_mask;
}

static unsigned color_base(const Tms9918 *t)
{
    return ((unsigned)t->reg[10] << 14 | (unsigned)t->reg[3] << 6) & t->vram_mask;
}

static unsigned pattern_base(const Tms9918 *t)
{
    return ((unsigned)t->reg[4] << 11) & t->vram_mask;
}

static void fill(uint8_t *p, unsigned n, uint8_t color)
{
    memset(p, color, n);
}

/* Eight pixels of a pattern byte in a color byte's two colors (0: `zero`), at once. */
static void pattern8(uint8_t *p, unsigned bits, unsigned color, unsigned zero)
{
    uint64_t on = tms_expand(bits, false) * 0xFFu;
    uint64_t fg = (color >> 4 ? color >> 4 : zero) * TMS_BYTES_1;
    uint64_t bg = (color & 0x0Fu ? color & 0x0Fu : zero) * TMS_BYTES_1;
    core_put_le64(p, (on & fg) | (~on & bg));
}

static void line_gfx1(const Tms9918 *t, unsigned y, uint8_t *p)
{
    unsigned names = name_base(t), patterns = pattern_base(t), colors = color_base(t), col;
    unsigned zero = zero_color(t);
    for (col = 0; col < 32; col++) {
        unsigned n = t->vram[names + (y >> 3) * 32u + col];
        pattern8(p + col * 8u, t->vram[patterns + n * 8u + (y & 7u)], t->vram[colors + (n >> 3)],
                 zero);
    }
}

/* Graphics 2 (and the V9938's 3): three pattern and color tables, one a third of the screen,
 * the tables' addresses masked by R3 and R4's low bits. */
static void line_gfx2(const Tms9918 *t, unsigned y, uint8_t *p)
{
    unsigned names = name_base(t), patterns = pattern_base(t), colors = color_base(t), col;
    unsigned zero = zero_color(t);
    for (col = 0; col < 32; col++) {
        unsigned n = (y >> 6) * 256u + t->vram[names + (y >> 3) * 32u + col];
        unsigned at = n * 8u + (y & 7u);
        pattern8(p + col * 8u, t->vram[tms_masked(patterns, 11, 13, at)],
                 t->vram[tms_masked(colors, 6, 13, at)], zero);
    }
}

/* A pattern byte's address: with M3 (the TMS chips' mixes) graphics 2's pattern table, the
 * pattern's number from the screen's quarter (64 lines each); else R4's table. */
static unsigned pattern_at(const Tms9918 *t, unsigned y, unsigned at)
{
    return (t->reg[0] & TMS_R0_M3) ? tms_masked(pattern_base(t), 11, 13, (y >> 6) * 2048u + at)
                                   : pattern_base(t) + at;
}

static void line_multi(const Tms9918 *t, unsigned y, uint8_t *p)
{
    unsigned names = name_base(t), col;
    uint8_t zero = zero_color(t);
    for (col = 0; col < 32; col++) {
        unsigned n = t->vram[names + (y >> 3) * 32u + col];
        uint8_t c = t->vram[pattern_at(t, y, n * 8u + ((y >> 2) & 7u))];
        fill(p + col * 8u, 4, (c >> 4) ? (uint8_t)(c >> 4) : zero);
        fill(p + col * 8u + 4u, 4, (c & 0x0Fu) ? (uint8_t)(c & 0x0Fu) : zero);
    }
}

/* Text's colors: R7's, 0 the backdrop. */
static uint8_t text_fg(const Tms9918 *t)
{
    return (t->reg[7] >> 4) ? (uint8_t)(t->reg[7] >> 4) : zero_color(t);
}

/* Six pixels of a pattern byte. */
static void pattern6(uint8_t *p, uint8_t bits, uint8_t fg, uint8_t bg)
{
    unsigned i;
    for (i = 0; i < 6; i++) {
        p[i] = (bits & (0x80u >> i)) ? fg : bg;
    }
}

static void line_text(const Tms9918 *t, unsigned y, uint8_t *p)
{
    unsigned names = name_base(t), col;
    uint8_t fg = text_fg(t), bg = backdrop(t);
    for (col = 0; col < 40; col++) {
        unsigned n = t->vram[names + (y >> 3) * 40u + col];
        pattern6(p + col * 6u, t->vram[pattern_at(t, y, n * 8u + (y & 7u))], fg, bg);
    }
}

/* The V9938's text 2: 80 columns of half pixels, the name table's and the blink table's
 * addresses masked by R2's and R3's low bits; a character whose blink bit is set in R12's
 * colors while the blink is on (its foreground 0: the background). */
static void line_text2(const Tms9918 *t, unsigned y, uint8_t *p)
{
    unsigned names = name_base(t), colors = color_base(t), patterns = pattern_base(t), col;
    uint8_t fg = text_fg(t), bg = backdrop(t), blink_fg = fg, blink_bg = bg;
    if (t->blink) {
        blink_bg = t->reg[12] & 0x0Fu;
        blink_fg = (t->reg[12] >> 4) ? (uint8_t)(t->reg[12] >> 4) : blink_bg;
    }
    for (col = 0; col < 80; col++) {
        unsigned index = (y >> 3) * 80u + col;
        unsigned n = t->vram[tms_masked(names, 10, 12, index)];
        bool blinks = (t->vram[tms_masked(colors, 6, 9, index >> 3)] & (0x80u >> (col & 7u))) != 0;
        pattern6(p + col * 6u, t->vram[patterns + n * 8u + (y & 7u)], blinks ? blink_fg : fg,
                 blinks ? blink_bg : bg);
    }
}

/* M1 + M2: forty columns of four pixels in text's color and two in the backdrop. */
static void line_stripes(const Tms9918 *t, unsigned y, uint8_t *p)
{
    unsigned col;
    (void)y;
    for (col = 0; col < 40; col++) {
        fill(p + col * 6u, 4, text_fg(t));
        fill(p + col * 6u + 4u, 2, backdrop(t));
    }
}

/* A mode that shows the backdrop (the V9938's mixes). */
static void line_blank(const Tms9918 *t, unsigned y, uint8_t *p)
{
    (void)t;
    (void)y;
    (void)p;
}

#define GFX1    { line_gfx1, KIND_GFX, 1, TMS_FORM_PIXELS, true, false, 0 }
#define GFX2    { line_gfx2, KIND_GFX2, 1, TMS_FORM_PIXELS, true, false, 0 }
#define TEXT    { line_text, KIND_TEXT, 0, TMS_FORM_PIXELS, false, false, 0 }
#define MULTI   { line_multi, KIND_MULTI, 1, TMS_FORM_PIXELS, false, false, 0 }
#define STRIPES { line_stripes, KIND_STRIPES, 0, TMS_FORM_PIXELS, false, false, 0 }

/* The TMS chips' modes by index (graphics 1 and 2 by M3). */
static const Mode TMS_MODES[8] = { GFX1, TEXT, MULTI, STRIPES, GFX2, TEXT, MULTI, STRIPES };

/* The V9938's (openMSX's DisplayMode): graphics 1-3, text 1 and 2, multicolor, graphics 4-7
 * (G4 0Ch, G5 10h, G6 14h, G7 1Ch); the rest blank. */
#define BLANK { line_blank, KIND_BLANK, 0, TMS_FORM_PIXELS, false, false, 0 }
#define GFX3  { line_gfx2, KIND_GFX2, 2, TMS_FORM_PIXELS, true, false, 0 }
#define TEXT2 { line_text2, KIND_TEXT2, 0, TMS_FORM_HALVES, false, false, 0 }
#define G4    { tms_line_g4, KIND_BITMAP, 2, TMS_FORM_PIXELS, true, false, 1 }
#define G5    { tms_line_g5, KIND_BITMAP, 2, TMS_FORM_G5, true, false, 2 }
#define G6    { tms_line_g6, KIND_BITMAP, 2, TMS_FORM_HALVES, true, true, 3 }
#define G7    { tms_line_g7, KIND_BITMAP, 2, TMS_FORM_G7, false, true, 4 }
static const Mode V99_MODES[32] = {
    GFX1,  TEXT,  MULTI, BLANK, GFX2,  BLANK, BLANK, BLANK,
    GFX3,  TEXT2, BLANK, BLANK, G4,    BLANK, BLANK, BLANK,
    G5,    BLANK, BLANK, BLANK, G6,    BLANK, BLANK, BLANK,
    BLANK, BLANK, BLANK, BLANK, G7,    BLANK, BLANK, BLANK,
};

static const Mode *mode_info(const Tms9918 *t)
{
    return (t->chip->v99 ? V99_MODES : TMS_MODES) + t->mode;
}

/* The column text starts at. */
static unsigned text_col(const Tms9918 *t)
{
    return t->chip->v99 ? V99_TEXT_COL : TEXT_ACTIVE_COL;
}

/* The pattern line active line `y` shows: the V9938's scrolled by R23. */
static unsigned pattern_y(const Tms9918 *t, unsigned y)
{
    return t->chip->v99 ? (y + t->reg[23]) & 0xFFu : y;
}

static unsigned sprite_height(const Tms9918 *t)
{
    return ((t->reg[1] & TMS_R1_SIZE) ? 16u : 8u) << (t->reg[1] & TMS_R1_MAG);
}

/* The sprite modes' lists: the Y that ends it, the sprites a line, the attributes' place in
 * their table (mode 2's after the colors: openMSX's masks). */
typedef struct SpriteMode {
    uint8_t  end;
    uint8_t  limit;
    uint16_t first;
    uint8_t  bits;
} SpriteMode;

static const SpriteMode SPRITE_MODES[3] = {
    { 0, 0, 0, 0 }, { 0xD0, 4, 0, 7 }, { 0xD8, 8, 512, 10 },
};

/* The sprites on (pattern) line `y` in sprite mode `sprites`: the first four (eight), the
 * fifth's (ninth's) flag and number, or where the list ended. */
static void evaluate_sprites(Tms9918 *t, unsigned y, unsigned sprites)
{
    const SpriteMode *m = &SPRITE_MODES[sprites];
    unsigned attributes = tms_attribute_base(t), height = sprite_height(t), i;
    bool fifth = false;
    t->sprite_count = 0;
    for (i = 0; i < 32; i++) {
        uint8_t sy = tms_sprite_byte(t, tms_masked(attributes, 7, m->bits, m->first + i * 4u));
        if (sy == m->end) {
            break;
        }
        if (((y - sy - 1u) & 0xFFu) >= height) {
            continue;
        }
        if (t->sprite_count == m->limit) {
            fifth = true;
            if (!(t->status & (TMS_STATUS_F | TMS_STATUS_5S))) {
                t->status = (uint8_t)((t->status & TMS_STATUS_C) | TMS_STATUS_5S | i);
            }
            break;
        }
        t->sprites[t->sprite_count++] = (uint8_t)i;
    }
    if (!fifth && !(t->status & TMS_STATUS_5S)) {
        t->status = (uint8_t)((t->status & ~TMS_STATUS_NUMBER) | CORE_MIN(i, 31u));
    }
}

/* The line's sprites over its active area `p`; `hit` marks the columns
 * where two meet. Color 0 transparent (the V9938's TP: a color; else it does not collide
 * there either). */
static void draw_sprites(const Tms9918 *t, unsigned y, uint8_t *p, uint8_t *hit)
{
    unsigned attributes = tms_attribute_base(t), patterns = tms_sprite_pattern_base(t);
    unsigned mag = t->reg[1] & TMS_R1_MAG, wide = t->reg[1] & TMS_R1_SIZE;
    unsigned width = (wide ? 16u : 8u) << mag, k;
    bool zero_shows = t->chip->v99 && (t->reg[8] & TMS_R8_TP);
    uint8_t opaque[256], any[256];
    memset(opaque, 0, sizeof opaque);
    memset(any, 0, sizeof any);
    for (k = 0; k < t->sprite_count; k++) {
        const uint8_t *a = t->vram + attributes + t->sprites[k] * 4u;
        int x = (int)a[1] - ((a[3] & 0x80u) ? 32 : 0);
        unsigned name = wide ? (a[2] & 0xFCu) : a[2];
        unsigned row = ((y - a[0] - 1u) & 0xFFu) >> mag;
        unsigned at = patterns + name * 8u + row;
        unsigned bits = (unsigned)t->vram[at] << 8 |
                        (wide ? t->vram[(at + 16u) & t->vram_mask] : 0u);
        uint8_t color = a[3] & 0x0Fu;
        bool collides = color || zero_shows || !t->chip->v99;
        unsigned i;
        for (i = 0; i < width; i++) {
            int px = x + (int)i;
            if (px < 0 || px > 255 || !(bits & (0x8000u >> (i >> mag)))) {
                continue;
            }
            if (collides) {
                hit[px] |= any[px];
                any[px] = 1;
            }
            if ((color || zero_shows) && !opaque[px]) {
                p[px] = color;
                opaque[px] = 1;
            }
        }
    }
}

/* The line filled with the border's color: the backdrop; graphics 5's two halves (R7's bits
 * 3-2, 1-0), graphics 7's R7 as its color. */
static void fill_border(Tms9918 *t, TmsForm form)
{
    unsigned c;
    if (form == TMS_FORM_G5) {
        for (c = 0; c < TMS_PICTURE_MAX_WIDTH; c += 2u) {
            t->line[c] = (uint8_t)((t->reg[7] >> 2) & 3u);
            t->line[c + 1u] = (uint8_t)(t->reg[7] & 3u);
        }
    } else {
        fill(t->line, t->line_wide ? TMS_PICTURE_MAX_WIDTH : TMS_PICTURE_WIDTH,
             form == TMS_FORM_G7 ? t->reg[7] : backdrop(t));
    }
}

/* R18's adjust of a nibble (the V9938): 0 none, 1-7 left or up 1-7, 8-15 right or down 8-1. */
static int adjust_of(unsigned nibble)
{
    return (int)((nibble ^ 7u) & 15u) - 7;
}

/* The frame line that shows the first active line: R18 moves it (the V9938). */
static unsigned shown_top(const Tms9918 *t)
{
    return (unsigned)((int)t->layout.top + t->v_adjust);
}

/* R18's horizontal adjust (the V9938): the built line's pixels `pixels` to the right (< 0:
 * left), the border's color where they left (`hit` too, a column a pixel). */
static void adjust_line(Tms9918 *t, int pixels, uint8_t *hit)
{
    unsigned scale = t->line_wide ? 2u : 1u, width = scale * TMS_PICTURE_WIDTH;
    unsigned n = (unsigned)(pixels < 0 ? -pixels : pixels);
    uint8_t  border = t->line[0];
    if (pixels > 0) {
        memmove(t->line + scale * n, t->line, width - scale * n);
        memset(t->line, border, scale * n);
        memmove(hit + n, hit, TMS_PICTURE_WIDTH - n);
        memset(hit, 0, n);
    } else {
        memmove(t->line, t->line + scale * n, width - scale * n);
        memset(t->line + width - scale * n, border, scale * n);
        memmove(hit, hit + n, TMS_PICTURE_WIDTH - n);
        memset(hit + TMS_PICTURE_WIDTH - n, 0, n);
    }
}

/* Mode 4's view of the chip as it is now. */
static TmsMode4 *mode4_view(Tms9918 *t)
{
    t->m4.vram = t->vram;
    t->m4.reg = t->reg;
    t->m4.masks = t->chip->masks;
    t->m4.tall = t->layout.active > 192u;
    return &t->m4;
}

/* Frame line `l` built into `line` (and `hit`, its columns where sprites meet). */
static void build_line_pixels(Tms9918 *t, unsigned l, uint8_t *hit)
{
    unsigned y = l - shown_top(t), py;
    const Mode *mode = mode_info(t);
    memset(hit, 0, TMS_PICTURE_WIDTH);
    t->line_mode4 = tms_mode4(t);
    t->line_wide = mode->form == TMS_FORM_HALVES || mode->form == TMS_FORM_G5;
    t->line_g7 = mode->form == TMS_FORM_G7;
    t->line_built = (int)l;
    fill_border(t, (TmsForm)mode->form);
    if (l < shown_top(t) || y >= t->layout.active || !(t->reg[1] & TMS_R1_BLANK)) {
        if (t->line_mode4 && (t->reg[1] & TMS_R1_BLANK) && !(t->status & TMS_STATUS_C)) {
            tms_mode4_border(mode4_view(t), v_of_line(t, l), hit + GFX_ACTIVE_COL);
        }
        return;
    }
    py = pattern_y(t, y);
    if (t->line_mode4) {
        if (tms_mode4_line(mode4_view(t), y, t->sprites_line == (int)l,
                           t->line + GFX_ACTIVE_COL, hit + GFX_ACTIVE_COL)) {
            t->status |= TMS_STATUS_5S;
        }
        t->sprites_line = (int)l;
    } else {
        unsigned col = mode->sprites ? GFX_ACTIVE_COL : text_col(t);
        unsigned scale = t->line_wide ? 2u : 1u;
        mode->line(t, py, t->line + scale * col);
        if (mode->sprites && !(t->chip->v99 && (t->reg[8] & TMS_R8_SPD))) {
            if (t->sprites_line != (int)l) {
                evaluate_sprites(t, py, mode->sprites);
                t->sprites_line = (int)l;
            }
            if (mode->sprites == 1u) {
                draw_sprites(t, py, t->line + GFX_ACTIVE_COL, hit + GFX_ACTIVE_COL);
            } else {
                tms_sprites2(t, py, (TmsForm)mode->form, t->line + scale * GFX_ACTIVE_COL,
                             hit + GFX_ACTIVE_COL);
            }
        }
        if (t->chip->v99 && (t->reg[18] & 0x0Fu)) {
            adjust_line(t, adjust_of(t->reg[18] & 0x0Fu), hit);
        }
    }
}

/* build_line_pixels, and whether any of its columns has sprites meeting (looked for once). */
static void build_line(Tms9918 *t, unsigned l, uint8_t *hit)
{
    build_line_pixels(t, l, hit);
    t->line_hits = memchr(hit, 1, TMS_PICTURE_WIDTH) != NULL;
}

/* A graphics 7 color (GGGRRRBB) as the picture's (GGGRRRBBB): blue's two bits 0, 2, 4, 7. */
static uint16_t g7_color(unsigned b)
{
    static const uint8_t BLUE[4] = { 0, 2, 4, 7 };
    return (uint16_t)((b & 0xFCu) << 1 | BLUE[b & 3u]);
}

/* The V9938's columns [c0, c1) of frame line `l` into the picture: the palette's colors (or
 * graphics 7's own), two columns a pixel (the line's own two in the 512-wide modes). Apart:
 * the other chips' copy stays small. */
static CORE_NOINLINE void copy_v99(Tms9918 *t, unsigned l, unsigned c0, unsigned c1)
{
    uint16_t *row = t->interlaced && t->odd ? t->odd_field[l] : t->picture[l];
    const uint8_t *line = t->line;
    const uint16_t *palette = t->cram;
    unsigned c;
    if (t->line_wide) {
        for (c = 2u * c0; c < 2u * c1; c++) {
            row[c] = palette[line[c] & 0x0Fu];
        }
    } else if (t->line_g7) {
        for (c = c0; c < c1; c++) {
            row[2u * c] = row[2u * c + 1u] = g7_color(line[c]);
        }
    } else {
        for (c = c0; c < c1; c++) {
            row[2u * c] = row[2u * c + 1u] = palette[line[c] & 0x0Fu];
        }
    }
}

/* The first column where sprites met whose collision the chip sees as [c0, c1) is drawn
 * (mode 4's COLLISION_DELAY pixels after them, FluBBa's VDP test; the others' at once), or
 * NULL. */
static const uint8_t *first_hit(const Tms9918 *t, unsigned c0, unsigned c1)
{
    unsigned delay = t->line_mode4 ? COLLISION_DELAY : 0u;
    if (c1 <= delay) {
        return NULL;
    }
    c0 = c0 > delay ? c0 - delay : 0u;
    return (const uint8_t *)memchr(t->line_hit + c0, 1, c1 - delay - c0);
}

/* Sprites met in columns [c0, c1) of frame line `l`: C set, with (the V9938's) the place
 * openMSX gives in S3-S6: x + 12, y + 8 of the line checked (the one above). */
static void collide(Tms9918 *t, unsigned l, unsigned c0, unsigned c1)
{
    const uint8_t *hit = first_hit(t, c0, c1);
    if (hit != NULL) {
        t->status |= TMS_STATUS_C;
        t->collision_x = (uint16_t)(hit - t->line_hit - (ptrdiff_t)GFX_ACTIVE_COL + 12);
        t->collision_y = (uint16_t)(l - shown_top(t) + 7u);
    }
}

/* Columns of frame line `l` whose pixels start in [from, to) (ticks of the line). */
static void draw_span(Tms9918 *t, unsigned l, unsigned from, unsigned to)
{
    uint8_t *hit = t->line_hit;
    unsigned c0, c1, c;
    if (l >= tms_picture_height(t) || to <= PICTURE_START) {
        return;
    }
    c0 = from <= PICTURE_START ? 0u : (from - PICTURE_START + 3u) / TMS_TICKS_PER_PIXEL;
    c1 = CORE_MIN((to - PICTURE_START + 3u) / TMS_TICKS_PER_PIXEL, TMS_PICTURE_WIDTH);
    if (c0 >= c1) {
        return;
    }
    if (t->line_built != (int)l) {
        build_line(t, l, hit);
    }
    if (t->chip->v99) {
        copy_v99(t, l, c0, c1);
    } else if (!t->chip->sega) {                   /* the colors as they are */
        for (c = c0; c < c1; c++) {
            t->picture[l][c] = t->line[c];
        }
    } else {
        const uint16_t *colors = t->line_mode4 ? t->cram
                                 : t->chip->gg ? GG_TMS_COLORS
                                               : SEGA_TMS_COLORS;
        for (c = c0; c < c1; c++) {
            t->picture[l][c] = colors[t->line[c] & TMS_MODE4_INDEX];
        }
    }
    if (t->line_hits && !(t->status & TMS_STATUS_C)) {
        collide(t, l, c0, c1);
    }
}

/* Whether graphics 2's table at `base` (its bits from `low` up ANDed with the index's) holds
 * byte `address` in third `third`. */
static bool third_reads(unsigned base, unsigned low, unsigned address, unsigned third)
{
    return tms_masked(base, low, 13, address) == address &&
           ((address >> 11) & 3u) == (third & (base >> 11) & 3u);
}

/* Whether (logical) VRAM byte `address` is in the tables of sprite mode `sprites`: mode 1's
 * attributes, mode 2's colors and attributes (their 640 bytes by openMSX's mask), the
 * patterns. */
static bool sprite_tables_hold(const Tms9918 *t, unsigned sprites, unsigned address)
{
    unsigned attributes = tms_attribute_base(t);
    if (sprites == 0) {
        return false;
    }
    if (sprites == 1u ? address - attributes < 128u
                      : tms_masked(attributes, 7, 10, address) == address &&
                            (address & 0x3FFu) < 640u) {
        return true;
    }
    return address - tms_sprite_pattern_base(t) < 2048u;
}

/* Whether VRAM byte `address` is one the rest of the line built reads: a
 * change to it must build the line again. Nothing while the line is
 * drawn up to its right border or shows no tables; else the line's row
 * of the name table, the rows of the pattern and color tables it may
 * take (those of its pixel row, in its third in graphics 2), the sprites'
 * tables; text 2 any of its tables'; a bitmap line its bytes. Addresses as
 * the CPU sees them (graphics 6 and 7's not interleaved). */
static bool line_reads(const Tms9918 *t, unsigned address)
{
    uint64_t rel = t->drawn - t->frame_start;
    unsigned l = (unsigned)(rel / TMS_TICKS_PER_LINE), pos = (unsigned)(rel % TMS_TICKS_PER_LINE);
    unsigned y = l - shown_top(t), py = pattern_y(t, y), kind = mode_info(t)->kind;
    unsigned cols = kind == KIND_TEXT ? 40u : 32u, names = name_base(t);
    unsigned end = (kind == KIND_TEXT || kind == KIND_TEXT2) && !t->line_mode4
                       ? text_col(t) + 240u
                       : GFX_ACTIVE_COL + 256u;
    unsigned row = kind == KIND_MULTI ? (py >> 2) & 7u : py & 7u;
    if (t->line_built != (int)l || l < shown_top(t) || y >= t->layout.active ||
        !(t->reg[1] & TMS_R1_BLANK) || pos >= PICTURE_START + end * TMS_TICKS_PER_PIXEL) {
        return false;
    }
    if (t->line_mode4) {
        return tms_mode4_reads(&t->m4, address);
    }
    if (kind == KIND_STRIPES || kind == KIND_BLANK) {
        return false;
    }
    if (kind == KIND_TEXT2 || sprite_tables_hold(t, mode_info(t)->sprites, address)) {
        return true;
    }
    if (kind == KIND_BITMAP) {
        return tms_bitmap_reads(t, py, address);
    }
    if (address - (names + (py >> 3) * cols) < cols) {
        return true;
    }
    if ((address & 7u) != row) {
        return false;
    }
    if (t->reg[0] & TMS_R0_M3) {   /* graphics 2, the mixes: their tables a third each */
        return third_reads(pattern_base(t), 11, address, py >> 6) ||
               (kind == KIND_GFX2 && third_reads(color_base(t), 6, address, py >> 6));
    }
    if (kind == KIND_GFX2) {       /* the V9938's graphics 3 */
        return third_reads(pattern_base(t), 11, address, py >> 6) ||
               third_reads(color_base(t), 6, address, py >> 6);
    }
    if (address - pattern_base(t) < 2048u) {
        return true;
    }
    return kind == KIND_GFX && address - color_base(t) < 32u;
}

/* ---- Time ---- */

/* The frame line F is set on: the bottom border's first (the TMS chips), the line after it
 * (the Sega chips: V = C1h in 192 lines). */
static unsigned flag_line(const Tms9918 *t)
{
    return t->layout.top + t->layout.active + (t->chip->sega ? 1u : 0u);
}

/* A line's events, at their ticks of the line (sorted by tick): the frame interrupt, the
 * status's F, the Sega chips' line counter, scrolls and mode 4's sprite evaluation. The TMS
 * chips' at the left border; the Sega chips' around the V counter's step, as FluBBa's VDP test
 * measures them on a real machine (17 §3): the line's sprites evaluated (the ninth's flag) as
 * the V counter steps, F a little after, /INT a few T-states later (the CPU here takes an
 * interrupt at once, the Z80 a little after), the line interrupt one pixel after the frame's. */
enum {
    EVENT_FRAME_IRQ = 1u, EVENT_F = 2u, EVENT_COUNTER = 4u, EVENT_SCROLL = 8u, EVENT_LINE = 16u,
    EVENT_SPRITES = 32u
};

typedef struct LineEvent {
    unsigned tick;
    unsigned what;
} LineEvent;

static const LineEvent TMS_EVENTS[] = { { PICTURE_START, EVENT_FRAME_IRQ | EVENT_F }, { 0, 0 } };
static const LineEvent SEGA_EVENTS[] = {
    { SEGA_V_CHANGE, EVENT_SPRITES }, { 156, EVENT_F }, { 172, EVENT_FRAME_IRQ },
    { 176, EVENT_COUNTER | EVENT_SCROLL }, { 0, 0 },
};
/* The V9938's: F as the TMS's; the line interrupt at the right border (openMSX's HSCAN; text's
 * 28 ticks sooner not made). */
static const LineEvent V99_EVENTS[] = {
    { PICTURE_START, EVENT_FRAME_IRQ | EVENT_F }, { V99_RIGHT_BORDER, EVENT_LINE }, { 0, 0 },
};

/* A chip's, by its family. */
static const LineEvent *events_of(const Tms9918 *t)
{
    return t->chip->v99 ? V99_EVENTS : t->chip->sega ? SEGA_EVENTS : TMS_EVENTS;
}

/* The V9938's line interrupt's line: R19 - R23 counted from the first active line. */
static unsigned v99_irq_line(const Tms9918 *t)
{
    return (unsigned)(t->reg[19] - t->reg[23]) & 0xFFu;
}

/* The tick of the line's first event that does `what`. */
static unsigned event_tick(const Tms9918 *t, unsigned what)
{
    const LineEvent *e = events_of(t);
    while (!(e->what & what)) {
        e++;
    }
    return e->tick;
}

/* When the frame interrupt is next set (or was last, if it is due now). */
static uint64_t flag_at(const Tms9918 *t)
{
    return t->frame_start + (uint64_t)flag_line(t) * TMS_TICKS_PER_LINE +
           event_tick(t, EVENT_FRAME_IRQ);
}

/* Line `l`'s events doing `what`: the frame interrupt and F on its line; the Sega chips' line
 * counter (decremented on the active lines and the one after them, reloaded on the others; its
 * underflow the line flag); the horizontal scroll taken for the line (a change shows from the
 * next) and the vertical scroll at the active area's start. */
static void line_event(Tms9918 *t, unsigned l, unsigned what)
{
    unsigned y = active_index(t, l);
    if (l == flag_line(t)) {
        if (what & EVENT_F) {
            t->status |= TMS_STATUS_F;
        }
        if (what & EVENT_FRAME_IRQ) {   /* F reaching /INT: not if the status was read since */
            t->frame_irq = (t->status & TMS_STATUS_F) != 0;
        }
    }
    if (what & EVENT_SCROLL) {
        t->m4.hscroll = t->reg[8];
        if (y == 0) {
            t->m4.vscroll = t->reg[9];
        }
    }
    if ((what & EVENT_SPRITES) && y < t->layout.active && tms_mode4(t)) {
        if (tms_mode4_evaluate(mode4_view(t), y)) {   /* the ninth's flag now, on or off */
            t->status |= TMS_STATUS_5S;
        }
        t->sprites_line = (int)l;
    }
    if ((what & EVENT_LINE) && y == v99_irq_line(t) && (t->reg[0] & TMS_R0_IE1)) {
        t->line_flag = true;
    }
    if (what & EVENT_COUNTER) {
        if (y > t->layout.active) {
            t->line_counter = t->reg[10];
        } else if (t->line_counter-- == 0) {
            t->line_counter = t->reg[10];
            t->line_flag = true;
        }
    }
}

/* A frame's start on the V9938: R18's vertical adjust taken, E/O toggled, text 2's blink
 * counted (R13's periods, ten frames a unit). */
static void v99_frame_start(Tms9918 *t)
{
    bool interlaced = (t->reg[9] & TMS_R9_IL) != 0;
    t->v_adjust = (int8_t)adjust_of(t->reg[18] >> 4);
    t->odd = !t->odd;
    if (interlaced && !t->interlaced) {     /* the odd field as the picture until drawn */
        memcpy(t->odd_field, t->picture, sizeof t->picture);
    }
    t->interlaced = interlaced;
    if (t->blink_count != 0 && --t->blink_count == 0) {
        t->blink = !t->blink;
        t->blink_count = (uint8_t)((t->blink ? t->reg[13] >> 4 : t->reg[13] & 0x0Fu) * 10u);
    }
}

/* Draws up to `to` (master ticks), each line's event and the frames' ends on the way. */
static void draw_to(Tms9918 *t, uint64_t to)
{
    for (;;) {
        uint64_t rel = t->drawn - t->frame_start, stop, event;
        const LineEvent *e;
        unsigned l, pos;
        if (rel >= frame_ticks(t)) {
            t->frame_start += frame_ticks(t);
            t->frames++;
            t->frame_done = true;
            t->line_built = -1;
            t->sprites_line = -1;
            t->layout = layout_of(t);
            if (t->chip->v99) {
                v99_frame_start(t);
            }
            continue;
        }
        if (t->drawn >= to) {
            return;
        }
        l = (unsigned)(rel / TMS_TICKS_PER_LINE);
        pos = (unsigned)(rel % TMS_TICKS_PER_LINE);
        stop = CORE_MIN(to, t->drawn + (TMS_TICKS_PER_LINE - pos));
        for (e = events_of(t); e->what != 0 && e->tick <= pos; e++) {
        }
        event = t->drawn - pos + e->tick;
        if (e->what != 0 && event <= stop) {
            stop = event;
        }
        draw_span(t, l, pos, pos + (unsigned)(stop - t->drawn));
        t->drawn = stop;
        if (e->what != 0 && stop == event) {
            line_event(t, l, e->what);
        }
    }
}

/* The chip run to `to`: the picture drawn, its events; the command engine's accesses in turn
 * (the picture drawn to each). */
static void advance(Tms9918 *t, uint64_t to)
{
    while (t->cmd_at < to) {
        draw_to(t, t->cmd_at);
        tms_cmd_step(t);
    }
    draw_to(t, to);
}

static uint64_t ticks_of(const Tms9918 *t, EmuTime now)
{
    return now * t->ticks_per_unit;
}

static EmuTime units_of(const Tms9918 *t, uint64_t ticks)
{
    return (ticks + t->ticks_per_unit - 1u) / t->ticks_per_unit;
}

/* The VRAM byte the CPU's address names, as the CPU sees it: the V9938's R14 its high bits;
 * none (the expansion VRAM, R45's MXC) gives TMS_VRAM_MAX. (R14 and R45 are 0 on the other
 * chips.) */
static unsigned cpu_address(const Tms9918 *t)
{
    return (t->reg[45] & TMS_R45_MXC) ? TMS_VRAM_MAX : (unsigned)t->reg[14] << 14 | t->address;
}

/* Where a byte the CPU sees at `address` is: interleaved in graphics 6 and 7. */
static unsigned vram_index(const Tms9918 *t, unsigned address)
{
    return t->planar ? tms_planar(address) : address;
}

void tms_store(Tms9918 *t, uint32_t index, uint8_t value)
{
    if (t->vram[index] == value) {
        return;
    }
    if (line_reads(t, t->planar ? ((index & 0xFFFFu) << 1) | (index >> 16) : index)) {
        t->line_built = -1;
    }
    t->vram[index] = value;
}

/* The CPU's address after an access: 14 bits; the V9938's modes (text 2, graphics 3-7) carry
 * into R14. */
static void step_address(Tms9918 *t)
{
    t->address = (uint16_t)((t->address + 1u) & 0x3FFFu);
    if (t->address == 0 && t->chip->v99 && mode_of(t) >= 8u) {
        t->reg[14] = (uint8_t)((t->reg[14] + 1u) & 0x07u);
    }
}

/* A CRAM byte the CPU writes at `address`: the Sega chips' an entry; the 315-5378's an
 * entry's low byte latched (even), or with its high byte (odd) the entry. */
static void write_cram(Tms9918 *t, unsigned address, uint8_t value)
{
    if (!t->chip->gg) {
        t->cram[address & (TMS_CRAM_SIZE - 1u)] = value & 0x3Fu;
    } else if (!(address & 1u)) {
        t->cram_latch = value;
    } else {
        t->cram[(address >> 1) & (TMS_CRAM_SIZE - 1u)] =
            (uint16_t)((value & 0x0Fu) << 8 | t->cram_latch);
    }
}

static void sync_ticks(Tms9918 *t, uint64_t now)
{
    while (t->accesses != 0 && CORE_MIN(t->access[0].dummy, t->access[0].at) <= now) {
        TmsAccess a = t->access[0];
        unsigned at;
        if (a.dummy != NO_DUMMY) {             /* the command engine not getting it either */
            advance(t, a.dummy);
            t->access[0].dummy = NO_DUMMY;
            if (t->cmd_at <= a.dummy) {
                tms_cmd_steal(t, a.dummy);
            }
            continue;
        }
        advance(t, a.at);
        t->access[0] = t->access[1];
        t->accesses--;
        at = cpu_address(t);
        if (a.write && t->chip->sega && t->code == 3u) {
            write_cram(t, t->address, a.value);
        } else if (a.write) {
            if (at < TMS_VRAM_MAX) {
                tms_store(t, vram_index(t, at), a.value);
            }
        } else {
            t->buffer = at < TMS_VRAM_MAX ? t->vram[vram_index(t, at)] : 0xFFu;
        }
        if (t->cmd_at <= a.at) {               /* its slot not the command engine's */
            tms_cmd_steal(t, a.at);
        }
        step_address(t);
    }
    advance(t, now);
}

/* Whether the V9938 sees a request at tick `seen` before its buffer is free: a memory cycle
 * after the slot its last request was given, a memory cycle before it if that is a late one
 * (openMSX's cpuRequestIsTooEarly). */
static bool too_early(const Tms9918 *t, uint64_t seen)
{
    int threshold = t->last_late ? -1 : 1, distance;
    unsigned pos, n;
    const SlotTable *table;
    if (seen >= t->last_slot + 5u) {
        return false;
    }
    table = table_at(t, seen, &pos);
    if (seen >= t->last_slot) {
        n = (unsigned)(seen - t->last_slot);
        distance = n == 0 ? 0 : (int)n - (int)padding(table->timing,
                                                     (pos + TMS_TICKS_PER_LINE - n) %
                                                         TMS_TICKS_PER_LINE, n);
    } else {
        n = (unsigned)(t->last_slot - seen);
        if (n > V99_PADDING_SPAN) {
            return true;
        }
        distance = -((int)n - (int)padding(table->timing, pos, n));
    }
    return distance < threshold;
}

/* A CPU's VRAM access asked for (the byte it writes the buffer's): the Sega chips' at once;
 * the TMS's at its first slot 28 ticks on, replacing one waiting; the V9938's as openMSX
 * measures it: seen 29 ticks on, at the first slot 16 memory cycles after that (a late
 * slot's lead more, never a tight slot: the one it would have had, if 18 to 21 ticks on, is
 * spent on a dummy read), behind one waiting; seen before its buffer is free (too_early),
 * it is lost (the address not moving). */
static void request_access(Tms9918 *t, bool write, uint64_t now)
{
    TmsAccess a;
    uint64_t seen = now + V99_REQUEST_SEEN;
    Slot slot, any;
    a.write = write;
    a.value = t->buffer;
    a.dummy = NO_DUMMY;
    if (!t->chip->v99) {
        a.at = t->chip->sega ? now : next_slot(t, now + TMS_ACCESS_DELAY);
        t->access[0] = a;
        t->accesses = 1;
        return;
    }
    if (t->accesses == 2u || too_early(t, seen)) {     /* (a third cannot wait: openMSX's) */
        return;
    }
    slot = slot_after(t, seen, V99_LOOKAHEAD, SLOT_CPU);
    any = slot_after(t, seen, V99_LOOKAHEAD, SLOT_CPU | SLOT_ANY);
    if (any.at != slot.at && any.at - seen >= V99_DUMMY_FROM && any.at - seen < V99_DUMMY_TO) {
        a.dummy = any.at;
    }
    a.at = slot.at;
    t->last_slot = slot.at;
    t->last_late = late(slot);
    t->access[t->accesses++] = a;
}

/* ---- API ---- */

/* Each register's bits that exist: the TMS chips', the V9938's 0-23 (openMSX). */
static const uint8_t REG_MASK[8] = { 0x03, 0xFB, 0x0F, 0xFF, 0x07, 0x7F, 0x07, 0xFF };
static const uint8_t V99_REG_MASK[24] = {
    0x7E, 0x7F, 0x7F, 0xFF, 0x3F, 0xFF, 0x3F, 0xFF, 0xFB, 0xBF, 0x07, 0x03,
    0xFF, 0xFF, 0x07, 0x0F, 0x0F, 0xBF, 0xFF, 0xFF, 0x3F, 0x3F, 0x3F, 0xFF,
};

/* The V9938's palette after a reset (its data book's appendix 8, as GRB nibbles). */
static const uint16_t V99_PALETTE[TMS_PALETTE_SIZE] = {
    0x000, 0x000, 0x611, 0x733, 0x117, 0x327, 0x151, 0x627,
    0x171, 0x373, 0x661, 0x664, 0x411, 0x265, 0x555, 0x777,
};

/* A palette entry from its GRB nibbles (0GGG 0RRR 0BBB) as kept: GGGRRRBBB. */
static uint16_t palette_color(unsigned grb)
{
    return (uint16_t)((grb >> 8 & 7u) << 6 | (grb >> 4 & 7u) << 3 | (grb & 7u));
}

/* In 4K mode (for 4027 chips) the chip puts an address's bits on the 16K chips' rows and
 * columns otherwise: bit 12 at bit 6, bits 6-11 at 7-12 (openMSX's VDPVRAM). */
static unsigned address_4k(unsigned a)
{
    return (a & 0x203Fu) | ((a & 0x1000u) >> 6) | ((a & 0x0FC0u) << 1);
}

/* `vram` kept by the addresses of the mode R1 chooses: reordered when it changes, so every
 * access reads it as it is. */
static void follow_4k(Tms9918 *t)
{
    uint8_t old[TMS_VRAM_SIZE];
    bool mode_4k = !(t->reg[1] & TMS_R1_16K);
    unsigned a;
    if (mode_4k == t->vram_4k) {
        return;
    }
    memcpy(old, t->vram, sizeof old);
    for (a = 0; a < TMS_VRAM_SIZE; a++) {
        if (mode_4k) {
            t->vram[a] = old[address_4k(a)];
        } else {
            t->vram[address_4k(a)] = old[a];
        }
    }
    t->vram_4k = mode_4k;
}

/* The V9938's register `index` (0-63) written: its bits that exist (24-31 and 47 up none; the
 * command engine's 32-46 kept as written). R13 starts the blink again (on, unless its on
 * period is 0), R16 drops a half-written palette entry, R0's IE1 cleared drops FH. */
static void v99_set_register(Tms9918 *t, unsigned index, uint8_t value)
{
    if (index >= 24u && (index < 32u || index >= TMS_REGS)) {
        return;
    }
    if (index < 24u) {
        value &= V99_REG_MASK[index];
    }
    if (index == 13u) {
        t->blink = (value & 0xF0u) != 0;
        t->blink_count = (uint8_t)((value & 0xF0u) && (value & 0x0Fu) ? (value >> 4) * 10u : 0u);
    } else if (index == 16u) {
        t->palette_latched = false;
    } else if (index == 0u && !(value & TMS_R0_IE1)) {
        t->line_flag = false;
    }
    t->reg[index] = value;
    if (index >= 32u) {
        tms_cmd_register(t, index - 32u, value);
    }
}

/* Register `index` written (the TMS chips: its bits that exist; the Sega chips' are kept as
 * written, 11 and above none; the V9938's v99_set_register). */
static void set_register(Tms9918 *t, unsigned index, uint8_t value)
{
    if (t->chip->sega) {
        if (index < TMS_SEGA_REGS) {
            t->reg[index] = value;
        }
    } else if (t->chip->v99) {
        v99_set_register(t, index, value);
    } else {
        t->reg[index & 7u] = value & REG_MASK[index & 7u];
        follow_4k(t);
    }
    follow_registers(t);
    t->line_built = -1;
}

void tms_init(Tms9918 *t, TmsChip chip, uint32_t ticks_per_unit)
{
    memset(t, 0, sizeof *t);
    t->chip = &tms_chips[chip];
    t->ticks_per_unit = ticks_per_unit;
    t->vram_mask = (t->chip->v99 ? TMS_VRAM_MAX : TMS_VRAM_SIZE) - 1u;
    t->line_built = -1;
    t->sprites_line = -1;
    t->vram_4k = tms_family(t);         /* R1 is 0 */
    t->layout = layout_of(t);
    tms_cmd_reset(t);
    follow_registers(t);
}

void tms_set_chip(Tms9918 *t, TmsChip chip)
{
    t->chip = &tms_chips[chip];
    t->layout = layout_of(t);
    follow_registers(t);
}

void tms_reset(Tms9918 *t, EmuTime now)
{
    unsigned i;
    memset(t->reg, 0, sizeof t->reg);
    if (tms_family(t)) {
        follow_4k(t);
    }
    if (t->chip->v99) {                 /* the color burst's registers as at power on */
        t->reg[21] = 0x3B;
        t->reg[22] = 0x05;
        for (i = 0; i < TMS_PALETTE_SIZE; i++) {
            t->cram[i] = palette_color(V99_PALETTE[i]);
        }
    }
    tms_cmd_reset(t);
    follow_registers(t);
    t->palette_latched = false;
    t->blink = false;
    t->blink_count = 0;
    t->odd = false;
    t->interlaced = false;
    t->v_adjust = 0;
    t->status = 0;
    t->collision_x = t->collision_y = 0;
    t->frame_irq = false;
    t->line_flag = false;
    t->line_counter = 0;
    t->code = 0;
    t->latched = false;
    t->cram_latch = 0;
    t->accesses = 0;
    t->last_slot = 0;
    t->last_late = false;
    t->frame_start = ticks_of(t, now);
    t->drawn = t->frame_start;
    t->line_built = -1;
    t->sprites_line = -1;
    t->layout = layout_of(t);
}

void tms_sync(Tms9918 *t, EmuTime now)
{
    sync_ticks(t, ticks_of(t, now));
}

/* The ports' writes (tms_write), at master tick `at`. */
static void write_data(Tms9918 *t, uint8_t value, uint64_t at)
{
    t->latched = false;
    t->buffer = value;
    request_access(t, true, at);
}

/* The control port: the first byte latched (the TMS and Sega chips' the address's low byte at
 * once), the second the address's high bits or a register. A register written changes the
 * address too but on the V9938, whose C0h-FFh do nothing. */
static void write_control(Tms9918 *t, uint8_t value, uint64_t at)
{
    if (!t->latched) {
        t->latch = value;
        t->latched = true;
        if (!t->chip->v99) {
            t->address = (uint16_t)((t->address & 0x3F00u) | value);
        }
        return;
    }
    t->latched = false;
    if (t->chip->v99 && (value & 0x80u)) {
        if (!(value & 0x40u)) {
            set_register(t, value & 0x3Fu, t->latch);
        }
        return;
    }
    t->address = (uint16_t)(((unsigned)(value & 0x3Fu) << 8) | t->latch);
    t->code = (uint8_t)(value >> 6);
    if (t->chip->sega ? t->code == 2u : (value & 0x80u) != 0) {
        set_register(t, value & (t->chip->sega ? 0x0Fu : 0x07u), t->latch);
    } else if (t->code == 0u) {
        request_access(t, false, at);
    }
}

/* The V9938's palette port: R16's entry from two bytes (0RRR0BBB, then 00000GGG), R16 then the
 * next. A change shows from its pixel (the line copies the palette's colors). */
static void write_palette(Tms9918 *t, uint8_t value, uint64_t at)
{
    unsigned index = t->reg[16] & 0x0Fu;
    (void)at;
    if (!t->palette_latched) {
        t->latch = value;
        t->palette_latched = true;
        return;
    }
    t->palette_latched = false;
    t->cram[index] = palette_color((unsigned)(value & 7u) << 8 | (t->latch & 0x77u));
    t->reg[16] = (uint8_t)((index + 1u) & 0x0Fu);
}

/* The V9938's indirect register: R17's register written, R17 then the next unless its bit 7. */
static void write_indirect(Tms9918 *t, uint8_t value, uint64_t at)
{
    uint8_t index = t->reg[17];
    (void)at;
    t->latch = value;
    set_register(t, index & 0x3Fu, value);
    if (!(index & 0x80u)) {
        t->reg[17] = (uint8_t)((index + 1u) & 0x3Fu);
    }
}

typedef void (*PortWrite)(Tms9918 *t, uint8_t value, uint64_t at);

static const PortWrite PORT_WRITES[4] = { write_data, write_control, write_palette,
                                          write_indirect };

/* The ports the chip has: 2, the V9938's 4. */
static unsigned port_count(const Tms9918 *t)
{
    return t->chip->v99 ? 4u : 2u;
}

void tms_write(Tms9918 *t, unsigned mode, uint8_t value, EmuTime now)
{
    uint64_t at = ticks_of(t, now);
    if (mode == 0) {                    /* the busiest port first, inlined */
        sync_ticks(t, at);
        write_data(t, value, at);
    } else if (mode < port_count(t)) {
        sync_ticks(t, at);
        PORT_WRITES[mode](t, value, at);
    }
}

void tms_set_register(Tms9918 *t, unsigned index, uint8_t value, EmuTime now)
{
    sync_ticks(t, ticks_of(t, now));
    set_register(t, index, value);
}

void tms_poke_vram(Tms9918 *t, uint32_t address, uint8_t value, EmuTime now)
{
    sync_ticks(t, ticks_of(t, now));
    t->vram[address & t->vram_mask] = value;
    t->line_built = -1;
}

unsigned tms_register_count(const Tms9918 *t)
{
    return t->chip->v99 ? TMS_REGS : t->chip->sega ? TMS_SEGA_REGS : 8u;
}

uint32_t tms_name_address(const Tms9918 *t, unsigned index)
{
    return tms_text2(t) ? tms_masked(name_base(t), 10, 12, index) : (name_base(t) + index) &
                                                                    t->vram_mask;
}

bool tms_text2(const Tms9918 *t)
{
    return t->chip->v99 && mode_info(t)->kind == KIND_TEXT2;
}

/* ---- The V9938's status registers (openMSX's) ---- */

/* Ticks into the frame of the V9938's line interrupt (its line's right border), or none. */
static bool v99_irq_at(const Tms9918 *t, uint64_t *at)
{
    unsigned l = t->layout.top + v99_irq_line(t);
    *at = (uint64_t)l * TMS_TICKS_PER_LINE + V99_RIGHT_BORDER;
    return l < t->layout.lines;
}

/* S1: FH (IE1 set: the interrupt's; else from the line's right border to the next line's
 * left border); the ID 0 (the V9938); no light pen. */
static uint8_t v99_status1(const Tms9918 *t, uint64_t rel)
{
    uint64_t at;
    if (t->reg[0] & TMS_R0_IE1) {
        return t->line_flag ? 1u : 0u;
    }
    return v99_irq_at(t, &at) && rel >= at && rel - at < 288u ? 1u : 0u;
}

/* S2 but the command engine's bits (TR, BD, CE): VR in the vertical blanking (from the active
 * area's end to a line before its start), HR in the horizontal (from the right border, 312
 * ticks), the 1s of bits 2-3, E/O. */
static uint8_t v99_status2(const Tms9918 *t, uint64_t rel)
{
    uint64_t start = (uint64_t)(t->layout.top - 1u) * TMS_TICKS_PER_LINE + PICTURE_START;
    uint64_t end = (uint64_t)(t->layout.top + t->layout.active) * TMS_TICKS_PER_LINE +
                   PICTURE_START;
    unsigned pos = (unsigned)(rel % TMS_TICKS_PER_LINE);
    bool vr = rel < start || rel >= end;
    bool hr = (pos + TMS_TICKS_PER_LINE - V99_RIGHT_BORDER) % TMS_TICKS_PER_LINE < 312u;
    return (uint8_t)(0x0Cu | (vr ? 0x40u : 0u) | (hr ? 0x20u : 0u) | (t->odd ? 0x02u : 0u));
}

/* S`n` read at the chip's time (the reads' effects: S0's flags and /INT, S1's FH, S5's
 * collision place, S7's and S9's the command engine's). S3-S6: the collision's place; S7-S9 and
 * S2's TR, BD, CE: the command engine's. */
static uint8_t v99_status(Tms9918 *t, unsigned n)
{
    static const uint8_t UNUSED_BITS[7] = { 0, 0, 0, 0, 0xFE, 0, 0xFC };
    uint64_t rel = t->drawn - t->frame_start;
    uint8_t v;
    if (n == 0) {
        v = t->status;
        t->status &= TMS_STATUS_NUMBER;
        t->frame_irq = false;
        return v;
    }
    if (n == 1u) {
        v = v99_status1(t, rel);
        if (t->reg[0] & TMS_R0_IE1) {
            t->line_flag = false;
        }
        return v;
    }
    if (n >= 3u && n <= 6u) {     /* the collision's place: x (3, 4), y (5, 6); 5 clears it */
        unsigned place = n < 5u ? t->collision_x : t->collision_y;
        if (n == 5u) {
            t->collision_x = t->collision_y = 0;
        }
        return (uint8_t)(((n & 1u) ? place : place >> 8) | UNUSED_BITS[n]);
    }
    if (n == 2u) {
        return (uint8_t)(v99_status2(t, rel) | tms_cmd_status(t, 2));
    }
    return n >= 7u && n <= 9u ? tms_cmd_status(t, n) : 0xFFu;
}

uint8_t tms_read(Tms9918 *t, unsigned mode, EmuTime now)
{
    uint64_t at = ticks_of(t, now);
    uint8_t v;
    if (mode >= 2u) {                   /* the V9938's 2 and 3: write only, the latch dropped */
        t->latched = t->latched && !t->chip->v99;
        return 0xFFu;
    }
    sync_ticks(t, at);
    t->latched = false;
    if (mode == 1u && t->chip->v99) {
        return v99_status(t, t->reg[15]);
    }
    if (mode == 1u) {
        v = t->status;
        t->status &= TMS_STATUS_NUMBER;
        t->frame_irq = false;
        t->line_flag = false;
        return v;
    }
    if (t->chip->v99 && t->accesses != 0 && !t->access[0].write &&
        t->access[0].at <= at + V99_READ_SAMPLE) {
        sync_ticks(t, t->access[0].at);         /* the read before, in time for this one */
    }
    v = t->buffer;
    request_access(t, false, at);
    return v;
}

EmuTime tms_next_irq(const Tms9918 *t)
{
    uint64_t f = flag_at(t), next;
    next = t->drawn >= f ? f + frame_ticks(t) : f;
    if (t->chip->sega && (t->reg[0] & TMS_R0_IE1)) {
        uint64_t pos = (t->drawn - t->frame_start) % TMS_TICKS_PER_LINE;
        uint64_t event = t->drawn - pos + event_tick(t, EVENT_COUNTER);
        next = CORE_MIN(next, t->drawn >= event ? event + TMS_TICKS_PER_LINE : event);
    }
    if (t->chip->v99 && (t->reg[0] & TMS_R0_IE1)) {
        uint64_t at;
        if (v99_irq_at(t, &at)) {
            at += t->frame_start;
            next = CORE_MIN(next, t->drawn >= at ? at + frame_ticks(t) : at);
        }
    }
    return units_of(t, next);
}

void tms_poke_cram(Tms9918 *t, unsigned index, uint16_t value, EmuTime now)
{
    sync_ticks(t, ticks_of(t, now));
    t->cram[index & (TMS_CRAM_SIZE - 1u)] =
        value & (t->chip->v99 ? 0x1FFu : t->chip->gg ? 0xFFFu : 0x3Fu);
}

uint8_t tms_cram_byte(const Tms9918 *t, unsigned offset)
{
    if (!t->chip->gg) {
        return (uint8_t)t->cram[offset & (TMS_CRAM_SIZE - 1u)];
    }
    return (uint8_t)(t->cram[(offset >> 1) & (TMS_CRAM_SIZE - 1u)] >> ((offset & 1u) * 8u));
}

void tms_poke_cram_byte(Tms9918 *t, unsigned offset, uint8_t value, EmuTime now)
{
    unsigned index, shift;
    if (!t->chip->gg) {
        tms_poke_cram(t, offset, value, now);
        return;
    }
    index = (offset >> 1) & (TMS_CRAM_SIZE - 1u);
    shift = (offset & 1u) * 8u;
    tms_poke_cram(t, index,
                  (uint16_t)((t->cram[index] & ~(0xFFu << shift)) | (unsigned)value << shift), now);
}

uint8_t tms_v_counter(Tms9918 *t, EmuTime now)
{
    uint64_t frame = frame_ticks(t);
    sync_ticks(t, ticks_of(t, now));
    return v_of_line(t, (unsigned)((t->drawn - t->frame_start + frame - SEGA_V_CHANGE) % frame /
                                   TMS_TICKS_PER_LINE));
}

/* The H counter at pixel `pixel` of a line (from its start). */
static uint8_t h_of_pixel(unsigned pixel)
{
    unsigned from_active = (pixel + 342u - ACTIVE_PIXEL) % 342u;
    return (uint8_t)(from_active < H_JUMP_PIXEL ? from_active / 2u
                                                : H_JUMP_TO + (from_active - H_JUMP_PIXEL) / 2u);
}

void tms_latch_h(Tms9918 *t, EmuTime now)
{
    sync_ticks(t, ticks_of(t, now));
    t->h_latched = h_of_pixel((unsigned)((t->drawn - t->frame_start) % TMS_TICKS_PER_LINE) /
                              TMS_TICKS_PER_PIXEL);
}

void tms_beam(Tms9918 *t, EmuTime now, unsigned *line, int *column)
{
    uint64_t rel;
    int ticks;
    sync_ticks(t, ticks_of(t, now));
    rel = t->drawn - t->frame_start;
    *line = (unsigned)(rel / TMS_TICKS_PER_LINE);
    ticks = (int)(rel % TMS_TICKS_PER_LINE) - (int)PICTURE_START;
    *column = ticks >= 0 ? ticks / (int)TMS_TICKS_PER_PIXEL
                         : -((-ticks + (int)TMS_TICKS_PER_PIXEL - 1) / (int)TMS_TICKS_PER_PIXEL);
}

void tms_latch_h_at(Tms9918 *t, int column)
{
    t->h_latched = h_of_pixel((unsigned)(column + (int)(PICTURE_START / TMS_TICKS_PER_PIXEL)));
}

EmuTime tms_frame_end(const Tms9918 *t)
{
    return units_of(t, t->frame_start + frame_ticks(t));
}

bool tms_take_frame(Tms9918 *t)
{
    bool done = t->frame_done;
    t->frame_done = false;
    return done;
}

uint32_t tms_tms9918_rgb(unsigned color)
{
    static const uint32_t RGB[16] = {
        0x000000, 0x000000, 0x40B74A, 0x75CF7E, 0x5955DE, 0x8077EF, 0xB85F51, 0x66DBEE,
        0xD9665A, 0xFD8A7E, 0xCCC360, 0xDED088, 0x3BA142, 0xB667B4, 0xCCCCCC, 0xFFFFFF,
    };
    return RGB[color & 0x0Fu];
}

uint32_t tms_sega_rgb(unsigned color)
{
    return ((color & 3u) * 0x55u) << 16 | ((color >> 2 & 3u) * 0x55u) << 8 |
           (color >> 4 & 3u) * 0x55u;
}

uint32_t tms_gg_rgb(unsigned color)
{
    return ((color & 0x0Fu) * 0x11u) << 16 | ((color >> 4 & 0x0Fu) * 0x11u) << 8 |
           (color >> 8 & 0x0Fu) * 0x11u;
}

uint32_t tms_color_rgb(const Tms9918 *t, unsigned color)
{
    static const uint8_t LEVEL[8] = { 0x00, 0x24, 0x49, 0x6D, 0x92, 0xB6, 0xDB, 0xFF };
    if (t->chip->v99) {
        return (uint32_t)LEVEL[color >> 3 & 7u] << 16 | (uint32_t)LEVEL[color >> 6 & 7u] << 8 |
               LEVEL[color & 7u];
    }
    if (t->chip->gg) {
        return tms_gg_rgb(color);
    }
    if (t->chip->lcd) {   /* --BBGGRR: each level << 2, of 4 bits */
        return tms_gg_rgb((color & 0x30u) << 6 | (color & 0x0Cu) << 4 | (color & 0x03u) << 2);
    }
    return t->chip->sega ? tms_sega_rgb(color) : tms_tms9918_rgb(color);
}

void tms_picture_rgb(const Tms9918 *t, uint32_t *pixels, int stride)
{
    tms_picture_rgb_area(t, 0, 0, tms_picture_width(t), tms_picture_rows(t), pixels, stride);
}

/* A picture's row from `from`, `width` columns: the 315-5378's colors made as they go (4096
 * of them), the others' through `colors`. */
static void row_rgb(const Tms9918 *t, const uint16_t *from, const uint32_t *colors,
                    unsigned count, uint32_t *row, unsigned width)
{
    unsigned x;
    if (t->chip->gg) {
        for (x = 0; x < width; x++) {
            row[x] = tms_gg_rgb(from[x]);
        }
        return;
    }
    for (x = 0; x < width; x++) {
        row[x] = colors[from[x] & (count - 1u)];
    }
}

void tms_picture_rgb_area(const Tms9918 *t, unsigned x0, unsigned y0, unsigned width,
                          unsigned height, uint32_t *pixels, int stride)
{
    uint32_t colors[512];
    unsigned count = t->chip->gg ? 0u : tms_color_count(t), x, y;
    for (x = 0; x < count; x++) {
        colors[x] = tms_color_rgb(t, x);
    }
    for (y = 0; y < height; y++) {
        unsigned at = y0 + y;
        const uint16_t *from = !t->interlaced ? t->picture[at]
                               : (at & 1u)    ? t->odd_field[at >> 1]
                                              : t->picture[at >> 1];
        row_rgb(t, from + x0, colors, count, pixels + (size_t)y * (size_t)stride, width);
    }
}
