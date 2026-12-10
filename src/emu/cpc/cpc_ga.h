/*
 * emu/cpc/cpc_ga.h - The CPC's Gate Array (15 §1, §3, §5; D-083).
 *
 * Port 7Fxxh, by the data's bits 7-6: 00 selects a pen (bit 4: the
 * border, else bits 0-3), 01 gives it a color (bits 0-4, one of the 32
 * hardware numbers, 27 colors), 10 is the mode and ROM register (bits
 * 0-1 the mode, taken from a HSYNC's 3rd µs to its end (9.3.4); bit 2 the lower ROM off, bit 3
 * the upper ROM off; bit 4 clears the interrupt counter), 11 is the 6128's
 * RAM banking (a PAL beside the chip: the machine's).
 *
 * The syncs (16.2.3 of Longshot's CRTC Compendium): when the CRTC's HSYNC
 * starts the color is blanked (black) until it ends, and the monitor's
 * C-HSYNC is sent from its 3rd µs for 4 µs at most (or until it ends);
 * when the CRTC's VSYNC starts the color is blanked for 26 HSYNCs and
 * the monitor's C-VSYNC sent from the end of the 2nd HSYNC to the end of
 * the 6th, whatever the CRTC's VSYNC does then (on the CRTC types 3 and 4,
 * the ASIC and pre-ASIC's, only while it lasts).
 *
 * The interrupt (§3): a 6-bit counter steps at the end of each HSYNC; at
 * 52 it restarts and raises /INT; two HSYNCs after a VSYNC starts it is
 * cleared, raising /INT if it had reached 32; acknowledging the interrupt
 * clears its bit 5 and lowers /INT.
 *
 * Pixels (§5): two bytes a character, 16 pixels of mode 2's width: mode 0
 * two pixels of 4 bits a byte (bits 1-5-3-7, 0-4-2-6), mode 1 four of 2
 * bits (3-7, 2-6, 1-5, 0-4), mode 2 eight of one, mode 3 mode 0's with
 * the low two bits only. A pixel is its pen's hardware color.
 *
 * Thread-safety: none; on the machine's thread. Tables: constant data.
 */
#ifndef EMU_CPC_CPC_GA_H
#define EMU_CPC_CPC_GA_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define CPC_GA_PENS     16
#define CPC_GA_BORDER   16        /* the border's pen */
#define CPC_COLORS     32        /* hardware color numbers */
#define CPC_COLOR_BLACK 20       /* what the Gate Array sends during the syncs */

/* What a write to port 7Fxxh was (the data's bits 7-6). */
typedef enum CpcGaFunction {
    CPC_GA_PEN,
    CPC_GA_INK,
    CPC_GA_MODE,
    CPC_GA_RAM
} CpcGaFunction;

#define CPC_GA_LOWER_OFF 0x04u    /* mode register: the lower ROM off */
#define CPC_GA_UPPER_OFF 0x08u    /* the upper ROM off */
#define CPC_GA_CLEAR_INT 0x10u    /* the interrupt counter cleared */

typedef struct CpcGa {
    uint8_t pen;                  /* selected: 0-15, or CPC_GA_BORDER */
    uint8_t ink[CPC_GA_PENS + 1]; /* each pen's hardware color, the border last */
    uint8_t mode_register;        /* as last written (its bits 0-3) */
    uint8_t mode;                 /* the mode drawn now (taken in a HSYNC from its 3rd µs) */
    uint8_t counter;              /* the interrupt counter, 0-51 */
    uint8_t vsync_wait;           /* HSYNCs left until a VSYNC clears the counter */
    bool    interrupt;            /* /INT raised */
    /* the syncs */
    bool    hsync, vsync;         /* the CRTC's, at the character before */
    uint8_t h06;                  /* characters since the CRTC's HSYNC started */
    uint8_t v26;                  /* HSYNCs ended since its VSYNC started */
    bool    vsync_on;             /* counting them */
    bool    blank_h, blank_v;     /* the color blanked for the HSYNC, the VSYNC */
    uint16_t blank_mask;          /* the pixels of this µs blanked (bit n: pixel n) */
    bool    c_hsync, c_vsync;     /* the signals to the monitor */
} CpcGa;

void cpc_ga_reset(CpcGa *ga);

/* Port 7Fxxh written: what it was (CPC_GA_RAM's value is the machine's). */
CpcGaFunction cpc_ga_write(CpcGa *ga, uint8_t value);

/* Where, inside the µs, a CRTC's syncs blank the color (Longshot's 14.7,
 * 16.2.1): the pixel the HSYNC's black starts at, the one the color
 * comes back at when it ends, the one the VSYNC's black starts at; and
 * whether the monitor's C-VSYNC needs the CRTC's VSYNC (the ASICs). */
typedef struct CpcGaSyncs {
    uint8_t hsync_on, hsync_off, vsync_on;
    bool    asic_vsync;
} CpcGaSyncs;

/* A character, with the CRTC's HSYNC and VSYNC as they are in it: the
 * syncs, the pixels blanked, the interrupt counter, the mode taken from
 * the HSYNC's 3rd µs to its end (one of 2 µs takes it as it ends, one of
 * 1 µs never: Longshot's 9.3.4). */
void cpc_ga_character(CpcGa *ga, bool hsync, bool vsync, const CpcGaSyncs *syncs);

/* The CPU's acknowledge of the interrupt. */
void cpc_ga_acknowledge(CpcGa *ga);

/* The pixels of this µs the syncs blank (bit n: pixel n). */
CORE_INLINE uint16_t cpc_ga_blank(const CpcGa *ga)
{
    return ga->blank_mask;
}

/* A byte's pixels in `mode`: their pens, left first; how many (2, 4, 8). */
unsigned cpc_ga_pens(unsigned mode, uint8_t byte, uint8_t pens[8]);

/* A character's 16 pixels from its two bytes, in the mode drawn now. */
void cpc_ga_draw(const CpcGa *ga, uint8_t *pixels, uint8_t first, uint8_t second);

/* 16 pixels of one color (the border, black). */
void cpc_ga_fill(uint8_t *pixels, uint8_t color);

/* A hardware color as 0x00RRGGBB (each gun 0, 50% or 100%), and as the
 * green monitor shows it (its luminance). */
uint32_t cpc_color_rgb(unsigned color);

/* The firmware's 27 colors (BASIC's INK numbers, 0 black to 26 bright white) as hardware
 * colors. */
extern const uint8_t cpc_firmware_colors[27];
uint32_t cpc_color_green(unsigned color);

CORE_EXTERN_C_END

#endif /* EMU_CPC_CPC_GA_H */
