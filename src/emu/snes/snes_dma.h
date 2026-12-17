/*
 * emu/snes/snes_dma.h - The 5A22's DMA and HDMA (20 §2, D-138).
 *
 * Eight channels, each a transfer between an A-bus address and a B-bus
 * register (2100h + BBAD) in one of eight patterns of B addresses (one
 * register, two, one twice, ...). DMA moves its count of bytes (0: 65536),
 * a channel after another, 8 master cycles each; HDMA moves a few bytes a
 * line from a table of line counters, directly or through indirect
 * addresses, set up at the frame's start. Neither moves the work RAM to its
 * own port, and the A bus does not reach the B bus nor the 5A22's
 * registers (the bytes read as open bus, the writes dropped). An HDMA
 * channel stops a DMA on the same channel. The timing around them (when
 * they start, the CPU's halt) is the machine's (snes_machine.h).
 *
 * Thread-safety: none.
 */
#ifndef EMU_SNES_SNES_DMA_H
#define EMU_SNES_SNES_DMA_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define SNES_DMA_CHANNELS 8u

/* DMAP's bits. */
#define SNES_DMA_B_TO_A    0x80u   /* the direction: B bus to A bus */
#define SNES_DMA_INDIRECT  0x40u   /* HDMA through indirect addresses */
#define SNES_DMA_DECREMENT 0x10u
#define SNES_DMA_FIXED     0x08u
#define SNES_DMA_MODE      0x07u   /* the B addresses' pattern */

typedef struct SnesDmaChannel {
    uint8_t  control;        /* DMAP (43x0) */
    uint8_t  b_address;      /* BBAD (43x1) */
    uint16_t a_address;      /* A1T (43x2-3): DMA's address, HDMA's table start */
    uint8_t  a_bank;         /* A1B (43x4) */
    uint16_t count;          /* DAS (43x5-6): DMA's bytes left; HDMA's indirect address */
    uint8_t  indirect_bank;  /* DASB (43x7) */
    uint16_t table;          /* A2A (43x8-9): HDMA's table address */
    uint8_t  line_counter;   /* NTRL (43xA) */
    uint8_t  unused;         /* 43xB, 43xF */
    bool     hdma_done;      /* the table ended this frame (until the vblank) */
    bool     hdma_transfer;  /* a transfer on the next line */
} SnesDmaChannel;

struct SnesMachine;

/* A register 43x0h-43xFh: `reg` is the address's low byte. Reads of the holes give
 * `open_bus`. */
uint8_t snes_dma_read(const struct SnesMachine *machine, unsigned reg, uint8_t open_bus);
void    snes_dma_write(struct SnesMachine *machine, unsigned reg, uint8_t value);

/* The registers at power on. */
void snes_dma_power_on(struct SnesMachine *machine);

/* DMA on MDMAEN's channels, the CPU's `t` advanced by its cycles (the alignment and the
 * CPU's resynchronisation are the caller's). */
void snes_dma_run(struct SnesMachine *machine);

/* HDMA: the frame's setup, a line's transfers. */
/* The picture's end: no channel's table has ended, none has a transfer pending, whether HDMA
 * is on or not (the console does it as the next frame starts; nothing sees the difference in
 * between). The frame's setup follows only with channels on. */
void snes_dma_hdma_reset(struct SnesMachine *machine);
void snes_dma_hdma_setup(struct SnesMachine *machine);
void snes_dma_hdma_line(struct SnesMachine *machine);

/* A channel enabled for HDMA whose table has not ended. */
bool snes_dma_hdma_active(const struct SnesMachine *machine);

CORE_EXTERN_C_END

#endif /* EMU_SNES_SNES_DMA_H */
