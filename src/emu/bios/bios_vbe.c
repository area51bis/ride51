/*
 * emu/bios/bios_vbe.c - VBE 2.0 (INT 10h AH=4Fh) of the SVGA's BIOS: our
 * own (D-005) for the S3 Trio64 (D-058 step 3).
 *
 * Modes (VESA's numbers, those that fit in the card's 4 MB): 100h 640x400,
 * 101h 640x480, 103h 800x600, 105h 1024x768, 107h 1280x1024 in 256
 * colors; 102h 800x600, 104h 1024x768, 106h 1280x1024 in 16 (planar);
 * 10Dh-10Fh 320x200, 110h-112h 640x480, 113h-115h 800x600, 116h-118h
 * 1024x768, 119h-11Bh 1280x1024 in 15, 16 and 32 bits (the "24-bit"
 * numbers are 32 bits a pixel, as S3's BIOS gives them: the Trio64 has no
 * packed 24-bit pixels); text 108h 80x60, 109h 132x25, 10Ah 132x43, 10Bh
 * 132x50, 10Ch 132x60 (8-dot characters at B8000h, the 8x16 font in 25
 * rows, else the 8x8; the BIOS's text functions work in them). A mode is
 * set from VESA's standard timings (60 Hz; 70 Hz for 400 lines; 132
 * columns at 40.28 MHz in the VGA's line rate): the CRTC with S3's overflow bits, the
 * clock synthesizer, the enhanced mapping, the pixel format; the 256-color
 * modes get mode 13h's palette, the planar ones the EGA's colors. The
 * window (A0000h, 64 KB, readable and writable, granularity 64 KB) moves
 * by bank; the linear frame buffer (all 4 MB, at pc_machine_lfb_address)
 * is on when the mode is set with bit 14.
 *
 * Functions: 00h (with "VBE2", the 512-byte block, its strings in the
 * OEM data), 01h, 02h (bit 14 linear, bit 15 keep memory; standard modes
 * too), 03h, 05h (and the window function called far: ModeInfo's
 * WinFuncPtr), 06h, 07h (in text: characters across, scan lines down,
 * with the preset row scan and the pel panning), 08h (the DAC stays 6
 * bits), 09h. Not supported (AX=014Fh): 04h (save and restore state), 0Ah
 * (the protected-mode interface), 0Bh and on; the BIOS draws nothing in
 * VBE's pictures (no teletype); 4F07h's start in a picture rounds down to
 * 4 bytes (no pel panning). The data area's mode is S3's number: the VBE
 * number less 98h (68h for 100h), as DOSBox's S3 gives it.
 */
#include "emu/bios/bios_internal.h"

#include <string.h>

/* VESA's standard timings: dots, the clock in Hz, sync polarities as
 * the misc register's bits 6-7. The 320x200 modes are 640x400's with the
 * dot clock halved and each line scanned twice. */
typedef struct Timing {
    uint16_t width, height;
    uint32_t clock;
    uint16_t h_total, h_sync, h_sync_end;
    uint16_t v_total, v_sync, v_sync_end;
    uint8_t  polarity;
    bool     halve;   /* 320x200: half the dot clock, double scan */
} Timing;

enum { T320, T400, T480, T600, T768, T1024, T132_350, T132_400, T132_480 };

static const Timing TIMINGS[] = {
    { 320, 200, 25175000, 400, 328, 376, 449, 412, 414, 0x40, true },
    { 640, 400, 25175000, 800, 656, 752, 449, 412, 414, 0x40, false },
    { 640, 480, 25175000, 800, 656, 752, 525, 490, 492, 0xC0, false },
    { 800, 600, 40000000, 1056, 840, 968, 628, 601, 605, 0x00, false },
    { 1024, 768, 65000000, 1344, 1048, 1184, 806, 771, 777, 0xC0, false },
    { 1280, 1024, 108000000, 1688, 1328, 1440, 1066, 1025, 1028, 0x00, false },
    /* 132 columns: 640x350's, 640x400's and 640x480's lines at 31.47 kHz */
    { 1056, 350, 40280000, 1280, 1088, 1240, 449, 387, 389, 0x80, false },
    { 1056, 400, 40280000, 1280, 1088, 1240, 449, 412, 414, 0x40, false },
    { 1056, 480, 40280000, 1280, 1088, 1240, 525, 490, 492, 0xC0, false },
};

typedef struct VbeMode {
    uint16_t number;
    uint8_t  timing;
    uint8_t  bits;     /* 4 (planar), 8, 15, 16, 32; 0 in text */
    uint8_t  char_height;   /* text: the font's lines */
} VbeMode;

