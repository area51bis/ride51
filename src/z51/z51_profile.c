/*
 * z51/z51_profile.c - The machines a program is compiled for (14 §E,
 * D-085): one row each; the compiler asks the profile, never a machine's
 * name.
 */
#include "z51/z51_internal.h"

#include <ctype.h>
#include <string.h>

/* The Spectrum's code from 8000h (above its contended memory), its stack at the top; the
 * CPC's from 1000h (under the firmware's memory, A600h on, which loading still uses), its
 * stack under the screen (C000h). */
/* The 128K's banks at C000h through port 7FFDh (its bits 0-2; 10h: the 48 BASIC ROM, screen 5);
 * the 6128's extra 64 KB at 4000h through the Gate Array's RAM configurations C4h-C7h. */
static const Z51Banks BANKS_128K = { "the 128K", 0xC000, 0, 7, 1u << 2 | 1u << 5, 0x7FFD, 0x10,
                                     0 };
static const Z51Banks BANKS_6128 = { "the 6128", 0x4000, 4, 7, 0, 0x7F00, 0xC0, 1 };

static const Z51Profile PROFILES[Z51_MACHINE_COUNT] = {
    { "zx48", Z51_SPECTRUM, "zx", "sna;tap;bin", 0x8000, 0x10000, 0x10000, 0xFF58, NULL },
    { "zx128", Z51_SPECTRUM, "zx", "sna;tap;bin", 0x8000, 0x10000, 0x10000, 0xFF58, &BANKS_128K },
    { "cpc464", Z51_CPC, "cpc", "cdt;dsk;sna;bin", 0x1000, 0xC000, 0xA600, 0xC000, NULL },
    { "cpc6128", Z51_CPC, "cpc", "cdt;dsk;sna;bin", 0x1000, 0xC000, 0xA600, 0xC000, &BANKS_6128 },
};

const Z51Profile *z51_profile(Z51Machine machine)
{
    return &PROFILES[(unsigned)machine < Z51_MACHINE_COUNT ? machine : Z51_ZX48];
}

bool z51_machine_named(const char *name, Z51Machine *machine)
{
    for (int i = 0; i < Z51_MACHINE_COUNT; i++) {
        if (!strcmp(PROFILES[i].name, name)) {
            *machine = (Z51Machine)i;
            return true;
        }
    }
    return false;
}

/* The family's #define, by Z51Family; the machine's is its name in capitals. */
static const char *const FAMILY_DEFINES[] = { "ZX", "CPC" };

void z51_predefine(Z51 *r)
{
    char machine[16];
    size_t i;
    for (i = 0; r->profile->name[i] && i < sizeof machine - 1; i++) {
        machine[i] = (char)toupper((unsigned char)r->profile->name[i]);
    }
    machine[i] = 0;
    z51_define(r, FAMILY_DEFINES[r->profile->family], false, 0);
    z51_define(r, machine, false, 0);
    if (r->profile->family == Z51_CPC && !z51_find_define(r, "CPC_MODE", 8, -1, 0)) {
        z51_define(r, "CPC_MODE", true, 1);      /* the mode the CPC starts in (D-085) */
    }
}

int32_t z51_memory_top(const Z51 *r)
{
    /* with banks at the top (the 128K's), under them: above C000h the bank changes; with the
     * ROM, the profile's (under the Spectrum's user graphics); else the profile's */
    if (r->banks && !z51_bank_hole(r)) {
        return r->profile->banks->window;
    }
    return (int32_t)(r->rom ? r->profile->rom_top : r->profile->top);
}

bool z51_in_window(const Z51 *r, int32_t address)
{
    return r->profile->banks && address >= r->profile->banks->window &&
           address < r->profile->banks->window + 0x4000;
}

bool z51_bank_hole(const Z51 *r)
{
    return r->banks && r->profile->banks->window + 0x4000u < r->profile->top;
}
