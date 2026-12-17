/*
 * emu/zx/zx_keys.c - The keys' names, and the keys of characters (see
 * zx_keys.h).
 */
#include "emu/zx/zx_keys.h"

#include <ctype.h>

static const char *const NAMES[ZX_KEY_COUNT] = {
    "CAPS SHIFT", "Z", "X", "C", "V",
    "A", "S", "D", "F", "G",
    "Q", "W", "E", "R", "T",
    "1", "2", "3", "4", "5",
    "0", "9", "8", "7", "6",
    "P", "O", "I", "U", "Y",
    "ENTER", "L", "K", "J", "H",
    "SPACE", "SYMBOL SHIFT", "M", "N", "B"
};

const char *zx_key_name(ZxKey key)
{
    return (unsigned)key < ZX_KEY_COUNT ? NAMES[key] : "";
}

static bool same_name(const char *a, const char *b)
{
    while (*a && *b) {
        if (toupper((unsigned char)*a) != toupper((unsigned char)*b)) {
            return false;
        }
        a++;
        b++;
    }
    return *a == *b;
}

ZxKey zx_key_find(const char *name)
{
    unsigned i;
    for (i = 0; i < ZX_KEY_COUNT; i++) {
        if (same_name(NAMES[i], name)) {
            return (ZxKey)i;
        }
    }
    return ZX_KEY_COUNT;
}

/* The symbols on the keys, typed with SYMBOL SHIFT. */
static const struct { char c; ZxKey key; } SYMBOLS[] = {
    { '!', ZX_KEY_1 }, { '@', ZX_KEY_2 }, { '#', ZX_KEY_3 }, { '$', ZX_KEY_4 },
    { '%', ZX_KEY_5 }, { '&', ZX_KEY_6 }, { '\'', ZX_KEY_7 }, { '(', ZX_KEY_8 },
    { ')', ZX_KEY_9 }, { '_', ZX_KEY_0 }, { '<', ZX_KEY_R }, { '>', ZX_KEY_T },
    { ';', ZX_KEY_O }, { '"', ZX_KEY_P }, { '^', ZX_KEY_H }, { '-', ZX_KEY_J },
    { '+', ZX_KEY_K }, { '=', ZX_KEY_L }, { ':', ZX_KEY_Z }, { '?', ZX_KEY_C },
    { '/', ZX_KEY_V }, { '*', ZX_KEY_B }, { ',', ZX_KEY_N }, { '.', ZX_KEY_M },
};

bool zx_keys_of_char(char c, ZxKey *first, ZxKey *second)
{
    char name[2];
    size_t i;
    *second = ZX_KEY_COUNT;
    if (c == ' ' || c == '\r' || c == '\n') {
        *first = c == ' ' ? ZX_KEY_SPACE : ZX_KEY_ENTER;
        return true;
    }
    if (isalnum((unsigned char)c)) {
        name[0] = c;
        name[1] = '\0';
        *first = zx_key_find(name);
        if (isupper((unsigned char)c)) {
            *second = ZX_KEY_CAPS_SHIFT;
        }
        return true;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(SYMBOLS); i++) {
        if (SYMBOLS[i].c == c) {
            *first = SYMBOLS[i].key;
            *second = ZX_KEY_SYMBOL_SHIFT;
            return true;
        }
    }
    return false;
}

/* The symbols printed on the ZX81's and the ZX80's keys, typed with SHIFT (where the
 * Spectrum's CAPS SHIFT is); ',' is SHIFT and the '.' key. */
const ZxKeySymbol zx_keys_symbols81[] = {
    { '"', ZX_KEY_P }, { '$', ZX_KEY_U }, { '(', ZX_KEY_I }, { ')', ZX_KEY_O },
    { '-', ZX_KEY_J }, { '+', ZX_KEY_K }, { '=', ZX_KEY_L }, { ':', ZX_KEY_Z },
    { ';', ZX_KEY_X }, { '?', ZX_KEY_C }, { '/', ZX_KEY_V }, { '*', ZX_KEY_B },
    { '<', ZX_KEY_N }, { '>', ZX_KEY_M }, { ',', ZX_KEY_SYMBOL_SHIFT }, { '\0', ZX_KEY_COUNT },
};

const ZxKeySymbol zx_keys_symbols80[] = {
    { '"', ZX_KEY_Y }, { '$', ZX_KEY_U }, { '(', ZX_KEY_I }, { ')', ZX_KEY_O },
    { '-', ZX_KEY_J }, { '+', ZX_KEY_K }, { '=', ZX_KEY_L }, { ':', ZX_KEY_Z },
    { ';', ZX_KEY_X }, { '?', ZX_KEY_C }, { '/', ZX_KEY_V }, { '*', ZX_KEY_P },
    { '<', ZX_KEY_N }, { '>', ZX_KEY_M }, { ',', ZX_KEY_SYMBOL_SHIFT }, { '\0', ZX_KEY_COUNT },
};

bool zx_keys_of_char81(const ZxKeySymbol *symbols, char c, ZxKey *first, ZxKey *second)
{
    char name[2];
    size_t i;
    *second = ZX_KEY_COUNT;
    if (c == ' ' || c == '\r' || c == '\n' || c == '.') {
        *first = c == ' ' ? ZX_KEY_SPACE : c == '.' ? ZX_KEY_SYMBOL_SHIFT : ZX_KEY_ENTER;
        return true;
    }
    if (isalnum((unsigned char)c)) {
        name[0] = c;
        name[1] = '\0';
        *first = zx_key_find(name);
        return true;
    }
    for (i = 0; symbols[i].c != '\0'; i++) {
        if (symbols[i].c == c) {
            *first = symbols[i].key;
            *second = ZX_KEY_CAPS_SHIFT;
            return true;
        }
    }
    return false;
}
