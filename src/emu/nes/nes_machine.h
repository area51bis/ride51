/*
 * emu/nes/nes_machine.h - A NES or Famicom (18, D-109).
 *
 * The 2A03's 6502 (emu/m6502), the PPU (nes_ppu.h), 2 KB of RAM, the
 * controller ports and a cartridge (nes_cart.h) on the CPU's map of 2 KB
 * pages: 0000h-1FFFh the RAM (mirrored), 2000h-3FFFh the PPU's registers
 * (mirrored every 8 bytes), 4000h-4017h the APU's and I/O's (4014h OAM
 * DMA, 4016h the pads' strobe, 4016h-4017h the pads), 4020h-FFFFh the
 * cartridge: its PRG RAM at 6000h-7FFFh, its PRG ROM at 8000h-FFFFh in 8
 * KB slots, writes there to its mapper. What nothing drives reads as the
 * data bus's last byte (open bus).
 *
 * Time: EmuTime counts the model's master clock; a CPU cycle is cpu_div
 * ticks, a PPU dot ppu_div (nes_model.h). The CPU runs between the
 * scheduler's events; the PPU is brought up to each access to its
 * registers (at the cycle's point Mesen's timing gives: reads, writes and
 * the NMI line's sampling each at their own) and at each run's end
 * (18 §3). The NMI is the PPU's edges given to the CPU with the cycle
 * that samples them; the scheduler wakes at the next one the PPU
 * foresees.
 *
 * DMA: RDY halts the CPU at its next read cycle for OAM DMA (a write to
 * 4014h: 256 reads from the page and writes to OAMDATA, 513 or 514
 * cycles) and for the DMC's bytes (3 or 4 cycles alone, 2 or so within
 * an OAM DMA). The cycles alternate get (odd) and put (even) as the
 * 2A03's DMA unit has them (NESdev's DMA page, Mesen's; the phase the
 * APU's frame counter has, blargg's IRQ during DMA): the halted cycle
 * repeats the CPU's read, the DMC needs a dummy cycle after it, reads
 * happen on get cycles, OAM's writes on put cycles, and a cycle with
 * nothing to do repeats the CPU's read (but of 4016h-4017h, whose pads a
 * held read does not clock again).
 *
 * The pads: a write to 4016h sets the strobe (bit 0), which reaches them
 * as a get cycle ends (one written in a put cycle and changed in the next
 * get never does: AccuracyCoin); while it is high the pads keep loading
 * their buttons and a read gives A, else each read the next of A, B,
 * Select, Start, Up, Down, Left, Right, then 1s (the official pads); bit
 * 0 of 4016h pad 1, of
 * 4017h pad 2, the bits above from the data bus. The Famicom's pad 2 has
 * no Select or Start; its microphone is 4016h's bit 2.
 *
 * The APU (nes_apu.h) at 4000h-4013h, 4015h and 4017h, lazy: its frame
 * and DMC IRQs and its DMA requests are given to the CPU ahead of time.
 *
 * A mapper's timers counted in CPU cycles (the FDS's) run at its accesses,
 * their IRQ given to the CPU ahead at the cycle they foresee.
 *
 * A mapper that counts the PPU's A12 rises (the MMC3) gets them as the
 * PPU runs; its IRQ is given to the CPU ahead too, at the rise the PPU
 * foresees that sets it (sampled as the NMI is), foreseen again when what
 * it depends on changes (the mapper's registers, the PPU's tables, its
 * rendering, OAM in 8 x 16, A12 moved by the CPU) or a frame on.
 *
 * Thread-safety: none; the machine runs on the emulation thread.
 */
#ifndef EMU_NES_NES_MACHINE_H
#define EMU_NES_NES_MACHINE_H

