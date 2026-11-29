/*
 * emu/zx/zx_machine.h - A ZX Spectrum (06, D-052 step 2).
 *
 * The Z80, ROMs and RAM banks, the ULA (video, contention, floating bus,
 * port FEh, keyboard), the beeper, an optional Kempston joystick and, on
 * the 128K, port 7FFDh's paging and the AY, and on the Pentagon the Beta
 * 128 disk interface and Turbo Sound, and the Inves Spectrum+'s
 * oddities (D-070), wired as the model describes. TR-DOS's ROM is
 * paged in by an opcode fetched from 3D00h-3DFFh with the 48K BASIC's
 * ROM in (the addresses are marks, checked before their instruction) and
 * out by one fetched from 4000h or above (every RAM page is hooked while
 * it is in).
 *
 * Ports are decoded as the hardware does, by a few address lines each
 * (a table of devices: mask and value): a read takes the first device
 * that answers (else the floating bus), a write reaches every device the
 * address selects (OUT to 7FFCh changes both the border and the paging).
 * The 128K's paging: bits 0-2 the bank at C000h, bit 3 the shadow screen
 * (bank 7), bit 4 the ROM (1: the 48K BASIC), bit 5 locks it until a
 * reset; reading an address 7FFDh answers to writes what was read. The
 * +2A's port 1FFDh (locked with 7FFDh): bit 0 RAM everywhere, in the
 * configuration bits 1-2 choose (banks 0-3, 4-7, 4-5-6-3, 4-7-6-3), else
 * bit 2 the ROM's high bit; bit 3 the disk motor, bit 4 the printer's
 * strobe (no printer is attached: its port reads busy, as the floating
 * bus there has bit 0 set). The +3's µPD765A (zx_upd765) at 2FFDh (its
 * status) and 3FFDh (its data), its drives' motor 1FFDh's bit 3, reset
 * with the machine.
 * Turbo Sound (NedoPC's, as Unreal Speccy and ZEsarUX have it): FFh
 * written to FFFDh makes the first AY the one FFFDh and BFFDh reach, FEh
 * the second, each keeping the register it had chosen; the first after a
 * reset. Only the first's port A is wired (to the 128K's sockets).
 *
 * Time: the master timeline counts T-states since the machine was made.
 * zx_machine_run runs frame by frame: /INT is held for the model's first
 * T-states of each frame, devices' events (tape pulses) cut the CPU's runs,
 * and each frame's end finishes the picture. Contention is applied per bus
 * access, I/O contention as the 48K's ULA does it (by the port's high byte
 * and bit 0); the +2A's gate array contends memory cycles only.
 *
 * Ownership: zx_machine_create allocates everything; nothing is allocated
 * while it runs. Thread-safety: none; on its emulation thread.
 */
#ifndef EMU_ZX_ZX_MACHINE_H
#define EMU_ZX_ZX_MACHINE_H

#include "core/status.h"
#include "emu/common/emu_sched.h"
#include "emu/common/emu_sound.h"
#include "emu/z80/z80.h"
#include "emu/zx/zx_ay.h"
#include "emu/zx/zx_beta.h"
#include "emu/zx/zx_beeper.h"
#include "emu/zx/zx_keys.h"
#include "emu/zx/zx_model.h"
#include "emu/zx/zx_serial.h"
#include "emu/zx/zx_tape.h"
#include "emu/zx/zx_ula.h"
#include "emu/zx/zx_upd765.h"

CORE_EXTERN_C_BEGIN

#define ZX_PAGE_SIZE 16384u
#define ZX_NO_ROM    0xFFu    /* zx_machine_rom_at0 with RAM everywhere */
#define ZX_MAX_AYS   2        /* Turbo Sound's */
#define ZX_MAX_DRIVES 4       /* the Beta 128's; the +3 has 2 */

typedef enum ZxStop {
    ZX_STOP_TIME,        /* the time asked for was reached */
    ZX_STOP_BREAK,       /* before an instruction at a breakpoint */
    ZX_STOP_REQUEST,     /* zx_machine_request_stop */
    ZX_STOP_WATCH        /* after an instruction that met a watch (zx_machine_watch_hit) */
} ZxStop;

typedef struct ZxMachine ZxMachine;

/* Typing has ended (zx_machine_type). */
typedef void (*ZxTypedFn)(void *user, ZxMachine *machine);

