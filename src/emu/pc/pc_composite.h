/*
 * emu/pc/pc_composite.h - The CGA's composite output seen on an NTSC set
 * (07 §5, D-126).
 *
 * The card makes its composite signal from each dot's RGBI color at the
 * 14.318 MHz dot clock, four dots a cycle of the 3.58 MHz color carrier:
 * a chroma square wave of a phase each color has (black and white none),
 * the luma of the intensity (the old card) or of R, G, B and the
 * intensity weighed (the new card, 1985). The levels are reenigne's
 * measurements of real cards, a color held steady. The set separates luma
 * (a filter over a carrier's cycle, which notches the carrier out) and
 * demodulates the chroma against the color burst, which is color 6's
 * phase, then turns YUV into RGB.
 *
 * Not modelled: the shapes of the edges between two colors (reenigne's
 * model has a level for each pair of neighbours), the hue the 80-column
 * mode's logic delay adds; the set's controls are fixed (the levels as
 * measured, black and white at 0 and 255).
 */
#ifndef EMU_PC_PC_COMPOSITE_H
#define EMU_PC_PC_COMPOSITE_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define PC_COMPOSITE_MAX_DOTS 4352   /* a line's dots at most */

/* What a dot adds to R, G and B of the dot it is a tap of (x 4096 x 255). */
typedef struct PcCompositeTap {
    int32_t r, g, b, unused;
} PcCompositeTap;

typedef struct PcComposite {
    /* The set's filters are linear: each output dot is the sum of its five
     * taps', by tap, the carrier's phase and the color; with the color
     * burst ([1]) and without ([0], luma alone). */
    PcCompositeTap taps[2][5][4][16];
    uint8_t        dots[PC_COMPOSITE_MAX_DOTS + 4];   /* a line, its edges' dots twice more */
} PcComposite;

void pc_composite_init(PcComposite *composite, bool new_cga);

/* Dots `dots[0..count)` (RGBI colors 0-15, the first at the carrier's
 * phase 0; count at most PC_COMPOSITE_MAX_DOTS) to 0x00RRGGBB in `out`.
 * Without the color burst the set shows luma only. */
void pc_composite_line(PcComposite *composite, const uint8_t *dots, int count, bool burst,
                       uint32_t *out);

CORE_EXTERN_C_END

#endif /* EMU_PC_PC_COMPOSITE_H */
