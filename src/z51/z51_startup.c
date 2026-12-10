/*
 * z51/z51_startup.c - Each machine's start-up (14 §E, Machine profiles): what the program does
 * before main, and what it needs after its code (its interrupt, its tables).
 */
#include "z51/z51_internal.h"

#include "fileformat/cpc/fmt_cpc_amsdos.h"

#include <stdio.h>
#include <string.h>

/* The Spectrum's: its device (the memory as its ROM leaves it), the stack, the 128K's bank 0,
 * IM 2 to the interrupt fn (its table placed by z51_gen_program) or the ROM's IM 1 */
static void device_spectrum(Z51 *r)
{
    z51_out_line(r, r->profile->banks ? "\tdevice zxspectrum128" : "\tdevice zxspectrum48");
}

/* IM 2 to the interrupt fn (its table placed by z51_gen_program, or by tail_spectrum), else IM 1
 * to the ROM's */
static void start_im(Z51 *r)
{
    if (r->interrupt) { /* I is the table's page; each entry points at a jump to the interrupt fn */
        z51_out_line(r, "\tld a,@im2table>>8"); /* (a label after it, at its first page boundary) */
        z51_out_line(r, "\tld i,a");
        z51_out_line(r, "\tim 2");
    } else {
        z51_out_line(r, "\tim 1");
    }
}

static void start_spectrum(Z51 *r)
{
    /* the stack: with banks, under C000h (above it the bank changes); with the ROM, under its user
     * graphics; else at the top */
    z51_out_line(r, r->banks ? "\tld sp,0xC000" : r->rom ? "\tld sp,0xFF58" : "\tld sp,0");
    if (r->banks) { /* bank 0 at C000h, the 48 BASIC ROM (the characters at 3D00h), screen 5 */
        z51_out_line(r, "\tld a,0x10");
        z51_out_line(r, "\tld (@bankm),a");
        z51_out_line(r, "\tld bc,0x7FFD");
        z51_out_line(r, "\tout (c),a");
    }
    start_im(r);
}

/* The CPC's: no device (64K of RAM, nothing in it); the ROMs paged out and the program's mode
 * (CPC_MODE, 1 by default) through the Gate Array's RMR, the firmware's inks and border, the
 * stack under the screen, IM 1 to @isr (its jump written at 0038h now: a tape or disk loads the
 * program while the firmware's restarts are there) */
static void device_cpc(Z51 *r)
{
    if (r->banks) {   /* the 6128's banks 4-7 at 4000h */
        z51_out_line(r, "\tdevice amstradcpc6128");
    }
}

/* Before the program takes the machine, the firmware still there. From a disk (@load.disk, set
 * by the .dsk's writer) AMSDOS first, when the program reads files (its banks, import "rom"):
 * RUN" started the program with the firmware reset, the cassette's CAS IN back (KL INIT BACK
 * of ROM 7, its memory under ABFFh, above the program's). With banks (D-087), each part in
 * @loads read from its file (a tape's next ones, a disk's NAME.B4...) with CAS IN, its bank
 * paged in at 4000h, the firmware's cassette messages off; the memory's own banks after */
static void load_cpc(Z51 *r)
{
    static const char *const DISK[] = {
        "\tld a,(@load.disk)", "\tor a", "\tjr z,@load.tape",
        "\tld c,7", "\tld de,0x0040", "\tld hl,0xABFF", "\tcall 0xBCCE",   /* KL INIT BACK */
        "@load.tape:",
    };
    static const char *const LOAD[] = {
        "\tld a,1", "\tcall 0xBC6B",                       /* CAS NOISY: no messages */
        "\tld hl,@loads",
        "@load.next:", "\tld a,(hl)", "\tor a", "\tjr z,@load.done",
        "\tpush hl", "\tld b,0x7F", "\tout (c),a",         /* its bank at 4000h */
        "\tinc hl", "\tld e,(hl)", "\tinc hl", "\tld d,(hl)", "\tinc hl", "\tpush de",
        "\tld e,(hl)", "\tinc hl", "\tld d,(hl)", "\tinc hl",   /* the firmware's 2 KB */
        "\tld b,(hl)", "\tinc hl",                           /* the name */
        "\tcall 0xBC77",                                       /* CAS IN OPEN */
        "\tpop hl", "\tcall 0xBC83",                         /* CAS IN DIRECT */
        "\tcall 0xBC7A",                                       /* CAS IN CLOSE */
        "\tpop hl", "\tld de,@load.size", "\tadd hl,de", "\tjr @load.next",
        "@load.done:", "\tld bc,0x7FC0", "\tout (c),c",
    };
    if (!r->banks && !r->rom) {
        return;
    }
    for (size_t i = 0; i < CORE_ARRAY_COUNT(DISK); i++) {
        z51_out_line(r, DISK[i]);
    }
    for (size_t i = 0; i < CORE_ARRAY_COUNT(LOAD) && r->banks; i++) {
        z51_out_line(r, LOAD[i]);
    }
}