/* Kempston joystick bits (port 1Fh, 1 = pressed). */
#define ZX_KEMPSTON_RIGHT 0x01u
#define ZX_KEMPSTON_LEFT  0x02u
#define ZX_KEMPSTON_DOWN  0x04u
#define ZX_KEMPSTON_UP    0x08u
#define ZX_KEMPSTON_FIRE  0x10u

/* What a debugger watches (zx_machine_set_watches): accesses of memory
 * by the CPU's addresses or a RAM bank's bytes wherever it is paged,
 * ports, interrupts. */
typedef enum ZxWatchKind {
    ZX_WATCH_MEMORY,      /* CPU addresses first..last */
    ZX_WATCH_BANK,        /* RAM bytes bank * 16 KB + offset, first..last */
    ZX_WATCH_PORT,        /* ports first..last; below 100h by the port's low byte */
    ZX_WATCH_INTERRUPT    /* vectors first..last (ZX_VECTOR_*) */
} ZxWatchKind;

#define ZX_WATCH_READ  0x01u   /* memory reads (not opcode fetches), IN */
#define ZX_WATCH_WRITE 0x02u   /* memory writes, OUT */

/* An interrupt's vector, as watched: RST n and the maskable interrupt in
 * IM 0 (the RST on the bus: the Spectrum's FFh is RST 38h) and IM 1 (38h)
 * by their address; in IM 2, 100h + the data bus's byte (the Spectrum's
 * FFh: 1FFh). Nothing makes an NMI on these models. */
#define ZX_VECTOR_IM2 0x100u

typedef struct ZxWatch {
    uint8_t  kind;         /* ZxWatchKind */
    uint8_t  access;       /* MEMORY, BANK, PORT: ZX_WATCH_READ / _WRITE */
    uint32_t first, last;
} ZxWatch;

struct ZxMachine {
    Z80            z;
    const ZxModel *model;
    ZxUla          ula;
    ZxBeeper       beeper;
    ZxAy           ay[ZX_MAX_AYS];   /* models with ZX_DEVICE_AY: the first; the second
                                      * with ZX_DEVICE_TURBO_SOUND */
    uint8_t        ay_chip;          /* the chip FFFDh and BFFDh reach (Turbo Sound) */
    ZxSerial       serial;           /* models with ZX_DEVICE_SERIAL: what is on the
                                      * RS232/MIDI socket (zx_machine_attach_serial) */
    ZxBeta         beta;             /* models with ZX_DEVICE_BETA: drives, controller and
                                      * whether TR-DOS's ROM is paged in */
    ZxUpd765       upd;              /* models with ZX_DEVICE_FDC765: the +3's */
    EmuSched       sched;
    EmuSound       sound;
    uint8_t       *rom;              /* rom_count ROMs, 16 KB each */
    const ZxRomSet *rom_set;         /* the ROMs zx_machine_load_roms loaded (NULL: others) */
    uint8_t       *ram;              /* bank_count banks: bank n at n x 16 KB */
    uint8_t        port_7ffd;        /* the paging (ZX_DEVICE_PAGING) */
    uint8_t        port_1ffd;        /* ZX_DEVICE_PAGING_1FFD's */
    bool           paging_locked;
    uint8_t        rom_paged;        /* the ROM at 0000h (unless all_ram) */
    bool           all_ram;          /* 1FFDh's RAM everywhere: bank_at[0] at 0000h */
    uint8_t        bank_at[4];       /* the RAM bank at CPU pages 1-3 (and 0 if all_ram) */
    uint8_t        screen_bank;      /* the bank the ULA shows */
    uint8_t        contended_now;    /* bit n: CPU page n holds a contended bank */
    uint8_t        screen_now;       /* bit n: CPU page n holds the screen's bank */
    bool           snowing;          /* I points at contended memory: every page hooked,
                                      * each M1's refresh shown to the ULA */
    bool           snow_off;         /* zx_machine_set_snow */
    struct {                         /* ZX_DEVICE_LATCHED_BUS: the CPU's last transfer
                                      * with a contended bank */
        uint8_t    value;
        EmuTime    time;             /* master time, the cycle's end */
    } bus;
    EmuTime        frame_start;      /* master time of the current frame's T-state 0 */
    uint64_t       frames;           /* frames completed */
    bool           kempston;         /* a Kempston interface at port 1Fh */
    uint8_t        kempston_bits;
    uint8_t        breaks[65536 / 8];   /* breakpoints, a bit per address */
    struct {                         /* zx_machine_type */
        unsigned   event;
        char      *text;             /* NULL: nothing to type */
        size_t     next;
        ZxKey      keys[2];          /* held now (ZX_KEY_COUNT: none) */
        ZxTypedFn  done;
        void      *user;
    } typing;
    ZxTape         tape;
    bool           tape_traps;       /* standard blocks load at once through the ROM */
    uint64_t       tape_sampled;     /* the frame in which EAR was last read while playing */
    struct {                         /* zx_machine_set_watches */
        ZxWatch   *list;
        unsigned   count;
        uint8_t    pages;            /* bit n: CPU page n holds watched memory */
        bool       ports, interrupts;   /* some of them are watched */
        bool       hit;              /* a watch was met in this run */
        unsigned   index;            /* which */
    } watch;
    struct {                         /* zx_machine_set_detect_loaders */
        bool       on;
        EmuTime    read;             /* the last read of port FEh */
        uint8_t    b;                /* B then */
        unsigned   reads;            /* successive reads as a loader's edge loop makes them */
        uint64_t   frame;            /* the last frame a loader read in (or the tape started) */
    } loader;
};