static const VbeMode MODES[] = {
    { 0x100, T400, 8 },   { 0x101, T480, 8 },   { 0x102, T600, 4 },   { 0x103, T600, 8 },
    { 0x104, T768, 4 },   { 0x105, T768, 8 },   { 0x106, T1024, 4 },  { 0x107, T1024, 8 },
    { 0x10D, T320, 15 },  { 0x10E, T320, 16 },  { 0x10F, T320, 32 },  { 0x110, T480, 15 },
    { 0x111, T480, 16 },  { 0x112, T480, 32 },  { 0x113, T600, 15 },  { 0x114, T600, 16 },
    { 0x115, T600, 32 },  { 0x116, T768, 15 },  { 0x117, T768, 16 },  { 0x118, T768, 32 },
    { 0x119, T1024, 15 }, { 0x11A, T1024, 16 }, { 0x11B, T1024, 32 },
    { 0x108, T480, 0, 8 },     { 0x109, T132_400, 0, 16 }, { 0x10A, T132_350, 0, 8 },
    { 0x10B, T132_400, 0, 8 }, { 0x10C, T132_480, 0, 8 },
};

#define VBE_OK     0x004Fu
#define VBE_FAILED 0x014Fu
#define MODE_LINEAR 0x4000u
#define MODE_KEEP   0x8000u

/* The strings of 4F00h, NUL-terminated one after the other in the ROM. */
static const char *const STRINGS[] = {
    "RIDE51 SVGA BIOS (S3 Trio64 compatible)", "RIDE51", "SVGA (S3 Trio64 compatible)", "1.0",
};

static const VbeMode *find(unsigned number)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(MODES); i++) {
        if (MODES[i].number == (number & 0x1FF)) {
            return &MODES[i];
        }
    }
    return NULL;
}

static bool is_text(const VbeMode *vm)
{
    return vm->bits == 0;
}

/* A text mode's columns and rows. */
static unsigned columns_of(const VbeMode *vm)
{
    return TIMINGS[vm->timing].width / 8;
}

static unsigned rows_of(const VbeMode *vm)
{
    return TIMINGS[vm->timing].height / vm->char_height;
}

/* Bytes a scan line takes (a plane's in the planar modes, a character
 * row's in text) and the memory a mode takes. */
static unsigned pitch_of(const VbeMode *vm)
{
    unsigned width = TIMINGS[vm->timing].width;
    if (is_text(vm)) {
        return columns_of(vm) * 2;
    }
    return vm->bits == 4 ? width / 8 : width * ((vm->bits + 7) / 8);
}

static uint32_t memory_of(const VbeMode *vm)
{
    uint32_t bytes;
    if (is_text(vm)) {
        return pitch_of(vm) * rows_of(vm);
    }
    bytes = pitch_of(vm) * TIMINGS[vm->timing].height;
    return vm->bits == 4 ? bytes * 4 : bytes;
}

static bool fits(const VbeMode *vm)
{
    return memory_of(vm) <= PC_S3_VRAM_SIZE;
}

/* ---- The ROM ------------------------------------------------------------------- */

void bios_vbe_rom(uint8_t *rom)
{
    static const uint8_t WINDOW[] = {   /* trap; retf */
        0x0F, 0x3F, (uint8_t)BIOS_TRAP_VBE_WINDOW, (uint8_t)(BIOS_TRAP_VBE_WINDOW >> 8), 0xCB
    };
    unsigned at = 0, i;
    size_t k;
    for (k = 0; k < CORE_ARRAY_COUNT(MODES); k++) {
        if (fits(&MODES[k])) {
            rom[BIOS_VBE_MODES + at++] = (uint8_t)MODES[k].number;
            rom[BIOS_VBE_MODES + at++] = (uint8_t)(MODES[k].number >> 8);
        }
    }
    rom[BIOS_VBE_MODES + at] = 0xFF;
    rom[BIOS_VBE_MODES + at + 1] = 0xFF;
    for (at = BIOS_VBE_STRINGS, i = 0; i < CORE_ARRAY_COUNT(STRINGS); i++) {
        size_t n = strlen(STRINGS[i]) + 1;
        memcpy(rom + at, STRINGS[i], n);
        at += (unsigned)n;
    }
    memcpy(rom + BIOS_VBE_WINDOW, WINDOW, sizeof(WINDOW));
}

/* ROM offset of string `index`. */
static unsigned string_at(unsigned index)
{
    unsigned at = BIOS_VBE_STRINGS, i;
    for (i = 0; i < index; i++) {
        at += (unsigned)strlen(STRINGS[i]) + 1;
    }
    return at;
}

/* ---- The S3's registers ---------------------------------------------------------- */

static void crtc(Bios *b, unsigned index, unsigned value)
{
    bios_out(b, 0x3D4, (uint8_t)index);
    bios_out(b, 0x3D5, (uint8_t)value);
}

