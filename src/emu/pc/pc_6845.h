/*
 * emu/pc/pc_6845.h - Motorola's 6845 CRT controller, as the CGA, the MDA
 * and the Hercules card have it (07 §5, D-126).
 *
 * Its 18 registers behind an index (the adapter decodes the ports), and
 * what they make of the adapter's dot clock: the frame's lines, the beam
 * and the status bits, the start address, the cursor and the text they
 * describe. The adapter says how many dots a character is (its mode
 * register chooses), the 6845 counts characters.
 *
 * Not modelled: interlace and skew (registers 8's bits), the light pen;
 * the vertical sync is 16 scan lines, as on the 6845.
 */
#ifndef EMU_PC_PC_6845_H
#define EMU_PC_PC_6845_H

#include "emu/common/emu_sched.h"
#include "emu/pc/pc_video.h"

CORE_EXTERN_C_BEGIN

typedef struct Pc6845 {
    uint8_t   index, reg[18];
    unsigned  char_dots;      /* dots a character, the adapter's choice */
    EmuSched *sched;
    EmuClock  clock;          /* the adapter's dot clock */
} Pc6845;

/* Where the beam is (pc_6845_status). */
enum { PC_6845_BLANK = 0x01, PC_6845_HSYNC = 0x02, PC_6845_VSYNC = 0x04 };

void pc_6845_init(Pc6845 *crtc, EmuSched *sched, uint64_t dot_hz, uint64_t master_hz);
void pc_6845_reset(Pc6845 *crtc);

/* The index register and the data register (a write to an absent
 * register is lost; only 0Ch-0Fh read back, the rest read 0). */
CORE_INLINE void pc_6845_select(Pc6845 *crtc, uint8_t value)
{
    crtc->index = value & 0x1F;
}

CORE_INLINE bool pc_6845_present(const Pc6845 *crtc)
{
    return crtc->index < sizeof(crtc->reg);
}

CORE_INLINE void pc_6845_write(Pc6845 *crtc, uint8_t value)
{
    crtc->reg[crtc->index] = value;
}

CORE_INLINE uint8_t pc_6845_read(const Pc6845 *crtc)
{
    return crtc->index >= 12 && crtc->index <= 17 ? crtc->reg[crtc->index] : 0;
}

/* Scan lines a character row. */
CORE_INLINE unsigned pc_6845_scans(const Pc6845 *crtc)
{
    return (crtc->reg[9] & 0x1Fu) + 1u;
}

/* Characters displayed a line, and their dots. */
CORE_INLINE unsigned pc_6845_columns(const Pc6845 *crtc)
{
    return crtc->reg[1];
}

CORE_INLINE unsigned pc_6845_display_dots(const Pc6845 *crtc)
{
    return crtc->reg[1] * crtc->char_dots;
}

/* Scan lines displayed, and in the whole frame. */
CORE_INLINE unsigned pc_6845_display_lines(const Pc6845 *crtc)
{
    return (crtc->reg[6] & 0x7Fu) * pc_6845_scans(crtc);
}

unsigned pc_6845_frame_lines(const Pc6845 *crtc);

/* The memory address of the first character (14 bits). */
CORE_INLINE unsigned pc_6845_start(const Pc6845 *crtc)
{
    return (unsigned)(crtc->reg[12] & 0x3F) << 8 | crtc->reg[13];
}

/* The beam now: the frame since the start, its scan line and the dot in
 * the line, counting the frame from `lead` lines before the first
 * displayed one (a picture with a border above it). */
void pc_6845_beam(const Pc6845 *crtc, unsigned lead, uint64_t *frame, unsigned *line,
                  unsigned *dot);

/* PC_6845_* of the beam now: off the displayed area, in a sync. */
unsigned pc_6845_status(const Pc6845 *crtc);

/* The text the registers describe (columns, rows, cell height, start,
 * cursor and its lines; `mono` false). */
void pc_6845_text(const Pc6845 *crtc, PcVideoText *out);

/* Whether the cursor is shown on frame `frame` (registers 10's bits 5-6:
 * on, off, blinking every 16 or 32 frames). */
bool pc_6845_cursor_on(const Pc6845 *crtc, uint64_t frame);

CORE_EXTERN_C_END

#endif /* EMU_PC_PC_6845_H */