/* load_cpc's list: for each bank used, its configuration (C4h-C7h), where it loads (4000h),
 * the firmware's buffer (8000h: not loaded yet), its name; then the memory from 8000h if the
 * program reaches it (its buffer 4000h, the memory's own bank 1 there); a 0 ends it */
static void loads_cpc(Z51 *r)
{
    char name[FMT_CPC_AMSDOS_NAME + 1], file[16], buf[160];
    if (r->banks || r->rom) {
        z51_out_line(r, "@load.disk:\tdb 0");   /* (1 on a disk) */
    }
    if (!r->banks) {
        return;
    }
    fmt_cpc_amsdos_name(r->name, name);
    z51_out_line(r, "@loads:");
    for (int b = 0; b < 8; b++) {
        bool used = false;
        for (int i = 0; i < r->nbds; i++) {
            used |= r->bds[i]->bank == b;
        }
        if (used) {
            snprintf(file, sizeof file, "%s.B%d", name, b);
            snprintf(buf, sizeof buf, "\tdb 0x%02X\n\tdw 0x4000,0x8000\n\tdb %d\n\tdm \"%-12s\"",
                     0xC0 | b, (int)strlen(file), file);
            z51_out_text(r, buf);
        }
    }
    snprintf(file, sizeof file, "%s.B2", name);
    snprintf(buf, sizeof buf,
             "\tdb 0xC0*((@common.end-1)>>15)\n\tdw 0x8000,0x4000\n\tdb %d\n\tdm \"%-12s\"",
             (int)strlen(file), file);
    z51_out_text(r, buf);
    z51_out_line(r, "\tdb 0");
    z51_out_line(r, "@load.size\tequ 18");
}

/* the firmware's inks for pens 0-15 and the border, as hardware colors */
const uint8_t z51_cpc_start_inks[17] = { 0x04, 0x0A, 0x13, 0x0C, 0x0B, 0x14, 0x15, 0x0D, 0x06,
                                         0x1E, 0x1F, 0x07, 0x12, 0x19, 0x04, 0x07, 0x04 };

/* the TMS9918's colors in the Master System's 6 bits */
const uint8_t z51_sms_start_palette[16] = { 0x00, 0x00, 0x08, 0x0C, 0x10, 0x30, 0x01, 0x3C,
                                            0x02, 0x03, 0x05, 0x0F, 0x04, 0x33, 0x15, 0x3F };

/* `n` bytes as a db line, after `label` (NULL: none) */
static void out_bytes(Z51 *r, const char *label, const uint8_t *bytes, size_t n)
{
    CoreStrBuf w;
    core_strbuf_init(&w);
    core_strbuf_append_fmt(&w, "%s\tdb ", label ? label : "");
    for (size_t i = 0; i < n; i++) {
        core_strbuf_append_fmt(&w, i ? ",0x%02X" : "0x%02X", bytes[i]);
    }
    z51_out_line(r, core_strbuf_cstr(&w));
    core_strbuf_fini(&w);
}

