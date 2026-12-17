/*
 * emu/snes/snes_machine.h - A Super Nintendo (20, D-138).
 *
 * The 5A22: a 65816 (emu/w65816), its registers (4200h-421Fh), its
 * multiplier and divider, eight DMA and HDMA channels (snes_dma.h), the
 * work RAM's 128 KB and its port on the B bus; the cartridge (snes_cart.h)
 * on the CPU's map of 4 KB pages, each with its access time (20 §1): 8
 * master cycles, 6 for the B bus and the 5A22's registers, 12 for
 * 4000h-41FFh, 6 for the ROM in banks 80h-FFh with MEMSEL (FastROM).
 *
 * The B bus (2100h-21FFh, DMA's B addresses) is a table of handlers by its
 * low byte, each told the access's time: the PPU's registers (snes_ppu.h),
 * the APU's ports (2140h-217Fh, snes_apu.h: the APU caught up to the
 * access), the work RAM's port.
 *
 * Time: EmuTime counts master cycles from power on. A line is 1364 (the
 * NTSC's line 240 1360 in odd non-interlaced fields), a frame the model's
 * lines; V and H come from the time since the frame began. The CPU halts
 * (RDY) at the first cycle that starts at or after:
 *   - the DRAM's refresh, once a line at H 530 + 8 - (the line's start
 *     mod 8): 40 cycles;
 *   - DMA, a CPU cycle after the one that wrote MDMAEN: aligned to a
 *     multiple of 8 master cycles, 8 more, then each channel 8 and each
 *     byte 8, then the CPU resynchronised to its cycle's length;
 *   - HDMA, a CPU cycle after its time: the frame's setup at line 0, H 12
 *     + (the line's start mod 8); each line under the picture's last at H
 *     1104; aligned and resynchronised as DMA, or inside a DMA running.
 * The positions are bsnes's (the 5A22's revision 2).
 *
 * Interrupts: RDNMI's flag rises at the picture's end (line 225, or 240
 * with overscan; H 2) and falls when read or at the frame's end; the
 * CPU's NMI edge 4 cycles later while NMITIMEN enables it (at once if it
 * is enabled with the flag up). TIMEUP rises at the H/V timer's place (H
 * IRQ at H = HTIME x 4 + 14, V IRQ at line VTIME, H 10) and falls when
 * read; the CPU's /IRQ follows it 4 cycles later. Both are given to the
 * CPU ahead, from the frame's timing.
 *
 * The multiplier and the divider take one step a CPU cycle (8 and 16), so
 * their results read early are partial, as the chip's.
 *
 * A debugger's breakpoints are the CPU's marks; its watches (emu_watch.h,
 * the work RAM's bytes numbered 0-1FFFFh) make the pages with watched
 * memory go through the bus while they are set.
 *
 * Thread-safety: none; the machine runs on the emulation thread.
 */
#ifndef EMU_SNES_SNES_MACHINE_H
#define EMU_SNES_SNES_MACHINE_H

#include "emu/common/emu_sched.h"
#include "emu/common/emu_sound.h"
#include "emu/common/emu_stop.h"
#include "emu/common/emu_watch.h"
#include "emu/snes/snes_apu.h"
#include "emu/snes/snes_cart.h"
#include "emu/snes/snes_cx4.h"
#include "emu/snes/snes_dma.h"
#include "emu/snes/snes_ertc.h"
#include "emu/snes/snes_model.h"
#include "emu/snes/snes_necdsp.h"
#include "emu/snes/snes_obc1.h"
#include "emu/snes/snes_pad.h"
#include "emu/snes/snes_ppu.h"
#include "emu/snes/snes_sa1.h"
#include "emu/snes/snes_sdd1.h"
#include "emu/snes/snes_spc7110.h"
#include "emu/snes/snes_srtc.h"
#include "emu/snes/snes_st018.h"
#include "emu/snes/snes_superfx.h"
#include "emu/w65816/w65816.h"

CORE_EXTERN_C_BEGIN

#define SNES_WRAM_SIZE 0x20000u
#define SNES_LINE      1364u      /* master cycles a line */

struct SnesMachine;

/* A B-bus register (2100h + its low byte), accessed at `now`. */
typedef uint8_t (*SnesBusRead)(struct SnesMachine *machine, uint8_t address, EmuTime now);
typedef void    (*SnesBusWrite)(struct SnesMachine *machine, uint8_t address, uint8_t value,
                                EmuTime now);

/* Where a DMA or HDMA stands. */
typedef enum SnesDmaState {
    SNES_DMA_IDLE,
    SNES_DMA_PENDING,     /* triggered: the first CPU cycle after it arms it */
    SNES_DMA_ARMED        /* the next CPU cycle runs it */
} SnesDmaState;