static uint8_t crtc_get(Bios *b, unsigned index)
{
    bios_out(b, 0x3D4, (uint8_t)index);
    return bios_in(b, 0x3D5);
}

static void seq(Bios *b, unsigned index, unsigned value)
{
    bios_out(b, 0x3C4, (uint8_t)index);
    bios_out(b, 0x3C5, (uint8_t)value);
}

static void unlock(Bios *b)
{
    crtc(b, 0x38, 0x48);
    crtc(b, 0x39, 0xA5);
    seq(b, 0x08, 0x06);
}

/* The synthesizer's M, N and R nearest `hz`, with its oscillator within
 * 135-270 MHz: 14.31818 MHz x (M + 2) / ((N + 2) x 2^R). */
static void set_clock(Bios *b, uint32_t hz)
{
    uint64_t best = UINT64_MAX;
    unsigned m, n, r, best_m = 0, best_n = 0, best_r = 0;
    for (r = 0; r < 4; r++) {
        for (n = 1; n < 32; n++) {
            for (m = 1; m < 128; m++) {
                uint64_t vco = 14318180ull * (m + 2) / (n + 2);
                uint64_t out = vco >> r, error = out > hz ? out - hz : hz - out;
                if (vco >= 135000000u && vco <= 270000000u && error < best) {
                    best = error;
                    best_m = m;
                    best_n = n;
                    best_r = r;
                }
            }
        }
    }
    seq(b, 0x12, best_n | best_r << 5);
    seq(b, 0x13, best_m);
}

/* The CRTC from a timing, in characters of 8 dots and in scan lines
 * (doubled for 320x200), with S3's bits above the VGA's. */
static void set_timing(Bios *b, const Timing *t, unsigned offset)
{
    unsigned scan = t->halve ? 2 : 1;
    unsigned ht = t->h_total / 8 - 5, hd = t->width / 8 - 1, hs = t->h_sync / 8;
    unsigned he = t->h_sync_end / 8, hbs = t->width / 8, hbe = t->h_total / 8 - 1;
    unsigned vt = t->v_total - 2, vd = t->height * scan - 1, vs = t->v_sync;
    unsigned vbs = t->height * scan, vbe = t->v_total - 1, lc = 0x7FF;
    crtc(b, 0x11, 0x00);   /* unprotect */
    crtc(b, 0x00, ht);
    crtc(b, 0x01, hd);
    crtc(b, 0x02, hbs);
    crtc(b, 0x03, 0x80 | (hbe & 0x1F));
    crtc(b, 0x04, hs);
    crtc(b, 0x05, (hbe & 0x20) << 2 | (he & 0x1F));
    crtc(b, 0x06, vt);
    crtc(b, 0x07, ((vt >> 8) & 1) | ((vd >> 8) & 1) << 1 | ((vs >> 8) & 1) << 2 |
                      ((vbs >> 8) & 1) << 3 | ((lc >> 8) & 1) << 4 | ((vt >> 9) & 1) << 5 |
                      ((vd >> 9) & 1) << 6 | ((vs >> 9) & 1) << 7);
    crtc(b, 0x08, 0x00);
    crtc(b, 0x09, (t->halve ? 0x80 : 0) | ((lc >> 9) & 1) << 6 | ((vbs >> 9) & 1) << 5);
    crtc(b, 0x0A, 0x20);   /* no cursor */
    crtc(b, 0x0C, 0x00);
    crtc(b, 0x0D, 0x00);
    crtc(b, 0x10, vs);
    crtc(b, 0x12, vd);
    crtc(b, 0x13, offset);
    crtc(b, 0x14, 0x00);
    crtc(b, 0x15, vbs);
    crtc(b, 0x16, vbe);
    crtc(b, 0x17, 0xE3);   /* byte mode */
    crtc(b, 0x18, lc);
    crtc(b, 0x51, ((offset >> 8) & 3) << 4);
    crtc(b, 0x5D, ((ht >> 8) & 1) | ((hd >> 8) & 1) << 1 | ((hbs >> 8) & 1) << 2 |
                      ((hs >> 8) & 1) << 4);
    crtc(b, 0x5E, ((vt >> 10) & 1) | ((vd >> 10) & 1) << 1 | ((vbs >> 10) & 1) << 2 |
                      ((vs >> 10) & 1) << 4 | ((lc >> 10) & 1) << 6);
    crtc(b, 0x11, (t->v_sync_end & 0x0F) | 0x20);   /* and protect again */
}

/* The pixel format of CR67h's bits 4-7 by bits a pixel. */
static unsigned pixel_format(unsigned bits)
{
    switch (bits) {
    case 15: return 0x30;
    case 16: return 0x50;
    case 32: return 0xD0;
    default: return 0x00;
    }
}

