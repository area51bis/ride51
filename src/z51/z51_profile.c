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
 * DFF0h (the RAM's end, where the mapper's registers show, left alone as games do). The Game
 * Gear's the same, its code in the ROM from 0041h (no pause button: no vector at 0066h). The
 * SG-1000's and the SC-3000's in the ROM as the Master System's (its pause button, the SC-3000's
 * RESET key, the NMI), up to BFFFh (no header, no mapper); the variables and the stack in their
 * 1 or 2 KB of RAM (C000h). The ColecoVision's in its cartridge's ROM after its header and
 * vectors (8024h) to FFFFh, the variables and the stack in its 1 KB of RAM (7000h). The NES's
 * (a 6502) in its NROM cartridge's 32 KB from 8000h to the vectors (FFFAh); the zero page the
 * locals' and the generator's, the stack page 1, page 2 the sprites' (their DMA), the variables
 * from 0300h to the RAM's end (0800h). The C64's (a 6510) a PRG in its RAM from 080Dh, after
 * the BASIC line that starts it (0801h: 10 SYS2061), with its variables to C000h, where the
 * VIC-II's 16 KB start (its screen, characters and sprites); the BASIC and KERNAL ROMs switched
 * out, the zero page from 02h the program's, the stack page 1. The SNES's (a 65816, D-141) in
 * its LoROM cartridge's bank 00h from 8000h to its header (FFB0h); the direct page (0000h) the
 * locals' and the generator's, the variables from 0100h in the work RAM's first 8 KB (each
 * bank's 0000h-1FFFh), the stack at their top. The ZX81's (16 KB) in a .p: its code, data and
 * variables in line 10's REM from 4082h (16514), which line 20 calls (RAND USR); the display
 * file and BASIC's variables after them; the stack the ROM's, under 8000h. The Atari's (an
 * XL/XE, a 6502, D-150) a XEX loaded from 2000h, its code and variables to C000h; the OS ROM
 * and BASIC switched out, the RAM under the OS (C000h-CFFFh, D800h-FFFFh) the screen's (its
 * display list, characters and players), the whole zero page the program's, the stack page 1. */
/* The 128K's banks at C000h through port 7FFDh (its bits 0-2; 10h: the 48 BASIC ROM, screen 5);
 * the 6128's extra 64 KB at 4000h through the Gate Array's RAM configurations C4h-C7h. */
static const Z51Banks BANKS_128K = { "the 128K", "zxspectrum128", 0xC000, 0, 7,
                                     1u << 2 | 1u << 5, 0x7FFD, 0, 0x07, 0x10, 0, false, 0x5B5C,
                                     0, 0x4000 };
static const Z51Banks BANKS_6128 = { "the 6128", "amstradcpc6128", 0x4000, 4, 7, 0, 0x7F00, 0,
                                     0x07, 0xC0, 1, false, 0, 0, 0x4000 };
/* A Sega cartridge's 16 KB banks at 8000h through the mapper's slot 2 (FFFFh): 2 shown at the
 * start, 0 and 1 the ROM at 0000h (the program) and 4000h; up to 1 MB. */
static const Z51Banks BANKS_SEGA = { "the cartridge", "segamapper", 0x8000, 2,
                                     Z51_BANK_COUNT - 1, 0, 0, 0xFFFF, 0xFF, 2, 2, true, 0, 0,
                                     0x4000 };
/* An MSX MegaROM's (ASCII16) 16 KB banks at 4000h, the cartridge's page 1, through 6000h: 0 shown
 * at the start, 0 and 1 the copier and the program it copies to the RAM; up to 1 MB. */
static const Z51Banks BANKS_ASCII16 = { "the cartridge", "msxascii16", 0x4000, 2,
                                        Z51_BANK_COUNT - 1, 0, 0, 0x6000, 0xFF, 0, 0, true, 0, 0,
                                        0x4000 };
/* The MSX2's memory mapper's segments 4-7 (128 KB) at 4000h through port FDh, page 1 the RAM's
 * slot (the start-up's): 2 shown there at the start (the BIOS's), 0-3 the 64 KB the program
 * runs in; loaded by the cartridge (fmt_msx_rom). */
