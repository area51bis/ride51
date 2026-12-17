/*
 * emu/c64/c64_machine.h - A Commodore 64 (19, D-137).
 *
 * The 6510 (emu/m6502's NMOS 6502 with its port at 0000h-0001h), 64 KB of
 * RAM, BASIC, the KERNAL and the characters' ROM, the VIC-II (c64_vic.h),
 * two CIAs (emu/cia) and the color RAM, on the CPU's map of 2 KB pages
 * the PLA chooses (19 §1): the port's LORAM, HIRAM and CHAREN, the
 * expansion port's /GAME and /EXROM (high: no cartridge). Page 0 goes
 * through the bus (the port), the I/O's 4 KB too; RAM and ROM are plain
 * pages, writes to a ROM reaching the RAM below.
 *
 * The port: 0000h its directions, 0001h its data; an input reads 1 (bits
 * 0-4 pulled up, bit 5 low through the motor's transistor), bits 6 and 7
 * the last 1 driven until their charge fades (C64Model.port_fade). A
 * write to either also writes the RAM below with the VIC-II's last byte.
 *
 * The datasette (19 §8a): PLAY down (alone, or with RECORD) pulls the
 * port's bit 4 (the sense) low; the port's bit 5 low (driven, or an input)
 * runs the motor. With PLAY alone the tape turns while the motor runs,
 * its signal's falls on CIA 1's /FLAG at their cycle (an event at each
 * change). With RECORD the port's bit 3 is recorded while the motor runs:
 * each cycle of it (rise to rise) a pulse at the tape's end, the tape's
 * blocks found again when the motor stops. Its tapes: C64 TAP files
 * (emu/tape).
 *
 * The serial bus (19 §8b): CIA 2's port A bits 3-5 pull ATN, CLK and
 * DATA low (a 1, or an input, through the 7406), bits 6-7 read CLK and
 * DATA; a true 1541 (c64_drive.h) as device 8 when its DOS is given,
 * run up to the C64's cycle before each access to CIA 2's port A and at
 * each run's end.
 *
 * Time: EmuTime counts CPU cycles. The VIC-II runs lazily up to the
 * cycle of each access to its registers (its φ1 first), to the cycle of a
 * write to the port or CIA 2's port A (its bank), and to each run's end.
 * The CPU halts at its first read cycle where the VIC-II's BA is low
 * (c64_vic_next_ba, given as halt_at) until BA rises. The VIC-II's /IRQ
 * is given to the CPU at its raster's cycle ahead (c64_vic_raster_at)
 * or, while its collisions' IRQ is enabled, the CPU runs an instruction
 * at a time with the chip run after each, so a collision's comes at its
 * cycle. The CIAs' /IRQ (CIA 1: the CPU's /IRQ; CIA 2: /NMI, with the
 * RESTORE key) foreseen ahead (cia_irq_at) and scheduled.
 *
 * The keyboard: an 8 x 8 matrix on CIA 1, port A its columns and port B
 * its rows; a key pressed joins its column and row both ways, so either
 * port driven low pulls the other's line. The joysticks: 2 on port A, 1
 * on port B (bits 0-4: up, down, left, right, fire; low when pressed).
 *
 * Thread-safety: none; the machine runs on the emulation thread.
 */
#ifndef EMU_C64_C64_MACHINE_H
#define EMU_C64_C64_MACHINE_H

#include "emu/c64/c64_cart.h"
#include "emu/c64/c64_drive.h"
#include "emu/c64/c64_model.h"
#include "emu/c64/c64_vic.h"
#include "emu/cia/cia.h"
#include "emu/common/emu_sched.h"
#include "emu/common/emu_sound.h"
#include "emu/common/emu_stop.h"
#include "emu/m6502/m6502_watch.h"
#include "emu/tape/tape.h"

CORE_EXTERN_C_BEGIN

#define C64_RAM_SIZE   0x10000u
#define C64_COLOR_SIZE 0x400u

