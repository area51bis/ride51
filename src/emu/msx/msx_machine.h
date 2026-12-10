/*
 * emu/msx/msx_machine.h - An MSX1 or MSX2 (16, D-098, D-100).
 *
 * The Z80, the slots with what the model puts in them (msx_model), the
 * VDP (tms9918), the PPI (ppi8255) with the keyboard, the AY with the
 * joysticks, the key click; the MSX2's memory mapper and clock (rp5c01).
 *
 * Memory (16 §1): four primary slots, each four 16 KB pages; PPI port A
 * chooses each page's slot (all slot 0 while it is an input, as after a
 * reset: the BIOS starts). An expanded slot's secondary slot for each
 * page is the byte written at FFFFh in it, read back inverted there. The
 * CPU sees memory in 8 KB halves (msx_slot), looked up at every access,
 * so a mapper's banks and a device's registers in memory cost nothing
 * more. The MSX2's RAM is behind its memory mapper: ports FCh-FFh choose
 * the 16 KB segment each page of its slot shows (3, 2, 1, 0 after a
 * reset), and read back with the bits past its size set.
 *
 * Ports, A7-A0 decoded (a table, as the CPC's): the VDP at 98h-99h, the
 * AY at A0h (register), A1h (write), A2h (read), the PPI at A8h-ABh; on
 * the MSX2 the clock at B4h-B5h and the mapper at FCh-FFh; the S-3527's
 * mirrors on the models that have it (msx_model's `engine`).
 * Port B reads the keyboard's row port C's bits 0-3 choose (a bit low
 * per key pressed); port C's bit 7 is the key click. The AY's port A
 * (register 14) reads the joystick port B's bit 6 chooses (bits 0-5 low
 * while pressed) and the tape's signal (bit 7); its port B is an output.
 *
 * The tape (16 §6): a CAS file (msx_cas: played as TZX 4Bh blocks), a
 * TSX or a TZX, in a deck whose PLAY is down: it turns while PPI port C's
 * bit 4 (low) runs the motor. Fast load: the BIOS's TAPION and TAPIN
 * (00E1h, 00E4h, while the BIOS is in page 0) answered from the tape's
 * blocks at once.
 *
 * The disk (16 §8): the Philips interface (msx_disk), the NMS 1200 plugged
 * into the second cartridge slot, with its ROM and two drives, or one
 * built into the model (the NMS 8245's, one drive).
 *
 * Time (16 §3): master time counts T-states at 3.579545 MHz. The MSX's
 * engine adds a wait state to every M1 cycle (each opcode and prefix
 * fetch, and the interrupt's acknowledge). The VDP is brought up to the
 * CPU's time at its ports' accesses and at each run's end; the run stops
 * where its F flag rises, so /INT is seen after the instruction during
 * which it did.
 *
 * Ownership: msx_machine_create allocates everything; nothing is
 * allocated while it runs. Thread-safety: none; on its emulation thread.
 */
#ifndef EMU_MSX_MSX_MACHINE_H
#define EMU_MSX_MSX_MACHINE_H

#include "core/status.h"
#include "emu/ay/ay.h"
#include "emu/common/emu_beeper.h"
#include "emu/common/emu_sched.h"
#include "emu/common/emu_sound.h"
#include "emu/common/emu_typing.h"
#include "emu/msx/msx_cart.h"
#include "emu/msx/msx_cas.h"
#include "emu/msx/msx_disk.h"
#include "emu/msx/msx_keys.h"
#include "emu/msx/msx_model.h"
#include "emu/msx/msx_slot.h"
#include "emu/msx/msx_tape_rec.h"
#include "emu/ppi/ppi8255.h"
#include "emu/rp5c01/rp5c01.h"
#include "emu/tape/tape.h"
#include "emu/tms9918/tms9918.h"
#include "emu/ym2413/ym2413.h"
#include "emu/z80/z80.h"
#include "emu/z80/z80_watch.h"

CORE_EXTERN_C_BEGIN