static void start_cpc(Z51 *r)
{
    char buf[64];
    int mode = z51_start_mode(r);   /* (CPC_MODE; any: 1) */
    z51_out_line(r, "\tld sp,0xC000");
    if (r->rom) {   /* import "rom": the firmware kept, its interrupt, its inks; its mode set */
        snprintf(buf, sizeof buf, "\tld a,%d", mode);
        z51_out_line(r, buf);
        z51_out_line(r, "\tcall 0xBC0E");   /* SCR SET MODE */
        return;
    }
    snprintf(buf, sizeof buf, "\tld bc,0x7F%02X", 0x8C | mode);   /* RMR: both ROMs off, the mode */
    z51_out_line(r, buf);
    z51_out_line(r, "\tout (c),c");
    z51_out_line(r, "\tld hl,@inks");
    z51_out_line(r, "\tld e,0");
    z51_out_line(r, "@inks.next:");
    z51_out_line(r, "\tout (c),e");                  /* the pen (16: the border) */
    z51_out_line(r, "\tld a,(hl)");
    z51_out_line(r, "\tor 0x40");
    z51_out_line(r, "\tout (c),a");                  /* its color */
    z51_out_line(r, "\tinc hl");
    z51_out_line(r, "\tinc e");
    z51_out_line(r, "\tld a,e");
    z51_out_line(r, "\tcp 17");
    z51_out_line(r, "\tjr nz,@inks.next");
    z51_out_line(r, "\tld a,0xC3");                  /* 0038h: jp @isr */
    z51_out_line(r, "\tld (0x0038),a");
    z51_out_line(r, "\tld hl,@isr");
    z51_out_line(r, "\tld (0x0039),hl");
    z51_out_line(r, "\tim 1");
}

/* The CPC's interrupt, six a frame: the one during the VSYNC (PPI port B bit 0) is the frame's:
 * it sets @frame (halt(): @halt waits for it) and goes on in the interrupt fn, if any (it keeps
 * every register and returns with EI, RETI); the others return at once */
static void tail_cpc(Z51 *r)
{
    static const char *const VSYNC[] = {   /* import "rom": halt() waits for the next VSYNC */
        "@halt:", "\tld b,0xF5", "@halt.in:", "\tin a,(c)", "\trra", "\tjr c,@halt.in",
        "@halt.out:", "\tin a,(c)", "\trra", "\tjr nc,@halt.out", "\tret",
    };
    static const char *const ISR[] = {
        "@isr:", "\tpush af", "\tpush bc", "\tld b,0xF5", "\tin a,(c)", "\tpop bc", "\trra",
        "\tjr c,@isr.frame", "\tpop af", "\tei", "\tret",
        "@isr.frame:", "\tld a,1", "\tld (@frame),a", "\tpop af",
    };
    static const char *const HALT[] = {
        "@halt:", "\txor a", "\tld (@frame),a", "@halt.wait:", "\thalt", "\tld a,(@frame)",
        "\tor a", "\tjr z,@halt.wait", "\tret", "@frame:\tdb 0",
    };
    char buf[160];
    if (r->rom) {
        for (size_t i = 0; i < CORE_ARRAY_COUNT(VSYNC); i++) {
            z51_out_line(r, VSYNC[i]);
        }
        return;
    }
    out_bytes(r, "@inks:", z51_cpc_start_inks, sizeof z51_cpc_start_inks);
    for (size_t i = 0; i < CORE_ARRAY_COUNT(ISR); i++) {
        z51_out_line(r, ISR[i]);
    }
    if (r->interrupt) {
        snprintf(buf, sizeof buf, "\tjp %s", r->interrupt->s->label);
        z51_out_line(r, buf);
    } else {
        z51_out_line(r, "\tei");
        z51_out_line(r, "\tret");
    }
    for (size_t i = 0; i < CORE_ARRAY_COUNT(HALT); i++) {
        z51_out_line(r, HALT[i]);
    }
}

static void tail_spectrum(Z51 *r)
{
    char buf[160];
    if (r->interrupt && r->im2_table < 0) { /* the table (257 bytes: the bus may give any one), then
                                               the jump where it points */
        z51_out_line(r, "\talign 256");
        z51_out_line(r, "@im2table:\tds 257,@im2jp&255");
        z51_out_line(r, "@im2jp\tequ (($>>8)+1)*257");
        z51_out_line(r, "\torg @im2jp");
        snprintf(buf, sizeof buf, "\tjp %s", r->interrupt->s->label);
        z51_out_line(r, buf);
    }
}

