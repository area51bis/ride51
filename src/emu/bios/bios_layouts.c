/*
 * emu/bios/bios_layouts.c - The keyboard layouts KEYB loads (07 §7), as
 * data: what each key of the US keyboard's positions gives in another
 * country, in code page 437, with AltGr and dead keys.
 *
 * A layout lists only the keys that differ from the US layout (whose
 * table is INT 09h's, bios_keyboard.c); a key it lists gives its own
 * characters without and with shift and with AltGr (right Alt, or Ctrl
 * with Alt, as MS-DOS's KEYB takes it). Dead keys give nothing at once:
 * the next key is composed with them (DK_ACUTE and 'e' give 'é'); a key
 * they do not compose with gives the accent and then itself, and space
 * gives the accent alone.
 *
 * The layouts are MS-DOS's KEYB codes: US, UK, SP, LA, FR, GR, IT, PO,
 * their keys as on MS-DOS 6's KEYBOARD.SYS for code page 437. Characters
 * that page lacks (the euro, Á, Ã, ...) are not given.
 */
#include "emu/bios/bios_internal.h"

#include <string.h>

/* Letters, which Caps Lock shifts. */
#define LETTER true

static const BiosLayoutKey UK_KEYS[] = {
    { 0x03, '2', '"', 0, false },     { 0x04, '3', 0x9C, 0, false },   /* £ */
    { 0x28, '\'', '@', 0, false },    { 0x29, '`', 0xAA, 0, false },   /* ¬ */
    { 0x2B, '#', '~', 0, false },     { 0x56, '\\', '|', 0, false },
};

static const BiosLayoutKey SP_KEYS[] = {
    { 0x29, 0xA7, 0xA6, '\\', false },                      /* º ª */
    { 0x02, '1', '!', '|', false },   { 0x03, '2', '"', '@', false },
    { 0x04, '3', 0xFA, '#', false },  { 0x05, '4', '$', '~', false },  /* · */
    { 0x07, '6', '&', 0xAA, false },  { 0x08, '7', '/', 0, false },    /* ¬ */
    { 0x09, '8', '(', 0, false },     { 0x0A, '9', ')', 0, false },
    { 0x0B, '0', '=', 0, false },     { 0x0C, '\'', '?', 0, false },
    { 0x0D, 0xAD, 0xA8, 0, false },                         /* ¡ ¿ */
    { 0x1A, BIOS_DK_GRAVE, BIOS_DK_CIRCUMFLEX, '[', false },
    { 0x1B, '+', '*', ']', false },
    { 0x27, 0xA4, 0xA5, 0, LETTER },                        /* ñ Ñ */
    { 0x28, BIOS_DK_ACUTE, BIOS_DK_DIAERESIS, '{', false },
    { 0x2B, 0x87, 0x80, '}', LETTER },                      /* ç Ç */
    { 0x33, ',', ';', 0, false },     { 0x34, '.', ':', 0, false },
    { 0x35, '-', '_', 0, false },     { 0x56, '<', '>', 0, false },
};

static const BiosLayoutKey LA_KEYS[] = {
    { 0x29, '|', 0xF8, 0xAA, false },                       /* ° ¬ */
    { 0x03, '2', '"', 0, false },     { 0x04, '3', '#', 0, false },
    { 0x07, '6', '&', 0, false },     { 0x08, '7', '/', 0, false },
    { 0x09, '8', '(', 0, false },     { 0x0A, '9', ')', 0, false },
    { 0x0B, '0', '=', 0, false },     { 0x0C, '\'', '?', '\\', false },
    { 0x0D, 0xA8, 0xAD, 0, false },                         /* ¿ ¡ */
    { 0x10, 'q', 'Q', '@', LETTER },
    { 0x1A, BIOS_DK_ACUTE, BIOS_DK_DIAERESIS, 0, false },
    { 0x1B, '+', '*', '~', false },
    { 0x27, 0xA4, 0xA5, 0, LETTER },                        /* ñ Ñ */
    { 0x28, '{', '[', '^', false },   { 0x2B, '}', ']', '`', false },
    { 0x33, ',', ';', 0, false },     { 0x34, '.', ':', 0, false },
    { 0x35, '-', '_', 0, false },     { 0x56, '<', '>', 0, false },
};

