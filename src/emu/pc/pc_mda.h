/*
 * emu/pc/pc_mda.h - IBM's Monochrome Display Adapter and the Hercules
 * Graphics Card (07 §5, D-126).
 *
 * The 6845 (pc_6845; index 3B4h, data 3B5h, seen four times in
 * 3B0h-3B7h) at 16.257 MHz, the mode control register (3B8h: bit 3 video
 * on, bit 5 blinking; the Hercules' bit 1 graphics and bit 7 the page
 * shown) and the status register (3BAh: bit 0 the horizontal sync; the
 * Hercules' bit 7 low in the vertical retrace, bits 4-6 its card's id,
 * 0). The MDA's 4 KB at B0000h are seen all over B0000h-B7FFFh; the
 * Hercules' 64 KB are two pages, B0000h and B8000h, the second one there
 * only when the configuration switch (3BFh, write-only: bit 0 allows
 * graphics, bit 1 the second page) allows it.
 *
 * Text: 80x25 characters of 9x14 dots (720x350) from the card's ROM
 * (pc_font's 8x14 characters, the ninth column the eighth's in C0h-DFh,
 * the line characters, else the background); attributes: 00h, 08h, 80h,
 * 88h invisible, 70h reverse, bit 3 bright, foreground 1 underlined (scan
 * line 12), bit 7 blinking (mode bit 5) or the reverse's bright
 * background. Graphics (Hercules): a bit a dot, 16 dots a character, four
 * banks of 8 KB by the scan line (720x348 by the BIOS-less setting
 * programs make). The card's signal is monochrome: the picture is grey,
 * normal and bright; a monitor's tint is not the card's (D-126).
 *
 * Not modelled: the status register's video bit (bit 3), the light pen,
 * the Hercules InColor and Plus (their RAM fonts).
 */
#ifndef EMU_PC_PC_MDA_H
#define EMU_PC_PC_MDA_H

#include "emu/pc/pc_6845.h"
#include "emu/pc/pc_raster.h"

CORE_EXTERN_C_BEGIN

#define PC_MDA_VRAM_SIZE 0x10000u   /* the Hercules'; the MDA uses 4 KB */
#define PC_MDA_FIRST     0xB0000u
#define PC_MDA_LAST      0xBFFFFu

typedef struct PcMda {
    uint8_t   vram[PC_MDA_VRAM_SIZE];
    uint8_t   font[256 * 14];     /* the character ROM */
    Pc6845    crtc;
    uint8_t   mode, config;       /* 3B8h, 3BFh */
    bool      hercules;
    uint64_t  changes;            /* writes that may change the picture */
    PcRaster  raster;
} PcMda;

void pc_mda_init(PcMda *mda, EmuSched *sched, uint64_t master_hz);
void pc_mda_fini(PcMda *mda);
/* The card (an MDA, or a Hercules with `hercules`) at a power-on. */
void pc_mda_reset(PcMda *mda, bool hercules);

/* Ports 3B0h-3BFh. With `take` false a read only looks. */
uint8_t pc_mda_read(PcMda *mda, uint16_t port, bool take);
void    pc_mda_write(PcMda *mda, uint16_t port, uint8_t value);

/* Where `address` (B0000h-BFFFFh) is in the card's memory, or -1 where
 * nothing answers. */
CORE_INLINE int32_t pc_mda_offset(const PcMda *mda, uint32_t address)
{
    if (address < 0xB8000u) {
        return (int32_t)((address - PC_MDA_FIRST) & (mda->hercules ? 0x7FFFu : 0x0FFFu));
    }
    return mda->hercules && (mda->config & 0x02) ? (int32_t)(0x8000u + (address & 0x7FFFu)) : -1;
}

CORE_INLINE uint8_t pc_mda_mem_read(const PcMda *mda, uint32_t address)
{
    int32_t at = pc_mda_offset(mda, address);
    return at >= 0 ? mda->vram[at] : 0xFF;
}

CORE_INLINE void pc_mda_mem_write(PcMda *mda, uint32_t address, uint8_t value)
{
    int32_t at = pc_mda_offset(mda, address);
    if (at >= 0) {
        mda->vram[at] = value;
        mda->changes++;
    }
}

bool     pc_mda_text(const PcMda *mda, PcVideoText *out);
void     pc_mda_text_cell(const PcMda *mda, const PcVideoText *text, unsigned index,
                          uint8_t *ch, uint8_t *attr);
void     pc_mda_picture_size(const PcMda *mda, int *width, int *height);
uint64_t pc_mda_picture_key(const PcMda *mda);
bool     pc_mda_render(PcMda *mda, uint32_t *pixels, int stride, int width, int height);
void     pc_mda_redraw(PcMda *mda);

/* Frames shown since the start. */
uint64_t pc_mda_frames(const PcMda *mda);

CORE_EXTERN_C_END

#endif /* EMU_PC_PC_MDA_H */