/* The MSX's screen modes as MSX-BASIC's SCREEN 0-3 set them, the colors COLOR 15,4,4's: the
 * VDP's registers with the display blanked (then shown with its interrupt: R1 | 60h), and the
 * VRAM filled meanwhile ('#' in a label: the mode's number). A line from "!" is the sprites'
 * (the start-up's only: a mode set as the program runs keeps them, no mode's tables are where
 * theirs are), one from "?" a mode's own routine's only (where the VRAM's address goes on).
 * SCREEN 0 (text, 40 x 24): the names at 0000h spaces, the BIOS's font at 0800h.
 * SCREEN 1 (text, 32 x 24): the font at 0000h, the names at 1800h spaces, no sprite (D0h at
 *   1B00h), the colors of the 32 groups of 8 characters at 2000h, the sprites' patterns at 3800h.
 * SCREEN 2 (graphics II): the patterns at 0000h cleared, the names at 1800h 0-255 in each third,
 *   no sprite, the colors at 2000h, the sprites' patterns cleared.
 * SCREEN 3 (multicolor, 64 x 48 blocks): the patterns at 0000h the background's, the names at
 *   0800h, each row of cells the patterns of its group of four rows (row r: r / 4 x 32 on), no
 *   sprite, the sprites' patterns cleared.
 * SCREEN 5 (the V9938's graphics 4, 256 x 212, a nibble a pixel): its page 0 at 0000h the paper
 *   (the address going on past 3FFFh by itself in the bitmap modes), the sprites' colors at
 *   7400h cleared, no sprite (D8h at 7600h: sprite mode 2's end), their patterns at 7800h
 *   cleared; its sprites always (their tables are where the other modes' patterns are). */
#define VRAM_AT(tag, high) tag "\txor a", tag "\tout (0x99),a", tag "\tld a," high, \
    tag "\tout (0x99),a"
#define VRAM_FILL(tag, count, value) tag "\tld de," count, tag "\tld l," value, \
    tag "\tcall @vdp.fill"
#define SPRITES_NONE(tag) VRAM_FILL(tag, "0x0140", "0xD0")
#define SPRITE_PATTERNS VRAM_AT("!", "0x78"), VRAM_FILL("!", "0x0200", "0")
#define MSX_MODES 6

static const char *const MSX_SCREEN0[] = {
    VRAM_AT("", "0x40"), VRAM_FILL("", "0x00F0", "0x20"),           /* the names */
    VRAM_AT("", "0x48"), "\tcall @vdp.font",
};
static const char *const MSX_SCREEN1[] = {
    VRAM_AT("", "0x40"), "\tcall @vdp.font",
    VRAM_AT("", "0x58"), VRAM_FILL("", "0x00C0", "0x20"),           /* the names */
    SPRITES_NONE("!"), VRAM_AT("?", "0x60"),
    VRAM_FILL("", "0x0008", "0xF4"),                                /* the colors */
    SPRITE_PATTERNS,
};
static const char *const MSX_SCREEN2[] = {
    VRAM_AT("", "0x40"), VRAM_FILL("", "0x0600", "0"),              /* the patterns */
    "\tld b,3", "\txor a",
    "@vdp.names#:", "\tout (0x98),a", "\tinc a", "\tjr nz,@vdp.names#",
    "\tdjnz @vdp.names#",
    SPRITES_NONE("!"), VRAM_AT("?", "0x60"),
    VRAM_FILL("", "0x0600", "0xF4"),                                /* the colors */
    VRAM_FILL("!", "0x0200", "0"),                                  /* the sprites' patterns */
};
static const char *const MSX_SCREEN3[] = {
    VRAM_AT("", "0x40"), VRAM_FILL("", "0x0180", "0x44"),           /* the patterns */
    VRAM_FILL("", "0x0080", "0"),                                   /* up to the names */
    "\tld c,0", "\tld d,6",
    "@vdp.group#:", "\tld e,4",
    "@vdp.row#:", "\tld a,c", "\tld b,32",
    "@vdp.name#:", "\tout (0x98),a", "\tinc a", "\tdjnz @vdp.name#",
    "\tdec e", "\tjr nz,@vdp.row#", "\tld c,a", "\tdec d", "\tjr nz,@vdp.group#",
    VRAM_AT("!", "0x5B"), SPRITES_NONE("!"), SPRITE_PATTERNS,
};
static const char *const MSX_SCREEN5[] = {
    VRAM_AT("", "0x40"), VRAM_FILL("", "0x1A80", "0x44"),           /* page 0, 212 lines */
    VRAM_AT("", "0x74"), VRAM_FILL("", "0x0080", "0"),              /* the sprites' colors */
    VRAM_FILL("", "0x0020", "0xD8"), VRAM_FILL("", "0x0260", "0"),  /* attributes, patterns */
};
/* With more than one mode the start-up's sprites, before its mode's routine */
static const char *const MSX_SPRITES[] = {
    VRAM_AT("", "0x5B"), SPRITES_NONE(""), VRAM_AT("", "0x78"), VRAM_FILL("", "0x0200", "0"),
};