/* A joystick's bits (msx_machine_set_joystick): set while pressed. */
#define MSX_JOY_UP     0x01u
#define MSX_JOY_DOWN   0x02u
#define MSX_JOY_LEFT   0x04u
#define MSX_JOY_RIGHT  0x08u
#define MSX_JOY_A      0x10u
#define MSX_JOY_B      0x20u

typedef enum MsxStop {
    MSX_STOP_TIME,       /* the time asked for was reached */
    MSX_STOP_BREAK,      /* before an instruction at a breakpoint */
    MSX_STOP_REQUEST,    /* msx_machine_request_stop */
    MSX_STOP_WATCH       /* after an instruction that met a watch (msx_machine_watch_hit) */
} MsxStop;

/* A half of the CPU's 64 KB as mapped now. */
typedef struct MsxHalf {
    const uint8_t *read;
    uint8_t       *write;
    MsxSlot       *slot;
    uint8_t        io;          /* MSX_IO_* of the slot, and MSX_IO_SUBSLOT */
} MsxHalf;

typedef struct MsxMachine {
    Z80             z;
    const MsxModel *model;
    Tms9918         vdp;
    Ppi8255         ppi;
    Ay              ay;
    Rp5c01          rtc;            /* the MSX2's clock (model->clock) */
    EmuBeeper       click;          /* the key click (PPI port C bit 7) */
    EmuSched        sched;
    EmuSound        sound;
    uint8_t        *memory;         /* 8 KB, the ROMs, the RAM, 16 KB of FFh */
    uint8_t        *rom;            /* the model's ROM parts, one after the other */
    uint8_t        *ram;            /* ram_size */
    size_t          ram_size;
    unsigned        segments;       /* the mapper's 16 KB segments; 0: no mapper */
    uint8_t         mapper[4];      /* each page's segment (ports FCh-FFh) */
    const uint8_t  *unmapped;       /* 16 KB of FFh */
    uint8_t         scratch[MSX_PAGE_SIZE];   /* a device's byte read, where the CPU reads it */
    MsxSlot         own[4][4];      /* each primary slot's secondary ones (one if not
                                     * expanded), as the model fills them */
    MsxSlot        *slots[4][4];    /* what they hold: their own, or a cartridge's */
    MsxCart         cart[MSX_CARTRIDGES];   /* the cartridge slots' (no memory: none) */
    Scc             scc[MSX_CARTRIDGES];    /* a Konami SCC cartridge's sound chip */
    Ym2413          opll;           /* MSX-MUSIC's (a cartridge's with `opll`, D-105) */
    MsxDiskIf      *disk;           /* the disk interface: built in, or in the second cartridge
                                     * slot; NULL: none */
    uint8_t         cart_at[MSX_CARTRIDGES];   /* each cartridge slot: primary x 4 + secondary */
    uint8_t         bios_at;        /* the slot of the ROM at 0000h, primary x 4 + secondary */
    uint8_t         ram_at;         /* the RAM's (or the mapper's) slot */
    uint8_t         subslot[4];     /* each expanded slot's FFFFh */
    MsxHalf         map[MSX_HALVES];
    uint8_t         keys[MSX_KEY_ROWS];   /* bit set: the key is pressed */
    uint8_t         joystick[2];    /* MSX_JOY_* */
    EmuTyping       typing;         /* msx_machine_type */
    Tape            tape;           /* the cassette in the deck */
    bool            tape_motor;     /* the motor's relay (PPI port C bit 4 low) */
    bool            tape_traps;     /* fast load: TAPION and TAPIN at once */
    bool            tape_reading;   /* fast load: TAPION found `tape_block`, ... */
    size_t          tape_block;
    size_t          tape_byte;      /* ... and TAPIN has read this many of its bytes */
    bool            tape_recording; /* the tape takes what is saved (a CAS, or blank) */
    MsxTapeRec      tape_rec;       /* then its CAS and what is saved */
    size_t          tape_built;     /* the CAS's size when the tape was made of it */
    EmuTime         slice_start;    /* master time of the CPU's T-state 0 */
    EmuTime         flag_at;        /* when the VDP's F flag rises next */
    uint64_t        picture_frames; /* the VDP's frames when last looked at, ... */
    EmuTime         picture_at;     /* ... and when that frame ended (msx_machine_picture_at) */
    uint8_t         breaks[65536 / 8];   /* breakpoints, a bit per address */
    EmuWatches      watch;          /* msx_machine_set_watches */
} MsxMachine;

