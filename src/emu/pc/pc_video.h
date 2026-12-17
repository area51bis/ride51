/*
 * emu/pc/pc_video.h - The machine's video adapter, whichever it is (07 §5,
 * D-058).
 *
 * The machine has one adapter, chosen in its configuration: the CGA
 * (pc_cga), the MDA or the Hercules card (pc_mda), or the EGA, the VGA or
 * the SVGA, an S3 Trio64 (models of pc_vga). The front ends and
 * the HLE layers ask for the picture, the text and the screen's memory
 * through these functions, which go to the adapter the machine has.
 */
#ifndef EMU_PC_PC_VIDEO_H
#define EMU_PC_PC_VIDEO_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

struct PcMachine;

typedef enum PcVideoAdapter {
    PC_VIDEO_VGA,          /* the default */
    PC_VIDEO_EGA,
    PC_VIDEO_CGA,
    PC_VIDEO_SVGA,         /* an S3 Trio64 with 4 MB and the VBE BIOS */
    PC_VIDEO_MDA,          /* IBM's Monochrome Display Adapter */
    PC_VIDEO_HERCULES,     /* the Hercules Graphics Card */
    PC_VIDEO_ADAPTER_COUNT
} PcVideoAdapter;

/* The adapter's name as options and menus give it ("vga", "ega", "cga",
 * "svga", "mda", "hercules"), and back (false if unknown). */
const char *pc_video_adapter_name(PcVideoAdapter adapter);
bool        pc_video_adapter_parse(const char *name, PcVideoAdapter *adapter);

/* The card an adapter is: the VGA's core (the EGA, the VGA, the SVGA),
 * the CGA, or the MDA's (the MDA, the Hercules). */
typedef enum PcVideoCard { PC_VIDEO_CARD_VGA, PC_VIDEO_CARD_CGA, PC_VIDEO_CARD_MDA } PcVideoCard;

CORE_INLINE PcVideoCard pc_video_card(PcVideoAdapter adapter)
{
    switch (adapter) {
    case PC_VIDEO_CGA:      return PC_VIDEO_CARD_CGA;
    case PC_VIDEO_MDA:
    case PC_VIDEO_HERCULES: return PC_VIDEO_CARD_MDA;
    default:                return PC_VIDEO_CARD_VGA;
    }
}

/* The monitor on the CGA (D-126): its RGBI one, or a composite one on
 * the old card's signal or on the new card's (the other cards have one
 * kind of monitor each). */
typedef enum PcVideoMonitor {
    PC_VIDEO_MONITOR_RGB,        /* the default */
    PC_VIDEO_MONITOR_COMPOSITE,
    PC_VIDEO_MONITOR_COMPOSITE_NEW,
    PC_VIDEO_MONITOR_COUNT
} PcVideoMonitor;

/* "rgb", "composite", "composite-new", and back. */
const char *pc_video_monitor_name(PcVideoMonitor monitor);
bool        pc_video_monitor_parse(const char *name, PcVideoMonitor *monitor);

/* The text on screen, as the registers describe it. */
typedef struct PcVideoText {
    unsigned columns, rows;
    unsigned char_height;      /* scan lines per character row */
    unsigned start;            /* CRTC start address */
    unsigned pitch;            /* CRTC address units from one row to the next */
    unsigned cursor;           /* cell index from the start, or UINT_MAX if hidden */
    unsigned cursor_start, cursor_end;   /* scan lines */
    bool     mono;
} PcVideoText;

/* Fills `out` and returns true in a text mode. */
bool pc_video_text(const struct PcMachine *machine, PcVideoText *out);

/* Character and attribute of cell `index` (from the start) of `text`. */
void pc_video_text_cell(const struct PcMachine *machine, const PcVideoText *text,
                        unsigned index, uint8_t *ch, uint8_t *attr);

/* The size in pixels of the picture the registers describe (0x0 when
 * nothing can be drawn). */
void pc_video_picture_size(const struct PcMachine *machine, int *width, int *height);

/* A value that changes whenever what is shown may change: draw again
 * only then. */
uint64_t pc_video_picture_key(const struct PcMachine *machine);

/* The picture now (0x00RRGGBB, `stride` pixels per row), cut to `width` x
 * `height`; false (and black) when nothing can be drawn. */
bool pc_video_render(struct PcMachine *machine, uint32_t *pixels, int stride, int width,
                     int height);
/* The whole frame drawn again as memory and registers are now, for a machine stopped in the
 * middle of a frame (a debugger's stop): render then shows what the program drew up to
 * there, as a monitor goes on showing it. */
void pc_video_redraw(struct PcMachine *machine);

/* A byte of the screen's memory at `address` (B0000h-BFFFFh) as the CPU
 * reads it in the current mode, and writing one there, without the
 * adapter's latches or write logic: for drivers that draw on the screen
 * without disturbing a program's registers (the mouse's cursor in text
 * and CGA modes). */
uint8_t pc_video_peek(const struct PcMachine *machine, uint32_t address);
void    pc_video_poke(struct PcMachine *machine, uint32_t address, uint8_t value);

CORE_EXTERN_C_END

#endif /* EMU_PC_PC_VIDEO_H */
