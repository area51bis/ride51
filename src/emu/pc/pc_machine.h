/*
 * emu/pc/pc_machine.h - An AT-class PC (07, D-048 step 2).
 *
 * The CPU, memory, and the chipset of an AT: two 8259 PICs, the 8254 PIT,
 * the 8042 keyboard controller, the MC146818 clock, the video adapter its
 * configuration names (a VGA, an EGA, a CGA, an MDA, a Hercules or an S3
 * Trio64: pc_video.h), and the system control ports 61h (speaker gate and
 * timer 2, refresh toggle) and 92h (fast A20 and reset).
 *
 * Memory: conventional RAM up to 640 KB, the adapter's window (the VGA's
 * and EGA's A0000h-BFFFFh, the CGA's B8000h-BFFFFh, the MDA's and
 * Hercules' B0000h-BFFFFh), nothing from C0000h
 * to EFFFFh (reads FFh), a 64 KB ROM at F0000h that the BIOS fills, and
 * extended RAM from 1 MB, and the SVGA's linear frame buffer where its
 * registers put it (its BIOS: pc_machine_lfb_address), mapped straight to
 * its memory. The CPU starts at F000:FFF0 (the BIOS's reset
 * code), not at the top of 4 GB.
 *
 * Time: the master timeline is the CPU's clock. pc_machine_run runs the CPU
 * until the next device event, fires it, and goes on; nothing is polled
 * per instruction. A device that schedules an event sooner during a run
 * (a program reprogramming the timer) cuts the run there.
 *
 * Services written in C are reached through the CPU's trap instruction:
 * the BIOS and DOS layers register the ranges of trap numbers they serve,
 * and a hook that runs at power-on.
 *
 * Ownership: pc_machine_create allocates everything; nothing is allocated
 * while it runs. Thread-safety: none; a machine runs on its emulation
 * thread.
 */
#ifndef EMU_PC_PC_MACHINE_H
#define EMU_PC_PC_MACHINE_H

#include "emu/common/emu_sched.h"
#include "emu/pc/pc_cga.h"
#include "emu/pc/pc_mda.h"
#include "emu/pc/pc_dma.h"
#include "emu/pc/pc_gameport.h"
#include "emu/pc/pc_kbc.h"
#include "emu/pc/pc_opl.h"
#include "emu/pc/pc_pic.h"
#include "emu/pc/pc_pit.h"
#include "emu/pc/pc_speaker.h"
#include "emu/pc/pc_rtc.h"
#include "emu/pc/pc_sb.h"
#include "emu/pc/pc_sound.h"
#include "emu/pc/pc_vga.h"
#include "emu/pc/pc_video.h"
#include "emu/x86/x86_cpu.h"

CORE_EXTERN_C_BEGIN

#define PC_CONVENTIONAL_KB 640u
#define PC_ROM_BASE        0xF0000u
#define PC_ROM_SIZE        0x10000u
#define PC_MAX_TRAP_RANGES 4
#define PC_VGA_FIRST       0xA0000u   /* the VGA's memory window */
#define PC_VGA_LAST        0xBFFFFu
#define PC_LFB_ALIGN       0x4000000u  /* the linear frame buffer: on a 64 MB boundary */

typedef struct PcConfig {
    X86Model cpu;          /* the CPU model (the 386 DX by default) */
    uint64_t cpu_hz;       /* the CPU clock: 25 MHz for a 386DX-25 */
    unsigned ram_kb;       /* where RAM ends, in KB: 640 for conventional memory only;
                            * above 1024, extended memory from 1 MB up to it */
    int64_t  rtc_start;    /* the clock's time at power-on, seconds since 1970 */
    bool     without_fpu;  /* no 387 beside a 386 (D-015: there is one by default; a 486 DX
                            * has its own) */
    PcVideoAdapter video;  /* the video adapter (the VGA by default) */
    PcVideoMonitor monitor; /* the CGA's monitor (RGB by default) */
    PcSoundCard sound_card; /* the sound card (the SB 2.0 by default) */
} PcConfig;

typedef enum PcStop {
    PC_STOP_NONE,          /* the time asked for has passed */
    PC_STOP_HALT,          /* HLT with interrupts disabled: nothing can wake the CPU */
    PC_STOP_TRAP,          /* a service asked to stop (a program ended, a breakpoint) */
    PC_STOP_UNSUPPORTED,   /* the program needs what is not emulated yet */
    PC_STOP_BREAK,         /* at an execution breakpoint of the CPU */
    PC_STOP_WATCH          /* a watch of the CPU was met (x86_cpu_watch_hit) */
} PcStop;

typedef struct PcMachine PcMachine;

/* pc_machine_set_monitor. */
typedef struct PcMonitor {
    void     *user;
    void    (*a20)(void *user, bool enabled);
    uint32_t (*dma_address)(void *user, uint32_t address);
} PcMonitor;

typedef X86TrapResult (*PcTrapFn)(void *user, PcMachine *machine, uint16_t number);

typedef struct PcTrapRange {
    uint16_t first, last;
    PcTrapFn fn;
    void    *user;
} PcTrapRange;