#include "emu/ay/ay.h"
#include "emu/common/emu_sched.h"
#include "emu/common/emu_sound.h"
#include "emu/m6502/m6502.h"
#include "emu/m6502/m6502_watch.h"
#include "emu/nes/nes_apu.h"
#include "emu/nes/nes_cart.h"
#include "emu/nes/nes_model.h"
#include "emu/nes/nes_ppu.h"

CORE_EXTERN_C_BEGIN

#define NES_RAM_SIZE 0x800u
#define NES_PADS     2u
#define NES_IO_REGS  0x18u   /* 4000h-4017h */

/* A pad's buttons, in the order it shifts them out. */
#define NES_PAD_A      0x01u
#define NES_PAD_B      0x02u
#define NES_PAD_SELECT 0x04u
#define NES_PAD_START  0x08u
#define NES_PAD_UP     0x10u
#define NES_PAD_DOWN   0x20u
#define NES_PAD_LEFT   0x40u
#define NES_PAD_RIGHT  0x80u

typedef enum NesStop {
    NES_STOP_TIME,       /* it reached the time asked */
    NES_STOP_BREAK,      /* a breakpoint, before its instruction */
    NES_STOP_REQUEST,    /* nes_machine_request_stop */
    NES_STOP_WATCH       /* after an instruction that met a watch (nes_machine_watch_hit) */
} NesStop;

/* The cycle's points Mesen's timing gives, in master ticks from a CPU cycle's start: the
 * PPU's dots that start before them are run (nes_machine.c). */
typedef struct NesTiming {
    uint8_t read;        /* a register read */
    uint8_t write;       /* a register write */
    uint8_t nmi;         /* the NMI line sampled */
} NesTiming;

typedef struct NesMachine {
    const NesModel *model;
    NesTiming       timing;
    M6502           cpu;
    NesPpu          ppu;
    NesApu          apu;
    Ay              psg;             /* a cartridge's YM2149 (the Sunsoft 5B's) */
    NesCart         cart;            /* cart.prg NULL: no cartridge */
    uint8_t         ram[NES_RAM_SIZE];
    EmuSched        sched;
    EmuSound        sound;
    unsigned        nmi_event;
    unsigned        cart_event;      /* the mapper's IRQ foreseen again */
    uint64_t        slice_start;     /* the CPU cycles before its `t` 0 */
    /* The controller ports. */
    uint8_t         pad[NES_PADS];   /* the buttons held */
    uint8_t         shift[NES_PADS]; /* what each pad shifts out */
    bool            strobe;          /* OUT0, as the pads see it ... */
    bool            strobe_next;     /* ... and 4016h's bit 0 written in a put cycle, which */
    uint64_t        strobe_at;       /* ... reaches them after the next get (or NEVER) */
    bool            cart_held;       /* the cartridge's IRQ before an access to it */
    bool            microphone;      /* the Famicom's, blown into */
    uint8_t         bus;             /* the external data bus, when not the CPU's ... */
    uint64_t        bus_at;          /* ... in this CPU cycle (after a 4015h read, a DMA's) */
    uint8_t         dma_page;        /* OAM DMA's source page ... */
    uint64_t        oam_at;          /* ... from this CPU cycle (NES_APU_NEVER: none) */
    uint8_t         io_written[NES_IO_REGS];   /* 4000h-4017h as last written (a debugger's) */
    /* The CPU's map: each page's sides (NULL: the bus), given to the CPU but where watched. */
    const uint8_t  *page_read[M6502_PAGE_COUNT];
    uint8_t        *page_write[M6502_PAGE_COUNT];
    EmuWatches      watch;           /* nes_machine_set_watches */
    uint8_t         breaks[65536 / 8];
} NesMachine;

/* A machine of `model`, switched on, no cartridge. */
NesMachine *nes_machine_create(const NesModel *model);
void        nes_machine_destroy(NesMachine *machine);

/* Power on: RAM cleared, the PPU's state, the cartridge's mapper and the CPU's reset. */
void nes_machine_power_on(NesMachine *machine);

