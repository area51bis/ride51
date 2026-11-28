/*
 * emu/pc/pc_cga.h - IBM's Color Graphics Adapter (07 §5, D-058 step 2).
 *
 * The 6845 CRTC (index 3D4h, data 3D5h; registers 0Ch-0Fh read back, the
 * rest write-only), the mode control register (3D8h), the colour select
 * register (3D9h) and the status register (3DAh: display enable off and
 * vertical retrace, from the 6845's timings and the 14.318 MHz clock).
 * 16 KB of memory at B8000h, seen again at BC000h. The character
 * generator is the card's own ROM of 8x8 characters (pc_font), not
 * programmable.
 *
 * Picture: text in 40 or 80 columns (mode bit 0), the attribute's
 * background intensity or blinking (bit 5), the cursor of registers 10
 * and 11 (blinking by frames); graphics of 320x200 in 4 colours (bit 1;
 * colour 0 the colour select's background, 1-3 its palette and
 * intensity, or cyan, red and white with bit 2) and of 640x200 in 2
 * (bit 4: the colour select's foreground), even scan lines from the first
 * 8 KB and odd ones from the second; video off (bit 3) is black. The 16
 * colours are the RGBI monitor's, dark yellow made brown. Lines are drawn
 * as the beam passes (pc_raster), caught up before register writes.
 *
 * Not modelled: snow in 80-column text (the CPU and the display share the
 * memory without it), the composite monitor's artifact colours, the
 * border (overscan) colour, the light pen, the 6845's interlace modes and
 * skew; the vertical sync is 16 scan lines.
 */
#ifndef EMU_PC_PC_CGA_H
#define EMU_PC_PC_CGA_H

#include "emu/common/emu_sched.h"
#include "emu/pc/pc_raster.h"
#include "emu/pc/pc_video.h"

CORE_EXTERN_C_BEGIN

#define PC_CGA_VRAM_SIZE 0x4000u
#define PC_CGA_FIRST     0xB8000u   /* its memory and the copy above it */
#define PC_CGA_LAST      0xBFFFFu

typedef struct PcCga {
    uint8_t   vram[PC_CGA_VRAM_SIZE];
    uint8_t   font[256 * 8];      /* the character ROM */
    uint8_t   index, crtc[18];
    uint8_t   mode, color;        /* 3D8h, 3D9h */
    uint64_t  changes;            /* writes that may change the picture */
    EmuSched *sched;
    EmuClock  clock;              /* 14.318 MHz */
    PcRaster  raster;
} PcCga;

void pc_cga_init(PcCga *cga, EmuSched *sched, uint64_t master_hz);
void pc_cga_fini(PcCga *cga);
void pc_cga_reset(PcCga *cga);

/* Ports 3D0h-3DFh. With `take` false a read only looks. */
uint8_t pc_cga_read(PcCga *cga, uint16_t port, bool take);
void    pc_cga_write(PcCga *cga, uint16_t port, uint8_t value);

/* The CPU's accesses to B8000h-BFFFFh. */
CORE_INLINE uint8_t pc_cga_mem_read(const PcCga *cga, uint32_t address)
{
    return cga->vram[address & (PC_CGA_VRAM_SIZE - 1)];
}

CORE_INLINE void pc_cga_mem_write(PcCga *cga, uint32_t address, uint8_t value)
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
