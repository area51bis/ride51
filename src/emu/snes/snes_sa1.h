/*
 * emu/snes/snes_sa1.h - The SA-1's boards (20 §9, D-138).
 *
 * A second 65816 (emu/w65816) at half the master clock, its time in master
 * clocks (an access 2, BW-RAM's 4, an internal cycle 2), with what the
 * chip adds around it as ares has it: the Super MMC (the ROM's four 1 MB
 * windows, for both processors), the BW-RAM (the cartridge's RAM: two
 * windows of 8 KB, linear in 40h-5Fh, a 2- or 4-bit bitmap view in
 * 60h-6Fh, its write protection), the 2 KB I-RAM, the interrupts both
 * ways with their vectors (the SA-1's from CRV, CNV and CIV; the CPU's
 * NMI and IRQ from SNV and SIV when SCNT says so), the H/V timer, the
 * DMA (normal, character conversion types 1 and 2), the arithmetic unit
 * (multiply, divide, cumulative sum) and the variable-length bit reader.
 *
 * It runs behind the CPU, caught up when the CPU touches its registers,
 * the I-RAM or the BW-RAM (always through the bus), at each run's end, and
 * while it runs every SNES_SA1_CHECK master clocks. The CPU's ROM pages
 * follow the MMC (snes_sa1_rom_page).
 *
 * Thread-safety: none; it runs on its machine's emulation thread.
 */
#ifndef EMU_SNES_SNES_SA1_H
#define EMU_SNES_SNES_SA1_H

#include "emu/common/emu_clock.h"
#include "emu/w65816/w65816.h"

CORE_EXTERN_C_BEGIN

#define SNES_SA1_IRAM  0x800u
#define SNES_SA1_CHECK 256u     /* master clocks between catch-ups while it runs */

typedef struct SnesSa1 {
    W65816   cpu;               /* `t` in master clocks from `base` */
    EmuTime  base;
    const uint8_t *rom;
    uint32_t rom_size;
    uint8_t *bwram;             /* the cartridge's RAM (NULL without) */
    uint32_t bwram_size;
    uint8_t  iram[W65816_PAGE_SIZE];   /* 2 KB; the rest of its page reads 0 */
    unsigned lines;             /* the H/V timer's frame */
    /* CCNT, SIE, the vectors, SCNT, CIE */
    bool     sa1_irq, sa1_rdyb, sa1_resb, sa1_nmi;
    uint8_t  smeg, cmeg;
    bool     cpu_irqen, chdma_irqen;
    uint16_t crv, cnv, civ, snv, siv;
    bool     cpu_ivsw, cpu_nvsw;
    bool     sa1_irqen, timer_irqen, dma_irqen, sa1_nmien;
    bool     sa1_irqcl, timer_irqcl, dma_irqcl, sa1_nmicl;
    /* the flags: SFR's (the CPU's), CFR's (the SA-1's) */
    bool     cpu_irqfl, chdma_irqfl;
    bool     sa1_irqfl, timer_irqfl, dma_irqfl, sa1_nmifl;
    /* the timer: TMC, HCNT, VCNT; its count from `timer_origin`, its next event */
    bool     hvselb, ven, hen;
    uint16_t hcnt, vcnt, hcr, vcr;
    EmuTime  timer_origin, timer_next;
    /* the MMC (CXB-FXB), the BW-RAM's maps and protection, the I-RAM's */
    uint8_t  mmc[4];
    bool     mmc_mode[4];
    uint8_t  sbm, cbm, bwp, siwp, ciwp;
    bool     sw46, swen, cwen;
    /* DMA */
    bool     dmaen, cden, cdsel, dd, chdend, cc1;   /* cc1: type 1 conversion on */
    uint8_t  sd, dmasize, dmacb;
    uint32_t dsa, dda;
    uint16_t dtc;
    bool     bbf;
    uint8_t  brf[16];
    unsigned cc2_line;
    /* the arithmetic, the bit reader */
    bool     acm, md, overflow;
    uint16_t ma, mb;
    uint64_t mr;                /* 40 bits */
    bool     hl;
    uint8_t  vb, vbit;
    uint32_t va;
    /* the CPU's IRQ from it (EMU_TIME_NEVER), and whether the CPU's ROM map changed */
    EmuTime  cpu_irq_at;
    bool     map_changed;
} SnesSa1;

/* The board's ROM and BW-RAM (the cartridge's: a power of two, or none); `lines` the
 * frame's (262, 312). */
void snes_sa1_init(SnesSa1 *s, const uint8_t *rom, uint32_t rom_size, uint8_t *bwram,
                   uint32_t bwram_size, unsigned lines);

/* Power on or /RESET at master time `now`: the SA-1 held in reset. */
void snes_sa1_reset(SnesSa1 *s, EmuTime now);

/* Run up to master time `now`. */
void snes_sa1_catch_up(SnesSa1 *s, EmuTime now);

/* Whether it runs (out of reset, not paused or stopped). */
bool snes_sa1_running(const SnesSa1 *s);

/* The CPU's side at `now`: 2200h-23FFh, 3000h-37FFh, 6000h-7FFFh by their address
 * (`bus` the open bus); the BW-RAM at 40h-4Fh by its offset. */
uint8_t snes_sa1_read(SnesSa1 *s, uint32_t address, uint8_t bus, EmuTime now);
void    snes_sa1_write(SnesSa1 *s, uint32_t address, uint8_t value, EmuTime now);
uint8_t snes_sa1_read_bwram(SnesSa1 *s, uint32_t offset, EmuTime now);
void    snes_sa1_write_bwram(SnesSa1 *s, uint32_t offset, uint8_t value, EmuTime now);

/* The ROM's 4 KB page at `address` (00h-3Fh, 80h-BFh 8000h-FFFFh; C0h-FFh) through
 * the MMC. */
const uint8_t *snes_sa1_rom_page(const SnesSa1 *s, uint32_t address);

/* The CPU's NMI or IRQ vector byte at `address` read as `value`: SNV's or SIV's when
 * SCNT switches them. */
uint8_t snes_sa1_cpu_vector(SnesSa1 *s, uint16_t address, uint8_t value, EmuTime now);

CORE_EXTERN_C_END

#endif /* EMU_SNES_SNES_SA1_H */
