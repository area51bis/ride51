/*
 * emu/bios/bios_rom.c - The ROM image: stubs, tables and the vectors.
 *
 * The ROM holds no BIOS logic: each service is a stub around the trap
 * instruction, and the few handlers that must call other vectors are
 * short x86 sequences around theirs. Entry points that programs may call
 * directly are at the IBM AT BIOS's addresses, as near jumps to the stubs.
 */
#include "emu/bios/bios_internal.h"

#include "core/assert.h"
#include "emu/pc/pc_font.h"

#include <string.h>

#define STUB_AREA 0x0100u   /* stubs are laid out from here */

typedef struct Rom {
    uint8_t *p;
    unsigned at;
} Rom;

static unsigned emit(Rom *r, const uint8_t *bytes, size_t n)
{
    unsigned start = r->at;
    CORE_ASSERT(r->at + n <= STUB_AREA + 0x1000);
    memcpy(r->p + r->at, bytes, n);
    r->at += (unsigned)n;
    return start;
}

static void put_trap(uint8_t *p, unsigned number)
{
    p[0] = 0x0F;
    p[1] = 0x3F;
    p[2] = (uint8_t)number;
    p[3] = (uint8_t)(number >> 8);
}

/* A service: trap; if it must wait, halt with interrupts on and trap again
 * after each interrupt; IRET. */
static unsigned emit_service(Rom *r, unsigned vector)
{
    uint8_t s[] = {
        0, 0, 0, 0,      /* trap vector */
        0x75, 0x08,      /* jnz done */
        0xFB,            /* wait: sti */
        0xF4,            /* hlt */
        0, 0, 0, 0,      /* trap vector + AGAIN */
        0x74, 0xF8,      /* jz wait */
        0xCF             /* done: iret */
    };
    put_trap(s, BIOS_TRAP_SERVICE + vector);
    put_trap(s + 8, BIOS_TRAP_AGAIN + vector);
    return emit(r, s, sizeof(s));
}

/* INT 08h: the tick, then INT 1Ch, then the EOI (IBM AT order). */
static unsigned emit_timer(Rom *r)
{
    uint8_t s[] = { 0xFB, 0, 0, 0, 0, 0xCD, 0x1C, 0xFA, 0x50, 0xB0, 0x20, 0xE6, 0x20, 0x58, 0xCF };
    put_trap(s + 1, BIOS_TRAP_TICK);
    return emit(r, s, sizeof(s));
}

/* INT 09h: read the scan code, offer it to INT 15h/4Fh (CF clear: taken),
 * translate it, call INT 1Bh (Ctrl-Break) or INT 05h (Print Screen) as the
 * trap asks, EOI. */
static unsigned emit_keyboard(Rom *r)
{
    uint8_t s[] = {
        0x50,                   /* push ax */
        0xE4, 0x60,             /* in al,60h */
        0xB4, 0x4F,             /* mov ah,4Fh */
        0xF9,                   /* stc */
        0xCD, 0x15,             /* int 15h */
        0x73, 0x12,             /* jnc eoi */
        0, 0, 0, 0,             /* trap KEY */
        0xF6, 0xC4, 0x01,       /* test ah,1 */
        0x74, 0x02,             /* jz +2 */
        0xCD, 0x1B,             /* int 1Bh */
        0xF6, 0xC4, 0x02,       /* test ah,2 */
        0x74, 0x02,             /* jz +2 */
        0xCD, 0x05,             /* int 5 */
        0xFA,                   /* eoi: cli */
        0xB0, 0x20, 0xE6, 0x20, /* mov al,20h; out 20h,al */
        0x58, 0xCF              /* pop ax; iret */
    };
    put_trap(s + 10, BIOS_TRAP_KEY);
    return emit(r, s, sizeof(s));
}

/* INT 70h (IRQ 8): the clock's interrupt, INT 4Ah on an alarm, EOI to both
 * controllers. */
static unsigned emit_rtc(Rom *r)
{
    uint8_t s[] = {
        0x50, 0, 0, 0, 0,       /* push ax; trap RTC */
        0xF6, 0xC4, 0x01,       /* test ah,1 */
        0x74, 0x02,             /* jz +2 */
        0xCD, 0x4A,             /* int 4Ah */
        0xFA,                   /* cli */
        0xB0, 0x20,             /* mov al,20h */
        0xE6, 0xA0, 0xE6, 0x20, /* out 0A0h,al; out 20h,al */
        0x58, 0xCF              /* pop ax; iret */
    };
    put_trap(s + 1, BIOS_TRAP_RTC);
    return emit(r, s, sizeof(s));
}

