/*
 * emu/bios/bios_modes.h - The video modes of the adapters' BIOSes (the
 * tables behind INT 10h AH=00h; bios_modes.c).
 */
#ifndef EMU_BIOS_BIOS_MODES_H
#define EMU_BIOS_BIOS_MODES_H

#include "emu/pc/pc_video.h"

/* The adapters a mode is on (bits by PcVideoAdapter). */
#define ON_VGA (1u << PC_VIDEO_VGA)
#define ON_EGA (1u << PC_VIDEO_EGA)
#define ON_CGA (1u << PC_VIDEO_CGA)
#define ON_SVGA (1u << PC_VIDEO_SVGA)
#define ON_MDA (1u << PC_VIDEO_MDA)
#define ON_HERCULES (1u << PC_VIDEO_HERCULES)

/* What a video mode is: text, 16-color planar, 256 colors, the CGA's
 * interleaved 4-color (modes 4, 5) and 2-color (mode 6) pictures, or a
 * VBE mode (where the BIOS draws nothing). */
enum { BIOS_TEXT, BIOS_PLANAR, BIOS_256, BIOS_CGA4, BIOS_CGA2, BIOS_VBE };

/* What the DAC is loaded with at a mode set (none: the EGA, the CGA, the
 * MDA and the Hercules have none). */
enum { DAC_NONE, DAC_EGA, DAC_CGA, DAC_MONO, DAC_256 };

typedef struct BiosVideoMode {
    uint8_t  adapters;       /* ON_* */
    uint8_t  mode;
    uint8_t  kind;           /* BIOS_TEXT ... */
    uint8_t  columns;
    uint8_t  rows;
    uint8_t  char_height;
    uint16_t page_size;
    bool     mono;
    uint8_t  dac;            /* DAC_* */
    uint8_t  mode_control;   /* the CGA's or MDA's mode register (data area 65h) */
    uint8_t  misc;
    uint8_t  seq[4];         /* sequencer 1-4 */
    uint8_t  crtc[25];
    uint8_t  attr[20];
    uint8_t  gc[9];          /* (the CGA's and MDA's modes use none of the registers) */
} BiosVideoMode;

/* Mode `mode` of `adapter`'s BIOS, or NULL if it has none (the SVGA's
 * are the VGA's; its VBE modes are bios_vbe.c's). A text mode comes in
 * `lines` scan lines (200, 350, 400) where the BIOS has it so, else in
 * its only ones. */
const BiosVideoMode *bios_video_mode(PcVideoAdapter adapter, unsigned mode, unsigned lines);

#endif /* EMU_BIOS_BIOS_MODES_H */
