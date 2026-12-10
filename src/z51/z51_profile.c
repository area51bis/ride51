/*
 * z51/z51_profile.c - The machines a program is compiled for (14 §E,
 * D-085): one row each; the compiler asks the profile, never a machine's
 * name.
 */
#include "z51/z51_internal.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The Spectrum's code from 8000h (above its contended memory), its stack at the top; the
 * CPC's from 1000h (under the firmware's memory, A600h on, which loading still uses), its
 * stack under the screen (C000h); the MSX's from 8000h (pages 2 and 3 its RAM, the BIOS in page
 * 0), its stack under the BIOS's work area (F380h). The Master System's in its cartridge's ROM
 * after the vectors (0069h: the reset's at 0000h, the interrupt's at 0038h, the pause's at
 * 0066h), its variables in the RAM (C000h), or all in the RAM from C000h; its stack under
 * DFF0h (the RAM's end, where the mapper's registers show, left alone as games do). */
/* The 128K's banks at C000h through port 7FFDh (its bits 0-2; 10h: the 48 BASIC ROM, screen 5);
 * the 6128's extra 64 KB at 4000h through the Gate Array's RAM configurations C4h-C7h. */
static const Z51Banks BANKS_128K = { "the 128K", 0xC000, 0, 7, 1u << 2 | 1u << 5, 0x7FFD, 0x10,
                                     0 };
static const Z51Banks BANKS_6128 = { "the 6128", 0x4000, 4, 7, 0, 0x7F00, 0xC0, 1 };

/* The MSX's interrupt fn: the VDP's status kept at STATFL, as the BIOS does. */
#define MSX_ACK "\tin a,(0x99)\n\tld (0xF3E7),a"

static const Z51Profile PROFILES[Z51_MACHINE_COUNT] = {
    { "zx48", Z51_SPECTRUM, "zx", "sna;tap;bin", 0x8000, 0x10000, 0x10000, 0xFF58, NULL, NULL, -1,
      0, 0, false, 0, -1, false },
    { "zx128", Z51_SPECTRUM, "zx", "sna;tap;bin", 0x8000, 0x10000, 0x10000, 0xFF58, &BANKS_128K,
      NULL, -1, 0, 0, false, 0, -1, false },
    { "cpc464", Z51_CPC, "cpc", "sna;cdt;dsk;bin", 0x1000, 0xC000, 0xA600, 0xC000, NULL, NULL, -1,
      0, 0, false, 0x07, 1, false },
    { "cpc6128", Z51_CPC, "cpc", "sna;cdt;dsk;bin", 0x1000, 0xC000, 0xA600, 0xC000, &BANKS_6128,
      NULL, -1, 0, 0, false, 0x07, 1, false },
    { "msx1", Z51_MSX, "msx", "rom;cas;bin", 0x8000, 0xF380, 0xF380, 0xF380, NULL,
      MSX_ACK, -1, 0, 0, false, 0x0F, 2, false },
    { "msx2", Z51_MSX, "msx", "rom;cas;bin", 0x8000, 0xF380, 0xF380, 0xF380, NULL,
      MSX_ACK, -1, 0, 0, false, 0x2F, 5, true },
    { "sms", Z51_MASTER_SYSTEM, "sms", "sms", 0xC000, 0xDFF0, 0xDFF0, 0xDFF0, NULL,
      "\tin a,(0xBF)\n\tld (@vdp.status),a", 0x0069, 0xC000, 0x7FF0, true, 0, -1,
      false },   /* (screen.z51's) */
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
static const char *const FAMILY_DEFINES[] = { "ZX", "CPC", "MSX", "MASTER_SYSTEM" };

/* By family: the define of the screen mode the program starts in (D-085) (NAME_n: one the
 * program may change to; the modes and the one by default the profile's), the define of their
 * count; NULL: none */
static const struct {
    const char *name;
    const char *count;
} MODE_DEFINES[] = {
    { NULL, NULL }, { "CPC_MODE", "CPC_MODES" }, { "MSX_SCREEN", "MSX_SCREENS" }, { NULL, NULL },
};

int32_t z51_define_value(const char *text)
{
    return strcmp(text, "any") == 0 ? Z51_MODE_ANY : (int32_t)strtol(text, NULL, 0);
}

int z51_start_mode(Z51 *r)
{
    const char *name = MODE_DEFINES[r->profile->family].name;
    Z51Define *d = name ? z51_find_define(r, name, strlen(name), -1, 0) : NULL;
    if (d && d->has_value && d->value >= 0) {
        return (int)d->value;
    }
    return r->profile->start_mode;
}

/* NAME_n defined (once) */
static bool mode_define(Z51 *r, const char *name, int n, bool add)
{
    char buf[32];
    snprintf(buf, sizeof buf, "%s_%d", name, n);
    if (z51_find_define(r, buf, strlen(buf), -1, 0)) {
        return true;
    }
    if (add) {
        z51_define(r, buf, false, 0);
    }
    return add;
}

bool z51_has_mode(Z51 *r, int n)
{
    const char *name = MODE_DEFINES[r->profile->family].name;
    return name && mode_define(r, name, n, false);
}

int z51_mode_count(Z51 *r)
{
    const char *name = MODE_DEFINES[r->profile->family].count;
    Z51Define *d = name ? z51_find_define(r, name, strlen(name), -1, 0) : NULL;
    return d && d->has_value ? (int)d->value : 1;
}

/* The screen modes' defines (D-085): NAME the mode it starts in (the machine's when not given or
 * `any`), NAME_n for it, every mode with `any`, and their count (CPC_MODES: 1, the library made
 * for that mode alone); a mode the machine has not an error */
static void predefine_modes(Z51 *r)
{
    const char *name = MODE_DEFINES[r->profile->family].name;
    if (!name) {
        return;
    }
    Z51Define *d = z51_find_define(r, name, strlen(name), -1, 0);
    bool any = d && d->has_value && d->value == Z51_MODE_ANY;
    if (!d || any || !d->has_value) {
        z51_define(r, name, true, r->profile->start_mode);
    }
    int start = z51_start_mode(r), count = 0;
    if (start < 0 || start > 7) {
        z51_err_file(r, -1, 0, 0, "%s %d: %s has no such mode", name, start, r->profile->name);
        return;
    }
    for (int n = 0; n < 8; n++) {
        bool has = mode_define(r, name, n, (any && (r->profile->modes >> n & 1u)) || n == start);
        if (has && !(r->profile->modes >> n & 1u)) {
            z51_err_file(r, -1, 0, 0, "%s_%d: %s has no mode %d", name, n, r->profile->name, n);
        }
        count += has;
    }
    z51_define(r, MODE_DEFINES[r->profile->family].count, true, count);
}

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
    predefine_modes(r);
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
