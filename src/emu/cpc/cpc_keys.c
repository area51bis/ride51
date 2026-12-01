/*
 * emu/cpc/cpc_keys.c - The keys (see cpc_keys.h).
 */
#include "emu/cpc/cpc_keys.h"

#include "core/str.h"

/* Each key: its name, the character it types alone and with SHIFT (0:
 * none). */
static const struct {
    const char *name;
    char        plain, shifted;
} KEYS[CPC_KEY_COUNT] = {
    { "CURSOR UP", 0, 0 }, { "CURSOR RIGHT", 0, 0 }, { "CURSOR DOWN", 0, 0 },
    { "F9", 0, 0 }, { "F6", 0, 0 }, { "F3", 0, 0 }, { "ENTER", 0, 0 }, { "F.", 0, 0 },
    { "CURSOR LEFT", 0, 0 }, { "COPY", 0, 0 }, { "F7", 0, 0 }, { "F8", 0, 0 },
    { "F5", 0, 0 }, { "F1", 0, 0 }, { "F2", 0, 0 }, { "F0", 0, 0 },
    { "CLR", 0, 0 }, { "[", '[', '{' }, { "RETURN", '\r', 0 }, { "]", ']', '}' },
    { "F4", 0, 0 }, { "SHIFT", 0, 0 }, { "\\", '\\', '`' }, { "CONTROL", 0, 0 },
    { "^", '^', 0 }, { "-", '-', '=' }, { "@", '@', '|' }, { "P", 'p', 'P' },
    { ";", ';', '+' }, { ":", ':', '*' }, { "/", '/', '?' }, { ".", '.', '>' },
    { "0", '0', '_' }, { "9", '9', ')' }, { "O", 'o', 'O' }, { "I", 'i', 'I' },
    { "L", 'l', 'L' }, { "K", 'k', 'K' }, { "M", 'm', 'M' }, { ",", ',', '<' },
    { "8", '8', '(' }, { "7", '7', '\'' }, { "U", 'u', 'U' }, { "Y", 'y', 'Y' },
    { "H", 'h', 'H' }, { "J", 'j', 'J' }, { "N", 'n', 'N' }, { "SPACE", ' ', 0 },
    { "6", '6', '&' }, { "5", '5', '%' }, { "R", 'r', 'R' }, { "T", 't', 'T' },
    { "G", 'g', 'G' }, { "F", 'f', 'F' }, { "B", 'b', 'B' }, { "V", 'v', 'V' },
    { "4", '4', '$' }, { "3", '3', '#' }, { "E", 'e', 'E' }, { "W", 'w', 'W' },
    { "S", 's', 'S' }, { "D", 'd', 'D' }, { "C", 'c', 'C' }, { "X", 'x', 'X' },
    { "1", '1', '!' }, { "2", '2', '"' }, { "ESC", 0, 0 }, { "Q", 'q', 'Q' },
    { "TAB", '\t', 0 }, { "A", 'a', 'A' }, { "CAPS LOCK", 0, 0 }, { "Z", 'z', 'Z' },
    { "JOY UP", 0, 0 }, { "JOY DOWN", 0, 0 }, { "JOY LEFT", 0, 0 }, { "JOY RIGHT", 0, 0 },
    { "JOY FIRE 2", 0, 0 }, { "JOY FIRE 1", 0, 0 }, { "JOY FIRE 3", 0, 0 }, { "DEL", 0, 0 },
};

const char *cpc_key_name(CpcKey key)
{
    return key < CPC_KEY_COUNT ? KEYS[key].name : "";
}

CpcKey cpc_key_find(const char *name)
{
    unsigned i;
    for (i = 0; i < CPC_KEY_COUNT; i++) {
        if (core_str_eq_nocase(core_str_from_cstr(KEYS[i].name), core_str_from_cstr(name))) {
            return (CpcKey)i;
        }
    }
    return CPC_KEY_COUNT;
}

bool cpc_keys_of_char(char c, CpcKey *first, CpcKey *second)
{
    unsigned i;
    if (c == '\n') {
        c = '\r';
    }
    *second = CPC_KEY_COUNT;
    for (i = 0; i < CPC_KEY_COUNT; i++) {
        if (KEYS[i].plain == c && c != 0) {
            *first = (CpcKey)i;
            return true;
        }
        if (KEYS[i].shifted == c && c != 0) {
            *first = (CpcKey)i;
            *second = CPC_KEY_SHIFT;
            return true;
        }
    }
    return false;
}