/* The attribute controller: the palette's 16 entries, then 10h-14h. */
static void set_attributes(Bios *b, const uint8_t palette[16], unsigned mode_control)
{
    unsigned i;
    (void)bios_in(b, 0x3DA);
    for (i = 0; i < 16; i++) {
        bios_out(b, 0x3C0, (uint8_t)i);
        bios_out(b, 0x3C0, palette[i]);
    }
    bios_out(b, 0x3C0, 0x10);
    bios_out(b, 0x3C0, (uint8_t)mode_control);
    bios_out(b, 0x3C0, 0x11);
    bios_out(b, 0x3C0, 0x00);
    bios_out(b, 0x3C0, 0x12);
    bios_out(b, 0x3C0, 0x0F);
    bios_out(b, 0x3C0, 0x13);
    bios_out(b, 0x3C0, 0x00);
    bios_out(b, 0x3C0, 0x14);
    bios_out(b, 0x3C0, 0x00);
    bios_out(b, 0x3C0, 0x20);
}

static void set_graphics_controller(Bios *b, const uint8_t gc[9])
{
    unsigned i;
    for (i = 0; i < 9; i++) {
        bios_out(b, 0x3CE, (uint8_t)i);
        bios_out(b, 0x3CF, gc[i]);
    }
}

/* The sequencer, the clock and the CRTC for `vm`'s timing; S3's mapping
 * and pixel format by the mode's kind. */
static void set_card(Bios *b, const VbeMode *vm, bool linear)
{
    const Timing *t = &TIMINGS[vm->timing];
    bool planar = vm->bits == 4, text = is_text(vm);
    uint32_t lfb = pc_machine_lfb_address(b->m);
    unlock(b);
    seq(b, 0x00, 0x01);   /* synchronous reset */
    seq(b, 0x01, 0x01 | (t->halve ? 0x08 : 0));
    seq(b, 0x02, text ? 0x03 : 0x0F);
    seq(b, 0x03, 0x00);
    seq(b, 0x04, text ? 0x02 : planar ? 0x06 : 0x0E);
    bios_out(b, 0x3C2, (uint8_t)(t->polarity | 0x2F));   /* color, the synthesizer */
    set_clock(b, t->clock);
    seq(b, 0x00, 0x03);
    crtc(b, 0x31, text ? 0x00 : 0x0D);   /* the bank, the enhanced mapping */
    crtc(b, 0x32, 0x00);
    crtc(b, 0x35, 0x00);
    crtc(b, 0x3A, planar || text ? 0x05 : 0x15);
    crtc(b, 0x43, 0x00);
    crtc(b, 0x67, pixel_format(vm->bits));
    crtc(b, 0x69, 0x00);
    crtc(b, 0x6A, 0x00);
    crtc(b, 0x59, lfb >> 24);
    crtc(b, 0x5A, (lfb >> 16) & 0xFF);
    crtc(b, 0x58, linear ? 0x13 : 0x03);   /* 4 MB window, on when asked */
    set_timing(b, t, text ? columns_of(vm) / 2 : pitch_of(vm) / (planar ? 2 : 8));
    if (text) {
        crtc(b, 0x09, (crtc_get(b, 0x09) & 0xE0) | (vm->char_height - 1u));
        crtc(b, 0x14, 0x1F);
        crtc(b, 0x17, 0xA3);   /* word mode */
    }
}

