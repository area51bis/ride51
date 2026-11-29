/*
 * emu/zx/zx_ula.h - The Spectrum's ULA (06 §2, D-052 step 2).
 *
 * Video, contention, the floating bus and port FEh (border, EAR/MIC out,
 * keyboard and EAR in).
 *
 * Video is drawn lazily: the picture is drawn up to a T-state just before
 * anything that changes it (a write to screen memory, a new border), in
 * blocks of 4 T-states (8 pixels), the unit the ULA reads the screen and
 * changes the border in. Mid-line changes of attributes and border
 * (multicolour, border effects) come out where they happen, with no work
 * per T-state.
 *
 * The picture is the whole visible frame, 352x296: 48 pixels of border
 * left and right, 48 lines above and 56 below the 256x192 screen (a
 * frame too short for them, the Pentagon's with 48 lines of border below,
 * shows the rest black, as its retrace is). Pixels
 * are colour indices 0-15 (8-15 bright); zx_ula_palette gives RGB.
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_ZX_ZX_ULA_H
#define EMU_ZX_ZX_ULA_H

#include "emu/zx/zx_model.h"

CORE_EXTERN_C_BEGIN

#define ZX_PICTURE_WIDTH  352
#define ZX_PICTURE_HEIGHT 296
#define ZX_BORDER_LEFT    48
#define ZX_BORDER_TOP     48
#define ZX_SCREEN_BYTES   6912   /* bitmap 6144 + attributes 768 */

/* Contention is looked up past the frame's end (the last instruction of a
 * frame overruns it); those entries are zero. */
#define ZX_CONTENTION_SLACK 256

typedef struct ZxUla {
    const ZxModel *model;
    const uint8_t *screen;          /* the 6912 bytes the ULA shows */
    uint32_t screen_tstate;         /* the model's, one later with late timings */
    uint32_t contention_tstate;
    uint32_t floating_tstate;
    bool     late;                  /* late timings */
    uint8_t  pixels[ZX_PICTURE_HEIGHT][ZX_PICTURE_WIDTH];
    uint32_t next_block;            /* the next 8-pixel block to draw this frame */
    int32_t  top_tstate;            /* T-state of the picture's first block; below 0 when
                                     * its top border is the previous frame's end (the
                                     * Inves: /INT as the paper begins) */
    bool     next_begun;            /* (top_tstate below 0) the next frame's picture is
                                     * being drawn at this frame's end */
    uint32_t blank_block;           /* the first block past the frame's end (the
                                     * vertical retrace, black: the Pentagon's last
                                     * 8 lines; BLOCKS: none) */
    uint8_t  border;                /* 0-7 */
    uint8_t  out;                   /* the last byte written to port FEh */
    uint8_t  keys[8];               /* by half row, bit n set: key n pressed */
    bool     ear_in;                /* the EAR socket's level (a tape) */
    bool     ear_in_connected;      /* else bit 6 reads as the board's issue gives */
    bool     issue2;                /* no tape: bit 6 reads 1 (issue 2), else the
                                     * EAR output, bit 4 of `out` (issue 3) */
    uint32_t frames;                /* complete frames: FLASH swaps every 16 */
    uint64_t changes;               /* counts what changes the picture */
    uint8_t *contention;            /* wait states by frame T-state (+ slack) */
} ZxUla;

void zx_ula_init(ZxUla *ula, const ZxModel *model, const uint8_t *screen);
void zx_ula_fini(ZxUla *ula);
void zx_ula_reset(ZxUla *ula);

/* Late timings, as many machines are when cold (06 §2): on a model whose
 * late timings are ZX_LATE_ULA, the ULA one T-state later than the
 * model's (its picture, contention and floating bus); on the others the
 * machine takes /INT early (zx_machine). */
void zx_ula_set_late(ZxUla *ula, bool late);

/* The ULA shows other memory from an I/O write at `t` on (the 128K's
 * shadow screen): as for a new border, the block being shown at `t` is
 * the first one read from it. */
void zx_ula_set_screen(ZxUla *ula, uint32_t t, const uint8_t *screen);

/* Wait states of a contended access starting at frame T-state `t`. */
CORE_INLINE unsigned zx_ula_delay(const ZxUla *ula, uint32_t t)
{
    return t < ula->model->frame_tstates + ZX_CONTENTION_SLACK ? ula->contention[t] : 0u;
}

/* Draws the picture up to frame T-state `t`: the blocks the ULA has read
 * (or the border has reached) before it. */
void zx_ula_draw_to(ZxUla *ula, uint32_t t);

/* The CPU's refresh cycle (an M1's T3, at frame T-state `t3`) put I and
 * the low bits of `r` on the bus while I points at contended memory: if
 * it meets the ULA's screen fetch it disturbs it (Weiv's research, 2022,
 * checked on 48K, 128K and +2 machines). Two T-states before the ULA reads
 * a pair of cells, the first pair is read with R's bits 6-0 as the low
 * bits of its addresses, from `snow` (the memory the refresh selects:
 * snow); while it reads the first pair, the second is not read and the
 * first is shown again (the double effect). */
void zx_ula_refresh(ZxUla *ula, uint32_t t3, uint8_t r, const uint8_t *snow);

/* Ends the frame: draws the rest, counts it (FLASH), starts the next. */
void zx_ula_end_frame(ZxUla *ula);

/* A write to the screen's memory by a memory cycle starting at `t` (its
 * wait states taken): the byte is written at the cycle's end (t + 3), so
 * the blocks that started before `t` keep the old byte and the one being
 * shown then takes the new one. */
CORE_INLINE void zx_ula_screen_write(ZxUla *ula, uint32_t t)
{
    zx_ula_draw_to(ula, t);
    ula->changes++;
}

/* Port FEh: a write at `t` (the I/O cycle's second T-state, where the
 * ULA latches it), and a read (`high` the port's high byte). A new border
 * colour shows from the 8-pixel block being shown at `t`. */
void    zx_ula_write(ZxUla *ula, uint32_t t, uint8_t value);
uint8_t zx_ula_read(const ZxUla *ula, uint8_t high);

/* What the floating bus holds at frame T-state `t` (FFh between fetches). */
uint8_t zx_ula_floating(const ZxUla *ula, uint32_t t);

/* The last byte the ULA fetched from the screen at or before frame
 * T-state `t`, and when (`*when`, a frame T-state; below 0: the previous
 * frame's last fetch): the +2A's latched bus. Its fetches are the four
 * T-states from floating_tstate of each 8 (bitmap, attribute, bitmap,
 * attribute) of the 192 screen lines; the byte is read from the screen as
 * it is now. */
uint8_t zx_ula_last_fetch(const ZxUla *ula, uint32_t t, int64_t *when);

/* The 16 colours as 0x00RRGGBB. */
extern const uint32_t zx_ula_palette[16];

/* The picture (0x00RRGGBB, `stride` pixels per row), the last complete
 * frame's and the current one's drawn part. */
void zx_ula_render(const ZxUla *ula, uint32_t *pixels, int stride);

CORE_EXTERN_C_END

#endif /* EMU_ZX_ZX_ULA_H */
