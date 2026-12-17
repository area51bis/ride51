/*
 * emu/gb/gb_machine.h - A Game Boy (23, D-147).
 *
 * The SM83 (emu/sm83), the PPU (gb_ppu.h), the APU (gb_apu.h), the timer (gb_timer.h), the
 * serial port (gb_serial.h), the pad (gb_pad.h), 8 KB of work RAM, 8 KB
 * of VRAM, OAM, high RAM and a cartridge (gb_cart.h) on the CPU's map of
 * 4 KB pages (23 §1): the ROM's banks and VRAM, the cartridge's RAM when
 * plain, the work RAM and its echo as host pointers; the rest through
 * the machine's handlers (the MBC's registers, F000h-FFFFh's echo, OAM,
 * the I/O registers as a table, high RAM, IE).
 *
 * Time: EmuTime counts dots (4.194304 MHz); a machine cycle is 4. The
 * CPU runs between the scheduler's events. The devices are lazy: each
 * interrupt source tells its next time ahead (the CPU raises IF then) and
 * the scheduler wakes the machine there to ask for the one after; a write
 * that changes it asks again at once.
 *
 * OAM DMA: a write to FF46h copies 160 bytes from its page to OAM, one a
 * machine cycle from the cycle after next. Meanwhile every page goes
 * through the handlers: OAM reads FFh, and the CPU's accesses to the bus
 * the DMA reads (the external bus: the cartridge and work RAM; or VRAM's)
 * meet the DMA's byte (reads) or are lost (writes).
 *
 * The machine starts without a boot ROM, in the state the model's leaves
 * at 0100h (gb_model.h); given one (gb_machine_set_boot), at 0000h with
 * the LCD off and the counters at 0, the boot ROM over the cartridge's
 * 0000h-00FFh (the Color's also over 0200h-08FFh) till FF50h is written.
 *
 * The Color (23 §3): VBK's VRAM bank, SVBK's work RAM bank at D000h; KEY0
 * (written by its boot ROM: its DMG mode for a monochrome cartridge, as
 * the header's 143h says without one); KEY1 and STOP: the double speed
 * (the CPU, the timer, DIV, the serial port and OAM DMA twice as fast, the
 * PPU and the APU not; the CPU held 2050 machine cycles meanwhile, DIV
 * cleared); HDMA (FF51h-FF55h): 16-byte blocks to VRAM, all at once (the
 * CPU held 32 dots a block) or one each HBlank of lines 0-143; RP's
 * register (no light seen), FF72h-FF75h, PCM12/PCM34, OPRI. STOP otherwise
 * stops the CPU (DIV cleared) till a key of a chosen row is pressed.
 *
 * Thread-safety: none; the machine runs on the emulation thread.
 */
#ifndef EMU_GB_GB_MACHINE_H
#define EMU_GB_GB_MACHINE_H

#include "emu/common/emu_sched.h"
#include "emu/common/emu_sound.h"
#include "emu/common/emu_stop.h"
#include "emu/gb/gb_apu.h"
#include "emu/gb/gb_cart.h"
#include "emu/gb/gb_model.h"
#include "emu/gb/gb_pad.h"
#include "emu/gb/gb_ppu.h"
#include "emu/gb/gb_serial.h"
#include "emu/gb/gb_timer.h"
#include "emu/sm83/sm83_watch.h"

CORE_EXTERN_C_BEGIN

#define GB_WRAM_SIZE 0x8000u     /* the Color's 8 banks of 4 KB (the others: 2) */
#define GB_VRAM_SIZE 0x4000u     /* the Color's 2 banks (the others: 1) */
#define GB_OAM_SIZE  0xA0u
#define GB_HRAM_SIZE 0x7Fu
#define GB_BOOT_SIZE 0x900u      /* the largest boot ROM, the Color's (gb_model.h) */


typedef struct GbMachine {
    const GbModel *model;
    Sm83           cpu;
    GbPpu          ppu;
    GbTimer        timer;
    GbSerial       serial;
    GbPad          pad;
    GbApu          apu;
    GbCart         cart;             /* cart.rom NULL: no cartridge */
    uint8_t        wram[GB_WRAM_SIZE];
    uint8_t        vram[GB_VRAM_SIZE];
    uint8_t        oam[GB_OAM_SIZE];
    uint8_t        hram[GB_HRAM_SIZE];
    uint8_t        boot[GB_BOOT_SIZE];
    bool           boot_given;       /* power on runs boot[] ... */
    bool           boot_on;          /* ... mapped till FF50h is written */
    bool           cgb_mode;         /* a Color, not in its DMG mode */
    unsigned       cycle;            /* a machine cycle's dots: 4, 2 in double speed */
    uint8_t        key0, key1, vbk, svbk, rp;   /* the Color's registers */
    uint8_t        extra[4];         /* FF72h-FF75h */
    bool           stop_mode;        /* STOP's: the CPU stopped till a key */
    EmuTime        hold_until;       /* the CPU held (HDMA, the speed switch) till then */
    unsigned       hold_event;
    /* HDMA. */
    uint16_t       hdma_source, hdma_dest;
    uint8_t        hdma_blocks;      /* 16-byte blocks left */
    bool           hdma_hblank;      /* a block each HBlank, running */
    unsigned       hdma_event;
    EmuSched       sched;
    EmuSound       sound;            /* the APU's */
    unsigned       irq_event[SM83_INT_JOYPAD];  /* a source's next time passed: ask again */
    unsigned       dma_event;        /* OAM DMA's end */
    uint64_t       slice_start;      /* the dots before the CPU's `t` 0 */
    /* OAM DMA. */
    uint8_t        dma_reg;          /* FF46h as written */
    uint16_t       dma_source;       /* the running copy's first address ... */
    EmuTime        dma_at;           /* ... its first byte's time ... */
    unsigned       dma_done;         /* ... and the bytes copied (GB_OAM_SIZE: none running) */
    uint16_t       dma_next_source;  /* a copy written while one runs: its source ... */
    EmuTime        dma_next_at;      /* ... and its first byte's time (EMU_TIME_NEVER) */
    /* The CPU's map without the DMA: each page's sides (NULL: the handlers). */
    const uint8_t *page_read[SM83_PAGE_COUNT];
    uint8_t       *page_write[SM83_PAGE_COUNT];
    uint8_t        breaks[0x10000u / 8u];     /* the debugger's breakpoints, a bit each */
    EmuWatches     watch;                     /* the debugger's watches (D-050) */
} GbMachine;