/* Programs the card for `vm` and the data area for it. */
static void set_vbe_mode(Bios *b, const VbeMode *vm, unsigned request)
{
    static const uint8_t PACKED[16] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
    static const uint8_t EGA[16] = { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x14, 0x07,
                                     0x38, 0x39, 0x3A, 0x3B, 0x3C, 0x3D, 0x3E, 0x3F };
    static const uint8_t GC_PACKED[9] = { 0, 0, 0, 0, 0, 0x40, 0x05, 0x0F, 0xFF };
    static const uint8_t GC_PLANES[9] = { 0, 0, 0, 0, 0, 0x00, 0x05, 0x0F, 0xFF };
    static const uint8_t GC_TEXT[9] = { 0, 0, 0, 0, 0, 0x10, 0x0E, 0x00, 0xFF };
    const Timing *t = &TIMINGS[vm->timing];
    bool planar = vm->bits == 4, linear = (request & MODE_LINEAR) != 0;
    set_card(b, vm, linear);
    b->vbe_mode = (uint16_t)(vm->number | (linear ? MODE_LINEAR : 0));
    b->vbe_x = b->vbe_y = 0;
    bios_set_bda8(b, BDA_VIDEO_MODE, (uint8_t)(vm->number - 0x98));   /* S3's: 100h is 68h */
    if (is_text(vm)) {
        set_attributes(b, EGA, 0x08);
        set_graphics_controller(b, GC_TEXT);
        bios_video_load_dac(b, DAC_EGA);
        bios_video_text_mode(b, columns_of(vm), rows_of(vm), vm->char_height,
                             (request & MODE_KEEP) != 0);
        return;
    }
    set_attributes(b, planar ? EGA : PACKED, planar ? 0x01 : 0x41);
    set_graphics_controller(b, planar ? GC_PLANES : GC_PACKED);
    if (vm->bits == 8) {
        bios_gfx_load_dac256(b);
    } else if (planar) {
        bios_video_load_dac(b, DAC_EGA);
    }
    if (!(request & MODE_KEEP)) {
        pc_vga_clear(&b->m->vga, memory_of(vm));
    }
    bios_set_bda16(b, BDA_COLUMNS, t->width / 8);
    bios_set_bda8(b, BDA_ROWS, (uint8_t)(t->height / 16 - 1));
    bios_set_bda16(b, BDA_CHAR_HEIGHT, 16);
    bios_set_bda16(b, BDA_PAGE_START, 0);
    bios_set_bda8(b, BDA_ACTIVE_PAGE, 0);
}

void bios_vbe_leave(Bios *b)
{
    static const uint8_t VGA[][2] = {   /* back to the VGA: S3's extensions off */
        { 0x31, 0x00 }, { 0x35, 0x00 }, { 0x3A, 0x05 }, { 0x43, 0x00 }, { 0x51, 0x00 },
        { 0x58, 0x00 }, { 0x5D, 0x00 }, { 0x5E, 0x00 }, { 0x67, 0x00 }, { 0x69, 0x00 },
        { 0x6A, 0x00 },
    };
    size_t i;
    b->vbe_mode = 0;
    if (b->m->video != PC_VIDEO_SVGA) {
        return;
    }
    unlock(b);
    for (i = 0; i < CORE_ARRAY_COUNT(VGA); i++) {
        crtc(b, VGA[i][0], VGA[i][1]);
    }
}

/* ---- The functions ------------------------------------------------------------------ */

static uint32_t es_di(const X86State *s)
{
    return bios_linear(s->seg[X86_ES].selector, bios_r16(s, X86_EDI));
}

static void put8(Bios *b, uint32_t at, unsigned value)
{
    x86_cpu_poke8(b->cpu, at, (uint8_t)value);
}

static void put16(Bios *b, uint32_t at, unsigned value)
{
    x86_cpu_poke16(b->cpu, at, (uint16_t)value);
}

static void put32(Bios *b, uint32_t at, uint32_t value)
{
    put16(b, at, value & 0xFFFF);
    put16(b, at + 2, value >> 16);
}

static void zero(Bios *b, uint32_t at, unsigned count)
{
    unsigned i;
    for (i = 0; i < count; i++) {
        put8(b, at + i, 0);
    }
}

/* 4F00h: the controller's information. */
static unsigned info(Bios *b, X86State *s)
{
    uint32_t at = es_di(s);
    bool vbe2 = x86_cpu_peek32(b->cpu, at) == 0x32454256u;   /* "VBE2" */
    unsigned i;
    zero(b, at, vbe2 ? 512 : 256);
    put32(b, at, 0x41534556u);   /* "VESA" */
    put16(b, at + 4, 0x0200);
    put32(b, at + 6, (uint32_t)BIOS_SEG << 16 | string_at(0));
    put32(b, at + 10, 0);        /* the DAC is 6 bits, the controller VGA */
    put32(b, at + 14, (uint32_t)BIOS_SEG << 16 | BIOS_VBE_MODES);
    put16(b, at + 18, PC_S3_VRAM_SIZE >> 16);
    put16(b, at + 20, 0x0100);   /* OEM software revision */
    for (i = 1; i < 4; i++) {
        put32(b, at + 18 + i * 4, (uint32_t)BIOS_SEG << 16 | string_at(i));
    }
    if (vbe2) {   /* the strings in the OEM data, where protected-mode callers reach them */
        uint32_t data = at + 256;
        for (i = 0; i < CORE_ARRAY_COUNT(STRINGS); i++) {
            size_t n = strlen(STRINGS[i]) + 1, k;
            uint32_t ptr = (uint32_t)s->seg[X86_ES].selector << 16 |
                           ((bios_r16(s, X86_EDI) + (data - at)) & 0xFFFF);
            put32(b, i == 0 ? at + 6 : at + 18 + i * 4, ptr);
            for (k = 0; k < n; k++) {
                put8(b, data + (uint32_t)k, (uint8_t)STRINGS[i][k]);
            }
            data += (uint32_t)n;
        }
    }
    return VBE_OK;
}