typedef struct SnesMachine {
    const SnesModel *model;
    W65816           cpu;
    SnesCart         cart;            /* empty without one */
    EmuSched         sched;
    EmuSound         sound;           /* the APU's */
    unsigned         frame_event;
    unsigned         vblank_event;    /* the picture's end: the PPU's */
    unsigned         chip_event;      /* the coprocessor's catch-up while it runs */
    uint64_t         slice_start;     /* master cycles before the CPU's `t` 0 */
    /* The frame. */
    EmuTime          frame_start;
    uint64_t         frames;
    bool             field;           /* odd field */
    bool             interlace;       /* SETINI's, taken at each frame's start */
    uint16_t         vdisp;           /* the picture's last line + 1: 225, or 240 with overscan */
    /* The 5A22's registers. */
    uint8_t          nmitimen, wrio, memsel, mdmaen, hdmaen;
    uint16_t         htime, vtime;
    uint8_t          wrmpya, wrmpyb, wrdivb;
    uint16_t         wrdiva;
    uint16_t         rddiv, rdmpy;
    /* The multiplier and divider: steps left, the shifted operand, the CPU cycle they
     * count from. */
    unsigned         alu_steps;
    bool             alu_divide;
    uint32_t         alu_shift;
    uint32_t         alu_cycle;
    /* The flags, lazily: RDNMI read at; TIMEUP up from (EMU_TIME_NEVER). */
    EmuTime          rdnmi_read_at;
    EmuTime          timeup_at;
    /* The work RAM's port. */
    uint32_t         wram_address;    /* 17 bits */
    /* DMA and HDMA. */
    SnesDmaChannel   dma[SNES_DMA_CHANNELS];
    SnesDmaState     dma_state, hdma_state;
    EmuTime          dma_at;          /* DMA's trigger */
    EmuTime          hdma_at;         /* the next HDMA's time ... */
    bool             hdma_setup;      /* ... and whether it is the frame's setup */
    EmuTime          refresh_at;      /* the next DRAM refresh */
    SnesPpu          ppu;
    SnesApu          apu;
    SnesPads         pads;            /* the controller ports, the auto-read */
    /* The cartridge's coprocessor (cart.chip): its IRQ, whether it has the ROM (its pages
     * then through the bus). */
    SnesNecDsp       necdsp;
    SnesSuperFx      superfx;
    SnesSa1          sa1;
    SnesObc1         obc1;
    SnesSdd1         sdd1;
    SnesSrtc         srtc;
    SnesSpc7110      spc7110;
    SnesCx4          cx4;
    SnesSt018        st018;
    SnesErtc         ertc;
    int64_t          clock_start;     /* a cartridge's clock's time when inserted (local) */
    EmuTime          chip_irq_at;
    bool             rom_lent;
    /* The CPU's map as the machine has it (its pages without memory: NULL); the CPU's own
     * leaves out the pages with watched memory. */
    const uint8_t   *page_read[W65816_PAGE_COUNT];
    uint8_t         *page_write[W65816_PAGE_COUNT];
    EmuWatches       watch;           /* snes_machine_set_watches */
    /* The B bus. */
    SnesBusRead      bus_read[256];
    SnesBusWrite     bus_write[256];
    uint8_t          wram[SNES_WRAM_SIZE];
} SnesMachine;

/* A machine of `model`, switched on, without a cartridge. NULL if out of memory. */
SnesMachine *snes_machine_create(const SnesModel *model);
void         snes_machine_destroy(SnesMachine *machine);

/* Puts a cartridge's ROM file in (the one there taken out) and powers on; refused, saying
 * so, when its coprocessor's firmware is not appended to it (snes_cart_set_firmware then). */
CoreStatus snes_machine_insert(SnesMachine *machine, const uint8_t *data, size_t size,
                               CoreError *error);

/* Puts a loaded cartridge in, its firmware given if it needs one (the machine owns it from
 * then on: `cart` left empty) and powers on; the cartridge of `from` (its SRAM as it is)
 * put in the same way; the cartridge taken out (powered on without). */
void snes_machine_insert_cart(SnesMachine *machine, SnesCart *cart);
void snes_machine_take_cart(SnesMachine *machine, SnesMachine *from);

/* A cartridge's clock (Sharp's, Epson's): its time when inserted (local seconds since 1970;
 * the core never reads the host's clock); its state as kept (snes_machine_clock_size bytes,
 * 0 without one, at most SNES_MACHINE_CLOCK_MAX) at host time `host` (local seconds), and
 * taken back at host time `host`, run on by the time between. */