/* INT 71h (IRQ 9): the AT routes it to INT 0Ah, where IRQ 2 was. */
static unsigned emit_irq9(Rom *r)
{
    static const uint8_t s[] = { 0x50, 0xB0, 0x20, 0xE6, 0xA0, 0x58, 0xCD, 0x0A, 0xCF };
    return emit(r, s, sizeof(s));
}

/* INT 75h (IRQ 13): the 387's error. Clear the AT's error latch (port
 * F0h), EOI to both controllers, then INT 02h, where the 8087's errors went
 * on the PC: programs hook it. */
static unsigned emit_fpu(Rom *r)
{
    static const uint8_t s[] = {
        0x50,                   /* push ax */
        0x30, 0xC0,             /* xor al,al */
        0xE6, 0xF0,             /* out 0F0h,al */
        0xB0, 0x20,             /* mov al,20h */
        0xE6, 0xA0,             /* out 0A0h,al */
        0xE6, 0x20,             /* out 20h,al */
        0x58,                   /* pop ax */
        0xCD, 0x02,             /* int 2 */
        0xCF,                   /* iret */
    };
    return emit(r, s, sizeof(s));
}

/* INT 74h (IRQ 12): the mouse's byte; when a package is complete, the
 * handler INT 15h/C207h installed is called far with status, X, Y and 0
 * pushed; EOI to both controllers. */
static unsigned emit_aux(Rom *r)
{
    uint8_t s[] = {
        0x60, 0x1E, 0x06,       /* pusha; push ds; push es */
        0, 0, 0, 0,             /* trap AUX: DX=1 to call, AX, BX, CX, DS set */
        0x85, 0xD2,             /* test dx,dx */
        0x74, 0x0D,             /* jz eoi */
        0x50, 0x53, 0x51,       /* push ax; push bx; push cx */
        0x31, 0xD2, 0x52,       /* xor dx,dx; push dx */
        0xFF, 0x1E, 0x22, 0x00, /* call far [22h] */
        0x83, 0xC4, 0x08,       /* add sp,8 */
        0xFA,                   /* eoi: cli */
        0xB0, 0x20,             /* mov al,20h */
        0xE6, 0xA0, 0xE6, 0x20, /* out 0A0h,al; out 20h,al */
        0x07, 0x1F, 0x61, 0xCF  /* pop es; pop ds; popa; iret */
    };
    put_trap(s + 3, BIOS_TRAP_AUX);
    return emit(r, s, sizeof(s));
}

/* Interrupts no one handles. */
static unsigned emit_spurious(Rom *r)
{
    uint8_t s[] = { 0, 0, 0, 0, 0xCF };
    put_trap(s, BIOS_TRAP_SPURIOUS);
    return emit(r, s, sizeof(s));
}

/* Reset (F000:E05B): POST, then boot; INT 18h if INT 19h returns. */
static unsigned emit_reset(Rom *r)
{
    uint8_t s[] = { 0, 0, 0, 0, 0xFB, 0xCD, 0x19, 0xCD, 0x18, 0xF4, 0xEB, 0xFD };
    put_trap(s, BIOS_TRAP_RESET);
    return emit(r, s, sizeof(s));
}

/* A near jump at `entry` to `target`. */
static void entry_jump(uint8_t *rom, unsigned entry, unsigned target)
{
    unsigned rel = (target - (entry + 3)) & 0xFFFF;
    rom[entry] = 0xE9;
    rom[entry + 1] = (uint8_t)rel;
    rom[entry + 2] = (uint8_t)(rel >> 8);
}

typedef enum Kind { K_SERVICE, K_TIMER, K_KEYBOARD, K_RTC, K_IRQ9, K_AUX, K_FPU, K_SPURIOUS } Kind;

typedef struct Handler {
    uint8_t  vector;
    uint8_t  kind;
    uint16_t entry;   /* the IBM AT entry point, or 0 */
} Handler;

static const Handler HANDLERS[] = {
    { 0x05, K_SERVICE, 0xFF54 }, { 0x08, K_TIMER, 0xFEA5 },    { 0x09, K_KEYBOARD, 0xE987 },
    { 0x0A, K_SPURIOUS, 0 },     { 0x0B, K_SPURIOUS, 0 },      { 0x0C, K_SPURIOUS, 0 },
    { 0x0D, K_SPURIOUS, 0 },     { 0x0E, K_SPURIOUS, 0xEF57 }, { 0x0F, K_SPURIOUS, 0 },
    { 0x10, K_SERVICE, 0xF065 }, { 0x11, K_SERVICE, 0xF84D },  { 0x12, K_SERVICE, 0xF841 },
    { 0x13, K_SERVICE, 0xEC59 }, { 0x14, K_SERVICE, 0xE739 },  { 0x15, K_SERVICE, 0xF859 },
    { 0x16, K_SERVICE, 0xE82E }, { 0x17, K_SERVICE, 0xEFD2 },  { 0x18, K_SERVICE, 0 },
    { 0x19, K_SERVICE, 0xE6F2 }, { 0x1A, K_SERVICE, 0xFE6E },  { 0x70, K_RTC, 0 },
    { 0x71, K_IRQ9, 0 },         { 0x72, K_SPURIOUS, 0 },      { 0x73, K_SPURIOUS, 0 },
    { 0x74, K_AUX, 0 },     { 0x75, K_FPU, 0 },           { 0x76, K_SPURIOUS, 0 },
    { 0x77, K_SPURIOUS, 0 },
};