MsxMachine *msx_machine_create(const MsxModel *model);
void        msx_machine_destroy(MsxMachine *machine);

/* Reads ROM `part` (core_alloc'd into `*data`): a shipped one by its file, the user's by its
 * SHA-1s (app_rom_find), whatever its name. */
typedef CoreStatus (*MsxRomReader)(void *user, const MsxPart *part, char **data, size_t *size,
                                   CoreError *error);

/* The model's ROMs read by `read`, each checked (msx_rom_check); fails saying which is
 * missing or wrong. */
CoreStatus msx_machine_load_roms(MsxMachine *machine, MsxRomReader read, void *user,
                                 CoreError *error);

/* Power on: RAM cleared, every chip reset (the clock keeps its time and memory). */
void msx_machine_power_on(MsxMachine *machine);

/* The clock's time (model->clock): `local_seconds` since 1970, local (the front end's, the
 * host's: app_local_seconds); 1980-01-01 until set. */
void msx_machine_set_clock(MsxMachine *machine, int64_t local_seconds);

/* The reset (the CPU's, the chips', the mappers'); RAM kept. */
void msx_machine_reset(MsxMachine *machine);

CORE_INLINE EmuTime msx_machine_now(const MsxMachine *machine)
{
    return machine->slice_start + machine->z.t;
}

/* A frame's T-states: 228 a line, 262 lines (TMS9918A) or 313 (TMS9929A). */
CORE_INLINE uint32_t msx_machine_frame_tstates(const MsxMachine *machine)
{
    return MSX_LINE_TSTATES * machine->vdp.chip->lines;
}

/* Runs until master time `until`, or until something stops it. */
MsxStop msx_machine_run(MsxMachine *machine, EmuTime until);

/* Runs a frame's time. */
MsxStop msx_machine_run_frame(MsxMachine *machine);

/* From a callback during a run: stops after the current instruction. */
void msx_machine_request_stop(MsxMachine *machine);

/* The last complete picture (tms9918's: colors in the chip's space,
 * tms_picture_width of TMS_PICTURE_MAX_WIDTH a row, msx_machine_picture_height
 * rows), and how many there have been. */
CORE_INLINE const uint16_t *msx_machine_picture(const MsxMachine *machine)
{
    return &machine->vdp.picture[0][0];
}

CORE_INLINE unsigned msx_machine_picture_height(const MsxMachine *machine)
{
    return tms_picture_height(&machine->vdp);
}

CORE_INLINE uint64_t msx_machine_pictures(const MsxMachine *machine)
{
    return machine->vdp.frames;
}

/* Master time the last picture ended (where a front end's frames start). */
CORE_INLINE EmuTime msx_machine_picture_at(const MsxMachine *machine)
{
    return machine->picture_at;
}

void msx_machine_set_key(MsxMachine *machine, MsxKey key, bool pressed);
void msx_machine_release_keys(MsxMachine *machine);

/* Joystick `port` (0, 1): MSX_JOY_* pressed. */
void msx_machine_set_joystick(MsxMachine *machine, unsigned port, uint8_t pressed);

/* Types `text` from master time `start` as a person would (emu_typing;
 * on the model's keyboard, msx_keys_of_char).
 * `done` (may be NULL) after the last key is released. */
void msx_machine_type(MsxMachine *machine, const char *text, EmuTime start, EmuTypedFn done,
                      void *user);

CORE_INLINE bool msx_machine_typing(const MsxMachine *machine)
{
    return emu_typing_active(&machine->typing);
}

/* ---- Cartridges ----------------------------------------------------------------- */