#define SNES_MACHINE_CLOCK_MAX 32u
void   snes_machine_set_clock(SnesMachine *machine, int64_t local);
size_t snes_machine_clock_size(const SnesMachine *machine);
void   snes_machine_clock_save(SnesMachine *machine, uint8_t *out, int64_t host);
void   snes_machine_clock_load(SnesMachine *machine, const uint8_t *in, int64_t host);
void snes_machine_eject(SnesMachine *machine);

/* Another IPL ROM for the APU (Nintendo's 64 bytes, the user's, 20 §7; RIDE51's own by
 * default): powers on. */
void snes_machine_set_ipl(SnesMachine *machine, const uint8_t ipl[SNES_APU_IPL_SIZE]);

/* The buttons held on port `port` (0, 1): SNES_PAD_*'s bits. Both ports hold a standard
 * pad. */
void snes_machine_set_pad(SnesMachine *machine, unsigned port, uint16_t held);

/* Power on: the work RAM as the chips leave it, the registers, the reset. */
void snes_machine_power_on(SnesMachine *machine);

/* /RESET: the CPU's, the 5A22's registers, the PPU's, the APU's. */
void snes_machine_reset(SnesMachine *machine);

/* Runs until `until` (master cycles) or a stop. */
EmuStop snes_machine_run(SnesMachine *machine, EmuTime until);
EmuStop snes_machine_run_frame(SnesMachine *machine);

/* From a callback: the run ends after the current instruction. */
void snes_machine_request_stop(SnesMachine *machine);

/* Runs a pending reset sequence, so that the next instruction is the program's first, at
 * its vector: where a debugger finds the machine as it starts. */
void snes_machine_start(SnesMachine *machine);

/* Breakpoints: the CPU stops before a marked address's instruction (24 bits). */
void snes_machine_set_breakpoint(SnesMachine *machine, uint32_t address, bool on);

/* The watches (copied; none: count 0; the work RAM's bytes numbered 0-1FFFFh, met wherever
 * the CPU sees them). A run stops after the instruction that meets one (EMU_STOP_WATCH). */
void snes_machine_set_watches(SnesMachine *machine, const EmuWatch *watches, unsigned count);
/* After EMU_STOP_WATCH: the watch met (false if none). */
bool snes_machine_watch_hit(const SnesMachine *machine, unsigned *index);

CORE_INLINE EmuTime snes_machine_now(const SnesMachine *machine)
{
    return machine->slice_start + machine->cpu.t;
}

/* V and H (master cycles into the line) at `when`, within the current frame or after. */
void snes_machine_position(const SnesMachine *machine, EmuTime when, unsigned *v, unsigned *h);

/* When the current frame ends. */
EmuTime snes_machine_frame_end(const SnesMachine *machine);

/* For the PPU: the picture's last line + 1 (225, or 240 with overscan) from `now`. */
void snes_machine_set_vdisp(SnesMachine *machine, unsigned vdisp, EmuTime now);

/* The pictures completed, and when the last was (its vblank). */
CORE_INLINE uint64_t snes_machine_pictures(const SnesMachine *machine)
{
    return machine->ppu.pictures;
}

CORE_INLINE EmuTime snes_machine_picture_at(const SnesMachine *machine)
{
    return machine->ppu.picture_at;
}

/* Master cycles a frame (the current field's). */
EmuTime snes_machine_frame_ticks(const SnesMachine *machine);

/* The A bus as the CPU and DMA see it: reads and writes with their effects
 * (a register's, the work RAM's port), without time. */
uint8_t snes_machine_read(SnesMachine *machine, uint32_t address);
void    snes_machine_write(SnesMachine *machine, uint32_t address, uint8_t value);

/* The B bus (2100h + `address`) at `now`, with effects. */
CORE_INLINE uint8_t snes_machine_bus_read(SnesMachine *machine, uint8_t address, EmuTime now)
{
    return machine->bus_read[address](machine, address, now);
}

CORE_INLINE void snes_machine_bus_write(SnesMachine *machine, uint8_t address, uint8_t value,
                                        EmuTime now)
{
    machine->bus_write[address](machine, address, value, now);
}

/* For DMA: the machine's work between two bytes (the DRAM's refresh, an HDMA due). */
void snes_machine_dma_service(SnesMachine *machine);

/* The CPU's memory without effects (registers read as open bus), and written. */
uint8_t snes_machine_peek(const SnesMachine *machine, uint32_t address);
void    snes_machine_poke(SnesMachine *machine, uint32_t address, uint8_t value);

CORE_EXTERN_C_END

#endif /* EMU_SNES_SNES_MACHINE_H */