static const struct {
    const char *const *lines;
    size_t             count;
    uint8_t            regs[10];  /* blanked (R8 and R9: the V9938's) */
    bool               font;      /* the BIOS's font copied (@vdp.font) */
} MSX_SCREENS[MSX_MODES] = {
    { MSX_SCREEN0, CORE_ARRAY_COUNT(MSX_SCREEN0),
      { 0x00, 0x90, 0x00, 0x00, 0x01, 0x36, 0x07, 0xF4, 0x08, 0x00 }, true },
    { MSX_SCREEN1, CORE_ARRAY_COUNT(MSX_SCREEN1),
      { 0x00, 0x80, 0x06, 0x80, 0x00, 0x36, 0x07, 0xF4, 0x08, 0x00 }, true },
    { MSX_SCREEN2, CORE_ARRAY_COUNT(MSX_SCREEN2),
      { 0x02, 0x80, 0x06, 0xFF, 0x03, 0x36, 0x07, 0xF4, 0x08, 0x00 }, false },
    { MSX_SCREEN3, CORE_ARRAY_COUNT(MSX_SCREEN3),
      { 0x00, 0x88, 0x02, 0x00, 0x00, 0x36, 0x07, 0xF4, 0x08, 0x00 }, false },
    { NULL, 0, { 0 }, false },                                      /* (SCREEN 4: none) */
    { MSX_SCREEN5, CORE_ARRAY_COUNT(MSX_SCREEN5),
      { 0x06, 0x00, 0x1F, 0xFF, 0x00, 0xEF, 0x0F, 0x04, 0x08, 0x80 }, false },
};

/* @vdp.regs: the 8 registers from HL; @vdp.fill: DE times 4 bytes of L (12 T-states apart: the
 * display blanked, the VDP's slots come often enough); @vdp.font: the BIOS's 256 characters (its
 * address at 0004h) where the VDP's address is */
static const char *const MSX_VDP[] = {
    "@vdp.regs:", "\tld bc,0x0880",
    "@vdp.reg:", "\tld a,(hl)", "\tout (0x99),a", "\tld a,c", "\tout (0x99),a", "\tinc hl",
    "\tinc c", "\tdjnz @vdp.reg", "\tret",
};
/* The V9938's: R0-R8 from HL, R9 with its 50 Hz bit the BIOS's (bit 7 of its byte at 002Bh),
 * R14 0 (the VRAM's addresses from 0) */
static const char *const MSX_V9938[] = {
    "@vdp.regs:", "\tld bc,0x0980",
    "@vdp.reg:", "\tld a,(hl)", "\tout (0x99),a", "\tld a,c", "\tout (0x99),a", "\tinc hl",
    "\tinc c", "\tdjnz @vdp.reg",
    "\tld a,(0x002B)", "\trlca", "\trlca", "\tand 2", "\tor (hl)", "\tout (0x99),a",
    "\tld a,0x89", "\tout (0x99),a",
    "\txor a", "\tout (0x99),a", "\tld a,0x8E", "\tout (0x99),a", "\tret",
};
static const char *const MSX_FILL[] = {
    "@vdp.fill:", "\tld c,0x98",
    "@vdp.fill4:", "\tout (c),l", "\tout (c),l", "\tout (c),l", "\tout (c),l", "\tdec de",
    "\tld a,d", "\tor e", "\tjr nz,@vdp.fill4", "\tret",
};
static const char *const MSX_FONT[] = {
    "@vdp.font:", "\tld hl,(0x0004)", "\tld bc,0x0098", "\tld d,8",
    "@vdp.font8:", "\totir", "\tdec d", "\tjr nz,@vdp.font8", "\tret",
};