static const Z51Banks BANKS_MAPPER = { "the MSX2", "msxmapper", 0x4000, 4, 7, 0, 0x00FD, 0, 0xFF,
                                       2, 2, false, 0, 0, 0x4000 };

/* The NES's cartridges (D-134): NROM's 32 KB with no banks; UxROM's, the MMC1's and the MMC3's
 * 16 KB banks at 8000h (the MMC3's two of 8 KB), the last 16 KB at C000h fixed; the CHR their
 * 8 KB of RAM, the mirroring vertical. UxROM up to 256 KB, its bus's conflicts met by writing
 * the bank over a byte that holds it (@page.banks, as many as the program has); the MMC1 up to
 * 256 KB, its registers written a bit at a time (reset first: an NMI that pages in between puts
 * @bankm back whole, and the rest of the bits are dropped at the next reset), its power-on mode
 * unknown: @reset and the vectors at every bank's end; the MMC3 up to 512 KB, its last 8 KB
 * always at E000h. */
static const Z51Banks BANKS_UXROM = { "the cartridge", "nesbanks", 0x8000, 0, 14, 0, 0, 0, 0xFF,
                                      0, 0, true, 0, 0, 0x4000 };
static const Z51Banks BANKS_MMC1 = { "the cartridge", "nesbanks", 0x8000, 0, 14, 0, 0, 0, 0xFF,
                                     0, 0, true, 0, 16, 0x4000 };
static const Z51Banks BANKS_MMC3 = { "the cartridge", "nesbanks", 0x8000, 0, 30, 0, 0, 0, 0xFF,
                                     0, 0, true, 0, 0, 0x4000 };
/* The SNES's LoROM cartridge (D-141): banks 01h-3Fh of 32 KB at 8000h, each in a bank of its
 * own (JSL and RTL, no paging), bank 00h the program's; up to 2 MB. */
static const Z51Banks BANKS_SNES = { "the cartridge", "sneslorom", 0x8000, 1, 63, 0, 0, 0, 0xFF,
                                     0, 0, true, 0, 0, 0x8000 };
/* The Game Boy's MBC5 cartridge (D-154): 16 KB banks at 4000h through its ROMB register (2000h),
 * bank 0 the program's at 0000h; 1 shown at the start; up to 1 MB. With banks the program's code
 * and constants end at 4000h (z51_rom_end). */
static const Z51Banks BANKS_MBC5 = { "the cartridge", "gbmbc5", 0x4000, 1, Z51_BANK_COUNT - 1,
                                     0, 0, 0x2000, 0xFF, 1, 1, true, 0, 0, 0x4000 };
#define MMC1_WRITE(reg) "\tsta " reg "\n\tlsr a\n\tsta " reg "\n\tlsr a\n\tsta " reg \
                        "\n\tlsr a\n\tsta " reg "\n\tlsr a\n\tsta " reg "\n"
static const Z51NesMapper NES_MAPPERS[Z51_MAPPER_COUNT] = {
    { "nrom", 0, NULL, NULL, NULL, NULL, false },
    { "uxrom", 2, NULL, NULL, NULL,
      "@page:\n\tsta @bankm\n\ttxa\n\tpha\n\tldx @bankm\n\tlda @page.banks,x\n"
      "\tsta @page.banks,x\n\tpla\n\ttax\n\trts",
      true },
    { "mmc1", 1, "\tlda #0x80\n\tsta 0x8000",
      "\tlda #0x80\n\tsta 0x8000\n\tlda #0x0E\n" MMC1_WRITE("0x8000") "\tlda #0\n"
      MMC1_WRITE("0xA000"),
      NULL,
      "@page:\n\tsta @bankm\n\tpha\n\tlda #0x80\n\tsta 0x8000\n\tpla\n" MMC1_WRITE("0xE000")
      "\trts",
      false },
    { "mmc3", 4, "\tlda #0\n\tsta 0x8000",
      "\tldx #5\n@start.chr:\n\tstx 0x8000\n\tlda @start.chr.banks,x\n\tsta 0x8001\n\tdex\n"
      "\tbpl @start.chr\n\tinx\n\tstx 0xA000\n\tlda #0x80\n\tsta 0xA001\n\tsta 0xE000",
      "@start.chr.banks:\n\tdb 0,2,4,5,6,7",   /* (the CHR RAM's 1 KB pages, R0-R5) */
      "@page:\n\tsta @bankm\n\tasl a\n\tpha\n\tlda #6\n\tsta 0x8000\n\tpla\n\tsta 0x8001\n"
      "\tora #1\n\tpha\n\tlda #7\n\tsta 0x8000\n\tpla\n\tsta 0x8001\n\trts",
      false },
};

