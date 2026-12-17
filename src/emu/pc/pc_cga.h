/*
 * emu/pc/pc_cga.h - IBM's Color Graphics Adapter (07 §5, D-058 step 2,
 * D-126).
 *
 * The 6845 (pc_6845; index 3D4h, data 3D5h, seen four times in 3D0h-3D7h),
 * the mode control register (3D8h), the color select register (3D9h) and
 * the status register (3DAh: display enable off and vertical retrace, from
 * the 6845's timings and the 14.318 MHz clock). 16 KB of memory at
 * B8000h, seen again at BC000h. The character generator is the card's own
 * ROM of 8x8 characters (pc_font), not programmable.
 *
 * Picture: text in 40 or 80 columns (mode bit 0), the attribute's
 * background intensity or blinking (bit 5), the cursor of registers 10
 * and 11 (blinking by frames); graphics of 320x200 in 4 colors (bit 1;
 * color 0 the color select's background, 1-3 its palette and
 * intensity, or cyan, red and white with bit 2) and of 640x200 in 2
 * (bit 4: the color select's foreground), even scan lines from the first
 * 8 KB and odd ones from the second; video off (bit 3) is black. Around it
 * the border, in the color select's color (black in 640x200). A line is
 * 14.318 MHz dots (320x200 is 640 wide): on the RGBI monitor the 16 colors
 * (dark yellow made brown), on a composite one the signal of the old or
 * the new card decoded (pc_composite; mode bit 2 takes the chroma away).
 * Lines are drawn as the beam passes (pc_raster), caught up before
 * register writes.
 *
 * Snow: in 80-column text the CPU and the display share the memory
 * without arbitration; an access while a character is displayed puts the
 * CPU's byte on the screen as that character and its attribute, for
 * that scan line.
 *
 * Not modelled: the light pen; the border's width is a monitor's, not
 * the 6845's sync positions.
 */
#ifndef EMU_PC_PC_CGA_H
#define EMU_PC_PC_CGA_H

#include "emu/pc/pc_6845.h"
#include "emu/pc/pc_composite.h"
#include "emu/pc/pc_raster.h"

CORE_EXTERN_C_BEGIN

#define PC_CGA_VRAM_SIZE 0x4000u
#define PC_CGA_FIRST     0xB8000u   /* its memory and the copy above it */
#define PC_CGA_LAST      0xBFFFFu

#define PC_CGA_BORDER_X  48u        /* dots of border left and right */
#define PC_CGA_BORDER_Y  16u        /* lines above and below */
#define PC_CGA_MAX_DOTS  (255u * 16u + 2u * PC_CGA_BORDER_X)   /* <= PC_COMPOSITE_MAX_DOTS */
#define PC_CGA_MAX_SNOW  1024u

/* A CPU access shown on the screen: picture line, character, byte. */
typedef struct PcCgaSnow {
    uint16_t y;
    uint8_t  column, byte;
} PcCgaSnow;

typedef struct PcCga {
    uint8_t     vram[PC_CGA_VRAM_SIZE];
    uint8_t     font[256 * 8];    /* the character ROM */
    Pc6845      crtc;
    uint8_t     mode, color;      /* 3D8h, 3D9h */
    PcVideoMonitor monitor;
    bool        snowy;            /* 80-column text: accesses snow */
    uint64_t    changes;          /* writes that may change the picture */
    uint64_t    snow_frame;
    unsigned    snow_count;
    PcCgaSnow   snow[PC_CGA_MAX_SNOW];
    PcComposite composite[2];     /* the old card's signal, the new one's */
    uint8_t     dots[PC_CGA_MAX_DOTS];   /* a line's colors */
    PcRaster    raster;
} PcCga;

void pc_cga_init(PcCga *cga, EmuSched *sched, uint64_t master_hz);
void pc_cga_fini(PcCga *cga);
void pc_cga_reset(PcCga *cga);
void pc_cga_set_monitor(PcCga *cga, PcVideoMonitor monitor);

/* Ports 3D0h-3DFh. With `take` false a read only looks. */
uint8_t pc_cga_read(PcCga *cga, uint16_t port, bool take);
void    pc_cga_write(PcCga *cga, uint16_t port, uint8_t value);

/* A CPU access in 80-column text (snow). */
void pc_cga_snow(PcCga *cga, uint8_t byte);

/* The CPU's accesses to B8000h-BFFFFh; a peek is a debugger's look. */
CORE_INLINE uint8_t pc_cga_mem_peek(const PcCga *cga, uint32_t address)
{
    return cga->vram[address & (PC_CGA_VRAM_SIZE - 1)];
}

CORE_INLINE uint8_t pc_cga_mem_read(PcCga *cga, uint32_t address)
{
    uint8_t value = cga->vram[address & (PC_CGA_VRAM_SIZE - 1)];
    if (cga->snowy) {
        pc_cga_snow(cga, value);
    }
    return value;
}

CORE_INLINE void pc_cga_mem_write(PcCga *cga, uint32_t address, uint8_t value)
{
    cga->vram[address & (PC_CGA_VRAM_SIZE - 1)] = value;
    cga->changes++;
    if (cga->snowy) {
        pc_cga_snow(cga, value);
    }
}

/* A driver's write, without snow (pc_video_poke). */
CORE_INLINE void pc_cga_mem_poke(PcCga *cga, uint32_t address, uint8_t value)
{
    cga->vram[address & (PC_CGA_VRAM_SIZE - 1)] = value;
    cga->changes++;
}

bool     pc_cga_text(const PcCga *cga, PcVideoText *out);
void     pc_cga_text_cell(const PcCga *cga, const PcVideoText *text, unsigned index,
                          uint8_t *ch, uint8_t *attr);
void     pc_cga_picture_size(const PcCga *cga, int *width, int *height);
uint64_t pc_cga_picture_key(const PcCga *cga);
bool     pc_cga_render(PcCga *cga, uint32_t *pixels, int stride, int width, int height);
void     pc_cga_redraw(PcCga *cga);   /* the whole frame as now (pc_raster_redraw) */

/* Frames shown since the start. */
uint64_t pc_cga_frames(const PcCga *cga);

CORE_EXTERN_C_END

#endif /* EMU_PC_PC_CGA_H */
