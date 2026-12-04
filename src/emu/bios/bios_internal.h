/*
 * emu/bios/bios_internal.h - Internals shared by the files of the BIOS.
 */
#ifndef EMU_BIOS_BIOS_INTERNAL_H
#define EMU_BIOS_BIOS_INTERNAL_H

#include "emu/bios/bios.h"
#include "emu/bios/bios_modes.h"

/* Trap numbers. A service stub traps with its vector; when the service
 * waits, it traps again with BIOS_TRAP_AGAIN added after each interrupt. */
enum {
    BIOS_TRAP_SERVICE = 0x000,
    BIOS_TRAP_AGAIN   = 0x100,
    BIOS_TRAP_RESET   = 0x200,   /* POST, or the resume of a shutdown code */
    BIOS_TRAP_TICK    = 0x201,   /* INT 08h's work */
    BIOS_TRAP_KEY     = 0x202,   /* INT 09h's work on the scan code in AL */
    BIOS_TRAP_RTC     = 0x203,   /* INT 70h's work */
    BIOS_TRAP_SPURIOUS = 0x204,  /* an IRQ nobody handles */
    BIOS_TRAP_AUX     = 0x205,   /* INT 74h's work on the mouse's byte */
    BIOS_TRAP_VBE_WINDOW = 0x206 /* VBE's window function, called far */
};

/* What a service did. */
typedef enum BiosResult {
    BIOS_DONE,    /* return to the caller */
    BIOS_WAIT,    /* wait for an interrupt and call it again */
    BIOS_STOP     /* stop the machine (no boot device) */
} BiosResult;

typedef BiosResult (*BiosService)(Bios *bios, X86State *s, bool again);

/* ---- Keyboard layouts (bios_layouts.c) ------------------------------------ */

/* Dead keys, as a layout key's character. */
enum {
    BIOS_DK_FIRST = 0x100,
    BIOS_DK_ACUTE = BIOS_DK_FIRST, BIOS_DK_GRAVE, BIOS_DK_DIAERESIS, BIOS_DK_CIRCUMFLEX,
    BIOS_DK_TILDE
};

/* A key whose characters differ from the US layout's: CP437 characters
 * (or BIOS_DK_*) without and with shift and with AltGr; 0: none. */
typedef struct BiosLayoutKey {
    uint8_t  code;      /* set 1 scan code */
    uint16_t normal, shift, altgr;
    bool     letter;    /* Caps Lock shifts it */
} BiosLayoutKey;

typedef struct BiosLayout {
    const char *id;     /* KEYB's code: "SP" */
    const char *name;   /* "Spain" */
    unsigned    keyboard_id;   /* KEYB's keyboard ID */
    const BiosLayoutKey *keys;
    size_t      count;
    bool        altgr;  /* right Alt (or Ctrl with Alt) is AltGr */
} BiosLayout;

const BiosLayout    *bios_layout_at(size_t index);
const BiosLayout    *bios_layout_find(const char *id);   /* any case; NULL if unknown */
const BiosLayoutKey *bios_layout_key(const BiosLayout *layout, unsigned code);   /* or NULL */
/* A dead key's accent alone, its composition with `base` (0: none), and
 * the base a composed character comes from (0: not one of its own). */
uint8_t bios_dead_spacing(unsigned dead);
uint8_t bios_dead_compose(unsigned dead, uint8_t base);
uint8_t bios_dead_base(unsigned dead, uint8_t composed);