/* Vectors that point at tables or at nothing (IBM AT). */
typedef struct Pointer {
    uint8_t  vector;
    uint16_t segment, offset;
} Pointer;

static const Pointer POINTERS[] = {
    { 0x1D, BIOS_SEG, BIOS_VIDEO_PARAMS }, { 0x1E, BIOS_SEG, BIOS_DISK_PARAMS },
    { 0x1F, BIOS_SEG, BIOS_FONTS_8X8 + 128 * 8 }, { 0x41, 0, 0 },
    { 0x43, BIOS_SEG, BIOS_FONT_8X8 }, { 0x46, 0, 0 },
    { 0x60, 0, 0 }, { 0x61, 0, 0 }, { 0x62, 0, 0 }, { 0x63, 0, 0 }, { 0x64, 0, 0 },
    { 0x65, 0, 0 }, { 0x66, 0, 0 }, { 0x67, 0, 0 },
};

/* The 6845 parameters, page lengths, columns and mode bytes of the CGA and
 * MDA modes (INT 1Dh), as on the AT. */
static const uint8_t VIDEO_PARAMS[] = {
    0x38, 0x28, 0x2D, 0x0A, 0x1F, 0x06, 0x19, 0x1C, 0x02, 0x07, 0x06, 0x07, 0, 0, 0, 0,
    0x71, 0x50, 0x5A, 0x0A, 0x1F, 0x06, 0x19, 0x1C, 0x02, 0x07, 0x06, 0x07, 0, 0, 0, 0,
    0x38, 0x28, 0x2D, 0x0A, 0x7F, 0x06, 0x64, 0x70, 0x02, 0x01, 0x06, 0x07, 0, 0, 0, 0,
    0x61, 0x50, 0x52, 0x0F, 0x19, 0x06, 0x19, 0x19, 0x02, 0x0D, 0x0B, 0x0C, 0, 0, 0, 0,
    0x00, 0x08, 0x00, 0x10, 0x00, 0x40, 0x00, 0x40,
    0x28, 0x28, 0x50, 0x50, 0x28, 0x28, 0x50, 0x50,
    0x2C, 0x28, 0x2D, 0x29, 0x2A, 0x2E, 0x1E, 0x29,
};

/* 1.44 MB diskette parameters (INT 1Eh). */
static const uint8_t DISK_PARAMS[] = { 0xDF, 0x02, 0x25, 0x02, 0x12, 0x1B, 0xFF, 0x6C, 0xF6,
                                       0x0F, 0x08 };

/* INT 15h/C0h: length, model FCh (AT), submodel, revision, features
 * (second PIC, clock, INT 15h/4Fh called by INT 09h). */
static const uint8_t CONFIG_TABLE[] = { 0x08, 0x00, 0xFC, 0x01, 0x00, 0x70, 0x00, 0x00, 0x00,
                                        0x00 };

/* INT 10h/1Bh's static functionality table (the VGA's): modes 0-7,
 * 0Dh-13h, 200, 350 and 400 scan lines, 8 pages of 80x25 text, cursor
 * emulation, palette and DAC. */
static const uint8_t VIDEO_FUNCTIONALITY[16] = { 0xFF, 0xE0, 0x0F, 0x00, 0x00, 0x00, 0x00,
                                                 0x07, 0x02, 0x08, 0x00, 0x00, 0x30, 0x00,
                                                 0x00, 0x00 };

static const char IDENTITY[] = "RIDE51 BIOS (HLE)";

static unsigned emit_kind(Rom *r, unsigned kind, unsigned vector, unsigned *spurious)
{
    switch (kind) {
    case K_TIMER:    return emit_timer(r);
    case K_KEYBOARD: return emit_keyboard(r);
    case K_RTC:      return emit_rtc(r);
    case K_IRQ9:     return emit_irq9(r);
    case K_AUX:      return emit_aux(r);
    case K_FPU:      return emit_fpu(r);
    case K_SPURIOUS:
        if (*spurious == 0) {
            *spurious = emit_spurious(r);   /* one stub serves them all */
        }
        return *spurious;
    default:         return emit_service(r, vector);
    }
}