/* The NES's row: its banks, where its code starts and must end (under @reset with one) */
#define NES_PROFILE(banks, org, end, m)                                                         \
    { "nes", Z51_NES_FAMILY, "nes", "nes", 0x0300, 0x0800, 0x0800, 0x0800, banks, NULL, org,     \
      0x0300, end, true, 0, -1, false, false, true, 0x8000, Z51_CPU_6502, 0x00,                 \
      &NES_MAPPERS[m] }
static const Z51Profile NES_PROFILES[Z51_MAPPER_COUNT] = {
    NES_PROFILE(NULL, 0x8000, 0xFFFA, Z51_NROM),
    NES_PROFILE(&BANKS_UXROM, 0xC000, 0xFFFA, Z51_UXROM),
    NES_PROFILE(&BANKS_MMC1, 0xC000, 0xFFF0, Z51_MMC1),
    NES_PROFILE(&BANKS_MMC3, 0xC000, 0xFFF0, Z51_MMC3),
};

/* The MSX's interrupt fn: the VDP's status kept at STATFL, as the BIOS does. */
#define MSX_ACK "\tin a,(0x99)\n\tld (0xF3E7),a"

static const Z51Profile PROFILES[Z51_MACHINE_COUNT] = {
    { "zx48", Z51_SPECTRUM, "zx", "sna;tap;bin", 0x8000, 0x10000, 0x10000, 0xFF58, NULL, NULL, -1,
      0, 0, false, 0, -1, false, false },
    { "zx128", Z51_SPECTRUM, "zx", "sna;tap;bin", 0x8000, 0x10000, 0x10000, 0xFF58, &BANKS_128K,
      NULL, -1, 0, 0, false, 0, -1, false, false },
    { "cpc464", Z51_CPC, "cpc", "sna;cdt;dsk;bin", 0x1000, 0xC000, 0xA600, 0xC000, NULL, NULL, -1,
      0, 0, false, 0x07, 1, false, false },
    { "cpc6128", Z51_CPC, "cpc", "sna;cdt;dsk;bin", 0x1000, 0xC000, 0xA600, 0xC000, &BANKS_6128,
      NULL, -1, 0, 0, false, 0x07, 1, false, false },
    { "msx1", Z51_MSX, "msx", "rom;cas;bin", 0x8000, 0xF380, 0xF380, 0xF380, &BANKS_ASCII16,
      MSX_ACK, -1, 0, 0, false, 0x0F, 2, false, false },
    { "msx2", Z51_MSX, "msx", "rom;cas;bin", 0x8000, 0xF380, 0xF380, 0xF380, &BANKS_MAPPER,
      MSX_ACK, -1, 0, 0, false, 0x2F, 5, true, false },
    { "sms", Z51_MASTER_SYSTEM, "sms", "sms", 0xC000, 0xDFF0, 0xDFF0, 0xDFF0, &BANKS_SEGA,
      "\tin a,(0xBF)\n\tld (@vdp.status),a", 0x0069, 0xC000, 0x7FF0, true, 0, -1,
      false, false },   /* (screen.z51's) */
    { "gg", Z51_GAME_GEAR, "gg", "gg", 0xC000, 0xDFF0, 0xDFF0, 0xDFF0, &BANKS_SEGA,
      "\tin a,(0xBF)\n\tld (@vdp.status),a", 0x0041, 0xC000, 0x7FF0, true, 0, -1, false,
      false },
    { "sg1000", Z51_SG_1000, "sg", "sg", 0xC000, 0xC400, 0xC400, 0xC400, NULL,
      "\tin a,(0xBF)\n\tld (@vdp.status),a", 0x0069, 0xC000, 0xC000, true, 0x0F, 2, false,
      false },
    { "sc3000", Z51_SG_1000, "sg", "sg", 0xC000, 0xC800, 0xC800, 0xC800, NULL,
      "\tin a,(0xBF)\n\tld (@vdp.status),a", 0x0069, 0xC000, 0xC000, true, 0x0F, 2, false,
      true },
    { "coleco", Z51_COLECOVISION, "coleco", "col", 0x7000, 0x7400, 0x7400, 0x7400, NULL,
      "\tin a,(0xBF)\n\tld (@vdp.status),a", 0x8024, 0x7000, 0x10000, true, 0x0F, 2, false,
      false, true, 0x8000 },
    NES_PROFILE(NULL, 0x8000, 0xFFFA, Z51_NROM),
    { "c64", Z51_C64_FAMILY, "c64", "prg", 0x080D, 0xC000, 0xC000, 0xC000, NULL, NULL, -1, 0, 0,
      false, 0x1F, 0, false, false, false, 0, Z51_CPU_6502, 0x02, NULL },
    { "snes", Z51_SNES_FAMILY, "snes", "sfc", 0x8000, 0x2000, 0x2000, 0x2000, &BANKS_SNES, NULL,
      0x8000, 0x0100, 0xFFB0, true, 0, -1, false, false, false, 0x8000, Z51_CPU_65816, 0x00, NULL,
      "where the cartridge's header is" },
    { "zx81", Z51_ZX81_FAMILY, "zx81", "p", 0x4082, 0x8000, 0x8000, 0x8000, NULL, NULL, -1, 0, 0,
      false, 0, -1, false, false, false, 0, Z51_CPU_Z80, 0x00, NULL, NULL, true, true },
    { "atari", Z51_ATARI_FAMILY, "atari", "xex", 0x2000, 0xC000, 0xC000, 0xC000, NULL, NULL, -1,
      0, 0, false, 0x0F, 0, false, false, false, 0, Z51_CPU_6502, 0x00, NULL },
    /* the Game Boy (D-154): a cartridge of 32 KB (MBC5's banks with bank { }), its header at
     * 0100h-014Fh, the work RAM at C000h-DFFFh, the stack at its top */
    { "gb", Z51_GAME_BOY, "gb", "gb", 0x0150, 0xE000, 0xE000, 0xE000, &BANKS_MBC5, NULL, 0x0150,
      0xC000,
      0x8000, true, 0, -1, false, false, false, 0, Z51_CPU_SM83, 0x00, NULL,
      "the cartridge's end" },
};