/* The reset button: the CPU's /RESET, the PPU's registers, the mapper's start. */
void nes_machine_reset(NesMachine *machine);

/* Runs until `until` (master ticks) or a stop. */
NesStop nes_machine_run(NesMachine *machine, EmuTime until);

/* Runs a pending reset sequence (the CPU's 7 cycles: after power on, the reset button), so
 * that the next instruction is the program's first, at its vector: where a debugger finds
 * the machine as it starts. */
void nes_machine_start(NesMachine *machine);

/* Runs a frame's ticks. */
NesStop nes_machine_run_frame(NesMachine *machine);

/* From a callback: the run ends after the current instruction. */
void nes_machine_request_stop(NesMachine *machine);

CORE_INLINE EmuTime nes_machine_now(const NesMachine *machine)
{
    return (machine->slice_start + machine->cpu.t) * machine->model->cpu_div;
}

/* A frame's master ticks (an even frame's). */
CORE_INLINE uint64_t nes_machine_frame_ticks(const NesMachine *machine)
{
    return nes_ppu_frame_ticks(&machine->ppu);
}

/* The pictures completed, and when the last was (the PPU's). */
CORE_INLINE uint64_t nes_machine_pictures(const NesMachine *machine)
{
    return machine->ppu.pictures;
}

CORE_INLINE EmuTime nes_machine_picture_at(const NesMachine *machine)
{
    return machine->ppu.picture_at;
}

/* Pad `port`'s buttons held (NES_PAD_*); the Famicom's microphone. */
void nes_machine_set_pad(NesMachine *machine, unsigned port, uint8_t held);
void nes_machine_set_microphone(NesMachine *machine, bool blowing);

/* The cartridge (taken: `cart` zeroed), or out. The machine is not switched on again. */
void nes_machine_insert(NesMachine *machine, NesCart *cart);
void nes_machine_eject(NesMachine *machine);

/* The FDS's drive (a disk in the cartridge, nes_fds.h): the disk out (-1) or side `side` in,
 * as nes_fds_insert. */
void nes_machine_insert_side(NesMachine *machine, int side);

/* The cartridge in, or NULL. */
CORE_INLINE const NesCart *nes_machine_cart(const NesMachine *machine)
{
    return machine->cart.prg != NULL ? &machine->cart : NULL;
}

/* The CPU's memory without effects (registers as nes_ppu_peek and the pads unread give),
 * and written (RAM, PRG RAM and CHR RAM only). */
uint8_t nes_machine_peek(const NesMachine *machine, uint16_t address);
void    nes_machine_poke(NesMachine *machine, uint16_t address, uint8_t value);

/* A write as the CPU's, now (between runs; a debugger's: no watch meets it): the RAM, the
 * PPU's, APU's and I/O registers, the cartridge's RAM and mapper. */
void nes_machine_write(NesMachine *machine, uint16_t address, uint8_t value);

/* The CPU cycles since the machine was made. */
CORE_INLINE uint64_t nes_machine_cycle(const NesMachine *machine)
{
    return machine->slice_start + machine->cpu.t;
}

/* Breakpoints: the CPU stops before a marked address's instruction. */
void nes_machine_set_breakpoint(NesMachine *machine, uint16_t address, bool on);
bool nes_machine_breakpoint(const NesMachine *machine, uint16_t address);

/* The watches (copied; none: count 0; the RAM's bytes numbered 0-7FFh, met at all four of
 * their addresses). A run stops after the instruction that meets one (NES_STOP_WATCH); the
 * pages with watched memory are reached through the bus meanwhile. */
void nes_machine_set_watches(NesMachine *machine, const EmuWatch *watches, unsigned count);
/* After NES_STOP_WATCH: the watch met (false if none). */
bool nes_machine_watch_hit(const NesMachine *machine, unsigned *index);

CORE_EXTERN_C_END

#endif /* EMU_NES_NES_MACHINE_H */