struct Bios {
    PcMachine *m;
    X86Cpu    *cpu;
    BiosBootFn boot;
    void      *boot_user;
    uint16_t   handler[256];    /* ROM offset of each vector's handler (0: dummy IRET) */
    bool       mouse_enabled;   /* INT 15h/C200h: packets go to the handler */
    bool       extended_claimed;   /* bios_claim_extended */
    unsigned   bell_event;      /* the end of a beep */
    uint16_t   vbe_mode;        /* the VBE mode set (bit 14: linear), 0 in the others */
    uint16_t   vbe_x, vbe_y;    /* VBE's display start as set (4F07h) */
    uint16_t   text_lines;      /* the scan lines of the text mode set (200, 350, 400) */
    const BiosLayout *layout;   /* the keyboard's (KEYB); US after the POST */
    uint16_t   dead;            /* a dead key pressed (BIOS_DK_*), 0: none */
    uint8_t    dead_code;       /* its scan code */
    /* the character being typed (bios_type): its keys' presses and releases in turn, the
     * next one sent by `typed_event`; idle when typed_steps is 0 */
    uint8_t    typed[4][6];
    uint8_t    typed_len[4];
    unsigned   typed_step, typed_steps;
    unsigned   typed_event;
};

/* The keyboard's typist (bios_type) made, and stopped. */
void bios_typing_init(Bios *bios);
void bios_typing_stop(Bios *bios);

/* ---- ROM ---------------------------------------------------------------- */

#define BIOS_DUMMY_IRET   0xFF53u   /* offsets in the ROM segment */
#define BIOS_CONFIG_TABLE 0xE6F5u
#define BIOS_VIDEO_PARAMS 0xF0A4u
#define BIOS_DISK_PARAMS  0xEFC7u
#define BIOS_FONT_8X8     0xFA6Eu   /* characters 00h-7Fh, where the AT has them */
#define BIOS_FONTS_8X8    0xB800u   /* all 256 (INT 10h/1130h BH=3, 4) */
#define BIOS_FONT_8X14    0xC000u
#define BIOS_NO_ALTERNATE 0xCE00u   /* an empty table of 9-dot alternates */
#define BIOS_FONT_8X16    0xD000u
#define BIOS_VIDEO_FUNCTIONALITY 0xE000u
#define BIOS_VBE_MODES    0xA000u   /* VBE's mode list */
#define BIOS_VBE_STRINGS  0xA100u   /* its OEM, vendor, product and revision strings */
#define BIOS_VBE_WINDOW   0xA200u   /* its window function (4F05h called far) */

/* Writes the ROM image into the machine's ROM. */
void bios_rom_build(Bios *bios);

/* The ROM font of `height` scan lines (8, 14 or 16) as a ROM offset. */
uint16_t bios_rom_font(unsigned height);

/* Points vectors 00h-77h of the IVT at their handlers in the ROM and
 * leaves the rest 0000:0000, as the AT's POST does. */
void bios_rom_set_vectors(Bios *bios);

/* ---- Registers ---------------------------------------------------------- */

CORE_INLINE unsigned bios_r8(const X86State *s, unsigned r)
{
    return x86_reg8(s->regs, r);
}

CORE_INLINE void bios_set_r8(X86State *s, unsigned r, unsigned v)
{
    x86_set_reg8(s->regs, r, v);
}

CORE_INLINE unsigned bios_r16(const X86State *s, unsigned reg)
{
    return x86_reg16(s->regs, reg);
}

CORE_INLINE void bios_set_r16(X86State *s, unsigned reg, unsigned v)
{
    x86_set_reg16(s->regs, reg, v);
}

CORE_INLINE uint32_t bios_linear(unsigned seg, unsigned offset)
{
    return ((uint32_t)seg << 4) + (offset & 0xFFFF);
}

/* Sets flag bits in the FLAGS the caller's IRET restores (the stub has
 * pushed nothing above the interrupt frame). */
void bios_return_flags(Bios *bios, const X86State *s, uint16_t mask, uint16_t value);

CORE_INLINE void bios_return_cf(Bios *bios, const X86State *s, bool carry)
{
    bios_return_flags(bios, s, X86_FLAG_CF, carry ? X86_FLAG_CF : 0);
}

/* ---- BIOS data area (0040:0000) ---------------------------------------- */