/* A key: its column (port A's bit) times 8 plus its row (port B's bit). */
#define C64_KEY(column, row) ((column) * 8u + (row))
#define C64_KEYS 64u

/* A joystick's lines (low when pressed on the machine; here set bits are pressed). */
#define C64_JOY_UP    0x01u
#define C64_JOY_DOWN  0x02u
#define C64_JOY_LEFT  0x04u
#define C64_JOY_RIGHT 0x08u
#define C64_JOY_FIRE  0x10u

/* The firmware (19 §7), the user's: BASIC, the KERNAL, the characters; the drive's DOS. */
typedef struct C64Roms {
    uint8_t basic[C64_BASIC_SIZE];
    uint8_t kernal[C64_KERNAL_SIZE];
    uint8_t chargen[C64_CHARGEN_SIZE];
    const C64DriveModel *drive;      /* the 1541's model, NULL: no drive */
    uint8_t dos[C64_DRIVE_ROM_SIZE]; /* its DOS */
} C64Roms;

struct C64Machine;

/* A mark's callback (c64_machine_set_trap): the KERNAL waiting for a key, for PRG files. */
typedef void (*C64TrapFn)(void *user, struct C64Machine *machine);

typedef struct C64Machine {
    const C64Model *model;
    M6502           cpu;
    C64Vic          vic;
    Cia             cia1, cia2;
    Sid             sid;
    C64Roms         roms;
    uint8_t         ram[C64_RAM_SIZE];
    uint8_t         color[C64_COLOR_SIZE];
    EmuSched        sched;
    EmuSound        sound;
    unsigned        cia1_event, cia2_event, vic_event, tape_event;
    uint64_t        slice_start;     /* the CPU cycles before its `t` 0 */
    bool            lockstep;        /* the VIC-II's collisions' IRQ enabled */
    /* The 6510's port. */
    uint8_t         port_dir, port_data;
    uint8_t         port_charge;     /* bits 6-7 last driven 1 ... */
    uint64_t        port_fade_at;    /* ... until here (as inputs) */
    uint8_t         pla;             /* the port's lines to the PLA: LORAM, HIRAM, CHAREN */
    bool            ultimax;         /* the map's: the cartridge's Ultimax ... */
    bool            io_mapped;       /* ... I/O at D000h ... */
    bool            kernal_mapped;   /* ... the KERNAL at E000h */
    uint8_t         nowhere[M6502_PAGE_SIZE];   /* Ultimax's writes no memory takes */
    /* The expansion port. */
    C64Cart         cart;            /* its type NULL: none */
    bool            cart_nmi;        /* cart.nmi as last seen (its fall an edge) */
    /* The NMI line: CIA 2's /IRQ, RESTORE, the cartridge (cart.nmi). */
    EmuTime         nmi_low_at;      /* CIA 2's /IRQ low from here (EMU_TIME_NEVER) */
    bool            restore;
    /* The datasette. */
    Tape            tape;            /* the cassette in it (none: not loaded) */
    bool            tape_pressed;    /* PLAY is down */
    bool            tape_motor;      /* the port's bit 5 runs the motor */
    bool            tape_recording;  /* RECORD is down (with PLAY) */
    bool            tape_written;    /* pulses recorded since c64_machine_tape_saved */
    bool            tape_out;        /* the port's bit 3 */
    bool            tape_out_run;    /* recording with the motor running */
    EmuTime         tape_out_rise;   /* its last rise (EMU_TIME_NEVER: none since RECORD) ... */
    EmuTime         tape_out_held;   /* ... the time it had run when the motor stopped */
    bool            fast_load;       /* the KERNAL's tape blocks and disk loads at once
                                      * (c64_tape.h, c64_disk_load.h) */
    bool            disk_loaded;     /* a disk's file loaded by the trap, LOADING to print */
    /* The serial bus and the 1541. */
    bool            has_drive;
    C64Drive        drive;
    EmuClock        drive_clock;     /* its cycles in the C64's */
    /* Input. */
    uint8_t         keys[8];         /* each column's rows pressed (bit set) */
    uint8_t         joy[2];          /* joystick 1 and 2 (C64_JOY_*) */
    /* PRG files: a mark (the KERNAL's wait for a key) and its callback. */
    uint16_t        trap_at;
    C64TrapFn       trap;
    void           *trap_user;
    uint8_t         breaks[65536 / 8];
    /* The map: each page's sides as the PLA gives them (NULL: the bus), given to the CPU but
     * where watched (c64_machine_set_watches). */
    const uint8_t  *page_read[M6502_PAGE_COUNT];
    uint8_t        *page_write[M6502_PAGE_COUNT];
    EmuWatches      watch;
} C64Machine;