static void out_lines(Z51 *r, const char *const *lines, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        z51_out_line(r, lines[i]);
    }
}

/* The lines of SCREEN `mode`'s set-up: blanked, the VRAM, shown ('#': the mode); the start-up's
 * (with the sprites') or the mode's routine's (with them too where SCREEN 5 is one of the
 * program's: its sprites' tables are in the others' patterns, theirs in its picture) */
static void out_screen(Z51 *r, int mode, bool start)
{
    bool sprites = start || z51_has_mode(r, 5);
    char buf[64];
    snprintf(buf, sizeof buf, "\tld hl,@vdp.off%d", mode);
    z51_out_line(r, buf);
    z51_out_line(r, "\tcall @vdp.regs");
    for (size_t i = 0; i < MSX_SCREENS[mode].count; i++) {
        const char *line = MSX_SCREENS[mode].lines[i];
        size_t n = 0;
        if ((*line == '?' && start) || (*line == '!' && !sprites)) {
            continue;
        }
        line += *line == '!' || *line == '?';
        for (; *line && n < sizeof buf - 1; line++) {
            buf[n++] = *line == '#' ? (char)('0' + mode) : *line;
        }
        buf[n] = 0;
        z51_out_line(r, buf);
    }
    snprintf(buf, sizeof buf, "\tld hl,@vdp.on%d", mode);
    z51_out_line(r, buf);
    z51_out_line(r, "\tcall @vdp.regs");
}

/* import "rom": the screen through the BIOS (CHGMOD), after COLOR 15,4,4 in its work area, so
 * that what the BIOS keeps is set; its IM 1 */
static const char *const MSX_ROM_COLORS[] = {
    "\tld hl,0x040F", "\tld (0xF3E9),hl", "\tld a,4", "\tld (0xF3EB),a",   /* COLOR 15,4,4 */
};

/* The stack under the BIOS's work area; the screen the program starts in: set up where it starts
 * with one mode, else the sprites cleared and a call to its routine (set_screen_mode calls them:
 * tail_msx); with the ROM the BIOS's CHGMOD. IM 2 to the interrupt fn (the Spectrum's table; the
 * fn reads the VDP's status, the profile's ack) or the BIOS's IM 1 */
static void start_msx(Z51 *r)
{
    char buf[32];
    int mode = z51_start_mode(r);
    snprintf(buf, sizeof buf, "\tld sp,0x%04X", (unsigned)r->profile->top);
    z51_out_line(r, buf);
    if (r->rom) {
        out_lines(r, MSX_ROM_COLORS, CORE_ARRAY_COUNT(MSX_ROM_COLORS));
        snprintf(buf, sizeof buf, "\tld a,%d", mode);
        z51_out_line(r, buf);
        z51_out_line(r, "\tcall 0x005F");                         /* CHGMOD */
    } else if (z51_mode_count(r) == 1) {
        out_screen(r, mode, true);
    } else {
        snprintf(buf, sizeof buf, "\tld hl,@vdp.off%d", mode);
        z51_out_line(r, buf);
        z51_out_line(r, "\tcall @vdp.regs");
        out_lines(r, MSX_SPRITES, CORE_ARRAY_COUNT(MSX_SPRITES));
        snprintf(buf, sizeof buf, "\tcall @vdp.screen%d", mode);
        z51_out_line(r, buf);
    }
    start_im(r);
}

/* @vdp.regs and @vdp.fill; with more than one mode, each mode's set-up as @vdp.screen<n>;
 * @vdp.font for SCREEN 0 or 1; each mode's registers, blanked and shown. Nothing with the ROM and
 * one mode (the BIOS's CHGMOD) */