/* Masks of the direct colors: sizes and positions of red, green, blue
 * and reserved. */
static void color_masks(Bios *b, uint32_t at, unsigned bits)
{
    static const uint8_t MASKS[3][8] = {
        { 5, 10, 5, 5, 5, 0, 1, 15 }, { 5, 11, 6, 5, 5, 0, 0, 0 }, { 8, 16, 8, 8, 8, 0, 8, 24 },
    };
    unsigned which = bits == 15 ? 0 : bits == 16 ? 1 : 2, i;
    for (i = 0; i < 8; i++) {
        put8(b, at + 31 + i, MASKS[which][i]);
    }
}

/* 4F01h's block of a text mode: in characters, the window at B8000h's
 * 32 KB, the BIOS's output. */
static void text_info(Bios *b, uint32_t at, const VbeMode *vm)
{
    unsigned pages = 0x8000u / memory_of(vm);
    put16(b, at, 0x000F);   /* supported, extra information, BIOS output, color; text */
    put8(b, at + 2, 0x07);
    put16(b, at + 4, 32);
    put16(b, at + 6, 32);
    put16(b, at + 8, 0xB800);
    put32(b, at + 12, (uint32_t)BIOS_SEG << 16 | BIOS_VBE_WINDOW);
    put16(b, at + 16, pitch_of(vm));
    put16(b, at + 18, columns_of(vm));
    put16(b, at + 20, rows_of(vm));
    put8(b, at + 22, 8);
    put8(b, at + 23, vm->char_height);
    put8(b, at + 24, 4);
    put8(b, at + 25, 4);
    put8(b, at + 26, 1);
    put8(b, at + 27, 0);    /* text */
    put8(b, at + 29, pages - 1);
    put8(b, at + 30, 1);
}

/* 4F01h: a mode's information. */
static unsigned mode_info(Bios *b, X86State *s)
{
    const VbeMode *vm = find(bios_r16(s, X86_ECX));
    const Timing *t;
    uint32_t at = es_di(s);
    bool planar;
    unsigned pages;
    if (vm == NULL || !fits(vm)) {
        return VBE_FAILED;
    }
    zero(b, at, 256);
    if (is_text(vm)) {
        text_info(b, at, vm);
        return VBE_OK;
    }
    t = &TIMINGS[vm->timing];
    planar = vm->bits == 4;
    pages = PC_S3_VRAM_SIZE / memory_of(vm);
    put16(b, at, planar ? 0x001B : 0x009B);   /* supported, color, graphics; linear */
    put8(b, at + 2, 0x07);                    /* window A: there, readable, writable */
    put16(b, at + 4, 64);
    put16(b, at + 6, 64);
    put16(b, at + 8, 0xA000);
    put32(b, at + 12, (uint32_t)BIOS_SEG << 16 | BIOS_VBE_WINDOW);
    put16(b, at + 16, pitch_of(vm));
    put16(b, at + 18, t->width);
    put16(b, at + 20, t->height);
    put8(b, at + 22, 8);
    put8(b, at + 23, 16);
    put8(b, at + 24, planar ? 4 : 1);
    put8(b, at + 25, vm->bits);
    put8(b, at + 26, 1);
    put8(b, at + 27, planar ? 3 : vm->bits == 8 ? 4 : 6);   /* planar, packed, direct */
    put8(b, at + 29, pages > 256 ? 255 : pages - 1);
    put8(b, at + 30, 1);
    if (vm->bits > 8) {
        color_masks(b, at, vm->bits);
    }
    if (!planar) {
        put32(b, at + 40, pc_machine_lfb_address(b->m));
    }
    return VBE_OK;
}

/* 4F02h: a VBE mode, or a standard one through AH=00h. */
static unsigned set_mode(Bios *b, X86State *s)
{
    unsigned request = bios_r16(s, X86_EBX);
    const VbeMode *vm;
    if ((request & 0x1FF) < 0x100) {
        X86State standard = *s;
        bios_set_r16(&standard, X86_EAX, (request & 0x7F) | (request & MODE_KEEP ? 0x80 : 0));
        bios_int10(b, &standard, false);
        return bios_bda8(b, BDA_VIDEO_MODE) == (request & 0x7F) ? VBE_OK : VBE_FAILED;
    }
    vm = find(request);
    if (vm == NULL || !fits(vm) || ((request & MODE_LINEAR) && (vm->bits == 4 || is_text(vm)))) {
        return VBE_FAILED;
    }
    set_vbe_mode(b, vm, request);
    return VBE_OK;
}