static const BiosLayoutKey FR_KEYS[] = {
    { 0x29, 0xFD, 0, 0, false },                            /* ² */
    { 0x02, '&', '1', 0, false },     { 0x03, 0x82, '2', '~', false },  /* é */
    { 0x04, '"', '3', '#', false },   { 0x05, '\'', '4', '{', false },
    { 0x06, '(', '5', '[', false },   { 0x07, '-', '6', '|', false },
    { 0x08, 0x8A, '7', '`', false },  { 0x09, '_', '8', '\\', false },  /* è */
    { 0x0A, 0x87, '9', '^', false },  { 0x0B, 0x85, '0', '@', false },  /* ç à */
    { 0x0C, ')', 0xF8, ']', false },  { 0x0D, '=', '+', '}', false },   /* ° */
    { 0x10, 'a', 'A', 0, LETTER },    { 0x11, 'z', 'Z', 0, LETTER },
    { 0x1A, BIOS_DK_CIRCUMFLEX, BIOS_DK_DIAERESIS, 0, false },
    { 0x1B, '$', 0x9C, 0, false },                          /* £ */
    { 0x1E, 'q', 'Q', 0, LETTER },    { 0x27, 'm', 'M', 0, LETTER },
    { 0x28, 0x97, '%', 0, false },    { 0x2B, '*', 0xE6, 0, false },    /* ù µ */
    { 0x2C, 'w', 'W', 0, LETTER },    { 0x32, ',', '?', 0, false },
    { 0x33, ';', '.', 0, false },     { 0x34, ':', '/', 0, false },
    { 0x35, '!', 0x15, 0, false },    { 0x56, '<', '>', 0, false },     /* § */
};

static const BiosLayoutKey GR_KEYS[] = {
    { 0x29, BIOS_DK_CIRCUMFLEX, 0xF8, 0, false },           /* ° */
    { 0x03, '2', '"', 0xFD, false },  { 0x04, '3', 0x15, 0, false },    /* ² § */
    { 0x07, '6', '&', 0, false },     { 0x08, '7', '/', '{', false },
    { 0x09, '8', '(', '[', false },   { 0x0A, '9', ')', ']', false },
    { 0x0B, '0', '=', '}', false },   { 0x0C, 0xE1, '?', '\\', false }, /* ß */
    { 0x0D, BIOS_DK_ACUTE, BIOS_DK_GRAVE, 0, false },
    { 0x10, 'q', 'Q', '@', LETTER },  { 0x15, 'z', 'Z', 0, LETTER },
    { 0x1A, 0x81, 0x9A, 0, LETTER },  { 0x1B, '+', '*', '~', false },   /* ü Ü */
    { 0x27, 0x94, 0x99, 0, LETTER },  { 0x28, 0x84, 0x8E, 0, LETTER },  /* ö Ö ä Ä */
    { 0x2B, '#', '\'', 0, false },    { 0x2C, 'y', 'Y', 0, LETTER },
    { 0x32, 'm', 'M', 0xE6, LETTER }, { 0x33, ',', ';', 0, false },     /* µ */
    { 0x34, '.', ':', 0, false },     { 0x35, '-', '_', 0, false },
    { 0x56, '<', '>', '|', false },
};

static const BiosLayoutKey IT_KEYS[] = {
    { 0x29, '\\', '|', 0, false },
    { 0x03, '2', '"', 0, false },     { 0x04, '3', 0x9C, 0, false },    /* £ */
    { 0x07, '6', '&', 0, false },     { 0x08, '7', '/', 0, false },
    { 0x09, '8', '(', 0, false },     { 0x0A, '9', ')', 0, false },
    { 0x0B, '0', '=', 0, false },     { 0x0C, '\'', '?', 0, false },
    { 0x0D, 0x8D, '^', 0, false },                          /* ì */
    { 0x1A, 0x8A, 0x82, '[', false }, { 0x1B, '+', '*', ']', false },   /* è é */
    { 0x27, 0x95, 0x87, '@', false }, { 0x28, 0x85, 0xF8, '#', false }, /* ò ç à ° */
    { 0x2B, 0x97, 0x15, 0, false },                         /* ù § */
    { 0x33, ',', ';', 0, false },     { 0x34, '.', ':', 0, false },
    { 0x35, '-', '_', 0, false },     { 0x56, '<', '>', 0, false },
};

static const BiosLayoutKey PO_KEYS[] = {
    { 0x29, '\\', '|', 0, false },
    { 0x03, '2', '"', '@', false },   { 0x04, '3', '#', 0x9C, false },  /* £ */
    { 0x05, '4', '$', 0x15, false },  { 0x07, '6', '&', 0, false },     /* § */
    { 0x08, '7', '/', '{', false },   { 0x09, '8', '(', '[', false },
    { 0x0A, '9', ')', ']', false },   { 0x0B, '0', '=', '}', false },
    { 0x0C, '\'', '?', 0, false },    { 0x0D, 0xAE, 0xAF, 0, false },   /* « » */
    { 0x1A, '+', '*', BIOS_DK_DIAERESIS, false },
    { 0x1B, BIOS_DK_ACUTE, BIOS_DK_GRAVE, 0, false },
    { 0x27, 0x87, 0x80, 0, LETTER },  { 0x28, 0xA7, 0xA6, 0, false },   /* ç Ç º ª */
    { 0x2B, BIOS_DK_TILDE, BIOS_DK_CIRCUMFLEX, 0, false },
    { 0x33, ',', ';', 0, false },     { 0x34, '.', ':', 0, false },
    { 0x35, '-', '_', 0, false },     { 0x56, '<', '>', 0, false },
};