static void tail_msx(Z51 *r)
{
    char buf[80];
    bool multi = z51_mode_count(r) > 1, font = false;
    int regs = r->profile->v9938 ? 10 : 8;
    if (!r->rom || multi) {
        if (r->profile->v9938) {
            out_lines(r, MSX_V9938, CORE_ARRAY_COUNT(MSX_V9938));
        } else {
            out_lines(r, MSX_VDP, CORE_ARRAY_COUNT(MSX_VDP));
        }
        out_lines(r, MSX_FILL, CORE_ARRAY_COUNT(MSX_FILL));
        for (int m = 0; m < MSX_MODES; m++) {
            if (!z51_has_mode(r, m)) {
                continue;
            }
            font |= MSX_SCREENS[m].font;
            if (multi) {
                snprintf(buf, sizeof buf, "@vdp.screen%d:", m);
                z51_out_line(r, buf);
                out_screen(r, m, false);
                z51_out_line(r, "\tret");
            }
        }
        if (font) {
            out_lines(r, MSX_FONT, CORE_ARRAY_COUNT(MSX_FONT));
        }
        for (int m = 0; m < MSX_MODES; m++) {
            if (z51_has_mode(r, m)) {
                for (int shown = 0; shown < 2; shown++) {
                    size_t n = (size_t)snprintf(buf, sizeof buf, "@vdp.%s%d:\tdb ",
                                                shown ? "on" : "off", m);
                    for (int i = 0; i < regs && n < sizeof buf; i++) {
                        unsigned v = MSX_SCREENS[m].regs[i] | (i == 1 && shown ? 0x60u : 0u);
                        n += (size_t)snprintf(buf + n, sizeof buf - n, "%s0x%02X", i ? "," : "",
                                              v);
                    }
                    z51_out_line(r, buf);
                }
            }
        }
    }
    tail_spectrum(r);
}

static void no_load(Z51 *r)
{
    CORE_UNUSED(r);
}

/* The Master System's (D-099, 17): no BIOS (none on most models: the cartridge starts at 0000h).
 * The stack under DFF0h, IM 1; the VDP in mode 4 as the library expects it (@vdp.regs: 192
 * lines, the names at 3800h, the sprites' table at 3F00h and their tiles from 256 (2000h), the
 * backdrop the sprites' color 0, no line interrupt), its VRAM cleared, both palettes the
 * TMS9918's 16 colors (SMS Power's values, screen.z51's names); with the code in the ROM the
 * variables with a value copied to the RAM and the others cleared; the display and its
 * interrupt on. The interrupt (0038h) reads the VDP's status, kept at @vdp.status, or goes to
 * the interrupt fn (which does: the profile's ack); the pause button's (0066h) sets @pause. */
static const char *const SMS_VDP[] = {
    "\tin a,(0xBF)",                                        /* the control port's latch reset */
    "\tld hl,@vdp.regs", "\tld bc,0x16BF", "\totir",         /* the registers, the display off */
    "\txor a", "\tout (0xBF),a", "\tld a,0x40", "\tout (0xBF),a",   /* the VRAM from 0000h */
    "\tld bc,0x00BE", "\tld d,64", "\txor a",
    "@start.vram:", "\tout (c),a", "\tdjnz @start.vram", "\tdec d", "\tjr nz,@start.vram",
    "\tout (0xBF),a", "\tld a,0xC0", "\tout (0xBF),a",          /* the CRAM from 0 */
    "\tld b,32", "\totir",                                    /* @vdp.palette: after the regs */
};
static const char *const SMS_COPY[] = {
    "\tld hl,@init", "\tld de,@data", "\tld bc,@zero-@data", "\tldir",
};
static const char *const SMS_ZERO[] = {
    "\tld hl,@zero", "\tld de,@zero+1", "\tld bc,@data.end-@zero-1", "\tld (hl),0", "\tldir",
};
static const char *const SMS_ON[] = {
    "\tld a,0xE0", "\tout (0xBF),a", "\tld a,0x81", "\tout (0xBF),a",
};
static const char *const SMS_ISR[] = {   /* with no interrupt fn */
    "\tpush af", "\tin a,(0xBF)", "\tld (@vdp.status),a", "\tpop af", "\tei", "\tret",
};
static const char *const SMS_TAIL[] = {
    "@nmi:", "\tpush af", "\tld a,1", "\tld (@pause),a", "\tpop af", "\tretn",
    ("@vdp.regs:\tdb 0x06,0x80,0xA0,0x81,0xFF,0x82,0xFF,0x83,0xFF,0x84,0xFF,0x85,0xFF,0x86,"
     "0x00,0x87,0x00,0x88,0x00,0x89,0xFF,0x8A"),   /* one line */
};
static const char *const SMS_VARS[] = { "@vdp.status:\tds 1", "@pause:\tds 1" };

