/*
 * emu/hg51b/hg51b.h - Hitachi's HG51B S169, the Cx4 (20 §9, D-138).
 *
 * An interpreter of the chip as ares has it: the 24-bit accumulator, sixteen
 * general registers, the multiplier, the bus's address and data registers
 * with their delayed accesses, the 3 KB data RAM and the firmware's 1024-word
 * data ROM; its program in two 256-word pages of cache loaded from the bus,
 * an eight-deep call stack; and its interface (cache base and program page,
 * DMA, wait states, suspend, the vectors, the registers seen from outside).
 *
 * Time `t` counts the chip's clocks: an instruction 1, a jump taken 3, a
 * bus access its wait states (the ROM's or the RAM's, set by the CPU).
 * The board's bus: its ROM, RAM, the data RAM and the interface's registers.
 *
 * Thread-safety: none; it runs on its machine's emulation thread.
 */
#ifndef EMU_HG51B_HG51B_H
#define EMU_HG51B_HG51B_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define HG51B_DATA_ROM 1024u
#define HG51B_DATA_RAM 3072u

/* What an address is on the board, for its wait states. */
enum { HG51B_OTHER, HG51B_ROM, HG51B_RAM };

typedef struct Hg51bBus {
    void    *user;
    uint8_t (*read)(void *user, uint32_t address);
    void    (*write)(void *user, uint32_t address, uint8_t value);
    unsigned (*area)(void *user, uint32_t address);   /* HG51B_ROM, _RAM, _OTHER */
} Hg51bBus;

typedef struct Hg51b {
    Hg51bBus bus;
    uint64_t t;
    uint16_t program[2][256];
    uint32_t data_rom[HG51B_DATA_ROM];
    uint8_t  data_ram[HG51B_DATA_RAM];
    /* the registers */
    uint16_t pb;            /* 15 bits */
    uint8_t  pc;
    bool     n, z, c, v, i;
    uint32_t a, mdr, rom, ram, mar, dpr, gpr[16];   /* 24 bits */
    uint16_t p;             /* 15 bits */
    uint64_t mul;           /* 48 bits */
    uint32_t stack[8];
    /* the interface */
    bool     lock, halt, irq_off, one_rom;
    bool     irq_line;          /* its IRQ to the CPU: set when it halts, IRQs on ... */
    uint64_t irq_t;             /* ... at this clock */
    uint8_t  vector[32];
    uint8_t  wait_rom, wait_ram;
    bool     suspend;
    uint8_t  suspend_clocks;    /* 0: until resumed */
    bool     cache_enable, cache_page, cache_preload, cache_lock[2];
    uint32_t cache_address[2], cache_base;
    uint16_t cache_pb;
    uint8_t  cache_pc;
    bool     dma_enable;
    uint32_t dma_source, dma_target;
    uint16_t dma_length;
    bool     bus_enable, bus_reading, bus_writing;
    uint8_t  bus_pending;
    uint32_t bus_address;
} Hg51b;

/* `data_rom` the firmware's 3072 bytes (1024 words of 3, low first). */
void hg51b_init(Hg51b *h, const Hg51bBus *bus, const uint8_t *data_rom);

/* Power on: halted, its registers cleared (the data RAM kept). */
void hg51b_power(Hg51b *h);

/* Run until clock `limit`. */
void hg51b_run(Hg51b *h, uint64_t limit);

/* Whether it runs (not halted, or loading its cache, in a DMA, a bus access), whether it
 * has the bus (loading, a DMA, an access pending). */
bool hg51b_running(const Hg51b *h);
bool hg51b_busy(const Hg51b *h);

/* The interface's registers (7F40h-7FFFh: `reg` the low 10 bits of 7C00h-7FFFh). */
uint8_t hg51b_read_io(const Hg51b *h, unsigned reg);
void    hg51b_write_io(Hg51b *h, unsigned reg, uint8_t value);

CORE_EXTERN_C_END

#endif /* EMU_HG51B_HG51B_H */