/* Lays out the stubs and entry points; `handler` gets each vector's
 * handler offset (0: none, the dummy IRET). */
static void layout(uint8_t *rom, uint16_t handler[256])
{
    Rom r;
    size_t i;
    unsigned spurious = 0, reset;
    r.p = rom;
    r.at = STUB_AREA;
    memset(handler, 0, 256 * sizeof(handler[0]));
    for (i = 0; i < CORE_ARRAY_COUNT(HANDLERS); i++) {
        const Handler *h = &HANDLERS[i];
        unsigned stub = emit_kind(&r, h->kind, h->vector, &spurious);
        if (h->entry != 0) {
            entry_jump(rom, h->entry, stub);
            handler[h->vector] = h->entry;
        } else {
            handler[h->vector] = (uint16_t)stub;
        }
    }
    reset = emit_reset(&r);
    entry_jump(rom, 0xE05B, reset);
}

/* The VGA BIOS's fonts (pc_font): 8x16, 8x14 and 8x8, the AT's 8x8 of
 * characters 00h-7Fh, no 9-dot alternates. */
static void build_fonts(uint8_t *rom)
{
    unsigned c;
    for (c = 0; c < 256; c++) {
        pc_font_glyph(c, 16, rom + BIOS_FONT_8X16 + c * 16);
        pc_font_glyph(c, 14, rom + BIOS_FONT_8X14 + c * 14);
        pc_font_glyph(c, 8, rom + BIOS_FONTS_8X8 + c * 8);
    }
    memcpy(rom + BIOS_FONT_8X8, rom + BIOS_FONTS_8X8, 128 * 8);
    rom[BIOS_NO_ALTERNATE] = 0;
}

uint16_t bios_rom_font(unsigned height)
{
    return height == 8 ? BIOS_FONTS_8X8 : height == 14 ? BIOS_FONT_8X14 : BIOS_FONT_8X16;
}

void bios_rom_build(Bios *b)
{
    uint8_t *rom = b->m->rom;
    static const uint8_t RESET_JUMP[] = { 0xEA, 0x5B, 0xE0, 0x00, 0xF0 };   /* jmp F000:E05B */
    static const char DATE[] = "11/22/26";
    memset(rom, 0, PC_ROM_SIZE);
    memcpy(rom, IDENTITY, sizeof(IDENTITY));
    layout(rom, b->handler);
    build_fonts(rom);
    bios_vbe_rom(rom);
    memcpy(rom + BIOS_VIDEO_FUNCTIONALITY, VIDEO_FUNCTIONALITY, sizeof(VIDEO_FUNCTIONALITY));
    memcpy(rom + BIOS_CONFIG_TABLE, CONFIG_TABLE, sizeof(CONFIG_TABLE));
    memcpy(rom + BIOS_DISK_PARAMS, DISK_PARAMS, sizeof(DISK_PARAMS));
    memcpy(rom + BIOS_VIDEO_PARAMS, VIDEO_PARAMS, sizeof(VIDEO_PARAMS));
    rom[BIOS_DUMMY_IRET] = 0xCF;
    memcpy(rom + 0xFFF0, RESET_JUMP, sizeof(RESET_JUMP));
    memcpy(rom + 0xFFF5, DATE, 8);
    rom[0xFFFE] = 0xFC;   /* model: AT */
}

/* The IBM AT's POST fills the first 120 vectors (00h-77h); the rest stay
 * 0000:0000. Extenders take the value of the vectors above as "unused":
 * DOS/4GW points INT 67h at its own IRET when it holds that value, before
 * asking it for VCPI. */
#define FILLED_VECTORS 0x78u

void bios_rom_set_vectors(Bios *b)
{
    unsigned v;
    size_t i;
    for (v = FILLED_VECTORS; v < 256; v++) {
        x86_cpu_poke16(b->cpu, v * 4, 0);
        x86_cpu_poke16(b->cpu, v * 4 + 2, 0);
    }
    for (v = 0; v < FILLED_VECTORS; v++) {
        uint16_t offset = b->handler[v] != 0 ? b->handler[v] : BIOS_DUMMY_IRET;
        x86_cpu_poke16(b->cpu, v * 4, offset);
        x86_cpu_poke16(b->cpu, v * 4 + 2, BIOS_SEG);
    }
    for (i = 0; i < CORE_ARRAY_COUNT(POINTERS); i++) {
        x86_cpu_poke16(b->cpu, POINTERS[i].vector * 4u, POINTERS[i].offset);
        x86_cpu_poke16(b->cpu, POINTERS[i].vector * 4u + 2, POINTERS[i].segment);
    }
}