enum {
    BDA_EBDA = 0x0E, BDA_EQUIPMENT = 0x10, BDA_MEMORY_KB = 0x13, BDA_KBD_FLAGS = 0x17,
    BDA_KBD_FLAGS2 = 0x18,
    BDA_ALT_INPUT = 0x19, BDA_KBD_HEAD = 0x1A, BDA_KBD_TAIL = 0x1C, BDA_KBD_BUFFER = 0x1E,
    BDA_DISK_STATUS = 0x41, BDA_MOTOR_COUNT = 0x40,
    BDA_VIDEO_MODE = 0x49, BDA_COLUMNS = 0x4A, BDA_PAGE_SIZE = 0x4C, BDA_PAGE_START = 0x4E,
    BDA_CURSOR_POS = 0x50, BDA_CURSOR_TYPE = 0x60, BDA_ACTIVE_PAGE = 0x62, BDA_CRTC_PORT = 0x63,
    BDA_MODE_CONTROL = 0x65, BDA_PALETTE = 0x66, BDA_RESET_FLAG = 0x72, BDA_TICKS = 0x6C,
    BDA_MIDNIGHT = 0x70, BDA_BREAK = 0x71, BDA_UNEXPECTED = 0x6B,
    BDA_KBD_START = 0x80, BDA_KBD_END = 0x82, BDA_ROWS = 0x84, BDA_CHAR_HEIGHT = 0x85,
    BDA_VIDEO_CONTROL = 0x87, BDA_VIDEO_SWITCHES = 0x88, BDA_VGA_FLAGS = 0x89, BDA_DCC = 0x8A,
    BDA_WAIT_FLAG_PTR = 0x98, BDA_WAIT_COUNT = 0x9C, BDA_WAIT_ACTIVE = 0xA0,
    BDA_KBD_FLAGS3 = 0x96, BDA_KBD_LEDS = 0x97,
    BDA_SHUTDOWN_RESUME = 0x67   /* far pointer used by shutdown codes 05h and 0Ah */
};

#define BDA_BASE 0x400u
#define BIOS_EBDA_KB 1u   /* the extended BIOS data area, at the top of conventional memory */
#define TICKS_PER_DAY 0x1800B0u

uint8_t  bios_bda8(const Bios *bios, unsigned offset);
uint16_t bios_bda16(const Bios *bios, unsigned offset);
uint32_t bios_bda32(const Bios *bios, unsigned offset);
void     bios_set_bda8(Bios *bios, unsigned offset, unsigned value);
void     bios_set_bda16(Bios *bios, unsigned offset, unsigned value);
void     bios_set_bda32(Bios *bios, unsigned offset, uint32_t value);

/* ---- Hardware ----------------------------------------------------------- */

CORE_INLINE uint8_t bios_in(Bios *bios, uint16_t port)
{
    return pc_machine_in(bios->m, port);
}

CORE_INLINE void bios_out(Bios *bios, uint16_t port, uint8_t value)
{
    pc_machine_out(bios->m, port, value);
}

/* The bell: 896 Hz on the speaker for a quarter of a second (the program
 * goes on meanwhile, where a BIOS would wait). */
void bios_beep(Bios *bios);

uint8_t bios_cmos_read(Bios *bios, unsigned index);
void    bios_cmos_write(Bios *bios, unsigned index, uint8_t value);

/* ---- Services (one file each) ------------------------------------------- */

BiosResult bios_int10(Bios *bios, X86State *s, bool again);   /* bios_video.c */

/* VBE (bios_vbe.c): INT 10h AH=4Fh; its window function's trap; leaving
 * VBE's modes (a standard mode set); the kind of the VBE mode set
 * (BIOS_TEXT or BIOS_VBE); its tables in the ROM. */
void     bios_vbe(Bios *bios, X86State *s);
void     bios_vbe_window(Bios *bios, X86State *s);
void     bios_vbe_leave(Bios *bios);
unsigned bios_vbe_kind(const Bios *bios);
void     bios_vbe_rom(uint8_t *rom);

/* The DAC's first 64 entries for a mode's attribute values (DAC_EGA,
 * DAC_CGA, DAC_MONO; bios_video.c). */