ZxMachine *zx_machine_create(const ZxModel *model);
void       zx_machine_destroy(ZxMachine *machine);

/* ROMs from `index` on: `size` is 16 KB a ROM (a 32 KB file fills two). */
CoreStatus zx_machine_load_rom(ZxMachine *machine, unsigned index, const uint8_t *data,
                               size_t size, CoreError *error);

/* Reads ROM file `name` (core_alloc'd into `*data`), for zx_machine_load_roms. */
typedef CoreStatus (*ZxRomReader)(void *user, const char *name, char **data, size_t *size,
                                  CoreError *error);

/* The ROMs of `set` (one of the model's), its files read by `read` in
 * order; fails naming the file that is missing, of a wrong size, or does
 * not fill the model's ROMs. */
CoreStatus zx_machine_load_roms(ZxMachine *machine, const ZxRomSet *set, ZxRomReader read,
                                void *user, CoreError *error);

/* Power on: RAM cleared, the CPU, the ULA, the paging and the AY reset. */
void zx_machine_power_on(ZxMachine *machine);

/* The reset button: the CPU, the ULA, the paging and the AY; RAM kept. */
void zx_machine_reset(ZxMachine *machine);

/* RAM bank `bank`'s 16 KB. */
CORE_INLINE uint8_t *zx_machine_bank(const ZxMachine *machine, unsigned bank)
{
    return machine->ram + (size_t)bank * ZX_PAGE_SIZE;
}

/* ZX_DEVICE_RAM_UNDER_ROM: the 16 KB under the ROM (after the banks). */
CORE_INLINE uint8_t *zx_machine_ram_under_rom(const ZxMachine *machine)
{
    return machine->ram + (size_t)machine->model->bank_count * ZX_PAGE_SIZE;
}

/* Whether CPU page `page` (0-3) holds RAM: 4000h up, or everywhere with 1FFDh's RAM. */
CORE_INLINE bool zx_machine_page_is_ram(const ZxMachine *machine, unsigned page)
{
    return page > 0 || machine->all_ram;
}

/* The RAM at CPU address `address` (the RAM under the ROM below 4000h on
 * models that have it, else the ROM's byte). */
CORE_INLINE uint8_t zx_machine_ram_at(const ZxMachine *machine, uint16_t address)
{
    if (!zx_machine_page_is_ram(machine, address >> 14)) {
        return (machine->model->devices & ZX_DEVICE_RAM_UNDER_ROM)
                   ? zx_machine_ram_under_rom(machine)[address]
                   : machine->z.page[0].read[address];
    }
    return zx_machine_bank(machine, machine->bank_at[address >> 14])[address & 0x3FFFu];
}

/* What loads a tape on the machine's ROMs (its set's, else the model's first set's). */
CORE_INLINE const char *zx_machine_tape_keys(const ZxMachine *machine)
{
    return (machine->rom_set != NULL ? machine->rom_set : &machine->model->rom_sets[0])
        ->tape_keys;
}

/* The AY chips the model has: 0, 1, or 2 with Turbo Sound. */
CORE_INLINE unsigned zx_machine_ay_count(const ZxMachine *machine)
{
    unsigned devices = machine->model->devices;
    return !(devices & ZX_DEVICE_AY) ? 0u : (devices & ZX_DEVICE_TURBO_SOUND) ? 2u : 1u;
}