/* A machine of `model` with the firmware `roms` (copied), switched on. NULL if out of
 * memory. */
C64Machine *c64_machine_create(const C64Model *model, const C64Roms *roms);
void        c64_machine_destroy(C64Machine *machine);

/* Power on: RAM as the chips leave it, the reset. */
void c64_machine_power_on(C64Machine *machine);

/* /RESET: the CPU's, the CIAs', the VIC-II's, the port. */
void c64_machine_reset(C64Machine *machine);

/* Runs until `until` (cycles) or a stop. */
EmuStop c64_machine_run(C64Machine *machine, EmuTime until);
EmuStop c64_machine_run_frame(C64Machine *machine);

/* From a callback: the run ends after the current instruction. */
void c64_machine_request_stop(C64Machine *machine);

CORE_INLINE EmuTime c64_machine_now(const C64Machine *machine)
{
    return machine->slice_start + machine->cpu.t;
}

/* The pictures completed (the VIC-II's), and when the last was. */
CORE_INLINE uint64_t c64_machine_pictures(const C64Machine *machine)
{
    return machine->vic.pictures;
}

/* Key `key` (C64_KEY) pressed or released; RESTORE (its own line: /NMI); joystick `port` (1
 * or 2) as C64_JOY_* bits. */
void c64_machine_set_key(C64Machine *machine, unsigned key, bool down);
void c64_machine_set_restore(C64Machine *machine, bool down);
void c64_machine_set_joystick(C64Machine *machine, unsigned port, uint8_t held);

/* Puts a C64 TAP in the datasette, rewound, PLAY up (the one there taken out); NULL: a blank
 * tape. */
CoreStatus c64_machine_insert_tape(C64Machine *machine, const uint8_t *data, size_t size,
                                   CoreError *error);
void c64_machine_eject_tape(C64Machine *machine);

/* PLAY pressed (alone) or released (RECORD too): the sense line, and the tape turns while the
 * motor runs. */
void c64_machine_press_play(C64Machine *machine, bool down);

/* RECORD and PLAY pressed: what the C64 writes goes at the tape's end. */
void c64_machine_press_record(C64Machine *machine);

/* Pulses were written at the tape's end (by the signal or fast save): its blocks found again
 * once the motor stops (at once if stopped). */
void c64_machine_tape_written(C64Machine *machine);

/* Whether something was written on the tape since the last call (then false until more is):
 * its file (machine->tape.data, .size) to write back. */
bool c64_machine_tape_saved(C64Machine *machine);

/* The tape turning (PLAY down, the motor running, not at its end). */
CORE_INLINE bool c64_machine_tape_turning(const C64Machine *machine)
{
    return machine->tape.playing;
}

/* Puts a D64 in the 1541 (the one there taken out); NULL: a blank disk. False with why in
 * `error` (no drive, not a D64). */
bool c64_machine_insert_disk(C64Machine *machine, const uint8_t *data, size_t size,
                             CoreError *error);
void c64_machine_eject_disk(C64Machine *machine);

