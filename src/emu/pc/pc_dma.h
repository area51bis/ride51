/*
 * emu/pc/pc_dma.h - The AT's two 8237A DMA controllers and their page
 * registers (07 §1; D-049 step 3).
 *
 * Controller 1 (ports 00h-0Fh) moves bytes on channels 0-3; controller 2
 * (C0h-DFh, a register every second port) moves words on channels 4-7,
 * channel 4 being the cascade from controller 1. The page registers
 * (81h-8Fh) give address bits 16-23 (17-23 for words, which cross no
 * 128 KB line).
 *
 * Per channel: base and current address and count (16 bits each, through
 * the byte flip-flop), the mode (verify, write to memory, read from memory;
 * auto-initialization; decrement; demand, single, block, cascade), the
 * mask, terminal count and request in the status register. Master clear,
 * mask all, clear masks, the temporary register.
 *
 * Devices do not run per byte: a device moves its data in its own time
 * with pc_dma_transfer, and the controller calls the device's sync hook
 * before any port of the controller is read or written (so a program that
 * reads the current count sees where the device is) and after a write (so
 * a device waiting for its channel goes on at once).
 *
 * Not modelled: memory-to-memory transfers (channels 0 and 1, command bit
 * 0), the priority between channels, the timing of a transfer on the bus.
 */
#ifndef EMU_PC_PC_DMA_H
#define EMU_PC_PC_DMA_H

#include "emu/x86/x86_mem.h"

CORE_EXTERN_C_BEGIN

#define PC_DMA_CHANNELS 8

typedef void (*PcDmaSync)(void *user);

typedef struct PcDmaChannel {
    uint16_t  base_address, base_count, address, count;
    uint8_t   mode;
    bool      masked, terminal, request;
    PcDmaSync sync;
    void     *user;
} PcDmaChannel;

typedef struct PcDma {
    X86MemMap   *memory;
    PcDmaChannel channel[PC_DMA_CHANNELS];
    uint8_t      page[16];       /* ports 80h-8Fh (80h is the POST port) */
    uint8_t      command[2], temp[2];
    bool         high_byte[2];   /* the flip-flop */
    uint32_t   (*remap)(void *user, uint32_t address);   /* pc_dma_set_remap */
    void        *remap_user;
} PcDma;

void pc_dma_init(PcDma *dma, X86MemMap *memory);
void pc_dma_reset(PcDma *dma);

/* A V86 monitor's translation of the addresses the channels put out
 * (physical in, physical out), or NULL for none. */
void pc_dma_set_remap(PcDma *dma, uint32_t (*fn)(void *user, uint32_t address), void *user);

/* A device on `channel`: its hook is called around the controller's ports. */
void pc_dma_attach(PcDma *dma, unsigned channel, PcDmaSync sync, void *user);

/* The device asks for transfers (the status register's request bits). */
void pc_dma_request(PcDma *dma, unsigned channel, bool on);

/* Ports 00h-0Fh and C0h-DFh (with `take` false, a read moves no flip-flop
 * and clears no status); and the page registers 81h-8Fh. */
uint8_t pc_dma_read(PcDma *dma, uint16_t port, bool take);
void    pc_dma_write(PcDma *dma, uint16_t port, uint8_t value);
uint8_t pc_dma_page_read(PcDma *dma, uint16_t port);
void    pc_dma_page_write(PcDma *dma, uint16_t port, uint8_t value);

/* Moves up to `size` bytes (whole words on channels 4-7) as the channel is
 * programmed: from memory into `data` (read transfers), from `data` into
 * memory (write transfers), or neither (verify). Stops at terminal count
 * unless the channel auto-initializes. Returns the bytes moved: 0 while the
 * channel is masked, in cascade mode or its controller disabled. */
size_t pc_dma_transfer(PcDma *dma, unsigned channel, uint8_t *data, size_t size);

/* Where the channel points now (physical). */
uint32_t pc_dma_address(const PcDma *dma, unsigned channel);

CORE_EXTERN_C_END

#endif /* EMU_PC_PC_DMA_H */