static void start_sms(Z51 *r)
{
    char buf[32];
    snprintf(buf, sizeof buf, "\tld sp,0x%04X", (unsigned)r->profile->top);
    z51_out_line(r, buf);
    z51_out_line(r, "\tim 1");
    out_lines(r, SMS_VDP, CORE_ARRAY_COUNT(SMS_VDP));
    if (r->in_rom && r->ram_init) {
        out_lines(r, SMS_COPY, CORE_ARRAY_COUNT(SMS_COPY));
    }
    if (r->in_rom) {
        out_lines(r, SMS_ZERO, CORE_ARRAY_COUNT(SMS_ZERO));   /* (@vdp.status at least) */
    }
    out_lines(r, SMS_ON, CORE_ARRAY_COUNT(SMS_ON));
}

/* The interrupt's handler at @isr: the interrupt fn's jump, or the status read (in the RAM: the
 * interrupt fn itself) */
static void isr_sms(Z51 *r, bool vector)
{
    char buf[300];
    if (r->interrupt) {
        snprintf(buf, sizeof buf, vector ? "@isr:\tjp %s" : "@isr\tequ %s",
                 r->interrupt->s->label);
        z51_out_line(r, buf);
        return;
    }
    z51_out_line(r, "@isr:");
    out_lines(r, SMS_ISR, CORE_ARRAY_COUNT(SMS_ISR));
}

static void tail_sms(Z51 *r)
{
    if (!r->in_rom) {      /* (the cartridge's vectors jump to them) */
        isr_sms(r, false);
    }
    out_lines(r, SMS_TAIL, CORE_ARRAY_COUNT(SMS_TAIL));
    out_bytes(r, "@vdp.palette:", z51_sms_start_palette, sizeof z51_sms_start_palette);
    out_bytes(r, NULL, z51_sms_start_palette, sizeof z51_sms_start_palette);
}

static void vars_sms(Z51 *r)
{
    out_lines(r, SMS_VARS, CORE_ARRAY_COUNT(SMS_VARS));
}

/* The code in the ROM: the reset's jump to @start at 0000h, the interrupt's handler at 0038h,
 * the pause's jump at 0066h; the constants that fit in the holes between them */
static void vectors_sms(Z51 *r)
{
    char buf[32];
    int at;
    z51_out_line(r, "@code.end:");
    z51_out_line(r, "\torg 0");
    z51_out_line(r, "\tjp @start");
    z51_fill_hole(r, 0x38 - 3);
    z51_out_line(r, "\torg 0x38");     /* (each vector at its place: a JP may become a JR) */
    isr_sms(r, true);
    at = 0x38 + (r->interrupt ? 3 : 9);
    z51_fill_hole(r, 0x66 - at);
    z51_out_line(r, "\torg 0x66");
    z51_out_line(r, "\tjp @nmi");
    snprintf(buf, sizeof buf, "\tassert $ <= %d", (int)r->org);
    z51_out_line(r, buf);
    z51_out_line(r, "\torg @code.end");
}

static void no_vectors(Z51 *r)
{
    CORE_UNUSED(r);
}

/* by Z51Family */
static const Z51Startup STARTUP[] = {
    { device_spectrum, true, no_load, start_spectrum, no_load, tail_spectrum, no_load,
      no_vectors, "interrupt table" },
    { device_cpc, false, load_cpc, start_cpc, loads_cpc, tail_cpc, no_load, no_vectors,
      "interrupt handler" },
    { no_load, true, no_load, start_msx, no_load, tail_msx, no_load, no_vectors,
      "interrupt table" },
    { no_load, false, no_load, start_sms, no_load, tail_sms, vars_sms, vectors_sms,
      "start-up" },
};

const Z51Startup *z51_startup(const Z51 *r)
{
    return &STARTUP[r->profile->family];
}