/* Cartridge slot `index` (0: the first, 1: the second) takes `cart`
 * (left empty; the one there before, or the disk interface, is closed).
 * The machine is not reset: the front end switches it on again, as one
 * must. */
void msx_machine_insert_cartridge(MsxMachine *machine, unsigned index, MsxCart *cart);
void msx_machine_eject_cartridge(MsxMachine *machine, unsigned index);

CORE_INLINE const MsxCart *msx_machine_cartridge(const MsxMachine *machine, unsigned index)
{
    return machine->cart[index % MSX_CARTRIDGES].memory != NULL
               ? &machine->cart[index % MSX_CARTRIDGES] : NULL;
}

/* Whether the CPU sees cartridge slot `index`'s cartridge at `address` now (not another slot's
 * memory there). */
CORE_INLINE bool msx_machine_sees_cartridge(const MsxMachine *machine, unsigned index,
                                           uint16_t address)
{
    return msx_machine_cartridge(machine, index) != NULL &&
           machine->map[address >> 13].slot == &machine->cart[index % MSX_CARTRIDGES].slot;
}

/* ---- The disk -------------------------------------------------------------------- */

#define MSX_DISK_SLOT 1u        /* the cartridge slot the disk interface takes */

/* Whether the disk interface is the NMS 1200 in the second cartridge slot (not built in). */
CORE_INLINE bool msx_machine_disk_in_slot(const MsxMachine *machine)
{
    return machine->disk != NULL && machine->model->disk == NULL;
}

/* The interface's drives (0: none). */
CORE_INLINE unsigned msx_machine_drives(const MsxMachine *machine)
{
    return machine->disk != NULL ? machine->disk->style->drives : 0u;
}

/* The disk interface into the second cartridge slot (its cartridge out), with `rom` (16 KB,
 * the caller checked: msx_rom_check); not reset (switch the machine on again, as one
 * must). Fails on a ROM of another size, and on a model with its own drive. */
CoreStatus msx_machine_plug_disk(MsxMachine *machine, const uint8_t *rom, size_t size,
                                 CoreError *error);

/* The NMS 1200 out, with its disks (a drive built in stays). */
void msx_machine_unplug_disk(MsxMachine *machine);

/* A disk into drive `drive` (0: A, 1: B) of the interface (taken: left empty; false, not
 * taken, without the interface or that drive), or out. */
bool msx_machine_insert_disk(MsxMachine *machine, unsigned drive, Disk *disk);
void msx_machine_eject_disk(MsxMachine *machine, unsigned drive);

/* Drive `drive`'s disk (disk_present: whether there is one), or NULL without the interface. */
CORE_INLINE Disk *msx_machine_disk(MsxMachine *machine, unsigned drive)
{
    return machine->disk != NULL ? msx_disk_if_disk(machine->disk, drive) : NULL;
}

/* ---- The tape --------------------------------------------------------------------- */

/* The BIOS's tape routines (every MSX's entry points). */
#define MSX_BIOS_TAPION 0x00E1u
#define MSX_BIOS_TAPIN  0x00E4u
#define MSX_BIOS_TAPOON 0x00EAu
#define MSX_BIOS_TAPOUT 0x00EDu
#define MSX_BIOS_TAPOOF 0x00F0u

/* Puts a tape (CAS, TSX or TZX; no bytes: a blank tape) in the deck, rewound, PLAY down. A
 * CAS or a blank tape takes what the MSX saves (msx_tape_rec): its blocks go after the
 * tape's last, which plays them once the motor stops. */
CoreStatus msx_machine_insert_tape(MsxMachine *machine, const uint8_t *data, size_t size,
                                   CoreError *error);
void msx_machine_eject_tape(MsxMachine *machine);

/* `from`'s tape into `to`'s deck (another model made), `from`'s deck left empty. */
void msx_machine_move_tape(MsxMachine *to, MsxMachine *from);
void msx_machine_rewind_tape(MsxMachine *machine);

