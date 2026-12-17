/*
 * emu/md/md_vdp.h - The Mega Drive's VDP, the 315-5313 (21 §4, D-149).
 *
 * Its ports (C00000h-C0001Fh, mirrored to DFFFFFh): data, control (the
 * registers, the address and its code in two words), the status, the HV
 * counter, the PSG (C00011h-C00017h, written; the machine's SN76489);
 * VRAM's 64 KB, CRAM's 64 colors, VSRAM's 40 words.
 *
 * Mode 5's picture: planes A and B (32, 64 or 128 cells; scrolled whole,
 * by cells or by lines across, whole or by 2-cell columns down: the
 * columns follow the plane's scroll across, the partial one at the left
 * by VSRAM's last column ANDed in H40, unscrolled in H32), the
 * window in place of plane A, 80 sprites (64 in H32) linked in a list, at
 * most 20 (16) and 40 (32) cells of them a line, masked by an x of 0, their
 * collisions; priority; shadow and highlight; interlace mode 2's 8 x 16
 * tiles; 256 or 320 pixels across, 224 or 240 lines.
 *
 * Mode 4 (register 1's M5 clear; the Master System's picture, emu/tms9918's
 * TmsMode4 made from it): 192 lines, 256 pixels (H40's others the
 * backdrop); its 16 KB by its own addresses on VRAM's words (Charles
 * MacDonald, 2013: its bit 0 swaps the word's bytes, bits 1-8 are VRAM's
 * 2-9, bit 9 VRAM's 1), an even byte a word's low one (Genesis Plus GX's
 * order: not confirmed on the console); the control port's one word, the
 * address stepped by register 15 + 1; CRAM's 32 colors written as BBGGRR in
 * the word's low bits; the V counter as the Master System's (DAh, then D5h;
 * PAL: F2h, then BAh); the interrupts not acknowledged by the 68000's, the
 * status read clears them. Registers 11-23 are not written in it.
 *
 * Colors: the DAC's 15 levels (BlastEm's table, measured on a console), a
 * component c at level 2c, shadowed at c, highlighted at c + 7.
 *
 * Drawn lazily: a line is made from the registers, VRAM and VSRAM as they
 * are when its first pixel is due, its colors looked up in CRAM as each
 * pixel is due (a color changed mid-line shows from its dot on).
 *
 * Time (Kabuto's hardware notes): a line is 3420 master cycles, its H
 * counter 342 pixels of 10 (H32) or 420 of 8, 30 of them 10 in the
 * horizontal sync (H40). A line starts as the V counter steps (H counter
 * 10Ah in H32, 14Ah in H40); its first pixel is at H counter 0. HINT's
 * counter steps on each line of the picture (reloaded from register 10 on
 * the others), its interrupt (level 4) when it passes 0; VINT (level 6)
 * and the F flag at H counter 2 of the first line under the picture.
 *
 * The 128 KB mode (register 1's bit 7, for the development boards' VRAM),
 * on the console's 64 KB: a VRAM write one slot, its word's low byte
 * stored at the address's lines rearranged (BlastEm's: bits 2-9 kept, 11-16
 * to 10-15, 10 to 1, 1 to 0, then bit 0 flipped).
 *
 * The FIFO: the data port's writes wait in it (4 of them) and land in the
 * line's access slots, 16 (H32) or 18 (H40) in the picture's lines at
 * their places (the slot map, BlastEm's), 167 or 205 in the others spread
 * evenly, a VRAM word taking two; a write to a full FIFO
 * waits for its oldest to land, a read for it to empty (the 68000 or the
 * Z80 held meanwhile); the status says empty and full.
 *
 * DMA: from the 68000's space (the CPU held on the bus till it ends),
 * VRAM fill (after the data port's next write), VRAM copy, in the access
 * slots after the FIFO's writes, a VRAM word or a copied byte taking two.
 *
 * Thread-safety: none; the machine's thread.
 */
#ifndef EMU_MD_MD_VDP_H
#define EMU_MD_MD_VDP_H

#include "emu/common/emu_clock.h"
#include "emu/tms9918/tms9918.h"

CORE_EXTERN_C_BEGIN

#define MD_VRAM_SIZE      0x10000u
#define MD_CRAM_COLORS    64u
#define MD_VSRAM_WORDS    40u
#define MD_VDP_REGISTERS  24u
#define MD_SPRITES        80u
#define MD_FIFO           4u
#define MD_ACTIVE_SLOTS   18u      /* a picture line's access slots at most (H40's) */
#define MD_PICTURE_WIDTH  320
#define MD_PICTURE_HEIGHT 480      /* interlace mode 2's 240 lines twice */

/* The status register's bits. */
#define MD_STATUS_PAL       0x0001u
#define MD_STATUS_DMA       0x0002u
#define MD_STATUS_HBLANK    0x0004u
#define MD_STATUS_VBLANK    0x0008u
#define MD_STATUS_ODD       0x0010u
#define MD_STATUS_COLLISION 0x0020u
#define MD_STATUS_OVERFLOW  0x0040u
#define MD_STATUS_VINT      0x0080u   /* F */
#define MD_STATUS_FIFO_FULL 0x0100u
#define MD_STATUS_FIFO_EMPTY 0x0200u

struct MdMachine;

typedef enum MdDma {
    MD_DMA_NONE,
    MD_DMA_68K,        /* from the 68000's space */
    MD_DMA_FILL_WAIT,  /* a fill, waiting for the data port's write */
    MD_DMA_FILL,
    MD_DMA_COPY
} MdDma;

