/*
 * z51/z51_startup.c - Each machine's start-up (14 §E, Machine profiles): what the program does
 * before main, and what it needs after its code (its interrupt, its tables).
 */
#include "z51/z51_internal.h"

#include "core/bytes.h"
#include "fileformat/cpc/fmt_cpc_amsdos.h"

#include <ctype.h>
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

/* The CPC's, the MSX's, the Master System's and the Game Gear's: no device (the CPC's 64K of
 * RAM, nothing in it; the MSX's program in its RAM; a Sega cartridge's ROM under 8000h, its RAM
 * from C000h); with banks, theirs (the profile's) */
static void device_banks(Z51 *r)
{
    char buf[40];
    if (r->banks) {
        snprintf(buf, sizeof buf, "\tdevice %s", r->profile->banks->device);
        z51_out_line(r, buf);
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

/* the firmware's inks for pens 0-15 and the border, as hardware colors (as it leaves them: the
 * start-up keeps them) */
const uint8_t z51_cpc_firmware_inks[17] = { 0x04, 0x0A, 0x13, 0x0C, 0x0B, 0x14, 0x15, 0x0D, 0x06,
                                         0x1E, 0x1F, 0x07, 0x12, 0x19, 0x04, 0x07, 0x04 };

/* the TMS9918's colors in the Master System's 6 bits (sms_set_tms_palette's) */
const uint8_t z51_sms_tms_palette[16] = { 0x00, 0x00, 0x08, 0x0C, 0x10, 0x30, 0x01, 0x3C,
                                            0x02, 0x03, 0x05, 0x0F, 0x04, 0x33, 0x15, 0x3F };

/* the same colors in the Game Gear's 12 bits: each level 0-3 of 2 bits one of 0-15 (times 5) */
uint16_t z51_gg_tms_color(int c)
{
    unsigned v = z51_sms_tms_palette[c];
    return (uint16_t)((v & 3u) * 5u | (v >> 2 & 3u) * 5u << 4 | (v >> 4 & 3u) * 5u << 8);
}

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

/* A variable of a machine's library that the start-up or the NMI works with (D-131): its label,
 * or NULL when the program does not use it */
static const char *lib_var(Z51 *r, const char *name)
{
    for (int i = 0; i < r->nsyms; i++) {
        Z51Sym *s = r->syms[i];
        if (s->kind == Z51_S_VAR && s->needed && !strcmp(s->name, name)) {
            return s->label;
        }
    }
    return NULL;
}

/* Whether the library's function `name` goes in (main or the interrupt reach it) */
static bool lib_fn(Z51 *r, const char *name)
{
    for (int i = 0; i < r->nsyms; i++) {
        Z51Sym *s = r->syms[i];
        if (s->kind == Z51_S_FN && s->f && s->f->reach && !strcmp(s->name, name)) {
            return true;
        }
    }
    return false;
}

/* A line of a template: each %k of `keys` the string in `subs` at its place */
static void template_line(Z51 *r, const char *t, const char *keys, const char *const *subs)
{
    char buf[300];
    size_t n = 0;
    for (const char *p = t; *p && n + 64 < sizeof buf; p++) {
        const char *s = p[0] == '%' && p[1] ? strchr(keys, p[1]) : NULL;
        if (s) {
            n += (size_t)snprintf(buf + n, sizeof buf - n, "%s", subs[s - keys]);
            p++;
        } else {
            buf[n++] = *p;
        }
    }
    buf[n] = 0;
    z51_out_text(r, buf);
}

/* The CPC's: the ROMs paged out and the program's mode (CPC_MODE, 1 by default) through the
 * Gate Array's RMR (the inks and the border as the firmware left them), the stack under the
 * screen, IM 1 to @isr
 * (its jump written at 0038h now: a tape or disk loads the program while the firmware's
 * restarts are there) */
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
    z51_out_line(r, "\tld a,0xC3");                  /* 0038h: jp @isr */
    z51_out_line(r, "\tld (0x0038),a");
    z51_out_line(r, "\tld hl,@isr");
    z51_out_line(r, "\tld (0x0039),hl");
    z51_out_line(r, "\tim 1");
}

/* The CPC's interrupt, six a frame: the one during the VSYNC (PPI port B bit 0) is the frame's:
 * it sets @frame (halt(): @halt waits for it) and goes on in the interrupt fn, if any (it keeps
 * every register and returns with EI, RETI); the others return at once, or with
 * cpc_set_every_interrupt go on in it too (ISR_EVERY) */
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
    static const char *const ISR_EVERY[] = {   /* screen.z51's: the interrupt counted (%N), the
                                                  interrupt fn at all six with %E */
        "@isr:", "\tpush af", "\tpush bc", "\tld b,0xF5", "\tin a,(c)", "\tpop bc", "\trra",
        "\tjr c,@isr.frame", "\tld a,(%N)", "\tinc a", "\tld (%N),a", "\tld a,(%E)", "\tor a",
        "\tjr nz,@isr.go", "\tpop af", "\tei", "\tret",
        "@isr.frame:", "\txor a", "\tld (%N),a", "\tinc a", "\tld (@frame),a", "@isr.go:",
        "\tpop af",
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
    const char *index = lib_var(r, "cpc_interrupt_index");
    if (index) {
        const char *subs[] = { index, lib_var(r, "cpc_every_interrupt") };
        for (size_t i = 0; i < CORE_ARRAY_COUNT(ISR_EVERY); i++) {
            template_line(r, ISR_EVERY[i], "NE", subs);
        }
    } else {
        for (size_t i = 0; i < CORE_ARRAY_COUNT(ISR); i++) {
            z51_out_line(r, ISR[i]);
        }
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
 * theirs are), one from "?" a mode's own routine's only (where the VRAM's address goes on);
 * "&" and "~" the font's (FONT).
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
 *   cleared; its sprites always (their tables are where the other modes' patterns are).
 * The SG-1000's the same (D-122) but SCREEN 5, its VDP's ports BEh and BFh (@vdp.data,
 * @vdp.control) and no font: its library's text puts its own there. */
#define VRAM_AT(tag, high) tag "\txor a", tag "\tout (@vdp.control),a", tag "\tld a," high, \
    tag "\tout (@vdp.control),a"
#define VRAM_FILL(tag, count, value) tag "\tld de," count, tag "\tld l," value, \
    tag "\tcall @vdp.fill"
#define SPRITES_NONE(tag) VRAM_FILL(tag, "0x0140", "0xD0")
#define SPRITE_PATTERNS VRAM_AT("!", "0x78"), VRAM_FILL("!", "0x0200", "0")
/* the font: the MSX's BIOS's ("&"), the patterns cleared where the machine has none ("~": the
 * library's text puts its own there) */
#define FONT "&\tcall @vdp.font", VRAM_FILL("~", "0x0200", "0")
#define MSX_MODES 6

static const char *const MSX_SCREEN0[] = {
    VRAM_AT("", "0x40"), VRAM_FILL("", "0x00F0", "0x20"),           /* the names */
    VRAM_AT("", "0x48"), FONT,
};
static const char *const MSX_SCREEN1[] = {
    VRAM_AT("", "0x40"), FONT,
    VRAM_AT("", "0x58"), VRAM_FILL("", "0x00C0", "0x20"),           /* the names */
    SPRITES_NONE("!"), VRAM_AT("?", "0x60"),
    VRAM_FILL("", "0x0008", "0xF4"),                                /* the colors */
    SPRITE_PATTERNS,
};
static const char *const MSX_SCREEN2[] = {
    VRAM_AT("", "0x40"), VRAM_FILL("", "0x0600", "0"),              /* the patterns */
    "\tld b,3", "\txor a",
    "@vdp.names#:", "\tout (@vdp.data),a", "\tinc a", "\tjr nz,@vdp.names#",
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
    "@vdp.name#:", "\tout (@vdp.data),a", "\tinc a", "\tdjnz @vdp.name#",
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
    "@vdp.reg:", "\tld a,(hl)", "\tout (@vdp.control),a", "\tld a,c", "\tout (@vdp.control),a",
    "\tinc hl", "\tinc c", "\tdjnz @vdp.reg", "\tret",
};
/* The V9938's: R0-R8 from HL, R9 with its 50 Hz bit the BIOS's (bit 7 of its byte at 002Bh),
 * R14 0 (the VRAM's addresses from 0) */
static const char *const MSX_V9938[] = {
    "@vdp.regs:", "\tld bc,0x0980",
    "@vdp.reg:", "\tld a,(hl)", "\tout (@vdp.control),a", "\tld a,c", "\tout (@vdp.control),a",
    "\tinc hl", "\tinc c", "\tdjnz @vdp.reg",
    "\tld a,(0x002B)", "\trlca", "\trlca", "\tand 2", "\tor (hl)", "\tout (@vdp.control),a",
    "\tld a,0x89", "\tout (@vdp.control),a",
    "\txor a", "\tout (@vdp.control),a", "\tld a,0x8E", "\tout (@vdp.control),a", "\tret",
};
static const char *const MSX_FILL[] = {
    "@vdp.fill:", "\tld c,@vdp.data",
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
    bool sprites = start || z51_has_mode(r, 5), msx = r->profile->family == Z51_MSX;
    char buf[64];
    snprintf(buf, sizeof buf, "\tld hl,@vdp.off%d", mode);
    z51_out_line(r, buf);
    z51_out_line(r, "\tcall @vdp.regs");
    for (size_t i = 0; i < MSX_SCREENS[mode].count; i++) {
        const char *line = MSX_SCREENS[mode].lines[i];
        size_t n = 0;
        if ((*line == '?' && start) || (*line == '!' && !sprites) || (*line == '&' && !msx) ||
            (*line == '~' && msx)) {
            continue;
        }
        line += *line == '!' || *line == '?' || *line == '&' || *line == '~';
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
/* With the MSX2's memory mapper's banks, page 1 the RAM's slot (page 3's; its secondary slot
 * too where it is expanded, kept in SLTTBL as the BIOS keeps it), segment 2 there (@bankm's) */
static const char *const MSX_MAPPER_PAGE1[] = {
    "\tin a,(0xA8)", "\tld b,a", "\tand 0xC0", "\trlca", "\trlca", "\tld e,a", "\tld d,0",
    "\tld hl,0xFCC1", "\tadd hl,de", "\tbit 7,(hl)", "\tjr z,@mapper.primary",   /* EXPTBL */
    "\tld hl,0xFCC5", "\tadd hl,de",                                             /* SLTTBL */
    "\tld a,(0xFFFF)", "\tcpl", "\tld c,a", "\tand 0xC0", "\trrca", "\trrca", "\trrca", "\trrca",
    "\tld e,a", "\tld a,c", "\tand 0xF3", "\tor e", "\tld (0xFFFF),a", "\tld (hl),a",
    "@mapper.primary:",
    "\tld a,b", "\tand 0xC0", "\trrca", "\trrca", "\trrca", "\trrca", "\tld c,a", "\tld a,b",
    "\tand 0xF3", "\tor c", "\tout (0xA8),a", "\tld a,2", "\tout (0xFD),a",
};

/* The screen the program starts in: set up where it starts with one mode, else the sprites
 * cleared and a call to its routine (set_screen_mode calls them: tail_tms) */
static void start_screen(Z51 *r)
{
    char buf[32];
    int mode = z51_start_mode(r);
    if (z51_mode_count(r) == 1) {
        out_screen(r, mode, true);
        return;
    }
    snprintf(buf, sizeof buf, "\tld hl,@vdp.off%d", mode);
    z51_out_line(r, buf);
    z51_out_line(r, "\tcall @vdp.regs");
    out_lines(r, MSX_SPRITES, CORE_ARRAY_COUNT(MSX_SPRITES));
    snprintf(buf, sizeof buf, "\tcall @vdp.screen%d", mode);
    z51_out_line(r, buf);
}

static void start_msx(Z51 *r)
{
    char buf[32];
    int mode = z51_start_mode(r);
    snprintf(buf, sizeof buf, "\tld sp,0x%04X", (unsigned)r->profile->top);
    z51_out_line(r, buf);
    if (r->banks && !r->profile->banks->rom) {
        out_lines(r, MSX_MAPPER_PAGE1, CORE_ARRAY_COUNT(MSX_MAPPER_PAGE1));
    }
    if (r->rom) {
        out_lines(r, MSX_ROM_COLORS, CORE_ARRAY_COUNT(MSX_ROM_COLORS));
        snprintf(buf, sizeof buf, "\tld a,%d", mode);
        z51_out_line(r, buf);
        z51_out_line(r, "\tcall 0x005F");                         /* CHGMOD */
    } else {
        start_screen(r);
    }
    start_im(r);
}

/* The VDP's ports; @vdp.regs and @vdp.fill; with more than one mode, each mode's set-up as
 * @vdp.screen<n>; the MSX's @vdp.font for SCREEN 0 or 1; each mode's registers, blanked and
 * shown. Nothing with the MSX's ROM and one mode (the BIOS's CHGMOD) */
static void tail_tms(Z51 *r)
{
    char buf[80];
    bool multi = z51_mode_count(r) > 1, font = false, msx = r->profile->family == Z51_MSX;
    int regs = r->profile->v9938 ? 10 : 8;
    snprintf(buf, sizeof buf, "@vdp.data\tequ 0x%02X\n@vdp.control\tequ 0x%02X",
             msx ? 0x98 : 0xBE, msx ? 0x99 : 0xBF);
    z51_out_text(r, buf);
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
            font |= MSX_SCREENS[m].font && msx;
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
}

static void tail_msx(Z51 *r)
{
    tail_tms(r);
    tail_spectrum(r);
}

static void no_load(Z51 *r)
{
    CORE_UNUSED(r);
}

/* The Master System's (D-099, 17): no BIOS (none on most models: the cartridge starts at 0000h).
 * The stack under DFF0h, IM 1; the VDP in mode 4 as the library expects it (@vdp.regs: 192
 * lines, the names at 3800h, the sprites' table at 3F00h and their tiles from 256 (2000h), the
 * backdrop the sprites' color 0, no line interrupt), its VRAM cleared (the palettes are the
 * program's: sms_set_tms_palette gives both the TMS9918's colors); with the code in the ROM the
 * variables with a value copied to the RAM and the others cleared; the display and its
 * interrupt on. The interrupt (0038h) reads the VDP's status, kept at @vdp.status, or goes to
 * the interrupt fn (which does: the profile's ack); the pause button's (0066h) sets @pause. The
 * Game Gear's the same (D-118) but no pause button (Start is a port's bit): no NMI. */
static const char *const SMS_VDP[] = {
    "\tin a,(0xBF)",                                        /* the control port's latch reset */
    "\tld hl,@vdp.regs", "\tld bc,0x16BF", "\totir",         /* the registers, the display off */
    "\txor a", "\tout (0xBF),a", "\tld a,0x40", "\tout (0xBF),a",   /* the VRAM from 0000h */
    "\tld bc,0x00BE", "\tld d,64", "\txor a",
    "@start.vram:", "\tout (c),a", "\tdjnz @start.vram", "\tdec d", "\tjr nz,@start.vram",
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
static const char *const SMS_NMI[] = {
    "@nmi:", "\tpush af", "\tld a,1", "\tld (@pause),a", "\tpop af", "\tretn",
};
static const char *const SMS_REGS[] = {
    ("@vdp.regs:\tdb 0x06,0x80,0xA0,0x81,0xFF,0x82,0xFF,0x83,0xFF,0x84,0xFF,0x85,0xFF,0x86,"
     "0x00,0x87,0x00,0x88,0x00,0x89,0xFF,0x8A"),   /* one line */
};
static const char *const SMS_VARS[] = { "@vdp.status:\tds 1", "@pause:\tds 1" };

/* whether the machine is the Game Gear: its colors' bytes, no pause button */
static bool game_gear(const Z51 *r)
{
    return r->profile->family == Z51_GAME_GEAR;
}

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

/* The SG-1000's and the SC-3000's (D-122): no BIOS. The stack at the RAM's top, IM 1; the
 * variables with a value copied to the RAM and the others cleared (the code always in the ROM);
 * the screen as the MSX's start-up sets it (its tables, the TMS9918's registers; shown with its
 * interrupt). The interrupt and the pause button's NMI (the SC-3000's RESET key) as the Master
 * System's. */
static void start_sg(Z51 *r)
{
    char buf[32];
    snprintf(buf, sizeof buf, "\tld sp,0x%04X", (unsigned)r->profile->top);
    z51_out_line(r, buf);
    z51_out_line(r, "\tim 1");
    if (r->in_rom && r->ram_init) {
        out_lines(r, SMS_COPY, CORE_ARRAY_COUNT(SMS_COPY));
    }
    if (r->in_rom) {
        out_lines(r, SMS_ZERO, CORE_ARRAY_COUNT(SMS_ZERO));
    }
    if (r->profile->keyboard) {   /* the 8255: A and B in, C out; row 7, the pads */
        z51_out_line(r, "\tld a,0x92");
        z51_out_line(r, "\tout (0xDF),a");
        z51_out_line(r, "\tld a,7");
        z51_out_line(r, "\tout (0xDE),a");
    }
    z51_out_line(r, "\tin a,(@vdp.control)");   /* the control port's latch reset */
    start_screen(r);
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
    if (!game_gear(r)) {
        out_lines(r, SMS_NMI, CORE_ARRAY_COUNT(SMS_NMI));
    }
    out_lines(r, SMS_REGS, CORE_ARRAY_COUNT(SMS_REGS));
    if (game_gear(r) && lib_fn(r, "gg_set_tms_palette")) {   /* each color its low byte first */
        uint8_t colors[32];
        for (int c = 0; c < 16; c++) {
            core_put_le16(colors + c * 2, z51_gg_tms_color(c));
        }
        out_bytes(r, "@vdp.tms:", colors, sizeof colors);
    } else if (!game_gear(r) && lib_fn(r, "sms_set_tms_palette")) {
        out_bytes(r, "@vdp.tms:", z51_sms_tms_palette, sizeof z51_sms_tms_palette);
    }
}

static void tail_sg(Z51 *r)
{
    if (!r->in_rom) {
        isr_sms(r, false);
    }
    out_lines(r, SMS_NMI, CORE_ARRAY_COUNT(SMS_NMI));
    tail_tms(r);
}

/* The ColecoVision's (D-127): its BIOS (or ride-sms's boot) starts the cartridge at its header's
 * address with the VDP's interrupt, the NMI, maybe on: it is turned off first (its handler
 * touches the RAM not yet cleared). Then the stack at the RAM's top; the variables with a value
 * copied to the RAM and the others cleared (the code always in the ROM); the screen as the
 * SG-1000's start-up sets it. The NMI cannot be held by DI: the library holds it with a count
 * (@nmi.held, vdp.inc's _hold_interrupts); one that comes meanwhile is only noted (@nmi.pending,
 * the VDP's status left unread: its line stays up, no other comes) and taken when the count goes
 * back to 0 (_release_interrupts jumps to @nmi). */
static const char *const COLECO_OFF[] = {
    "\tin a,(0xBF)", "\tld a,0x80", "\tout (0xBF),a", "\tld a,0x81", "\tout (0xBF),a",
};
static const char *const COLECO_NMI[] = {
    "@nmi:", "\tpush af", "\tld a,(@nmi.held)", "\tor a", "\tjr nz,@nmi.later",
};
static const char *const COLECO_ISR[] = {   /* with no interrupt fn */
    "\tin a,(0xBF)", "\tld (@vdp.status),a", "\tpop af", "\tretn",
};
static const char *const COLECO_LATER[] = {
    "@nmi.later:", "\tld a,1", "\tld (@nmi.pending),a", "\tpop af", "\tretn",
};
static const char *const COLECO_VARS[] = {
    "@vdp.status:\tds 1", "@nmi.held:\tds 1", "@nmi.pending:\tds 1",
};

static void start_coleco(Z51 *r)
{
    char buf[32];
    out_lines(r, COLECO_OFF, CORE_ARRAY_COUNT(COLECO_OFF));
    snprintf(buf, sizeof buf, "\tld sp,0x%04X", (unsigned)r->profile->top);
    z51_out_line(r, buf);
    if (r->in_rom && r->ram_init) {   /* (in the RAM: refused by its output) */
        out_lines(r, SMS_COPY, CORE_ARRAY_COUNT(SMS_COPY));
    }
    if (r->in_rom) {
        out_lines(r, SMS_ZERO, CORE_ARRAY_COUNT(SMS_ZERO));
    }
    start_screen(r);
}

/* @nmi: held, noted; else the interrupt fn (its own RETN), or the status read */
static void tail_coleco(Z51 *r)
{
    char buf[300];
    out_lines(r, COLECO_NMI, CORE_ARRAY_COUNT(COLECO_NMI));
    if (r->interrupt) {
        z51_out_line(r, "\tpop af");
        snprintf(buf, sizeof buf, "\tjp %s", r->interrupt->s->label);
        z51_out_line(r, buf);
    } else {
        out_lines(r, COLECO_ISR, CORE_ARRAY_COUNT(COLECO_ISR));
    }
    out_lines(r, COLECO_LATER, CORE_ARRAY_COUNT(COLECO_LATER));
    tail_tms(r);
}

static void vars_coleco(Z51 *r)
{
    out_lines(r, COLECO_VARS, CORE_ARRAY_COUNT(COLECO_VARS));
}

/* The cartridge's header at 8000h: 55h AAh (started at once, no title), the BIOS's tables none,
 * the start; RST 08h-38h's vectors (nothing calls them: the constants that fit), the NMI's at
 * 8021h */
static void vectors_coleco(Z51 *r)
{
    char buf[32];
    z51_out_line(r, "@code.end:");
    z51_out_line(r, "\torg 0x8000");
    z51_out_line(r, "\tdb 0x55,0xAA");
    z51_out_line(r, "\tdw 0,0,0,0");
    z51_out_line(r, "\tdw @start");
    z51_hole(r, 0x8021 - 0x800C);
    z51_out_line(r, "\torg 0x8021");
    z51_out_line(r, "\tjp @nmi");
    snprintf(buf, sizeof buf, "\tassert $ <= %d", (int)r->org);
    z51_out_line(r, buf);
    z51_out_line(r, "\torg @code.end");
}

static void vars_sms(Z51 *r)
{
    out_lines(r, SMS_VARS, game_gear(r) ? 1 : CORE_ARRAY_COUNT(SMS_VARS));
}

/* The code in the ROM: the reset's jump to @start at 0000h, the interrupt's handler at 0038h,
 * the pause's jump at 0066h (not the Game Gear's); the constants that fit in the holes between
 * them */
static void vectors_sms(Z51 *r)
{
    char buf[32];
    int at;
    z51_out_line(r, "@code.end:");
    z51_out_line(r, "\torg 0");
    z51_out_line(r, "\tjp @start");
    z51_hole(r, 0x38 - 3);
    z51_out_line(r, "\torg 0x38");     /* (each vector at its place: a JP may become a JR) */
    isr_sms(r, true);
    at = 0x38 + (r->interrupt ? 3 : 9);
    if (!game_gear(r)) {
        z51_hole(r, 0x66 - at);
        z51_out_line(r, "\torg 0x66");
        z51_out_line(r, "\tjp @nmi");
    } else {
        z51_hole(r, (int)r->org - at);
    }
    snprintf(buf, sizeof buf, "\tassert $ <= %d", (int)r->org);
    z51_out_line(r, buf);
    z51_out_line(r, "\torg @code.end");
}

/* The NES's (D-129, a 6502): the CPU set (no decimal mode, the stack at 01FFh), the PPU's
 * NMI and rendering off, the APU's IRQs off; two frames waited for the PPU to warm up, the RAM
 * cleared between them (the sprites' page FFh: hidden under the screen); the PPU's memory
 * cleared (the tiles' 8 KB of CHR RAM, the nametables; the palettes the program's); the
 * variables' values copied; then the NMI on (the background's
 * tiles at 0000h, the sprites' at 1000h) and, from the next frame, the background and the
 * sprites shown. */
static const char *const NES_START[] = {
    "\tcld", "\tldx #255", "\ttxs", "\tinx", "\tstx 0x2000", "\tstx 0x2001", "\tstx 0x4010",
    "\tlda #0x40", "\tsta 0x4017", "\tbit 0x2002", "@start.vb1:", "\tbit 0x2002",
    "\tbpl @start.vb1", "\ttxa", "@start.clear:", "\tsta 0x0000,x", "\tsta 0x0100,x",
    "\tsta 0x0300,x", "\tsta 0x0400,x", "\tsta 0x0500,x", "\tsta 0x0600,x", "\tsta 0x0700,x",
    "\tinx", "\tbne @start.clear", "\tlda #255", "@start.hide:", "\tsta 0x0200,x", "\tinx",
    "\tbne @start.hide", "@start.vb2:", "\tbit 0x2002", "\tbpl @start.vb2",
    "\tlda #0", "\tsta 0x2006", "\tsta 0x2006", "\tldy #48", "@start.vram:", "\tsta 0x2007",
    "\tinx", "\tbne @start.vram", "\tdey", "\tbne @start.vram",
};
static const char *const NES_COPY[] = {   /* @init's bytes to @data, through @ptr */
    "\tlda #<@init", "\tsta @ptr", "\tlda #>@init", "\tsta @ptr+1", "\tlda #<@data", "\tsta @r0",
    "\tlda #>@data", "\tsta @r0+1", "\tldy #0", "\tldx #>(@zero-@data)", "\tbeq @start.rest",
    "@start.copy:", "\tlda (@ptr),y", "\tsta (@r0),y", "\tiny", "\tbne @start.copy",
    "\tinc @ptr+1", "\tinc @r0+1", "\tdex", "\tbne @start.copy", "@start.rest:",
    "\tcpy #<(@zero-@data)", "\tbeq @start.copied", "\tlda (@ptr),y", "\tsta (@r0),y", "\tiny",
    "\tbne @start.rest", "@start.copied:",
};
static const char *const NES_ON[] = {
    "\tlda #0x88", "\tsta 0x2000", "\tbit 0x2002", "@start.vb3:", "\tbit 0x2002",
    "\tbpl @start.vb3", "\tlda #0x1E", "\tsta 0x2001",
};

static const char *const NES_SAVE[] = { "\tpha", "\ttxa", "\tpha", "\ttya", "\tpha" };
static const char *const NES_RESTORE[] = { "\tpla", "\ttay", "\tpla", "\ttax", "\tpla" };
static const char *const NES_DMA[] = { "\tlda #0", "\tsta 0x2003", "\tlda #2", "\tsta 0x4014" };
/* halt()'s @halt on a 6502: until the frame's interrupt counts the next frame */
static const char *const M6502_HALT[] = {
    "@halt:", "\tlda @frames", "@halt.wait:", "\tcmp @frames", "\tbeq @halt.wait", "\trts",
};

/* The interrupt fn (its own RTI) or the return */
static void m6502_irq_end(Z51 *r)
{
    char buf[80];
    if (r->interrupt) {
        snprintf(buf, sizeof buf, "\tjmp %s", r->interrupt->s->label);
        z51_out_line(r, buf);
    } else {
        z51_out_line(r, "\trti");
    }
}

/* The frame counted, then the interrupt fn or the return */
static void m6502_frame_end(Z51 *r)
{
    z51_out_line(r, "\tinc @frames");
    m6502_irq_end(r);
}

static void device_nes(Z51 *r)
{
    device_banks(r);
    z51_out_line(r, "\tcpu 6502");
}

static void start_nes(Z51 *r)
{
    out_lines(r, NES_START, CORE_ARRAY_COUNT(NES_START));
    if (r->profile->mapper->init) {   /* (D-134) */
        z51_out_text(r, r->profile->mapper->init);
    }
    if (r->ram_init) {
        out_lines(r, NES_COPY, CORE_ARRAY_COUNT(NES_COPY));
    }
    out_lines(r, NES_ON, CORE_ARRAY_COUNT(NES_ON));
}

/* The NMI's queue of the PPU's memory (D-131, screen.z51's): entries of the address's high byte
 * (bit 7: a fill, bit 6: down a column, 32 bytes on), its low byte, a count (1-255), then the
 * bytes (a fill's one byte). Not while the program is adding to it (%L, its lock). */
static const char *const NES_QUEUE[] = {
    "\tlda %L", "\tbne @nmi.queued", "\tldx #0", "@nmi.entry:", "\tcpx %Q",
    "\tbcs @nmi.flushed", "\tlda %q,x", "\tand #0x40",
    "\tlsr a", "\tlsr a", "\tlsr a", "\tlsr a", "\tora %C", "\tsta 0x2000", "\tlda %q,x",
    "\tsta 0x2006", "\tlda %q+1,x", "\tsta 0x2006", "\tldy %q+2,x", "\tlda %q,x",
    "\tbmi @nmi.fill", "@nmi.copy:", "\tlda %q+3,x", "\tsta 0x2007", "\tinx", "\tdey",
    "\tbne @nmi.copy", "\tinx", "\tinx", "\tinx", "\tjmp @nmi.entry", "@nmi.fill:",
    "\tlda %q+3,x", "@nmi.filling:", "\tsta 0x2007", "\tdey", "\tbne @nmi.filling", "\tinx",
    "\tinx", "\tinx", "\tinx", "\tjmp @nmi.entry", "@nmi.flushed:", "\tlda #0", "\tsta %Q",
    "\tsta %B", "@nmi.queued:",
};


/* NES_QUEUE's: %q the queue, %Q its bytes used, %B its cost, %L its lock, %C the PPU control's
 * value (a variable's or the start's #88h) */
static const char NES_KEYS[] = "qQBLC";
static void nes_line(Z51 *r, const char *t, const char *const *subs)
{
    template_line(r, t, NES_KEYS, subs);
}

/* @nmi (D-131): what the program uses of the frame's work, A, X and Y kept round it: the PPU's
 * status read (the last frame's sprite flags); the sprites' DMA from 0200h; while rendering is
 * on, the queue written to the PPU, then its control and scroll set again (the queue's addresses
 * moved them); the mask. Then the frame counted, the
 * interrupt fn (its own RTI); @irq; halt()'s @halt */
static void tail_nes(Z51 *r)
{
    char buf[300];
    const char *oam = lib_var(r, "nes_oam"), *queued = lib_var(r, "nes_vram_queued"),
               *ctrl = lib_var(r, "nes_ppu_ctrl"), *mask = lib_var(r, "nes_ppu_mask"),
               *sx = lib_var(r, "nes_scroll_x"), *sy = lib_var(r, "nes_scroll_y"),
               *status = lib_var(r, "nes_ppu_status");
    bool ppu = queued || ctrl || sx || sy;
    z51_out_line(r, "@nmi:");
    if (oam || ppu || mask || status) {
        out_lines(r, NES_SAVE, CORE_ARRAY_COUNT(NES_SAVE));
    }
    if (status || ppu) {   /* (the status read: the address's latch reset too) */
        z51_out_line(r, "\tlda 0x2002");
        if (status) {
            snprintf(buf, sizeof buf, "\tsta %s", status);
            z51_out_line(r, buf);
        }
    }
    if (oam) {
        out_lines(r, NES_DMA, CORE_ARRAY_COUNT(NES_DMA));
    }
    if (ppu) {
        const char *subs[5] = { lib_var(r, "nes_vram_queue"), queued,
                                lib_var(r, "nes_vram_cost"), lib_var(r, "nes_vram_lock"),
                                ctrl ? ctrl : "#0x88" };
        if (mask) {   /* (rendering off: the program writes the PPU itself) */
            snprintf(buf, sizeof buf, "\tlda %s", mask);
            z51_out_line(r, buf);
            z51_out_line(r, "\tand #0x18");
            z51_out_line(r, "\tbeq @nmi.ppu");
        }
        for (size_t i = 0; queued && i < CORE_ARRAY_COUNT(NES_QUEUE); i++) {
            nes_line(r, NES_QUEUE[i], subs);
        }
        nes_line(r, "\tlda %C", subs);
        z51_out_line(r, "\tsta 0x2000");
        for (int k = 0; k < 2; k++) {
            const char *v = k ? sy : sx;
            snprintf(buf, sizeof buf, v ? "\tlda %s" : "\tlda #0", v);
            z51_out_line(r, buf);
            z51_out_line(r, "\tsta 0x2005");
        }
        z51_out_line(r, "@nmi.ppu:");
    }
    if (mask) {
        snprintf(buf, sizeof buf, "\tlda %s", mask);
        z51_out_line(r, buf);
        z51_out_line(r, "\tsta 0x2001");
    }
    if (oam || ppu || mask || status) {
        out_lines(r, NES_RESTORE, CORE_ARRAY_COUNT(NES_RESTORE));
    }
    m6502_frame_end(r);
    z51_out_text(r, "@irq:\n\trti");
    out_lines(r, M6502_HALT, CORE_ARRAY_COUNT(M6502_HALT));
    if (r->profile->mapper->data) {
        z51_out_text(r, r->profile->mapper->data);
    }
}

static void no_vars(Z51 *r)
{
    CORE_UNUSED(r);
}

/* the 6502's vectors at FFFAh: the NMI, the reset, the IRQ; a mapper that powers on with any
 * bank at C000h, its @reset under them (the profile's rom_end; in every bank, the MMC1's: the
 * .nes's writer copies them) */
static void vectors_nes(Z51 *r)
{
    const char *reset = r->profile->mapper->reset;
    z51_out_line(r, "@code.end:");
    if (reset) {
        char buf[40];
        snprintf(buf, sizeof buf, "\torg %d\n@reset:", (int)r->profile->rom_end);
        z51_out_text(r, buf);
        z51_out_text(r, reset);
        z51_out_line(r, "\tjmp @start");
    }
    z51_out_line(r, "\torg 0xFFFA");
    z51_out_line(r, reset ? "\tdw @nmi,@reset,@irq" : "\tdw @nmi,@start,@irq");
    z51_out_line(r, "\torg @code.end");
}

static void no_vectors(Z51 *r)
{
    CORE_UNUSED(r);
}

/* The C64's (D-139, a 6510): the program's PRG starts with the BASIC line RUN starts it from,
 * 10 SYS and its address (from 0801h, BASIC's start) */
static void device_c64(Z51 *r)
{
    char digits[8], buf[160];
    int n = snprintf(digits, sizeof digits, "%d", (int)r->org);
    int next = 0x0801 + 2 + 2 + 1 + n + 1;
    z51_out_line(r, "\tcpu 6502");
    if (next + 2 > r->org) {
        z51_err_file(r, -1, 0, 0, "--org: the C64's program starts at 080Dh at the earliest "
                                  "(the BASIC line that starts it is before it)");
        return;
    }
    size_t k = (size_t)snprintf(buf, sizeof buf, "\torg 0x0801\n\tdw %d,10\n\tdb 0x9E", next);
    for (int i = 0; i < n; i++) {
        k += (size_t)snprintf(buf + k, sizeof buf - k, ",%d", digits[i]);
    }
    snprintf(buf + k, sizeof buf - k, ",0\n\tdw 0");
    z51_out_text(r, buf);
}

/* The C64's start (the interrupts held): no decimal mode, the stack at 01FFh; the RAM at
 * A000h-BFFFh and E000h-FFFFh (BASIC and the KERNAL out), the I/O at D000h; the CIAs'
 * interrupts off, CIA 1's ports the keyboard's (no column selected), CIA 2's the VIC-II's bank
 * (C000h-FFFFh) with the serial bus let go; the zero page cleared; the VIC-II's 16 KB from
 * C000h cleared (the screen, sprite shapes 16-31, the characters at C800h), the color RAM white,
 * the SID silent; the VIC-II: text, 40 x 25 (the border and the background the KERNAL's), no
 * sprites, the screen at C000h, the
 * characters at C800h, its raster interrupt at line 251 (under the screen, PAL's and NTSC's):
 * the frame's, through the vectors at FFFAh (RESTORE's NMI returns at once). */
static const char *const C64_START[] = {
    "\tcld", "\tldx #255", "\ttxs", "\tlda #0x2F", "\tsta 0x00", "\tlda #0x35", "\tsta 0x01",
    "\tlda #0x7F", "\tsta 0xDC0D", "\tsta 0xDD0D", "\tlda 0xDC0D", "\tlda 0xDD0D",
    "\tlda #0", "\tldx #2", "@start.zp:", "\tsta 0x00,x", "\tinx", "\tbne @start.zp",
    "\tsta 0xDC03", "\tsta 0xDD00", "\tsta 0xD015",
    "\tldx #24", "@start.sid:", "\tsta 0xD400,x", "\tdex", "\tbpl @start.sid",
    "\ttay", "\tsta @ptr", "\tlda #0xC0", "\tsta @ptr+1", "\tldx #16", "\ttya",
    "@start.vic:", "\tsta (@ptr),y", "\tiny", "\tbne @start.vic", "\tinc @ptr+1", "\tdex",
    "\tbne @start.vic",
};

/* (after the mode's color RAM's value in A) */
static const char *const C64_COLOR[] = {
    "@start.color:", "\tsta 0xD800,x", "\tsta 0xD900,x", "\tsta 0xDA00,x", "\tsta 0xDB00,x",
    "\tinx", "\tbne @start.color", "\tlda #0xFF", "\tsta 0xDC02", "\tsta 0xDC00",
    "\tsta 0xD019", "\tlda #0x3F", "\tsta 0xDD02",
};

/* the bitmaps (C64_SCREEN 3 and 4): E000h-FFFFh cleared (the vectors set after); then the
 * screen's cells their colors (the mode's, in A) */
static const char *const C64_BITMAP[] = {
    "\tlda #0xE0", "\tsta @ptr+1", "\tldx #32", "\tlda #0", "@start.bitmap:", "\tsta (@ptr),y",
    "\tiny", "\tbne @start.bitmap", "\tinc @ptr+1", "\tdex", "\tbne @start.bitmap",
};

static const char *const C64_CELLS[] = {
    "@start.cells:", "\tsta 0xC000,x", "\tsta 0xC100,x", "\tsta 0xC200,x", "\tsta 0xC2E8,x",
    "\tinx", "\tbne @start.cells",
};

static const char *const C64_END[] = {
    "\tlda #251", "\tsta 0xD012", "\tlda #<@irq", "\tsta 0xFFFE", "\tlda #>@irq",
    "\tsta 0xFFFF", "\tlda #<@nmi", "\tsta 0xFFFA", "\tlda #>@nmi", "\tsta 0xFFFB", "\tlda #1",
    "\tsta 0xD01A", "\tcli",
};

/* each mode's VMCSB, SCROLX and SCROLY (the screen at C000h, the characters at C800h or the
 * bitmap at E000h; screen.z51's c64_set_mode), the color RAM's value (white; the multicolor
 * bitmap's pen 3, cyan) and a bitmap's cells (0: none; white on black; pens 1 and 2 white and
 * red: screen.z51's colors) */
static const uint8_t C64_MODE_REGS[5][5] = {
    { 0x02, 0x08, 0x1B, 1, 0 },    { 0x02, 0x18, 0x1B, 1, 0 },    { 0x02, 0x08, 0x5B, 1, 0 },
    { 0x08, 0x08, 0x3B, 1, 0x10 }, { 0x08, 0x18, 0x3B, 3, 0x12 },
};

static void start_c64(Z51 *r)
{
    const uint8_t *regs = C64_MODE_REGS[z51_start_mode(r)];
    char buf[96];
    out_lines(r, C64_START, CORE_ARRAY_COUNT(C64_START));
    snprintf(buf, sizeof buf, "\tlda #%u", regs[3]);
    z51_out_text(r, buf);
    out_lines(r, C64_COLOR, CORE_ARRAY_COUNT(C64_COLOR));
    if (regs[4] != 0) {
        out_lines(r, C64_BITMAP, CORE_ARRAY_COUNT(C64_BITMAP));
        snprintf(buf, sizeof buf, "\tlda #%u", regs[4]);
        z51_out_text(r, buf);
        out_lines(r, C64_CELLS, CORE_ARRAY_COUNT(C64_CELLS));
    }
    snprintf(buf, sizeof buf, "\tlda #%u\n\tsta 0xD018\n\tlda #%u\n\tsta 0xD016\n\tlda #%u\n"
                              "\tsta 0xD011",
             regs[0], regs[1], regs[2]);
    z51_out_text(r, buf);
    out_lines(r, C64_END, CORE_ARRAY_COUNT(C64_END));
}

/* With c64_set_raster_splits (screen.z51's): the interrupt now into %S (the one after the last,
 * 1 to %C, or 0: the frame's, counted), the next one's line on D012 (%L's, or 251) */
static const char *const C64_SPLITS[] = {
    "\tpha", "\ttya", "\tpha", "\tldy %S", "\tcpy %C", "\tiny", "\tbcc @irq.now", "\tldy #0",
    "\tinc @frames", "@irq.now:", "\tsty %S", "\tcpy %C", "\tbcs @irq.last", "\tlda %L,y",
    "\tbcc @irq.set", "@irq.last:", "\tlda #251", "@irq.set:", "\tsta 0xD012", "\tpla", "\ttay",
    "\tpla",
};

/* @irq: the VIC-II's raster interrupt acknowledged (its flag written back as read), the frame
 * counted (or C64_SPLITS), the interrupt fn; @nmi; halt()'s @halt */
static void tail_c64(Z51 *r)
{
    const char *lines = lib_var(r, "c64_raster_lines");
    z51_out_text(r, "@irq:\n\tasl 0xD019");
    if (lines) {
        const char *subs[] = { lines, lib_var(r, "c64_raster_count"),
                               lib_var(r, "c64_raster_split") };
        for (size_t i = 0; i < CORE_ARRAY_COUNT(C64_SPLITS); i++) {
            template_line(r, C64_SPLITS[i], "LCS", subs);
        }
        m6502_irq_end(r);
    } else {
        m6502_frame_end(r);
    }
    z51_out_text(r, "@nmi:\n\trti");
    out_lines(r, M6502_HALT, CORE_ARRAY_COUNT(M6502_HALT));
}

/* The SNES's (D-141, a 65816): native mode, the stack at the RAM's 8 KB's top (1FFFh), the direct
 * page at 0000h, the data bank 00h; the PPU in forced blank and its registers and the CPU's
 * cleared (Nintendo's values: mode 7's matrix the identity, color math off); through DMA from a
 * constant byte the work RAM's 128 KB cleared, the VRAM and the CGRAM, the sprites hidden (y
 * F0h, small); the variables' values copied (MVN); A, X and Y 8 bits (the 6502's code runs as
 * it is), the NMI and the pads' automatic reading on, the screen shown (black). */
static const char *const SNES_START[] = {
    "\tclc", "\txce", "\trep #0x38", "\tldx #0x1FFF", "\ttxs", "\tlda #0", "\ttcd",
    "\tsep #0x20", "\tlda #0x8F", "\tsta 0x2100", "\tldx #0x2101", "@start.regs:", "\tstz 0,x",
    "\tinx", "\tcpx #0x210D", "\tbne @start.regs", "@start.scroll:", "\tstz 0,x", "\tstz 0,x",
    "\tinx", "\tcpx #0x2115", "\tbne @start.scroll", "\tlda #0x80", "\tsta 0x2115",
    "\tstz 0x2116", "\tstz 0x2117", "\tstz 0x211A", "\tldx #0x211B", "@start.m7:",
    "\tstz 0,x", "\tstz 0,x",
    "\tinx", "\tcpx #0x2121", "\tbne @start.m7", "\tlda #1", "\tstz 0x211B", "\tsta 0x211B",
    "\tstz 0x211E", "\tsta 0x211E", "\tstz 0x2121", "\tldx #0x2123", "@start.window:",
    "\tstz 0,x", "\tinx", "\tcpx #0x2134", "\tbne @start.window", "\tlda #0x30", "\tsta 0x2130",
    "\tlda #0xE0", "\tsta 0x2132", "\tldx #0x4200", "@start.cpu:", "\tstz 0,x", "\tinx",
    "\tcpx #0x420E", "\tbne @start.cpu", "\tlda #0xFF", "\tsta 0x4201",
    "\tstz 0x2181", "\tstz 0x2182", "\tstz 0x2183", "\tldx #0x8008", "\tstx 0x4300",
    "\tldx #@start.zero", "\tstx 0x4302", "\tstz 0x4304", "\tldx #0", "\tstx 0x4305",
    "\tlda #1", "\tsta 0x420B", "\tsta 0x420B", "\tldx #0x1809", "\tldy #0",
    "\tjsr @start.dma", "\tldx #0x2208", "\tldy #0x0200", "\tjsr @start.dma", "\tstz 0x2102",
    "\tstz 0x2103", "\tldx #0x0408", "\tldy #0x0200", "\tjsr @start.hide", "\tldy #0x0020",
    "\tjsr @start.dma",
};
static const char *const SNES_COPY[] = {   /* @init's bytes to @data */
    "\trep #0x20", "\tldx #@init", "\tldy #@data", "\tlda #@zero-@data-1", "\tmvn #0,#0",
};
static const char *const SNES_ON[] = {
    "\tsep #0x30", "\tlda #0x81", "\tsta 0x4200", "\tlda #0x0F", "\tsta 0x2100",
};
/* @start.dma: DMA channel 0 from the byte at @start.zero (@start.hide: F0h), its mode and B-bus
 * register in X (as 4300h-4301h), the count in Y (0: 64 KB); X and Y 16 bits, A 8. (The work
 * RAM is cleared without it: its stack too.) */
static const char SNES_DMA[] = "@start.hide:\n\tpea @start.zero+1\n\tbra @start.dma.from\n"
                               "@start.dma:\n\tpea @start.zero\n@start.dma.from:\n"
                               "\tstx 0x4300\n\tplx\n\tstx 0x4302\n\tsty 0x4305\n\tlda #1\n"
                               "\tsta 0x420B\n\trts\n@start.zero:\n\tdb 0,0xF0";

/* The NMI's queue of the VRAM and the CGRAM (screen.z51's), by DMA channel 0: entries of a kind
 * (bit 0 down a column, bit 1 a fill of a word: its low bytes then its high, bit 2 the CGRAM's,
 * bit 3 the bytes copied after the entry, bits 4 and 5 the words' low or high bytes only: %Y and
 * %Z, SNES_BYTES, when snes_copy_bytes_to_vram goes in), the address, the count, the source
 * (with far pointers its bank after it: %D the bank's DMA register written, %H the header's
 * bytes, %F a fill's entry's). Not while the program is adding to it (%L, its lock). */
static const char *const SNES_QUEUE[] = {
    "\tlda %L", "\tbeq @nmi.queue", "\tjmp @nmi.queued", "@nmi.queue:", "\tldx #0",
    "@nmi.entry:", "\tcpx %Q", "\tbcc @nmi.one", "\tjmp @nmi.flushed", "@nmi.one:",
    "\tlda %q,x", "\tbit #4", "\tbeq @nmi.vram", "\tjmp @nmi.cgram",
    "@nmi.vram:", "%Y", "\tbit #2", "\tbeq @nmi.words", "\tjmp @nmi.fill", "@nmi.words:",
    "\tand #1", "\tora #0x80", "\tsta 0x2115", "\tjsr @nmi.address",
    "\tlda #1", "\tsta 0x4300", "\tlda #0x18", "\tsta 0x4301", "@nmi.copy:",
    "\tjsr @nmi.dma", "\tlda %q,x", "\tand #8", "\tbeq @nmi.rom", "\tlda %q+3,x",
    "@nmi.rom:", "\tclc", "\tadc #%H", "\tpha", "\ttxa", "\tclc", "\tadc 1,s", "\ttax",
    "\tpla", "\tjmp @nmi.entry", "@nmi.cgram:", "\tlda %q+1,x", "\tsta 0x2121",
    "\tstz 0x4300", "\tlda #0x22", "\tsta 0x4301", "\tbra @nmi.copy", "@nmi.fill:",
    "\tand #1", "\tsta 0x2115", "\tjsr @nmi.address", "\tlda #8", "\tsta 0x4300",
    "\tlda #0x18", "\tsta 0x4301", "\tjsr @nmi.dma", "\tlda %q,x", "\tand #1",
    "\tora #0x80", "\tsta 0x2115", "\tjsr @nmi.address", "\tlda #0x19", "\tsta 0x4301",
    "\trep #0x20", "\tlda %q+5,x", "\tinc a", "\tsta 0x4302", "\tsep #0x20", "\tlda %q+3,x",
    "\tsta 0x4305", "\tlda %q+4,x", "\tsta 0x4306",
    "\tlda #1", "\tsta 0x420B", "\ttxa", "\tclc", "\tadc #%F", "\ttax", "\tjmp @nmi.entry",
    "@nmi.address:", "\tlda %q+1,x", "\tsta 0x2116", "\tlda %q+2,x", "\tsta 0x2117",
    "\trts", "@nmi.dma:", "\tlda %q+5,x", "\tsta 0x4302", "\tlda %q+6,x", "\tsta 0x4303",
    "%D", "\tlda %q+3,x", "\tsta 0x4305", "\tlda %q+4,x", "\tsta 0x4306",
    "\tlda #1", "\tsta 0x420B", "\trts", "%Z", "@nmi.flushed:", "\tstz %Q", "\tstz %B",
    "\tstz %B+1", "@nmi.queued:",
};

/* SNES_QUEUE's entries of the low or high bytes (A the kind): VMAIN's address on after that
 * byte, DMA's mode 0 to VMDATAL or VMDATAH */
static const char SNES_BYTES_TEST[] = "\tbit #0x30\n\tbeq @nmi.words.only\n\tjmp @nmi.bytes\n"
                                      "@nmi.words.only:";
static const char SNES_BYTES[] = "@nmi.bytes:\n\tstz 0x4300\n\tand #0x20\n\tbeq @nmi.low\n"
                                 "\tlda #0x80\n\tsta 0x2115\n\tlda #0x19\n\tbra @nmi.byte\n"
                                 "@nmi.low:\n\tstz 0x2115\n\tlda #0x18\n@nmi.byte:\n"
                                 "\tsta 0x4301\n\tjsr @nmi.address\n\tjmp @nmi.copy";

/* lib/snes's apu.z51 (D-141): the SPC700's driver sent through the IPL ROM (A 8 bits, X 16):
 * its bytes as one block at 02FCh, run at @apu.driver; the IPL's last value (the count after
 * the bytes and 2) the first of the program's count (%C, snes_apu_count); the driver ready when
 * port 1 is 0. */
static const char *const SNES_APU_SEND[] = {
    "\tsep #0x20", "\tldx #0xBBAA", "@start.apu.boot:", "\tcpx 0x2140", "\tbne @start.apu.boot",
    "\tldx #0x02FC", "\tstx 0x2142", "\tlda #1", "\tsta 0x2141", "\tlda #0xCC",
    "\tsta 0x2140", "@start.apu.go:", "\tcmp 0x2140", "\tbne @start.apu.go", "\tldx #0",
    "@start.apu.byte:", "\tlda @apu.bytes,x", "\tsta 0x2141", "\ttxa", "\tsta 0x2140",
    "@start.apu.echo:", "\tcmp 0x2140", "\tbne @start.apu.echo", "\tinx",
    "\tcpx #@apu.end-@apu.bytes", "\tbne @start.apu.byte", "\tldx #@apu.driver",
    "\tstx 0x2142", "\tstz 0x2141", "\tlda #(@apu.end-@apu.bytes+2)&0xFF", "\tsta 0x2140",
    "\tsta %C", "@start.apu.ready:", "\tlda 0x2141", "\tbne @start.apu.ready",
};
/* The SPC700's driver: sample 63 of the directory at 0200h (a square wave of 32 samples, BRR:
 * 16 high, 16 low, looped); each voice silent, its pitch 0, playing sample 63 at the gain's 7Fh
 * (X 0 meanwhile), the echo's writes off, the volume of all 7Fh, every voice keyed on; then
 * each value the CPU counts on port 0 (the last in 00h, echoed when done): port 1 a DSP
 * register (00h-7Fh) for port 2's value, 80h and 81h the RAM pointer's (01h) low and high
 * bytes, 82h port 2's value where it points, the pointer on. */
static const char *const SNES_APU_DRIVER[] = {
    "\tcpu spc700", "@apu.bytes:", "\tdisp 0x02FC", "\tdw @apu.wave,@apu.wave", "@apu.wave:",
    "\tdb 0xB0,0x77,0x77,0x77,0x77,0x77,0x77,0x77,0x77",
    "\tdb 0xB3,0x99,0x99,0x99,0x99,0x99,0x99,0x99,0x99", "@apu.regs:",
    "\tdb 0x6C,0x20,0x0C,0x7F,0x1C,0x7F,0x2C,0,0x3C,0,0x2D,0,0x3D,0,0x4D,0,0x5D,0x02,0x5C,0",
    "\tdb 0x4C,0xFF", "@apu.driver:", "\tmov x,#0", "\tmov y,#0x70", "@apu.voice:",
    "\tmov 0xF2,y", "\tmov 0xF3,x", "\tinc 0xF2", "\tmov 0xF3,x", "\tinc 0xF2",
    "\tmov 0xF3,x", "\tinc 0xF2", "\tmov 0xF3,x", "\tinc 0xF2", "\tmov 0xF3,#63",
    "\tinc 0xF2", "\tmov 0xF3,x", "\tinc 0xF2", "\tinc 0xF2", "\tmov 0xF3,#0x7F",
    "\tmov a,y", "\tsetc", "\tsbc a,#0x10", "\tmov y,a", "\tbpl @apu.voice", "@apu.init:",
    "\tmov a,@apu.regs+x", "\tmov 0xF2,a",
    "\tinc x", "\tmov a,@apu.regs+x", "\tmov 0xF3,a", "\tinc x",
    "\tcmp x,#@apu.driver-@apu.regs", "\tbne @apu.init", "\tmov a,0xF4", "\tmov 0x00,a",
    "\tmov 0xF4,a", "\tmov 0xF5,#0", "@apu.loop:", "\tmov a,0xF4", "\tcmp a,0x00",
    "\tbeq @apu.loop", "\tmov 0x00,a", "\tmov a,0xF5", "\tbmi @apu.ram", "\tmov 0xF2,a",
    "\tmov 0xF3,0xF6", "@apu.done:", "\tmov 0xF4,0x00", "\tbra @apu.loop", "@apu.ram:",
    "\tcmp a,#0x82", "\tbeq @apu.store", "\tand a,#1", "\tmov x,a", "\tmov a,0xF6",
    "\tmov 0x01+x,a", "\tbra @apu.done", "@apu.store:", "\tmov a,0xF6", "\tmov y,#0",
    "\tmov [0x01]+y,a", "\tincw 0x01", "\tbra @apu.done", "\tent", "@apu.end:",
    "\tcpu 65816",
};

static void device_snes(Z51 *r)
{
    device_banks(r);
    z51_out_line(r, "\tcpu 65816");
}

/* lib/snes's screen (screen.z51, sprites.z51): mode 1, the first background's cells at 7C00h and
 * its tiles at 0000h, the sprites' tiles at 4000h (8 x 8 and 16 x 16), the background and the
 * sprites shown, its V scroll one less (its line 0 at the top); the palettes the program's */
static const char *const SNES_SCREEN[] = {
    "\tlda #1", "\tsta 0x2105", "\tlda #0x7C", "\tsta 0x2107", "\tlda #2", "\tsta 0x2101",
    "\tlda #0x11", "\tsta 0x212C", "\tlda #0xFF", "\tsta 0x210E", "\tlda #3", "\tsta 0x210E",
};
/* whether the program uses lib/snes's screen: its sprites, its INIDISP, its backgrounds' mode */
static bool snes_screen_used(Z51 *r)
{
    return lib_var(r, "snes_oam") || lib_var(r, "snes_inidisp") || lib_var(r, "_bgmode");
}

static void start_snes(Z51 *r)
{
    char buf[80];
    const char *oam = lib_var(r, "snes_oam"), *count = lib_var(r, "snes_apu_count");
    out_lines(r, SNES_START, CORE_ARRAY_COUNT(SNES_START));
    if (oam) {   /* (the copy hidden: y F0h) */
        snprintf(buf, sizeof buf, "\tldx #%s\n\tstx 0x2181\n\tstz 0x2183", oam);
        z51_out_text(r, buf);
        z51_out_text(r, "\tldx #0x8008\n\tldy #512\n\tjsr @start.hide");
    }
    if (snes_screen_used(r)) {
        out_lines(r, SNES_SCREEN, CORE_ARRAY_COUNT(SNES_SCREEN));
    }
    if (r->ram_init) {
        out_lines(r, SNES_COPY, CORE_ARRAY_COUNT(SNES_COPY));
    }
    if (count) {
        for (size_t i = 0; i < CORE_ARRAY_COUNT(SNES_APU_SEND); i++) {
            template_line(r, SNES_APU_SEND[i], "C", &count);
        }
    }
    out_lines(r, SNES_ON, CORE_ARRAY_COUNT(SNES_ON));
}

/* the PPU's registers written twice (low byte, high) the NMI writes from the variables the
 * program uses: screen.z51's scrolls, mode7.z51's matrix and center */
static const struct {
    const char *var;
    unsigned reg;
} SNES_TWICE[] = {
    { "snes_bg1_hofs", 0x210D }, { "snes_bg1_vofs", 0x210E }, { "snes_bg2_hofs", 0x210F },
    { "snes_bg2_vofs", 0x2110 }, { "snes_bg3_hofs", 0x2111 }, { "snes_bg3_vofs", 0x2112 },
    { "snes_bg4_hofs", 0x2113 }, { "snes_bg4_vofs", 0x2114 }, { "snes_m7a", 0x211B },
    { "snes_m7b", 0x211C },      { "snes_m7c", 0x211D },      { "snes_m7d", 0x211E },
    { "snes_m7x", 0x211F },      { "snes_m7y", 0x2120 },
};

/* @nmi: the NMI's flag read, the frame counted (A 8 bits: the status RTI restores), then the
 * interrupt fn (its own RTI) or the return; @irq (the other vectors'); halt()'s @halt; the
 * start-up's DMA (after the code: the assembler's widths are 8 bits there) */
static void tail_snes(Z51 *r)
{
    char buf[120];
    const char *oam = lib_var(r, "snes_oam"), *queued = lib_var(r, "snes_vram_queued"),
               *inidisp = lib_var(r, "snes_inidisp"), *status = lib_var(r, "snes_ppu_status"),
               *hdma = lib_var(r, "snes_hdma_on");
    const char *twice[CORE_ARRAY_COUNT(SNES_TWICE)];
    bool work = oam || queued || inidisp || status || hdma;
    for (size_t i = 0; i < CORE_ARRAY_COUNT(SNES_TWICE); i++) {
        twice[i] = lib_var(r, SNES_TWICE[i].var);
        work |= twice[i] != NULL;
    }
    z51_out_line(r, "@nmi:");
    z51_out_text(r, work ? "\trep #0x30\n\tpha\n\tphx\n\tphy\n\tsep #0x30\n\tbit 0x4210"
                         : "\tsep #0x20\n\tbit 0x4210");
    if (status) {
        snprintf(buf, sizeof buf, "\tlda 0x213E\n\tsta %s", status);
        z51_out_text(r, buf);
    }
    if (oam) {
        snprintf(buf, sizeof buf, "\trep #0x10\n\tstz 0x2102\n\tstz 0x2103\n\tldx #0x0400\n"
                                  "\tstx 0x4300\n\tldx #%s", oam);
        z51_out_text(r, buf);
        z51_out_text(r, "\tstx 0x4302\n\tstz 0x4304\n\tldx #544\n\tstx 0x4305\n\tlda #1\n"
                        "\tsta 0x420B\n\tsep #0x10");
    }
    if (queued) {
        const char *q = lib_var(r, "snes_vram_queue");
        bool bytes = lib_fn(r, "snes_copy_bytes_to_vram");
        const char *subs[9] = { q, queued, lib_var(r, "snes_vram_cost"),
                                lib_var(r, "snes_vram_lock"),
                                r->far_ptrs ? z51_strf(r, "\tlda %s+7,x\n\tsta 0x4304", q)
                                            : "\tstz 0x4304",
                                r->far_ptrs ? "8" : "7", r->far_ptrs ? "10" : "9",
                                bytes ? SNES_BYTES_TEST : "", bytes ? SNES_BYTES : "" };
        for (size_t i = 0; i < CORE_ARRAY_COUNT(SNES_QUEUE); i++) {
            template_line(r, SNES_QUEUE[i], "qQBLDHFYZ", subs);
        }
    }
    for (size_t i = 0; i < CORE_ARRAY_COUNT(SNES_TWICE); i++) {
        if (twice[i]) {
            unsigned reg = SNES_TWICE[i].reg;
            snprintf(buf, sizeof buf, "\tlda %s\n\tsta 0x%X\n\tlda %s+1\n\tsta 0x%X", twice[i],
                     reg, twice[i], reg);
            z51_out_text(r, buf);
        }
    }
    if (inidisp) {
        snprintf(buf, sizeof buf, "\tlda %s\n\tsta 0x2100", inidisp);
        z51_out_text(r, buf);
    }
    if (hdma) {   /* (the channels started: from the next frame's top) */
        snprintf(buf, sizeof buf, "\tlda %s\n\tsta 0x420C", hdma);
        z51_out_text(r, buf);
    }
    if (work) {
        z51_out_text(r, "\trep #0x30\n\tply\n\tplx\n\tpla\n\tsep #0x30");
    }
    m6502_frame_end(r);
    z51_out_text(r, "@irq:\n\trti");
    out_lines(r, M6502_HALT, CORE_ARRAY_COUNT(M6502_HALT));
    z51_out_text(r, "\ta8\n\ti16");
    z51_out_text(r, SNES_DMA);
    z51_out_text(r, "\ti8");
    if (lib_var(r, "snes_apu_count")) {
        out_lines(r, SNES_APU_DRIVER, CORE_ARRAY_COUNT(SNES_APU_DRIVER));
    }
}

/* the 65816's vectors: native mode's COP, BRK, ABORT, NMI and IRQ (FFE4h-FFEFh); emulation
 * mode's COP, ABORT, NMI, RESET and IRQ (FFF4h-FFFFh); the cartridge's header under them, its
 * output's */
static void vectors_snes(Z51 *r)
{
    z51_out_line(r, "@code.end:");
    z51_out_text(r, "\torg 0xFFE4\n\tdw @irq,@irq,@irq,@nmi,0,@irq\n"
                    "\torg 0xFFF4\n\tdw @irq,0,@irq,@irq,@start,@irq");
    z51_out_line(r, "\torg @code.end");
}

/* The ZX81's .p (D-146): the system variables saved from VERSN (4009h), as SAVE leaves them in
 * SLOW mode, its BASIC to run from line 10 as it loads (NXTLIN), the display file and the
 * variables the tail's; then line 10's start: its number, its length, REM. The program from org
 * (4082h, 16514) is the REM's text, its end the tail's. */
static const char *const ZX81_SYSVARS[] = {
    "\torg 0x4009", "\tdb 0", "\tdw 20", "\tdw @zx81.dfile", "\tdw @zx81.dfile+1",
    "\tdw @zx81.vars", "\tdw 0", "\tdw @zx81.last", "\tdw @zx81.last-1", "\tdw 0",
    "\tdw @zx81.last", "\tdw @zx81.last", "\tdb 0", "\tdw 0x405D", "\tdb 0", "\tdb 2", "\tdw 10",
    "\tdw 0xFFFF", "\tdb 0", "\tdb 55", "\tdw @zx81.line10", "\tdw 0", "\tdb 0", "\tdw 0",
    "\tdw 0x0C8D", "\tdw 0", "\tdw 0xFFFF", "\tdb 0,0", "\tdb 0xBC", "\tdb 33,24", "\tdb 0x40",
    "\tds 32", "\tdb 0x76", "\tds 32", "@zx81.line10:", "\tdb 0,10",
    "\tdw @zx81.line20-@zx81.line10-4", "\tdb 0xEA",
};

static void device_zx81(Z51 *r)
{
    char buf[40];
    if (r->org < 0x4082) {
        z51_err_file(r, -1, 0, 0, "--org: the ZX81's program starts at 4082h at the earliest "
                                  "(its system variables and line 10's start are before it)");
        return;
    }
    out_lines(r, ZX81_SYSVARS, CORE_ARRAY_COUNT(ZX81_SYSVARS));
    if (r->org > 0x4082) {
        snprintf(buf, sizeof buf, "\tds %d", (int)r->org - 0x4082);
        z51_out_line(r, buf);
    }
    if (r->interrupt) {   /* (the library's zx81_slow puts the hook back: zx81/screen) */
        z51_out_line(r, "@hook\tequ @hook.display");
    }
}

/* In SLOW mode, with an interrupt fn, the ROM's display taken over (IX, where its NMI jumps
 * when the margin's lines are counted): from the next frame (once the frame's part has
 * returned, the display next) the display's part is @hook's */
static const char *const ZX81_HOOK_ON[] = {
    "\tbit 6,(iy+0x3B)", "\tjr z,@start.fast", "\tld hl,0x4034", "\tld a,(hl)",
    "@start.frame:", "\tcp (hl)", "\tjr z,@start.frame", "\tld ix,@hook", "@start.fast:",
};

static void start_zx81(Z51 *r)
{
    if (r->interrupt) {
        out_lines(r, ZX81_HOOK_ON, CORE_ARRAY_COUNT(ZX81_HOOK_ON));
    }
}

/* @hook.display: the ROM's display (0281h), then its frame's part through @hook.frame; that
 * part (0229h: FRAMES, the keyboard, the VSYNC) returns to @hook.after (four words for its
 * registers' pops), which puts the hook back and calls the interrupt fn (not while it still
 * runs: @hook.busy), then the NMI's registers popped as the ROM does. halt()'s @halt: in SLOW
 * mode until FRAMES changes (in FAST mode no frames: at once). */
static const char *const ZX81_HOOK[] = {
    "@hook.display:", "\tld a,r", "\tld bc,0x1901", "\tld a,0xF5", "\tcall 0x02B5", "\tdec hl",
    "\tcall 0x0292", "@hook.frame:", "\tld hl,@hook.after", "\tpush hl", "\tpush hl",
    "\tpush hl", "\tpush hl", "\tpush hl", "\tjp 0x0229", "@hook.after:", "\tld ix,@hook",
    "\tld hl,@hook.busy", "\tbit 0,(hl)", "\tjr nz,@hook.out", "\tinc (hl)", "\tcall %s",
    "\tld hl,@hook.busy", "\tdec (hl)", "@hook.out:", "\tpop hl", "\tpop de", "\tpop bc",
    "\tpop af", "\tret", "@hook.busy:\tdb 0",
};
static const char *const ZX81_HALT[] = {
    "@halt:", "\tbit 6,(iy+0x3B)", "\tret z", "\tld hl,0x4034", "\tld a,(hl)", "@halt.wait:",
    "\tcp (hl)", "\tjr z,@halt.wait", "\tret",
};
/* line 10's end; line 20, RAND USR VAL "org"; the display file (a NEWLINE, then 24 lines of 32
 * spaces, each with its own); no variables */
static const char *const ZX81_LINE20[] = {
    "\tdb 0x76", "@zx81.line20:", "\tdb 0,20", "\tdw @zx81.dfile-@zx81.line20-4",
    "\tdb 0xF9,0xD4,0xC5,0x0B",
};

static void tail_zx81(Z51 *r)
{
    char buf[80], digits[8];
    if (r->interrupt) {
        for (size_t i = 0; i < CORE_ARRAY_COUNT(ZX81_HOOK); i++) {
            snprintf(buf, sizeof buf, ZX81_HOOK[i], r->interrupt->s->label);
            z51_out_line(r, buf);
        }
    }
    if (r->use_halt) {
        out_lines(r, ZX81_HALT, CORE_ARRAY_COUNT(ZX81_HALT));
    }
    out_lines(r, ZX81_LINE20, CORE_ARRAY_COUNT(ZX81_LINE20));
    int n = snprintf(digits, sizeof digits, "%d", (int)r->org);
    size_t k = (size_t)snprintf(buf, sizeof buf, "\tdb ");
    for (int i = 0; i < n; i++) {   /* (the ZX81's digits: 1Ch-25h) */
        k += (size_t)snprintf(buf + k, sizeof buf - k, "0x%02X,", 0x1C + digits[i] - '0');
    }
    snprintf(buf + k, sizeof buf - k, "0x0B,0x76");
    z51_out_line(r, buf);
    z51_out_line(r, "@zx81.dfile:\tdb 0x76");
    for (int i = 0; i < 24; i++) {
        z51_out_text(r, "\tds 32\n\tdb 0x76");
    }
    z51_out_text(r, "@zx81.vars:\tdb 0x80\n@zx81.last:");
}

/* The ZX81's interrupts stay held (its ROM's display alone takes them); main returned, the
 * program keeps the display (a HALT would go on past the NMI's return) */
static const Z51StartLines ZX81_LINES = { "\tdi", NULL, "\tcall main", "\tjr $" };

/* The Atari's (D-150, an XL/XE's 6502): its XEX loaded and run by the OS (RUNAD: @start); no
 * decimal mode, the stack at 01FFh; ANTIC's NMIs and DMA, POKEY's IRQs and GTIA's players off;
 * the OS ROM and BASIC switched out (PORTB FEh: the RAM under them, the XEGS's game ROM out
 * too); the zero page cleared, the RAM under the OS cleared (C000h-CFFFh, D800h-FFFFh: the
 * text's screen at C000h and its characters at C400h, the display lists at D800h-D9FFh, the players
 * at D800h-DFFFh, the bitmap at E010h); GTIA's registers 0 but its colors (the players at 0:
 * hidden; the colors as the OS left them); POKEY silent, its keyboard scanned (SKCTL 3); then
 * each mode's display list the program has (start_atari), ANTIC's registers, its DMA on from the
 * vertical blank (the playfield normal, no players: sprites.z51 turns them on); the vectors at
 * FFFAh and the vertical blank's NMI: the frame's. */
static const char *const ATARI_START[] = {
    "\tcld", "\tldx #255", "\ttxs", "\tlda #0", "\tsta 0xD40E", "\tsta 0xD400", "\tsta 0xD20E",
    "\tsta 0xD01D", "\tldx #0xFE", "\tstx 0xD301", "\ttax", "@start.zp:", "\tsta 0x00,x",
    "\tinx", "\tbne @start.zp", "\ttay", "\tsta @ptr", "\tlda #0xC0", "\tldx #16",
    "\tjsr @start.clear", "\tlda #0xD8", "\tldx #40", "\tjsr @start.clear", "\tldx #0x11",
    "@start.gtia:", "\tsta 0xD000,x", "\tdex", "\tbpl @start.gtia", "\tsta 0xD01B",
    "\tsta 0xD01C", "\tsta 0xD01E", "\tlda #8", "\tsta 0xD01F",
    "\tldx #8", "\tlda #0", "@start.pokey:", "\tsta 0xD200,x", "\tdex", "\tbpl @start.pokey",
    "\tlda #3", "\tsta 0xD20F",
};

static const char *const ATARI_END[] = {
    "\tsta 0xD403", "\tlda #0xD8", "\tsta 0xD407", "\tlda #0xC4", "\tsta 0xD409", "\tlda #2",
    "\tsta 0xD401", "\tlda #<@nmi", "\tsta 0xFFFA", "\tlda #>@nmi", "\tsta 0xFFFB",
    "\tlda #<@start", "\tsta 0xFFFC", "\tlda #>@start", "\tsta 0xFFFD", "\tlda #<@irq",
    "\tsta 0xFFFE", "\tlda #>@irq", "\tsta 0xFFFF", "@start.vb:", "\tlda 0xD40B", "\tcmp #124",
    "\tbcc @start.vb", "\tlda #0x22", "\tsta 0xD400", "\tlda #0x40", "\tsta 0xD40E",
};

/* (the start-up's) A pages from A's high byte cleared (@ptr's low byte and Y 0) */
static const char *const ATARI_CLEAR[] = {
    "@start.clear:", "\tsta @ptr+1", "\ttya", "@start.page:", "\tsta (@ptr),y", "\tiny",
    "\tbne @start.page", "\tinc @ptr+1", "\tdex", "\tbne @start.page", "\trts",
};

/* (the start-up's) the display lists, each at @ptr, its ANTIC mode in A: 24 blank lines, then
 * the text's (@start.text, modes 2 and 4: 24 rows from C000h) or a bitmap's (@start.bitmap,
 * modes 0Fh and 0Eh: 102 lines from E010h to F000h, where ANTIC's count goes round within 4 KB,
 * and 90 from F000h; 202 bytes), the jump back to it at the vertical blank. @start.lms: a line
 * of mode @r0 from A:@r1 (ANTIC's LMS) and X more */
static const char *const ATARI_DL[] = {
    "@start.blanks:", "\tsta @r0", "\tldy #2", "\tlda #0x70", "@start.blank:",
    "\tsta (@ptr),y", "\tdey", "\tbpl @start.blank", "\tldy #2", "\trts", "@start.lms:",
    "\tpha", "\tiny", "\tlda @r0", "\tora #0x40", "\tsta (@ptr),y", "\tiny", "\tlda @r1",
    "\tsta (@ptr),y", "\tiny", "\tpla", "\tsta (@ptr),y", "\tlda @r0", "@start.line:", "\tiny",
    "\tsta (@ptr),y", "\tdex", "\tbne @start.line", "\trts",
};

static const char *const ATARI_TEXT_DL[] = {
    "@start.text:", "\tjsr @start.blanks", "\tlda #0", "\tsta @r1", "\tlda #0xC0", "\tldx #23",
    "\tjsr @start.lms",
};

static const char *const ATARI_BITMAP_DL[] = {
    "@start.bitmap:", "\tjsr @start.blanks", "\tlda #0x10", "\tsta @r1", "\tlda #0xE0",
    "\tldx #101", "\tjsr @start.lms", "\tlda #0", "\tsta @r1", "\tlda #0xF0", "\tldx #89",
    "\tjsr @start.lms",
};

static const char *const ATARI_JVB[] = {
    "@start.jvb:", "\tiny", "\tlda #0x41", "\tsta (@ptr),y", "\tiny", "\tlda @ptr",
    "\tsta (@ptr),y", "\tiny", "\tlda @ptr+1", "\tsta (@ptr),y", "\trts",
};

/* each mode's (screen.z51's ATARI_MODE_): its display list's place and ANTIC's mode */
static const struct {
    uint16_t dl;
    uint8_t antic;
} ATARI_MODES[4] = {
    { 0xD800, 0x02 }, { 0xD9E0, 0x04 }, { 0xD820, 0x0F }, { 0xD900, 0x0E },
};

static bool atari_has_bitmap(Z51 *r)
{
    return z51_has_mode(r, 2) || z51_has_mode(r, 3);
}

static bool atari_has_text(Z51 *r)
{
    return z51_has_mode(r, 0) || z51_has_mode(r, 1);
}

static void device_atari(Z51 *r)
{
    z51_out_line(r, "\tcpu 6502");
}

static void start_atari(Z51 *r)
{
    char buf[96];
    out_lines(r, ATARI_START, CORE_ARRAY_COUNT(ATARI_START));
    for (int m = 0; m < 4; m++) {
        if (z51_has_mode(r, m)) {
            snprintf(buf, sizeof buf, "\tlda #0x%02X\n\tsta @ptr\n\tlda #0x%02X\n\tsta @ptr+1\n"
                                      "\tlda #0x%02X\n\tjsr @start.%s",
                     ATARI_MODES[m].dl & 0xFF, ATARI_MODES[m].dl >> 8, ATARI_MODES[m].antic,
                     m < 2 ? "text" : "bitmap");
            z51_out_text(r, buf);
        }
    }
    int start = z51_start_mode(r);
    snprintf(buf, sizeof buf, "\tlda #0x%02X\n\tsta 0xD402\n\tlda #0x%02X",
             ATARI_MODES[start].dl & 0xFF, ATARI_MODES[start].dl >> 8);
    z51_out_text(r, buf);
    out_lines(r, ATARI_END, CORE_ARRAY_COUNT(ATARI_END));
}

/* @nmi: ANTIC's NMI acknowledged (only the vertical blank's is on), the frame counted, the
 * interrupt fn; @irq; halt()'s @halt; the start-up's page clearing, the display lists' making */
/* With display list interrupts (screen.z51's atari_set_row_flags): NMIST's bit 7 a DLI's, %D
 * counted (the interrupt fn's), else the vertical blank's (%D 0 again, the frame counted) */
static const char *const ATARI_DLI[] = {
    "\tbit 0xD40F", "\tsta 0xD40F", "\tbpl @nmi.vbi", "\tinc %D",
};
static const char *const ATARI_VBI[] = {
    "@nmi.vbi:", "\tpha", "\tlda #0", "\tsta %D", "\tpla",
};

static void tail_atari(Z51 *r)
{
    const char *dli = lib_var(r, "atari_dli");
    if (dli) {
        z51_out_line(r, "@nmi:");
        for (size_t i = 0; i < CORE_ARRAY_COUNT(ATARI_DLI); i++) {
            template_line(r, ATARI_DLI[i], "D", &dli);
        }
        m6502_irq_end(r);
        for (size_t i = 0; i < CORE_ARRAY_COUNT(ATARI_VBI); i++) {
            template_line(r, ATARI_VBI[i], "D", &dli);
        }
    } else {
        z51_out_text(r, "@nmi:\n\tsta 0xD40F");
    }
    m6502_frame_end(r);
    z51_out_text(r, "@irq:\n\trti");
    out_lines(r, M6502_HALT, CORE_ARRAY_COUNT(M6502_HALT));
    out_lines(r, ATARI_CLEAR, CORE_ARRAY_COUNT(ATARI_CLEAR));
    out_lines(r, ATARI_DL, CORE_ARRAY_COUNT(ATARI_DL));
    if (atari_has_text(r)) {   /* (into @start.jvb, past the bitmap's) */
        out_lines(r, ATARI_TEXT_DL, CORE_ARRAY_COUNT(ATARI_TEXT_DL));
        if (atari_has_bitmap(r)) {
            z51_out_line(r, "\tjmp @start.jvb");
        }
    }
    if (atari_has_bitmap(r)) {
        out_lines(r, ATARI_BITMAP_DL, CORE_ARRAY_COUNT(ATARI_BITMAP_DL));
    }
    out_lines(r, ATARI_JVB, CORE_ARRAY_COUNT(ATARI_JVB));
}

/* The Game Boy's (D-154, an SM83). The boot ROM leaves the screen on and the interrupts off, A
 * the model: the stack at the work RAM's top (A kept on it for gb_model); the screen off in the
 * blank (it may only be turned off then); the variables' values copied and the others cleared;
 * with lib/gb's VRAM its HRAM bytes cleared (the shades and palettes are the program's: the boot
 * ROM's are left); with its sprites the DMA's routine copied to FF80h;
 * the screen on (the background, its tiles at 8800h-97FFh: tiles.z51's, the window's map at
 * 9C00h; the sprites with lib/gb's); the VBlank's interrupt on (halt() waits for it), @vblank its
 * handler or else the interrupt fn. */
static const char *const GB_BLANK[] = {
    "@start.blank:", "\tld a,(0xFF44)", "\tcp 144", "\tjr c,@start.blank",   /* LY */
    "\txor a", "\tld (0xFF40),a",                                           /* LCDC: off */
};
static const char *const GB_ZERO[] = {   /* (none, too) */
    "\tld hl,@zero", "\tld bc,@data.end-@zero", "@start.zero:", "\tld a,b", "\tor c",
    "\tjr z,@start.zeroed", "\tld (hl),0", "\tinc hl", "\tdec bc", "\tjr @start.zero",
    "@start.zeroed:",
};
static const char *const GB_HELD[] = {   /* (the family's lines: the SM83's made of them) */
    "\txor a", "\tld (%H),a", "\tld (%L),a",
};
static const char *const GB_ON[] = {   /* (after LCDC's value in A); IF cleared, IE: VBlank */
    "\tld (0xFF40),a", "\txor a", "\tld (0xFF0F),a", "\tinc a", "\tld (0xFFFF),a",
};

/* @vblank (with lib/gb's VRAM or sprites): what the program uses of the frame's work before the
 * interrupt fn; held while the library writes a byte of the VRAM (gb_vram_held: only noted in
 * gb_vblank_late, the library runs it from @vblank.now after the byte); then the sprites' copy
 * sent by the DMA routine the start-up put at FF80h */
static const uint8_t GB_DMA[] = {   /* (at FF80h: LDH (46h),A; LD A,40; DEC A; JR NZ; RET) */
    0xE0, 0x46, 0x3E, 0x28, 0x3D, 0x20, 0xFD, 0xC9,
};
static const char *const GB_DMA_COPY[] = {
    "\tld hl,@gb.dma", "\tld de,0xFF80", "\tld bc,8", "\tldir",
};

/* GB_HELD's and @vblank's: %H gb_vram_held, %L gb_vblank_late */
static const char GB_KEYS[] = "HL";

static bool gb_vblank(Z51 *r)
{
    return lib_var(r, "gb_vram_held") || lib_var(r, "gb_oam");
}

static void device_gb(Z51 *r)
{
    device_banks(r);
    z51_out_line(r, "\tcpu sm83");
}

static void start_gb(Z51 *r)
{
    char buf[32];
    const char *model = lib_var(r, "gb_model");
    snprintf(buf, sizeof buf, "\tld sp,0x%04X", (unsigned)r->profile->top);
    z51_out_line(r, buf);
    if (model) {
        z51_out_line(r, "\tpush af");
    }
    out_lines(r, GB_BLANK, CORE_ARRAY_COUNT(GB_BLANK));
    if (r->ram_init) {
        out_lines(r, SMS_COPY, CORE_ARRAY_COUNT(SMS_COPY));
    }
    out_lines(r, GB_ZERO, CORE_ARRAY_COUNT(GB_ZERO));
    if (lib_var(r, "gb_vram_held")) {
        const char *subs[2] = { lib_var(r, "gb_vram_held"), lib_var(r, "gb_vblank_late") };
        for (size_t i = 0; i < CORE_ARRAY_COUNT(GB_HELD); i++) {
            template_line(r, GB_HELD[i], GB_KEYS, subs);
        }
    }
    if (lib_var(r, "gb_oam")) {
        out_lines(r, GB_DMA_COPY, CORE_ARRAY_COUNT(GB_DMA_COPY));
    }
    if (model) {
        z51_out_line(r, "\tpop af");
        snprintf(buf, sizeof buf, "\tld (%s),a", model);
        z51_out_line(r, buf);
    }
    /* LCDC: on, the window's map 9C00h, the background (and the sprites, lib/gb's) */
    z51_out_line(r, lib_var(r, "gb_oam") ? "\tld a,0xC3" : "\tld a,0xC1");
    out_lines(r, GB_ON, CORE_ARRAY_COUNT(GB_ON));
}

static void tail_gb(Z51 *r)
{
    char buf[300];
    const char *oam = lib_var(r, "gb_oam");
    const char *subs[2] = { lib_var(r, "gb_vram_held"), lib_var(r, "gb_vblank_late") };
    bool held = subs[0] != NULL;
    if (oam) {
        out_bytes(r, "@gb.dma:", GB_DMA, sizeof GB_DMA);
    }
    if (!gb_vblank(r)) {
        return;
    }
    z51_out_line(r, "@vblank:");
    z51_out_line(r, "\tpush af");
    if (held) {
        template_line(r, "\tld a,(%H)\n\tor a\n\tjr nz,@vblank.later", GB_KEYS, subs);
    }
    z51_out_line(r, "@vblank.now:");
    if (oam) {
        snprintf(buf, sizeof buf, "\tld a,%s>>8\n\tcall 0xFF80", oam);   /* (GB_DMA) */
        z51_out_text(r, buf);
    }
    z51_out_line(r, "\tpop af");
    if (r->interrupt) {
        snprintf(buf, sizeof buf, "\tjp %s", r->interrupt->s->label);
        z51_out_line(r, buf);
    } else {
        z51_out_line(r, "\treti");
    }
    if (held) {
        template_line(r, "@vblank.later:\n\tld a,1\n\tld (%L),a\n\tpop af\n\treti", GB_KEYS,
                      subs);
    }
}

/* The cartridge's header (0100h-014Fh): the entry's jump to @start, the logo the boot ROM checks,
 * the title (the program's file's name), the Color's flag (80h: it runs on both), a cartridge
 * of 32 KB with no mapper nor RAM, or with banks an MBC5's (19h); the ROM's size and the
 * checksums the .gb's writer puts. */
static const uint8_t GB_LOGO[48] = {
    0xCE, 0xED, 0x66, 0x66, 0xCC, 0x0D, 0x00, 0x0B, 0x03, 0x73, 0x00, 0x83, 0x00, 0x0C, 0x00, 0x0D,
    0x00, 0x08, 0x11, 0x1F, 0x88, 0x89, 0x00, 0x0E, 0xDC, 0xCC, 0x6E, 0xE6, 0xDD, 0xDD, 0xD9, 0x99,
    0xBB, 0xBB, 0x67, 0x63, 0x6E, 0x0E, 0xEC, 0xCC, 0xDD, 0xDC, 0x99, 0x9F, 0xBB, 0xB9, 0x33, 0x3E,
};
enum { GB_TITLE = 11 };

static void gb_header(Z51 *r)
{
    uint8_t h[0x150 - 0x134] = { 0 };
    const char *path = r->files[r->units[0].file].path, *name = path;
    for (const char *p = path; *p; p++) {
        name = *p == '/' || *p == '\\' ? p + 1 : name;
    }
    for (size_t i = 0, k = 0; name[i] && name[i] != '.' && k < GB_TITLE; i++) {
        unsigned char c = (unsigned char)toupper((unsigned char)name[i]);
        if (isalnum(c) || c == ' ' || c == '-' || c == '_') {
            h[k++] = c == '_' ? ' ' : c;
        }
    }
    h[0x143 - 0x134] = 0x80;   /* (the rest 0: no RAM; 14Ah 1: not Japan's) */
    h[0x147 - 0x134] = r->banks ? 0x19 : 0x00;
    h[0x14A - 0x134] = 0x01;
    z51_out_line(r, "\torg 0x104");
    out_bytes(r, NULL, GB_LOGO, sizeof GB_LOGO);
    out_bytes(r, NULL, h, sizeof h);
}

/* The vectors: the VBlank's at 0040h (the interrupt fn's jump, or RETI), the entry at 0100h and
 * the header; the constants in the holes round them */
static void vectors_gb(Z51 *r)
{
    char buf[300];
    z51_out_line(r, "@code.end:");
    z51_out_line(r, "\torg 0");
    z51_hole(r, 0x40);
    z51_out_line(r, "\torg 0x40");
    const char *to = gb_vblank(r) ? "@vblank" : r->interrupt ? r->interrupt->s->label : NULL;
    if (to) {
        snprintf(buf, sizeof buf, "\tjp %s", to);
        z51_out_line(r, buf);
    } else {
        z51_out_line(r, "\treti");
    }
    z51_hole(r, 0x100 - (to ? 0x43 : 0x41));
    z51_out_line(r, "\torg 0x100");
    z51_out_line(r, "\tnop");
    z51_out_line(r, "\tjp @start");
    gb_header(r);
    snprintf(buf, sizeof buf, "\tassert $ == 0x150 && $ <= %d", (int)r->org);
    z51_out_line(r, buf);
    z51_out_line(r, "\torg @code.end");
}

/* by Z51Family */
static const Z51Startup STARTUP[] = {
    { device_spectrum, true, no_load, start_spectrum, no_load, tail_spectrum, no_load,
      no_vectors, "interrupt table" },
    { device_banks, false, load_cpc, start_cpc, loads_cpc, tail_cpc, no_load, no_vectors,
      "interrupt handler" },
    { device_banks, true, no_load, start_msx, no_load, tail_msx, no_load, no_vectors,
      "interrupt table" },
    { device_banks, false, no_load, start_sms, no_load, tail_sms, vars_sms, vectors_sms,
      "start-up" },
    { device_banks, false, no_load, start_sms, no_load, tail_sms, vars_sms, vectors_sms,
      "start-up" },
    { device_banks, false, no_load, start_sg, no_load, tail_sg, vars_sms, vectors_sms,
      "start-up" },
    { device_banks, false, no_load, start_coleco, no_load, tail_coleco, vars_coleco,
      vectors_coleco, "start-up" },
    { device_nes, false, no_load, start_nes, no_load, tail_nes, no_vars, vectors_nes,
      "start-up" },
    { device_c64, false, no_load, start_c64, no_load, tail_c64, no_vars, no_vectors,
      "start-up" },
    { device_snes, false, no_load, start_snes, no_load, tail_snes, no_vars, vectors_snes,
      "start-up" },
    { device_zx81, false, no_load, start_zx81, no_load, tail_zx81, no_vars, no_vectors,
      "start-up and display file", &ZX81_LINES },
    { device_atari, false, no_load, start_atari, no_load, tail_atari, no_vars, no_vectors,
      "start-up" },
    { device_gb, false, no_load, start_gb, no_load, tail_gb, no_vars, vectors_gb,
      "start-up" },
};
CORE_STATIC_ASSERT(CORE_ARRAY_COUNT(STARTUP) == Z51_FAMILY_COUNT, startup_by_family);

const Z51Startup *z51_startup(const Z51 *r)
{
    return &STARTUP[r->profile->family];
}