#define KEYS_OF(table) table, CORE_ARRAY_COUNT(table)

static const BiosLayout LAYOUTS[] = {
    { "US", "United States", 103, NULL, 0, false },
    { "UK", "United Kingdom", 166, KEYS_OF(UK_KEYS), false },
    { "SP", "Spain", 172, KEYS_OF(SP_KEYS), true },
    { "LA", "Latin America", 171, KEYS_OF(LA_KEYS), true },
    { "FR", "France", 189, KEYS_OF(FR_KEYS), true },
    { "GR", "Germany", 129, KEYS_OF(GR_KEYS), true },
    { "IT", "Italy", 141, KEYS_OF(IT_KEYS), true },
    { "PO", "Portugal", 163, KEYS_OF(PO_KEYS), true },
};

/* What each dead key composes, by the base character: CP437's letters. */
typedef struct DeadKey {
    uint8_t     spacing;   /* the accent alone (space, or a key it does not take) */
    const char *bases;
    const char *composed;
} DeadKey;

static const DeadKey DEAD_KEYS[] = {
    [BIOS_DK_ACUTE - BIOS_DK_FIRST]      = { '\'', "aeiouE", "\xA0\x82\xA1\xA2\xA3\x90" },
    [BIOS_DK_GRAVE - BIOS_DK_FIRST]      = { '`', "aeiou", "\x85\x8A\x8D\x95\x97" },
    [BIOS_DK_DIAERESIS - BIOS_DK_FIRST]  = { '"', "aeiouyAOU",
                                             "\x84\x89\x8B\x94\x81\x98\x8E\x99\x9A" },
    [BIOS_DK_CIRCUMFLEX - BIOS_DK_FIRST] = { '^', "aeiou", "\x83\x88\x8C\x93\x96" },
    [BIOS_DK_TILDE - BIOS_DK_FIRST]      = { '~', "nN", "\xA4\xA5" },
};

size_t bios_layout_count(void)
{
    return CORE_ARRAY_COUNT(LAYOUTS);
}

const BiosLayout *bios_layout_at(size_t index)
{
    return index < CORE_ARRAY_COUNT(LAYOUTS) ? &LAYOUTS[index] : NULL;
}

const BiosLayout *bios_layout_find(const char *id)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(LAYOUTS); i++) {
        const char *a = LAYOUTS[i].id, *b = id;
        while (*a != '\0' && (*b == *a || *b == *a - 'A' + 'a')) {
            a++;
            b++;
        }
        if (*a == '\0' && *b == '\0') {
            return &LAYOUTS[i];
        }
    }
    return NULL;
}

const BiosLayoutKey *bios_layout_key(const BiosLayout *layout, unsigned code)
{
    size_t i;
    for (i = 0; i < layout->count; i++) {
        if (layout->keys[i].code == code) {
            return &layout->keys[i];
        }
    }
    return NULL;
}

uint8_t bios_dead_spacing(unsigned dead)
{
    return DEAD_KEYS[dead - BIOS_DK_FIRST].spacing;
}

uint8_t bios_dead_compose(unsigned dead, uint8_t base)
{
    const DeadKey *k = &DEAD_KEYS[dead - BIOS_DK_FIRST];
    const char *at = base != 0 ? strchr(k->bases, (char)base) : NULL;
    return at != NULL ? (uint8_t)k->composed[at - k->bases] : 0;
}

uint8_t bios_dead_base(unsigned dead, uint8_t composed)
{
    const DeadKey *k = &DEAD_KEYS[dead - BIOS_DK_FIRST];
    const char *at = composed != 0 ? strchr(k->composed, (char)composed) : NULL;
    return at != NULL ? (uint8_t)k->bases[at - k->composed] : 0;
}

const char *bios_layout_id(size_t index)
{
    return index < CORE_ARRAY_COUNT(LAYOUTS) ? LAYOUTS[index].id : NULL;
}

const char *bios_layout_name(size_t index)
{
    return index < CORE_ARRAY_COUNT(LAYOUTS) ? LAYOUTS[index].name : NULL;
}

bool bios_set_layout(Bios *b, const char *id)
{
    const BiosLayout *layout = bios_layout_find(id);
    if (layout == NULL) {
        return false;
    }
    b->layout = layout;
    b->dead = 0;
    return true;
}

const char *bios_layout(const Bios *b)
{
    return b->layout->id;
}

unsigned bios_layout_keyboard_id(const Bios *b)
{
    return b->layout->keyboard_id;
}
