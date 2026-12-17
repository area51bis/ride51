/*
 * emu/gsu/gsu.h - The Super FX (GSU, the MARIO chip) (20 §9, D-138).
 *
 * An interpreter of the GSU as ares has it: sixteen registers (R15 the
 * program counter, a byte prefetched: the delay slot), the prefixes
 * (ALT1-3, WITH, FROM, TO) as SFR's bits, the 512-byte instruction cache,
 * the ROM buffer (R14, GETB and GETC) and the RAM buffer (stores land
 * later), PLOT and RPIX with their two pixel caches over the bitplanes of
 * the screen's characters, the multipliers' extra time.
 *
 * Time `t` counts the chip's clocks (21.44 MHz): a cached opcode 1 or 2
 * (CLSR), a byte from ROM or RAM 5 or 6; a run goes on while GO is set,
 * idles to its end without it.
 *
 * The CPU takes the ROM and the RAM from it by clearing SCMR's RON and RAN
 * (ares's): an access of the GSU to one it has not then waits until SCMR
 * gives it back, the instruction run again from its start (its registers
 * kept from before it, as SCMR's are clear only while the CPU uses them).
 *
 * The board's memories: the cartridge's ROM (banks 00h-3Fh as LoROM's
 * halves, 40h-5Fh whole) and RAM (70h-71h), both the owner's.
 *
 * Thread-safety: none; it runs on its machine's emulation thread.
 */
#ifndef EMU_GSU_GSU_H
#define EMU_GSU_GSU_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

/* SFR's bits. */
#define GSU_SFR_Z    0x0002u
#define GSU_SFR_CY   0x0004u
#define GSU_SFR_S    0x0008u
#define GSU_SFR_OV   0x0010u
#define GSU_SFR_G    0x0020u   /* GO: running */
#define GSU_SFR_R    0x0040u   /* the ROM buffer filling */
#define GSU_SFR_ALT1 0x0100u
#define GSU_SFR_ALT2 0x0200u
#define GSU_SFR_IL   0x0400u
#define GSU_SFR_IH   0x0800u
#define GSU_SFR_B    0x1000u   /* WITH */
#define GSU_SFR_IRQ  0x8000u

typedef struct GsuPixelCache {
    uint16_t offset;    /* y x 32 + x / 8; FFFFh none */
    uint8_t  pending;   /* the pixels plotted, a bit each (bit 7 the leftmost) */
    uint8_t  data[8];
} GsuPixelCache;

typedef struct Gsu {
    uint16_t r[16];
    uint16_t sfr;
    unsigned sreg, dreg;              /* FROM's and TO's */
    unsigned modified;                /* the registers written by the instruction */
    uint8_t  pipeline;                /* the opcode prefetched */
    uint16_t ramaddr;                 /* the last RAM address (SBK's) */
    uint8_t  pbr, rombr, rambr, scbr, colr, vcr;
    uint16_t cbr;
    /* SCMR, POR, CFGR, CLSR, BRAMR */
    unsigned ht, md;
    bool     ron, ran;
    bool     por_obj, por_freeze_high, por_high_nibble, por_dither, por_transparent;
    bool     cfgr_irq, cfgr_ms0, clsr, bramr;
    /* the buffers: ready at these clocks */
    uint64_t rom_ready, ram_ready;
    uint8_t  romdr;
    uint32_t cache_valid;             /* the cache's: a bit a 16-byte line */
    GsuPixelCache pixel[2];
    /* time, and the stop's interrupt */
    uint64_t t;
    bool     irq_raised;              /* a STOP asked for the CPU's /IRQ ... */
    uint64_t irq_at;                  /* ... at this clock */
    /* SCMR's RON or RAN clear: an access refused, and the GSU waiting for SCMR */
    bool     refused, waiting;
    /* (what an instruction run again does not take back from here on) */
    uint8_t  cache[512];
    /* the board's memories */
    const uint8_t *rom;
    uint32_t rom_size, rom_mask;
    uint8_t *ram;
    uint32_t ram_mask;
} Gsu;

/* The board's ROM and RAM (sizes: the RAM's a power of two). */
void gsu_init(Gsu *g, const uint8_t *rom, uint32_t rom_size, uint8_t *ram, uint32_t ram_size);

/* Power on (the registers, the caches and buffers cleared) at clock `t`. */
void gsu_power(Gsu *g, uint64_t t);

/* Runs to clock `until` (the last instruction may end past it). */
void gsu_run(Gsu *g, uint64_t until);

/* The CPU's side: 3000h-32FFh (the address's low 10 bits). Reading 3031h clears IRQ. */
uint8_t gsu_read_io(Gsu *g, unsigned address);
void    gsu_write_io(Gsu *g, unsigned address, uint8_t value);

/* The registers' bytes without effects (the debugger's). */
uint8_t gsu_peek_io(const Gsu *g, unsigned address);

CORE_EXTERN_C_END

#endif /* EMU_GSU_GSU_H */