const Z51Profile *z51_profile(Z51Machine machine)
{
    return &PROFILES[(unsigned)machine < Z51_MACHINE_COUNT ? machine : Z51_ZX48];
}

const Z51Profile *z51_nes_profile(Z51Mapper mapper)
{
    return &NES_PROFILES[(unsigned)mapper < Z51_MAPPER_COUNT ? mapper : Z51_NROM];
}

bool z51_mapper_named(const char *name, Z51Mapper *mapper)
{
    for (int i = 0; i < Z51_MAPPER_COUNT; i++) {
        if (!strcmp(NES_MAPPERS[i].name, name)) {
            *mapper = (Z51Mapper)i;
            return true;
        }
    }
    return false;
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
static const char *const FAMILY_DEFINES[] = { "ZX", "CPC", "MSX", "MASTER_SYSTEM", "GAME_GEAR",
                                               "SG_1000", "COLECOVISION", "NES", "C64",
                                               "SNES", "ZX81", "ATARI", "GAME_BOY" };
CORE_STATIC_ASSERT(CORE_ARRAY_COUNT(FAMILY_DEFINES) == Z51_FAMILY_COUNT, defines_by_family);

/* By family: the define of the screen mode the program starts in (D-085) (NAME_n: one the
 * program may change to; the modes and the one by default the profile's), the define of their
 * count; NULL: none */
static const struct {
    const char *name;
    const char *count;
} MODE_DEFINES[] = {
    { NULL, NULL }, { "CPC_MODE", "CPC_MODES" }, { "MSX_SCREEN", "MSX_SCREENS" }, { NULL, NULL },
    { NULL, NULL }, { "SG_SCREEN", "SG_SCREENS" }, { "COLECO_SCREEN", "COLECO_SCREENS" },
    { NULL, NULL }, { "C64_SCREEN", "C64_SCREENS" }, { NULL, NULL }, { NULL, NULL },
    { "ATARI_SCREEN", "ATARI_SCREENS" }, { NULL, NULL },
};
CORE_STATIC_ASSERT(CORE_ARRAY_COUNT(MODE_DEFINES) == Z51_FAMILY_COUNT, modes_by_family);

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

/* each CPU's define, by Z51Cpu (the 65816 runs the 6502's code too) */
static const char *const CPU_DEFINES[] = { "CPU_Z80", "CPU_6502", "CPU_6502", "CPU_SM83" };
CORE_STATIC_ASSERT(CORE_ARRAY_COUNT(CPU_DEFINES) == Z51_CPU_COUNT, cpu_defines_by_cpu);

void z51_predefine(Z51 *r)
{
    char machine[16];
    size_t i;
    for (i = 0; r->profile->name[i] && i < sizeof machine - 1; i++) {
        machine[i] = (char)toupper((unsigned char)r->profile->name[i]);
    }
    machine[i] = 0;
    if (r->mapper_elsewhere) {
        z51_err_file(r, -1, 0, 0, "--mapper: only the NES's cartridges have mappers");
    }
    if (r->far_elsewhere) {
        z51_err_file(r, -1, 0, 0, "--pointers far: only the SNES has far pointers");
    }
    if (r->far_ptrs) {
        z51_define(r, "FAR_POINTERS", false, 0);
    }
    if (r->in_rom) {   /* the code is not written: an asm fn keeps its values in the RAM */
        z51_define(r, "CODE_IN_ROM", false, 0);
    }
    z51_define(r, FAMILY_DEFINES[r->profile->family], false, 0);
    z51_define(r, machine, false, 0);
    z51_define(r, CPU_DEFINES[r->profile->cpu], false, 0);
    if (r->profile->cpu == Z51_CPU_65816) {
        z51_define(r, "CPU_65816", false, 0);
    }
    predefine_modes(r);
}

int32_t z51_memory_top(const Z51 *r)
{
    /* with banks at the top (the 128K's), under them: above C000h the bank changes; with the
     * ROM, the profile's (under the Spectrum's user graphics); else the profile's (a cartridge's
     * banks are under its RAM, the MSX2's under the program) */
    if (r->banks && !z51_bank_hole(r) && !r->profile->banks->rom &&
        r->profile->banks->window > r->org) {
        return r->profile->banks->window;
    }
    return (int32_t)(r->rom ? r->profile->rom_top : r->profile->top);
}

int32_t z51_rom_end(const Z51 *r)
{
    const Z51Banks *b = r->profile->banks;
    return r->banks && b->rom && b->window > r->profile->rom_org && b->window < r->profile->rom_end
               ? b->window
               : r->profile->rom_end;
}

bool z51_in_window(const Z51 *r, int32_t address)
{
    return r->profile->banks && address >= r->profile->banks->window &&
           address < r->profile->banks->window + r->profile->banks->size;
}

bool z51_banks_apart(const Z51 *r)
{
    return r->profile->cpu == Z51_CPU_65816;
}

bool z51_bank_hole(const Z51 *r)
{
    return r->banks && !r->profile->banks->rom && r->profile->banks->window > r->org &&
           (uint32_t)r->profile->banks->window + r->profile->banks->size < r->profile->top;
}

long z51_span(const Z51 *r, int32_t from, int32_t to)
{
    long n = to - from;
    if (z51_bank_hole(r) && from <= r->profile->banks->window &&
        to >= r->profile->banks->window + r->profile->banks->size) {
        n -= r->profile->banks->size;
    }
    return n;
}