/* The ROM at 0000h: the one 7FFDh (and 1FFDh) selects, or TR-DOS's while
 * paged in; ZX_NO_ROM with RAM everywhere. */
CORE_INLINE unsigned zx_machine_rom_at0(const ZxMachine *machine)
{
    return machine->all_ram    ? ZX_NO_ROM
           : machine->beta.paged ? machine->model->dos_rom
                                 : machine->rom_paged;
}

/* TR-DOS's ROM paged in or out (a snapshot, a debugger); nothing on
 * models without the Beta 128. */
void zx_machine_page_dos(ZxMachine *machine, bool in);

/* Ports 7FFDh and 1FFDh set as a snapshot has them (the lock too),
 * whatever the lock was; nothing on models without them. */
void zx_machine_set_paging(ZxMachine *machine, uint8_t port_7ffd, uint8_t port_1ffd);

/* Late timings (zx_ula_set_late). */
void zx_machine_set_late_timings(ZxMachine *machine, bool late);

/* The ULA's snow (on by default where the model has it, as real machines
 * show it): off reproduces what emulators without it show, as the
 * reference pictures of some test programs were made. */
void zx_machine_set_snow(ZxMachine *machine, bool on);

/* A register of AY `chip` set from outside (a snapshot, the debugger):
 * the sockets on the first's port A see it. */
void zx_machine_set_ay_reg(ZxMachine *machine, unsigned chip, unsigned index, uint8_t value);

/* Every AY's stereo (zx_ay_set_stereo); nothing on models without one. */
void zx_machine_set_ay_stereo(ZxMachine *machine, ZxAyStereo stereo);

/* Detecting loaders (on by default, as Fuse): a program reading port FEh
 * as a loader's edge loop does (a read every LOADER_GAP T-states or
 * sooner, B one up or down since the last, LOADER_READS times running)
 * starts a stopped tape; a playing one stops when no loader has read it
 * for LOADER_IDLE_FRAMES frames (a game reading the keyboard while the
 * tape plays on, a program working between blocks). Play starts it as
 * before; the ROM's loader starts it too. */
#define ZX_LOADER_GAP         500u
#define ZX_LOADER_READS       10u
#define ZX_LOADER_IDLE_FRAMES 100u   /* 2 s: the ROM's LD-START waits 1 s without reading */
void zx_machine_set_detect_loaders(ZxMachine *machine, bool on);

/* The watches (copied; none: count 0). A run stops after the instruction
 * that meets one (ZX_STOP_WATCH); the pages with watched memory are
 * hooked meanwhile, nothing costs anything without them. */
void zx_machine_set_watches(ZxMachine *machine, const ZxWatch *watches, unsigned count);
/* After ZX_STOP_WATCH: the watch met (false if none). */
bool zx_machine_watch_hit(const ZxMachine *machine, unsigned *index);

/* A serial device at `baud` on the RS232/MIDI socket, the Spectrum's
 * bytes to `received` (zx_serial_send on machine->serial gives it bytes
 * to send); or none. Models with ZX_DEVICE_SERIAL only. */
void zx_machine_attach_serial(ZxMachine *machine, bool attached, uint32_t baud,
                              ZxSerialByteFn received, void *user);

/* Runs until master time `until`, or until something stops it. */
ZxStop zx_machine_run(ZxMachine *machine, EmuTime until);

/* Runs to the end of the current frame. */
ZxStop zx_machine_run_frame(ZxMachine *machine);

/* From a callback during a run: stops after the current instruction. */
void zx_machine_request_stop(ZxMachine *machine);

CORE_INLINE EmuTime zx_machine_now(const ZxMachine *machine)
{
    return machine->frame_start + machine->z.t;
}

void zx_machine_set_key(ZxMachine *machine, ZxKey key, bool pressed);
void zx_machine_release_keys(ZxMachine *machine);

/* Types `text` from master time `start` as a person would: each
 * character's keys (zx_keys_of_char; others are skipped) held for 4
 * frames, then released for 4, which the ROM's keyboard scan takes as one
 * keystroke. Replaces what was being typed; `done` (may be NULL) is called
 * after the last key is released. Runs in the machine's time, whoever
 * runs it (a window, headless, a debugger). */
void zx_machine_type(ZxMachine *machine, const char *text, EmuTime start, ZxTypedFn done,
                     void *user);