struct PcMachine {
    PcConfig    config;
    X86MemMap   memory;
    X86Cpu     *cpu;
    EmuSched    sched;
    PcPic       pic;
    PcPit       pit;
    PcKbc       kbc;
    PcRtc       rtc;
    PcVideoAdapter video;     /* the adapter wired since the last power-on */
    PcVga       vga;          /* the EGA or VGA */
    PcCga       cga;
    PcMda       mda;          /* the MDA or the Hercules */
    uint32_t    lfb_base, lfb_size;   /* the SVGA's frame buffer as mapped (size 0: none) */
    EmuSound    sound;
    PcSpeaker   speaker;
    PcSoundCard sound_card;   /* the card wired since the last power-on */
    PcOpl       opl;          /* the card's FM chip (the SB Pro's left one) */
    PcOpl       opl_right;    /* the SB Pro's right one */
    PcDma       dma;
    PcSb        sb;
    PcGameport  gameport;     /* port 201h (the front end connects its joysticks) */
    uint8_t    *ram;
    uint32_t    ram_size;
    uint8_t    *rom;
    uint8_t     port_device[65536];   /* port -> device (pc_machine.c) */
    uint8_t     port61;
    uint8_t     port92;
    bool        reset_pending;
    PcTrapRange traps[PC_MAX_TRAP_RANGES];
    unsigned    trap_count;
    void      (*power_on)(void *user, PcMachine *machine);
    void       *power_on_user;
    PcMonitor   monitor;          /* pc_machine_set_monitor; a20 NULL: none */
};

PcMachine *pc_machine_create(const PcConfig *config);
void       pc_machine_destroy(PcMachine *machine);

/* Power-on: every device to its reset state, RAM cleared, the power-on
 * hook (the BIOS builds its ROM there), the CPU at F000:FFF0. */
void pc_machine_power_on(PcMachine *machine);

/* Runs `cycles` CPU cycles of emulated time, or until something stops;
 * the sound made meanwhile goes to the host's ring (when sound is on). */
PcStop pc_machine_run(PcMachine *machine, uint64_t cycles);

/* Emulated time: CPU cycles since the machine was made (a power-on does
 * not turn time back, so scheduled events stay ordered). */
CORE_INLINE EmuTime pc_machine_now(const PcMachine *machine)
{
    return x86_cpu_cycles(machine->cpu);
}

/* Serves trap numbers [first, last] with `fn`. */
void pc_machine_add_traps(PcMachine *machine, uint16_t first, uint16_t last, PcTrapFn fn,
                          void *user);

/* Stops serving the traps given to `fn` with `user`. */
void pc_machine_remove_traps(PcMachine *machine, PcTrapFn fn, void *user);

void pc_machine_set_power_on(PcMachine *machine, void (*fn)(void *user, PcMachine *machine),
                             void *user);

/* Where the SVGA's BIOS puts its linear frame buffer: the first 64 MB
 * boundary from 64 MB up that is above RAM; the memory map covers 4 MB
 * there. */
uint32_t pc_machine_lfb_address(const PcMachine *machine);

/* The CPU model of the next power-on. */
void pc_machine_set_cpu(PcMachine *machine, X86Model model);

/* The sound card of the next power-on. */
void pc_machine_set_sound(PcMachine *machine, PcSoundCard card);

/* The video adapter of the next power-on (the adapter is the machine's
 * hardware: it changes only when the machine is switched off and on). */
void pc_machine_set_video(PcMachine *machine, PcVideoAdapter adapter);

/* The monitor on the CGA, at once (a monitor is plugged in, the machine
 * runs on). */
void pc_machine_set_video_monitor(PcMachine *machine, PcVideoMonitor monitor);

/* Resets the CPU alone, as the 8042, port 92h or a triple fault do: at the
 * end of the current instruction, the CPU restarts at F000:FFF0 with the
 * rest of the machine untouched. */
void pc_machine_reset_cpu(PcMachine *machine);

/* A V86 monitor (the DOS's EMM386) virtualizes what EMM386 traps on a
 * real PC: it keeps its tables above 1 MB, so it holds the CPU's A20 on
 * and emulates the gate in its page tables (`a20` hears what the 8042 or
 * port 92h set the gate to, at once and at every change); and it remaps
 * pages of the first megabyte, so DMA, which sees physical memory, has
 * its addresses translated as the monitor's page tables would
 * (`dma_address`, physical in and out). NULL ends the monitor; so do a
 * CPU reset and a power-on (it is gone with the CPU's state). */
void pc_machine_set_monitor(PcMachine *machine, const PcMonitor *monitor);

/* The A20 gate as the 8042 and port 92h set it (what a program asking
 * the BIOS or XMS sees), whether or not a monitor holds the CPU's line. */
bool pc_machine_a20_gate(const PcMachine *machine);

/* Port access for services written in C (the BIOS programs the chipset
 * through its ports, as a real BIOS does). */
uint8_t pc_machine_in(PcMachine *machine, uint16_t port);

/* What reading `port` would give, without changing anything (no buffer
 * emptied, no flag cleared, no index moved): for debuggers. */
uint8_t pc_machine_peek(PcMachine *machine, uint16_t port);
void    pc_machine_out(PcMachine *machine, uint16_t port, uint8_t value);

/* Raises or lowers IRQ `irq` (0-15) for devices outside this module. */
void pc_machine_set_irq(PcMachine *machine, unsigned irq, bool level);

CORE_EXTERN_C_END

#endif /* EMU_PC_PC_MACHINE_H */