/* 4F05h: BH=0 moves window A (BL=0) to bank DX, BH=1 tells where it is. */
static unsigned window(Bios *b, X86State *s)
{
    if (bios_r8(s, X86_BL) != 0 || bios_r8(s, X86_BH) > 1) {
        return VBE_FAILED;
    }
    unlock(b);
    if (bios_r8(s, X86_BH) == 0) {
        crtc(b, 0x6A, bios_r16(s, X86_EDX) & 0x7F);
    } else {
        bios_set_r16(s, X86_EDX, crtc_get(b, 0x6A) & 0x7F);
    }
    return VBE_OK;
}

/* The current VBE mode, or NULL. */
static const VbeMode *current(const Bios *b)
{
    return b->vbe_mode != 0 ? find(b->vbe_mode) : NULL;
}

unsigned bios_vbe_kind(const Bios *b)
{
    const VbeMode *vm = current(b);
    return vm != NULL && is_text(vm) ? BIOS_TEXT : BIOS_VBE;
}

/* The line offset register's unit in bytes: a doubleword of text (two
 * characters in word mode), 2 bytes of a plane, 8 bytes of packed pixels. */
static unsigned offset_unit(const VbeMode *vm)
{
    return is_text(vm) ? 4u : vm->bits == 4 ? 2u : 8u;
}

/* Bytes of `count` units across (characters, pixels) and back. */
static unsigned bytes_across(const VbeMode *vm, unsigned count)
{
    if (is_text(vm)) {
        return count * 2;
    }
    return vm->bits == 4 ? (count + 7) / 8 : count * ((vm->bits + 7u) / 8u);
}

static unsigned units_across(const VbeMode *vm, unsigned bytes)
{
    if (is_text(vm)) {
        return bytes / 2;
    }
    return vm->bits == 4 ? bytes * 8 : bytes / ((vm->bits + 7u) / 8u);
}

/* Scan lines that fit with `pitch` bytes a line: in text the rows the 32 KB
 * at B8000h hold, in their characters' lines. */
static unsigned lines_in(const VbeMode *vm, unsigned pitch)
{
    if (is_text(vm)) {
        return 0x8000u / pitch * vm->char_height;
    }
    return (vm->bits == 4 ? PC_S3_VRAM_SIZE / 4 : PC_S3_VRAM_SIZE) / pitch;
}

/* Bytes a scan line (a row in text) has now (the line offset register). */
static unsigned current_pitch(Bios *b, const VbeMode *vm)
{
    unsigned offset = crtc_get(b, 0x13) | ((crtc_get(b, 0x51) >> 4) & 3u) << 8;
    return offset * offset_unit(vm);
}

/* 4F06h: the logical scan line, set in pixels (characters in text; BL=0)
 * or bytes (2), read (1), or its maximum (3). */
static unsigned scan_line(Bios *b, X86State *s)
{
    const VbeMode *vm = current(b);
    unsigned pitch, unit;
    if (vm == NULL) {
        return VBE_FAILED;
    }
    unit = offset_unit(vm);
    switch (bios_r8(s, X86_BL)) {
    case 0x00: case 0x02:
        pitch = bios_r16(s, X86_ECX);
        if (bios_r8(s, X86_BL) == 0x00) {
            pitch = bytes_across(vm, pitch);
        }
        pitch = (pitch + unit - 1) / unit;
        if (pitch > 0x3FF || pitch * unit < pitch_of(vm)) {
            return VBE_FAILED;
        }
        unlock(b);
        crtc(b, 0x13, pitch & 0xFF);
        crtc(b, 0x51, (crtc_get(b, 0x51) & 0xCF) | ((pitch >> 8) & 3) << 4);
        break;
    case 0x01:
        break;
    case 0x03:
        pitch = 0x3FF * unit;
        bios_set_r16(s, X86_EBX, pitch);
        bios_set_r16(s, X86_ECX, units_across(vm, pitch));
        return VBE_OK;
    default:
        return VBE_FAILED;
    }
    pitch = current_pitch(b, vm);
    bios_set_r16(s, X86_EBX, pitch);
    bios_set_r16(s, X86_ECX, units_across(vm, pitch));
    bios_set_r16(s, X86_EDX, lines_in(vm, pitch));
    return VBE_OK;
}

/* The display start in a text mode at dot x, scan line y: the character
 * row and column, then the preset row scan (CRTC 08h) and the pel panning
 * (attribute 13h) for the rest. */
static void text_start(Bios *b, const VbeMode *vm, unsigned x, unsigned y)
{
    unsigned start = y / vm->char_height * (current_pitch(b, vm) / 2) + x / 8;
    crtc(b, 0x0C, (start >> 8) & 0xFF);
    crtc(b, 0x0D, start & 0xFF);
    crtc(b, 0x08, y % vm->char_height);
    (void)bios_in(b, 0x3DA);
    bios_out(b, 0x3C0, 0x33);   /* 13h, the display on */
    bios_out(b, 0x3C0, (uint8_t)(x % 8));
}