bool zx_machine_typing(const ZxMachine *machine);

/* Breakpoints: a run stops before the instruction at one (ZX_STOP_BREAK).
 * The next run goes on from it after z80_skip_mark(&machine->z). They
 * share the CPU's marks with the ROM's tape trap; a breakpoint at the
 * trap's address stops before the trap. */
void zx_machine_set_breakpoint(ZxMachine *machine, uint16_t address, bool on);
void zx_machine_clear_breakpoints(ZxMachine *machine);
bool zx_machine_breakpoint(const ZxMachine *machine, uint16_t address);

/* ---- Disks (models with ZX_DEVICE_BETA or ZX_DEVICE_FDC765) --------------------- */

/* The model's drives: the Beta 128's 4 (A-D), the +3's 2 (A, B), else 0. */
CORE_INLINE unsigned zx_machine_drive_count(const ZxMachine *machine)
{
    unsigned devices = machine->model->devices;
    return (devices & ZX_DEVICE_BETA) ? ZX_WD_DRIVES
           : (devices & ZX_DEVICE_FDC765) ? ZX_UPD_DRIVES
                                          : 0u;
}

/* The reset button with TR-DOS started (Fuse's and Unreal's reset to
 * TR-DOS): the machine reset, the 48K BASIC's ROM selected (7FFDh 10h,
 * not locked; TR-DOS 5.03 calls its routines) and TR-DOS's ROM paged in
 * at 0000h. TR-DOS starts at its prompt, and runs the disk's "boot" if
 * drive A holds one. */
void zx_machine_boot_dos(ZxMachine *machine);

/* Drive `drive` (below zx_machine_drive_count) takes `disk` (left empty;
 * the drive's disk before is freed); and empties. */
void zx_machine_insert_disk(ZxMachine *machine, unsigned drive, ZxDisk *disk);
void zx_machine_eject_disk(ZxMachine *machine, unsigned drive);

/* The disk in drive `drive` (no disk: zx_disk_present false). */
CORE_INLINE ZxDisk *zx_machine_disk(ZxMachine *machine, unsigned drive)
{
    return (machine->model->devices & ZX_DEVICE_FDC765)
               ? &machine->upd.drives[drive % ZX_UPD_DRIVES].disk
               : &machine->beta.fdc.drives[drive % ZX_WD_DRIVES].disk;
}

/* ---- Tape --------------------------------------------------------------------- */

/* Puts a tape (TAP or TZX) in the player, rewound and stopped. Nothing
 * loads until a program asks: when the ROM's loader starts (LOAD ""), the
 * tape starts playing if it is stopped, and plays on (for the program's
 * own loaders) until its end, a stop block or zx_machine_stop_tape. */
CoreStatus zx_machine_insert_tape(ZxMachine *machine, const uint8_t *data, size_t size,
                                  CoreError *error);
void zx_machine_eject_tape(ZxMachine *machine);
void zx_machine_play_tape(ZxMachine *machine);
void zx_machine_stop_tape(ZxMachine *machine);

/* Fast load (on by default): when the ROM's loader starts on a standard
 * block it can still read whole (not past its pilot tone), the block goes
 * to memory at once, the loader returns as if it had read it and the tape
 * goes on from the next block. Other blocks (turbo, custom loaders) play
 * as pulses. */
void zx_machine_set_tape_traps(ZxMachine *machine, bool on);

/* A program is loading: the tape plays and port FEh's EAR was read in this
 * frame or the one before (a game that runs on with the tape playing and
 * does not listen to it is not loading). Front ends run the machine at
 * full speed then, so a turbo or custom loader is quick too. */
bool zx_machine_loading(const ZxMachine *machine);

/* Memory as the CPU sees it now (no contention, no side effects). */
uint8_t zx_machine_peek(const ZxMachine *machine, uint16_t address);
void    zx_machine_poke(ZxMachine *machine, uint16_t address, uint8_t value);

/* What an IN from `port` would read now, without contention or the time
 * it takes; and an OUT now, as the CPU's does (border, beeper). For a
 * debugger, between runs. */
uint8_t zx_machine_peek_port(ZxMachine *machine, uint16_t port);
void    zx_machine_out(ZxMachine *machine, uint16_t port, uint8_t value);

CORE_EXTERN_C_END

#endif /* EMU_ZX_ZX_MACHINE_H */