/* A data port's write waiting in the FIFO: where, what, when it lands. */
typedef struct MdFifoEntry {
    EmuTime  at;
    uint32_t address;
    uint16_t value;
    uint8_t  code;
} MdFifoEntry;

typedef struct MdVdp {
    uint8_t  reg[MD_VDP_REGISTERS];
    bool     second;              /* the control port's next word is the address's second */
    uint8_t  code;                /* CD5-CD0 */
    uint32_t address;             /* 17 bits (A16 for the 128 KB mode) */
    uint16_t sticky;              /* the status's collision, overflow and F */
    bool     hint_pending;
    int      hint_counter;
    uint16_t hv_latched;          /* the HV counter while register 0's M3 holds it */
    /* The FIFO: its writes in order from `fifo_head`, the last's landing. */
    MdFifoEntry fifo[MD_FIFO];
    unsigned fifo_head, fifo_count;
    EmuTime  fifo_free;
    uint16_t slot_offset[2][MD_ACTIVE_SLOTS];   /* a picture line's slots (H32, H40) */
    /* DMA. */
    MdDma    dma;
    uint32_t dma_left;            /* words (from the 68000), bytes (fill, copy) */
    uint32_t dma_source;          /* the 68000's byte address, or VRAM's for a copy */
    uint16_t fill;                /* the fill's word */
    EmuTime  dma_at;              /* the next unit's time */
    /* The frame. */
    unsigned vdisp;               /* the picture's lines this frame: 224 or 240 */
    bool     odd;                 /* the odd field (interlace) */
    unsigned drawn;               /* lines drawn this frame */
    bool     overflowed;          /* the last line drawn ran out of sprite cells */
    /* The line being shown: its dots (a color, bits 6-7 its shadow or highlight), how
     * many are in the picture, its row, when its first was due. */
    uint8_t  dots[MD_PICTURE_WIDTH];
    unsigned dot_width, dot_done, dot_row;
    bool     dot_h40;
    EmuTime  dot_at;
    /* The memories; the sprites' y, size and link as the VDP keeps them. */
    uint8_t  vram[MD_VRAM_SIZE];
    uint16_t cram[MD_CRAM_COLORS];
    uint16_t vsram[MD_VSRAM_WORDS];
    uint8_t  sat[MD_SPRITES * 4u];
    uint32_t colors[3][MD_CRAM_COLORS];   /* CRAM as 0x00RRGGBB: normal, shadow, highlight */
    /* Mode 4: VRAM by its addresses (made again when stale), the view its lines are made from. */
    uint8_t  m4_vram[TMS_VRAM_SIZE];
    bool     m4_stale;
    TmsMode4 m4;
    /* The picture: its rows' widths, the last complete. */
    uint32_t picture[MD_PICTURE_HEIGHT * MD_PICTURE_WIDTH];
    uint16_t row_width[MD_PICTURE_HEIGHT];
    unsigned picture_height;
    uint64_t pictures;
    EmuTime  picture_at;
} MdVdp;

/* Power on (the memories cleared) and the reset (the registers, the latch, DMA). */
void md_vdp_power_on(struct MdMachine *machine);
void md_vdp_reset(struct MdMachine *machine);

/* The ports (C00000h-DFFFFFh) at `now`; `wait` set to the master cycles the access
 * waited (the FIFO full, or not empty for a read). */
uint16_t md_vdp_read(struct MdMachine *machine, uint32_t address, unsigned flags, EmuTime now,
                     EmuTime *wait);
void     md_vdp_write(struct MdMachine *machine, uint32_t address, uint16_t value,
                      unsigned flags, EmuTime now, EmuTime *wait);

/* The machine's line event: line `line` of the frame starts at `now` (the frame's first:
 * a new field). */
void md_vdp_line(struct MdMachine *machine, unsigned line, EmuTime now);
/* VINT's time in the frame, from the frame's start. */
EmuTime md_vdp_vint_offset(const struct MdMachine *machine);
void md_vdp_vint(struct MdMachine *machine, EmuTime now);

/* The interrupt acknowledged (level 4 or 6): its flag cleared. */
void md_vdp_acknowledge(struct MdMachine *machine, unsigned level, EmuTime now);

/* The 68000 held for DMA: when it ends. */
EmuTime md_vdp_dma_end(const struct MdMachine *machine);

/* Drawn up to `now`. */
void md_vdp_catch_up(struct MdMachine *machine, EmuTime now);

/* A debugger's writes at `now`, as the ports make them: register `index`; a byte of a
 * memory (CRAM's and VSRAM's words high byte first, their unused bits kept clear). */
typedef enum MdVdpMemory { MD_VDP_VRAM, MD_VDP_CRAM, MD_VDP_VSRAM } MdVdpMemory;
void md_vdp_set_register(struct MdMachine *machine, unsigned index, uint8_t value,
                         EmuTime now);
void md_vdp_poke(struct MdMachine *machine, MdVdpMemory memory, uint32_t address,
                 uint8_t value, EmuTime now);

/* The status register and the HV counter at `now`, without effects. */
uint16_t md_vdp_status(const struct MdMachine *machine, EmuTime now);
uint16_t md_vdp_hv(const struct MdMachine *machine, EmuTime now);

CORE_EXTERN_C_END

#endif /* EMU_MD_MD_VDP_H */
