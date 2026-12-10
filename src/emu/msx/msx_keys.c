/*
 * emu/msx/msx_keys.c - The keys (see msx_keys.h).
 */
#include "emu/msx/msx_keys.h"

#include "core/str.h"

/* Each key's name: what the international keyboard prints on it. */
static const char *const NAMES[MSX_KEY_COUNT] = {
    "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "-", "=", "\\", "[", "]", ";", "'", "`", ",",
    ".", "/", "DEAD", "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M", "N", "O",
    "P", "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z", "SHIFT", "CTRL", "GRAPH", "CAPS",
    "CODE", "F1", "F2", "F3", "F4", "F5", "ESC", "TAB", "STOP", "BS", "SELECT", "RETURN", "SPACE",
    "HOME", "INS", "DEL", "LEFT", "UP", "DOWN", "RIGHT", "NUM *", "NUM +", "NUM /", "NUM 0",
    "NUM 1", "NUM 2", "NUM 3", "NUM 4", "NUM 5", "NUM 6", "NUM 7", "NUM 8", "NUM 9", "NUM -",
    "NUM ,", "NUM .",
};

static const char *const LAYOUTS[MSX_LAYOUT_COUNT] = {
    "international", "Japanese", "Spanish", "French", "German", "British",
};

/* By layout, each printable character's (20h-7Eh) key and the shifts it needs: openMSX's
 * unicodemaps (int, jp_ansi, es, fr, de, gb). */
#define SH (1u << 8)
#define CO (1u << 9)
#define GR (1u << 10)

static const uint16_t TYPED[MSX_LAYOUT_COUNT][0x7F - 0x20] = {
    { /* international */
        64, 1 | SH, 16 | SH, 3 | SH, 4 | SH, 5 | SH, 7 | SH, 16, 9 | SH, 0 | SH, 8 | SH, 11 | SH,
        18, 10, 19, 20, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 15 | SH, 15, 18 | SH, 11, 19 | SH, 20 | SH,
        2 | SH, 22 | SH, 23 | SH, 24 | SH, 25 | SH, 26 | SH, 27 | SH, 28 | SH, 29 | SH, 30 | SH,
        31 | SH, 32 | SH, 33 | SH, 34 | SH, 35 | SH, 36 | SH, 37 | SH, 38 | SH, 39 | SH, 40 | SH,
        41 | SH, 42 | SH, 43 | SH, 44 | SH, 45 | SH, 46 | SH, 47 | SH, 13, 12, 14, 6 | SH,
        10 | SH, 17, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40,
        41, 42, 43, 44, 45, 46, 47, 13 | SH, 12 | SH, 14 | SH, 17 | SH,
    },
    { /* Japanese */
        64, 1 | SH, 2 | SH, 3 | SH, 4 | SH, 5 | SH, 6 | SH, 7 | SH, 8 | SH, 9 | SH, 16 | SH,
        15 | SH, 18, 10, 19, 20, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 16, 15, 18 | SH, 10 | SH, 19 | SH,
        20 | SH, 13, 22 | SH, 23 | SH, 24 | SH, 25 | SH, 26 | SH, 27 | SH, 28 | SH, 29 | SH,
        30 | SH, 31 | SH, 32 | SH, 33 | SH, 34 | SH, 35 | SH, 36 | SH, 37 | SH, 38 | SH, 39 | SH,
        40 | SH, 41 | SH, 42 | SH, 43 | SH, 44 | SH, 45 | SH, 46 | SH, 47 | SH, 14, 12, 17, 11,
        21 | SH, 13 | SH, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39,
        40, 41, 42, 43, 44, 45, 46, 47, 14 | SH, 12 | SH, 17 | SH, 11 | SH,
    },
    { /* Spanish */
        64, 1 | SH, 16 | SH, 3 | SH, 4 | SH, 5 | SH, 7 | SH, 16, 9 | SH, 0 | SH, 8 | SH, 11 | SH,
        18, 10, 19, 20, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 17 | SH, 17, 18 | SH, 11, 19 | SH, 20 | SH,
        2 | SH, 22 | SH, 23 | SH, 24 | SH, 25 | SH, 26 | SH, 27 | SH, 28 | SH, 29 | SH, 30 | SH,
        31 | SH, 32 | SH, 33 | SH, 34 | SH, 35 | SH, 36 | SH, 37 | SH, 38 | SH, 39 | SH, 40 | SH,
        41 | SH, 42 | SH, 43 | SH, 44 | SH, 45 | SH, 46 | SH, 47 | SH, 13, 12, 14, 6 | SH,
        10 | SH, 35 | CO, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39,
        40, 41, 42, 43, 44, 45, 46, 47, 13 | SH, 12 | SH, 14 | SH, 35 | SH | CO,
    },
    { /* French */
        64, 8, 3, 17, 14, 16 | SH, 1, 4, 5, 10, 14 | SH, 20 | SH, 34, 11, 18 | SH, 19 | SH,
        0 | SH, 1 | SH, 2 | SH, 3 | SH, 4 | SH, 5 | SH, 6 | SH, 7 | SH, 8 | SH, 9 | SH, 19, 18,
        12, 20, 12 | SH, 34 | SH, 2 | CO, 38 | SH, 23 | SH, 24 | SH, 25 | SH, 26 | SH, 27 | SH,
        28 | SH, 29 | SH, 30 | SH, 31 | SH, 32 | SH, 33 | SH, 15 | SH, 35 | SH, 36 | SH, 37 | SH,
        22 | SH, 39 | SH, 40 | SH, 41 | SH, 42 | SH, 43 | SH, 47 | SH, 45 | SH, 46 | SH, 44 | SH,
        5 | SH | CO, 19 | SH | CO, 10 | SH | CO, 6 | CO, 11 | SH, 4 | CO, 38, 23, 24, 25, 26, 27,
        28, 29, 30, 31, 32, 33, 15, 35, 36, 37, 22, 39, 40, 41, 42, 43, 47, 45, 46, 44, 5 | CO,
        1 | CO, 10 | CO, 7 | SH | CO,
    },
    { /* German */
        64, 1 | SH, 2 | SH, 17, 4 | SH, 5 | SH, 6 | SH, 11 | GR, 8 | SH, 9 | SH, 14 | SH, 14, 18,
        20, 19, 7 | SH, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 19 | SH, 18 | SH, 12, 0 | SH, 12 | SH,
        10 | SH, 2 | CO, 22 | SH, 23 | SH, 24 | SH, 25 | SH, 26 | SH, 27 | SH, 28 | SH, 29 | SH,
        30 | SH, 31 | SH, 32 | SH, 33 | SH, 34 | SH, 35 | SH, 36 | SH, 37 | SH, 38 | SH, 39 | SH,
        40 | SH, 41 | SH, 42 | SH, 43 | SH, 44 | SH, 45 | SH, 47 | SH, 46 | SH, 8 | CO, 7 | CO,
        9 | CO, 17 | SH, 20 | SH, 11 | SH | GR, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33,
        34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 47, 46, 8 | SH | CO, 1 | CO, 9 | SH | CO,
        17 | GR,
    },
    { /* British */
        64, 1 | SH, 16 | SH, 3 | SH, 4 | SH, 5 | SH, 7 | SH, 16, 9 | SH, 0 | SH, 8 | SH, 11 | SH,
        18, 10, 19, 20, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 15 | SH, 15, 18 | SH, 11, 19 | SH, 20 | SH,
        2 | SH, 22 | SH, 23 | SH, 24 | SH, 25 | SH, 26 | SH, 27 | SH, 28 | SH, 29 | SH, 30 | SH,
        31 | SH, 32 | SH, 33 | SH, 34 | SH, 35 | SH, 36 | SH, 37 | SH, 38 | SH, 39 | SH, 40 | SH,
        41 | SH, 42 | SH, 43 | SH, 44 | SH, 45 | SH, 46 | SH, 47 | SH, 13, 12, 14, 6 | SH,
        10 | SH, 12 | CO, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39,
        40, 41, 42, 43, 44, 45, 46, 47, 13 | SH, 12 | SH, 14 | SH, 17 | SH,
    },
};