/* The disk in `from`'s 1541 moved into `to`'s (another machine made: a model, a drive), what
 * is written on it and not saved yet kept so. False (the disk left) if either has no drive or
 * there is no disk. */
bool c64_machine_move_disk(C64Machine *to, C64Machine *from);

/* Puts a CRT cartridge in the expansion port (the one there taken out), the machine reset.
 * False with why in `error` (c64_cart_open). */
bool c64_machine_insert_cart(C64Machine *machine, const uint8_t *data, size_t size,
                             CoreError *error);
/* Takes it out, the machine reset. */
void c64_machine_eject_cart(C64Machine *machine);

/* The cartridge in `from` moved into `to` (another machine made), what is written on its
 * flash and not saved yet kept so; `to` reset. */
void c64_machine_move_cart(C64Machine *to, C64Machine *from);

/* The cartridge's freeze button (Action Replay); false if it has none. */
bool c64_machine_freeze(C64Machine *machine);

/* Whether the cartridge's flash was written since the last call (then false until it is
 * again): c64_cart_image to write it back. */
bool c64_machine_cart_saved(C64Machine *machine);

/* Whether there is a disk in the 1541. */
bool c64_machine_has_disk(const C64Machine *machine);

/* The disk's write-protect notch covered (`on`: the DOS refuses to write, 26) or not. */
void c64_machine_set_write_protect(C64Machine *machine, bool on);

/* Whether something was written on the disk since the last call (then false until more is);
 * the disk as a D64 (c64_disk_image) to write back. */
bool c64_machine_disk_saved(C64Machine *machine);

/* The 1541's motor turning. */
bool c64_machine_drive_busy(const C64Machine *machine);

/* Fast load (off from c64_machine_create): each block the KERNAL reads from the tape or
 * writes to it at once (c64_tape.h), its LOADs from the disk at once (c64_disk_load.h);
 * other loaders run on the signal and the true drive. */
void c64_machine_set_fast_load(C64Machine *machine, bool on);

/* The tape busy: turning, recording with the motor running, or the KERNAL's pause after
 * FOUND with PLAY down. */
bool c64_machine_tape_busy(const C64Machine *machine);

/* The CPU's memory as the PLA maps it now, without effects (I/O as the chips' peeks give it),
 * and written (the RAM below, the color RAM's nibbles, the port's registers). */
uint8_t c64_machine_peek(const C64Machine *machine, uint16_t address);
void    c64_machine_poke(C64Machine *machine, uint16_t address, uint8_t value);

/* Breakpoints: the CPU stops before a marked address's instruction. */
void c64_machine_set_breakpoint(C64Machine *machine, uint16_t address, bool on);
bool c64_machine_breakpoint(const C64Machine *machine, uint16_t address);

/* The watches (copied; none: count 0; the RAM's bytes numbered 0-FFFFh, met where the CPU
 * reads or writes the RAM itself, not a ROM or I/O over it). A run stops after the
 * instruction that meets one (EMU_STOP_WATCH); the pages with watched memory are reached
 * through the bus meanwhile. */
void c64_machine_set_watches(C64Machine *machine, const EmuWatch *watches, unsigned count);
/* After EMU_STOP_WATCH: the watch met (false if none). */
bool c64_machine_watch_hit(const C64Machine *machine, unsigned *index);

/* Past the CPU's reset sequence, at the reset vector's instruction: the machine as a debugger
 * finds it when it starts. */
void c64_machine_start(C64Machine *machine);

/* The CPU's cycles since the machine was made. */
CORE_INLINE uint64_t c64_machine_cycle(const C64Machine *machine)
{
    return machine->slice_start + machine->cpu.t;
}

/* A trap at `address` (0: none): `fn` called before the instruction there, once each time the
 * CPU comes to it. */
void c64_machine_set_trap(C64Machine *machine, uint16_t address, C64TrapFn fn, void *user);

CORE_EXTERN_C_END

#endif /* EMU_C64_C64_MACHINE_H */