/* 4F07h: the display start at pixel CX of line DX (BL=00h, 80h: in the
 * retrace), or where it is (01h). */
static unsigned display_start(Bios *b, X86State *s)
{
    const VbeMode *vm = current(b);
    uint32_t bytes, start;
    if (vm == NULL) {
        return VBE_FAILED;
    }
    if (bios_r8(s, X86_BL) == 0x01) {
        bios_set_r16(s, X86_EBX, 0);
        bios_set_r16(s, X86_ECX, b->vbe_x);
        bios_set_r16(s, X86_EDX, b->vbe_y);
        return VBE_OK;
    }
    if ((bios_r8(s, X86_BL) & 0x7F) != 0) {
        return VBE_FAILED;
    }
    b->vbe_x = (uint16_t)bios_r16(s, X86_ECX);
    b->vbe_y = (uint16_t)bios_r16(s, X86_EDX);
    unlock(b);
    if (is_text(vm)) {
        text_start(b, vm, b->vbe_x, b->vbe_y);
        return VBE_OK;
    }
    bytes = (uint32_t)b->vbe_y * current_pitch(b, vm) +
            (vm->bits == 4 ? b->vbe_x / 8u : bytes_across(vm, b->vbe_x));
    start = vm->bits == 4 ? bytes : bytes / 4;   /* bytes of a plane, or doublewords */
    crtc(b, 0x0C, (start >> 8) & 0xFF);
    crtc(b, 0x0D, start & 0xFF);
    crtc(b, 0x69, (start >> 16) & 0x1F);
    return VBE_OK;
}

/* 4F08h: the DAC stays 6 bits wide. */
static unsigned dac_width(Bios *b, X86State *s)
{
    CORE_UNUSED(b);
    if (bios_r8(s, X86_BL) > 1) {
        return VBE_FAILED;
    }
    bios_set_r8(s, X86_BH, 6);
    return VBE_OK;
}

/* 4F09h: CX entries from DX, as blue, green, red and a pad byte at ES:DI;
 * set (BL=00h, 80h) or read (01h). */
static unsigned palette(Bios *b, X86State *s)
{
    unsigned first = bios_r16(s, X86_EDX), count = bios_r16(s, X86_ECX), i;
    uint32_t at = es_di(s);
    unsigned bl = bios_r8(s, X86_BL);
    if ((bl & 0x7F) > 1 || first + count > 256) {
        return VBE_FAILED;
    }
    if (bl == 0x01) {
        bios_out(b, 0x3C7, (uint8_t)first);
        for (i = 0; i < count; i++, at += 4) {
            uint8_t r = bios_in(b, 0x3C9), g = bios_in(b, 0x3C9), bl2 = bios_in(b, 0x3C9);
            put8(b, at, bl2);
            put8(b, at + 1, g);
            put8(b, at + 2, r);
            put8(b, at + 3, 0);
        }
        return VBE_OK;
    }
    bios_out(b, 0x3C8, (uint8_t)first);
    for (i = 0; i < count; i++, at += 4) {
        bios_out(b, 0x3C9, x86_cpu_peek8(b->cpu, at + 2));
        bios_out(b, 0x3C9, x86_cpu_peek8(b->cpu, at + 1));
        bios_out(b, 0x3C9, x86_cpu_peek8(b->cpu, at));
    }
    return VBE_OK;
}

static unsigned get_mode(Bios *b, X86State *s)
{
    bios_set_r16(s, X86_EBX, b->vbe_mode != 0 ? b->vbe_mode : bios_bda8(b, BDA_VIDEO_MODE));
    return VBE_OK;
}

typedef unsigned (*VbeFn)(Bios *b, X86State *s);

static const VbeFn FUNCTIONS[] = {
    info, mode_info, set_mode, get_mode, NULL, window, scan_line, display_start, dac_width,
    palette,
};

void bios_vbe(Bios *b, X86State *s)
{
    unsigned al = bios_r8(s, X86_AL);
    VbeFn fn = al < CORE_ARRAY_COUNT(FUNCTIONS) ? FUNCTIONS[al] : NULL;
    bios_set_r16(s, X86_EAX, fn != NULL ? fn(b, s) : VBE_FAILED);
}

/* The window function: 4F05h without INT 10h, called far (AX and DX may
 * change). */
void bios_vbe_window(Bios *b, X86State *s)
{
    bios_set_r16(s, X86_EAX, window(b, s));
}