const char *msx_key_name(MsxKey key)
{
    return key < MSX_KEY_COUNT ? NAMES[key] : "";
}

MsxKey msx_key_find(const char *name)
{
    unsigned i;
    for (i = 0; i < MSX_KEY_COUNT; i++) {
        if (core_str_eq_nocase(core_str_from_cstr(NAMES[i]), core_str_from_cstr(name))) {
            return (MsxKey)i;
        }
    }
    return MSX_KEY_COUNT;
}

const char *msx_layout_name(MsxLayout layout)
{
    return layout < MSX_LAYOUT_COUNT ? LAYOUTS[layout] : "";
}

bool msx_keys_of_char(MsxLayout layout, char c, MsxKey keys[MSX_KEYS_OF_CHAR])
{
    static const struct {
        unsigned bit;
        MsxKey   key;
    } SHIFTS[] = { { SH, MSX_KEY_SHIFT }, { CO, MSX_KEY_CODE }, { GR, MSX_KEY_GRAPH } };
    unsigned i, n = 1, typed;
    keys[1] = keys[2] = MSX_KEY_COUNT;
    if (c == '\r' || c == '\n') {
        keys[0] = MSX_KEY_RETURN;
        return true;
    }
    if (c == '\t') {
        keys[0] = MSX_KEY_TAB;
        return true;
    }
    if (layout >= MSX_LAYOUT_COUNT || c < 0x20 || c > 0x7E) {
        return false;
    }
    typed = TYPED[layout][c - 0x20];
    keys[0] = (MsxKey)(typed & 0xFFu);
    for (i = 0; i < CORE_ARRAY_COUNT(SHIFTS); i++) {
        if (typed & SHIFTS[i].bit) {
            keys[n++] = SHIFTS[i].key;
        }
    }
    return true;
}