/* The tape at the start of block `block` (a tape browser's choice), turning if the motor
 * runs. */
void msx_machine_seek_tape(MsxMachine *machine, size_t block);

/* Fast load (off from msx_machine_create, as on the machine): TAPION finds the next block of
 * bytes at once (carry clear; set when there is none), TAPIN gives its bytes one by one
 * (carry set past its last, where the tape goes on from the next block). Blocks a program
 * reads itself play as they are. On a tape that takes what is saved, TAPOON, TAPOUT and
 * TAPOOF save a block at once. */
void msx_machine_set_tape_traps(MsxMachine *machine, bool on);

/* The tape's CAS, with what was saved on it; NULL if it takes nothing (a TSX or TZX). */
CORE_INLINE const uint8_t *msx_machine_tape_cas(const MsxMachine *machine, size_t *size)
{
    *size = machine->tape_rec.size;
    return machine->tape_recording ? machine->tape_rec.cas : NULL;
}

/* Whether the MSX saved blocks on the tape since the last call. */
CORE_INLINE bool msx_machine_tape_saved(MsxMachine *machine)
{
    return machine->tape_recording && msx_tape_rec_take_changed(&machine->tape_rec);
}

/* The tape turning (a program loading). */
CORE_INLINE bool msx_machine_loading(const MsxMachine *machine)
{
    return machine->tape.playing;
}

/* The tape's next file from where it is (msx_cas's kinds), its name in `name` (7 bytes). */
MsxTapeFile msx_machine_tape_file(const MsxMachine *machine, char *name);

/* The tape's next file, if a binary one that loads at 8000h or above, started as BLOAD"CAS:",R
 * would once it has loaded it: its bytes in RAM, the BIOS in pages 0 and 1 and the RAM in 2
 * and 3, SP F380h, interrupts on (IM 1), at its entry; the tape after it, for the files the
 * program loads. Any BIOS (C-BIOS too): its entry points are all such a program calls. False
 * (nothing done) if the next file is not one. */
bool msx_machine_start_tape_program(MsxMachine *machine);

/* ---- For a debugger ----------------------------------------------------------- */

/* Breakpoints: a run stops before the instruction at one (MSX_STOP_BREAK);
 * the next run goes on from it after z80_skip_mark(&machine->z). */
void msx_machine_set_breakpoint(MsxMachine *machine, uint16_t address, bool on);
bool msx_machine_breakpoint(const MsxMachine *machine, uint16_t address);

/* The watches (copied; none: count 0; RAM bytes numbered as the RAM's own
 * addresses, 0000h-FFFFh, met wherever its slot is selected): a run stops
 * after the instruction that meets one (MSX_STOP_WATCH). The interrupt is
 * watched at 38h (IM 0 and 1) or 1FFh (IM 2: nothing drives the bus). */
void msx_machine_set_watches(MsxMachine *machine, const EmuWatch *watches, unsigned count);
/* After MSX_STOP_WATCH: the watch met (false if none). */
bool msx_machine_watch_hit(const MsxMachine *machine, unsigned *index);

/* A byte as the CPU reads its memory now (devices' registers: their
 * memory's), without effects; written where the CPU writes it (nothing
 * where it is ROM). */
CORE_INLINE uint8_t msx_machine_peek(const MsxMachine *machine, uint16_t address)
{
    return machine->map[address >> 13].read[address & (MSX_PAGE_SIZE - 1u)];
}
void msx_machine_poke(MsxMachine *machine, uint16_t address, uint8_t value);

/* The primary slot of each page (PPI port A's), and an expanded slot's
 * secondary ones. */
uint8_t msx_machine_slot_select(const MsxMachine *machine);

/* A port as IN would read it now, without effects (the VDP's: FFh);
 * written as OUT does, now. */
uint8_t msx_machine_peek_port(MsxMachine *machine, uint16_t port);
void    msx_machine_out(MsxMachine *machine, uint16_t port, uint8_t value);

CORE_EXTERN_C_END

#endif /* EMU_MSX_MSX_MACHINE_H */