/* A machine of `model`, switched on, no cartridge. */
GbMachine *gb_machine_create(const GbModel *model);
void       gb_machine_destroy(GbMachine *machine);

/* The boot ROM run from power on (the model's boot_size bytes, copied), or none (NULL): the
 * next power on. */
void gb_machine_set_boot(GbMachine *machine, const uint8_t *boot);

/* Power on: memory cleared, the cartridge's MBC reset; the boot ROM run, or the state it
 * leaves (gb_model.h). */
void gb_machine_power_on(GbMachine *machine);

/* Runs until `until` (dots) or a stop. */
EmuStop gb_machine_run(GbMachine *machine, EmuTime until);

/* The pictures completed, and when the last was. */
CORE_INLINE uint64_t gb_machine_pictures(const GbMachine *machine)
{
    return machine->ppu.pictures;
}

CORE_INLINE EmuTime gb_machine_picture_at(const GbMachine *machine)
{
    return machine->ppu.picture_at;
}

/* The last complete picture as 0x00RRGGBB (the model's shades), GB_SCREEN_W x GB_SCREEN_H,
 * `stride` pixels a row. */
void gb_machine_picture_rgb(const GbMachine *machine, uint32_t *pixels, int stride);

/* Runs a frame's dots. */
EmuStop gb_machine_run_frame(GbMachine *machine);

/* From a callback: the run ends after the current instruction. */
void gb_machine_request_stop(GbMachine *machine);

CORE_INLINE EmuTime gb_machine_now(const GbMachine *machine)
{
    return machine->slice_start + machine->cpu.t;
}

/* The pad's keys held (GB_PAD_*). */
void gb_machine_set_pad(GbMachine *machine, uint8_t held);

/* The cartridge (taken: `cart` zeroed), or out. The machine is not switched on again. */
void gb_machine_insert(GbMachine *machine, GbCart *cart);
void gb_machine_eject(GbMachine *machine);

/* The cartridge in, or NULL. */
CORE_INLINE const GbCart *gb_machine_cart(const GbMachine *machine)
{
    return machine->cart.rom != NULL ? &machine->cart : NULL;
}

/* The debugger's (D-050): a breakpoint at `address` (the CPU stops before its instruction:
 * EMU_STOP_BREAK); the watches (copied; none: count 0; the work RAM's bytes numbered 0 up,
 * the Color's banks one after another; interrupts by their vectors, 40h-60h), stopping
 * after the instruction that meets one (EMU_STOP_WATCH); after it, the watch met
 * (gb_machine_watch_hit). */
void gb_machine_set_breakpoint(GbMachine *machine, uint16_t address, bool on);
bool gb_machine_breakpoint(const GbMachine *machine, uint16_t address);
void gb_machine_set_watches(GbMachine *machine, const EmuWatch *watches, unsigned count);
bool gb_machine_watch_hit(const GbMachine *machine, unsigned *index);

/* The byte behind the CPU's `address` now (the ROM's bank, VRAM's, the work RAM's, OAM,
 * high RAM; the boot ROM while mapped), or NULL where none is (I/O, a cartridge's RAM
 * behind its MBC, FEA0h-FEFFh). */
uint8_t *gb_machine_byte_at(GbMachine *machine, uint16_t address);

/* The CPU's memory as mapped now, without effects: the bytes behind it whatever the PPU or
 * a DMA does (gb_machine_byte_at), the rest as the CPU reads it (I/O's registers read
 * without effects); written to the byte behind it (the ROM patched), or where the CPU
 * writes. */
uint8_t gb_machine_peek(GbMachine *machine, uint16_t address);
void    gb_machine_poke(GbMachine *machine, uint16_t address, uint8_t value);

/* The bytes the serial port sends, told as each transfer starts (NULL: none). */
void gb_machine_watch_serial(GbMachine *machine, void (*sent)(void *user, uint8_t byte),
                             void *user);

CORE_EXTERN_C_END

#endif /* EMU_GB_GB_MACHINE_H */