void bios_video_load_dac(Bios *bios, unsigned dac);
/* The BIOS's state for a text mode the registers already have (VBE's):
 * the ROM font of `height` lines, the data area for `columns` x `rows`,
 * the screen cleared unless `keep`, the cursor at the top left
 * (bios_video.c). */
void bios_video_text_mode(Bios *bios, unsigned columns, unsigned rows, unsigned height,
                          bool keep);
BiosResult bios_int16(Bios *bios, X86State *s, bool again);   /* bios_keyboard.c */
BiosResult bios_int1a(Bios *bios, X86State *s, bool again);   /* bios_time.c */
BiosResult bios_int15(Bios *bios, X86State *s, bool again);   /* bios_system.c */
BiosResult bios_int05(Bios *bios, X86State *s, bool again);
BiosResult bios_int11(Bios *bios, X86State *s, bool again);
BiosResult bios_int12(Bios *bios, X86State *s, bool again);
BiosResult bios_int13(Bios *bios, X86State *s, bool again);
BiosResult bios_int14(Bios *bios, X86State *s, bool again);
BiosResult bios_int17(Bios *bios, X86State *s, bool again);
BiosResult bios_int18(Bios *bios, X86State *s, bool again);
BiosResult bios_int19(Bios *bios, X86State *s, bool again);

/* INT 15h's waits on the clock's periodic interrupt (bios_time.c). */
/* The pointing device (bios_mouse.c): the EBDA at POST, INT 74h's work,
 * INT 15h AH=C2h. */
void       bios_mouse_init(Bios *bios);
void       bios_mouse_interrupt(Bios *bios, X86State *s);
BiosResult bios_int15_mouse(Bios *bios, X86State *s);

BiosResult bios_event_wait(Bios *bios, X86State *s, bool again);   /* AH=83h */
BiosResult bios_wait(Bios *bios, X86State *s, bool again);         /* AH=86h */

/* Work of the interrupt handlers. */
void bios_tick(Bios *bios, X86State *s);           /* bios_time.c */
void bios_rtc_interrupt(Bios *bios, X86State *s);   /* bios_time.c: AH = 1 calls INT 4Ah */
void bios_key(Bios *bios, X86State *s);             /* bios_keyboard.c: AH = requests */
void bios_spurious(Bios *bios, X86State *s);        /* bios_system.c */

/* Requests of INT 09h's trap to its stub (in AH). */
enum { BIOS_KEY_CALL_1B = 0x01, BIOS_KEY_CALL_05 = 0x02 };

/* POST parts. */
void bios_video_init(Bios *bios);                   /* bios_video.c: mode 3 */
void bios_keyboard_init(Bios *bios);                /* bios_keyboard.c */
void bios_time_init(Bios *bios);                    /* bios_time.c */

/* ---- Graphics modes (bios_graphics.c) ------------------------------------ */

/* The kind of the current mode (from the data area's mode number;
 * bios_video.c). */
unsigned bios_video_kind(const Bios *bios);

/* The 256-color default palette of mode 13h into the DAC. */
void     bios_gfx_load_dac256(Bios *bios);
/* Clears the screen of the current graphics mode. */
void     bios_gfx_clear(Bios *bios);
/* A pixel (bit 7 of `color`: XOR, but in the 256-color mode), and reading one back. */
void     bios_gfx_pixel(Bios *bios, unsigned x, unsigned y, unsigned color);
unsigned bios_gfx_read_pixel(Bios *bios, unsigned x, unsigned y);
/* Character `ch` at a text cell, in `color` on black (bit 7: XOR, but in the 256-color mode). */
void     bios_gfx_char(Bios *bios, unsigned row, unsigned col, unsigned ch, unsigned color);
/* Scrolls the cell window by `lines` (0: clears it), filling with `color`. */
void     bios_gfx_scroll(Bios *bios, unsigned top, unsigned left, unsigned bottom,
                         unsigned right, unsigned lines, unsigned color, bool up);

/* Text output for messages of the BIOS itself (teletype on page 0). */
void bios_video_print(Bios *bios, const char *text);

#endif /* EMU_BIOS_BIOS_INTERNAL_H */
