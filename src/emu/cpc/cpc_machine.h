/*
 * emu/cpc/cpc_machine.h - An Amstrad CPC 464 or 6128 (15, D-083).
 *
 * The Z80, ROMs and RAM, the Gate Array (cpc_ga), the CRTC (cpc_crtc), the
 * monitor (cpc_monitor), the PPI (ppi8255) with the keyboard and the AY
 * behind it, wired as the model describes.
 *
 * Memory: the lower ROM (the OS) at 0000h and an upper ROM at C000h (port
 * DFxxh's choice: 7 is AMSDOS where the model has it, any other BASIC)
 * are read in place of the RAM while the Gate Array's mode register
 * enables them; writes always go to the RAM. The 6128's PAL pages its
 * banks in eight configurations (port 7Fxxh, function 11). The Gate
 * Array shows the first 64 KB, whatever is paged.
 *
 * Ports, by single address lines, low (15 §1): the Gate Array A15 low and
 * A14 high, the PAL A15 low, the CRTC A14 (A9-A8: select, write, status,
 * read), the upper ROM A13, the PPI A11 (A9-A8: port). A write reaches
 * every device its address selects; a read is what every device it
 * selects drives, ANDed (FFh with none).
 *
 * Disk (the 6128): the µPD765A (disk_upd765, wired as the +3's) at FB7Eh
 * (its status) and FB7Fh (its data), A10, A8 and A7 decoding them; the
 * drives' motor FA7Eh bit 0. Drive A is the built-in 3" drive, drive B an
 * FD-1 (the same) once a disk is put in it. AMSDOS is upper ROM 7.
 *
 * Tape: a cassette (CDT, which is TZX) turns while PLAY is down
 * and the motor's relay is closed (PPI port C bit 4, the firmware's
 * choice); its signal is PPI port B bit 7. Putting one in presses PLAY,
 * as one does before typing RUN"; at its end PLAY comes up.
 *
 * Time (15 §3): master time counts T-states at 4 MHz. The Gate Array
 * lets the CPU use the bus at one T-state in four: each memory cycle's T2
 * and each I/O cycle's TW (its /WAIT samples) are moved to that phase by
 * wait states, so every instruction's length falls out of its cycles.
 * The video runs a character (1 µs) at a time, brought up to the CPU's
 * time before every write and every I/O cycle, and at the times its
 * interrupt may rise (the end of the next HSYNC), so /INT is seen after
 * the instruction during which it rose.
 *
 * Ownership: cpc_machine_create allocates everything; nothing is
 * allocated while it runs. Thread-safety: none; on its emulation thread.
 */
#ifndef EMU_CPC_CPC_MACHINE_H
#define EMU_CPC_CPC_MACHINE_H

#include "core/status.h"
#include "emu/ay/ay.h"
#include "emu/common/emu_sched.h"
#include "emu/common/emu_sound.h"
#include "emu/common/emu_typing.h"
#include "emu/cpc/cpc_crtc.h"
#include "emu/cpc/cpc_ga.h"
#include "emu/cpc/cpc_keys.h"
#include "emu/cpc/cpc_model.h"
#include "emu/cpc/cpc_monitor.h"
#include "emu/ppi/ppi8255.h"
#include "emu/cpc/cpc_program.h"
#include "emu/disk/disk_image.h"
#include "emu/disk/disk_upd765.h"
#include "emu/tape/tape.h"
#include "emu/z80/z80.h"
#include "emu/z80/z80_watch.h"

CORE_EXTERN_C_BEGIN

#define CPC_PAGE_SIZE     16384u
#define CPC_FRAME_TSTATES 79872u   /* the firmware's frame: 312 lines of 64 µs */
#define CPC_UPPER_DOS     7u       /* the upper ROM that is AMSDOS */

/* The ROMs: the lower, BASIC (upper 0), AMSDOS (upper 7). */
#define CPC_ROM_LOWER 0u
#define CPC_ROM_BASIC 1u
#define CPC_ROM_DOS   2u
#define CPC_ROMS      3u

typedef enum CpcStop {
    CPC_STOP_TIME,       /* the time asked for was reached */
    CPC_STOP_BREAK,      /* before an instruction at a breakpoint */
    CPC_STOP_REQUEST,    /* cpc_machine_request_stop */
    CPC_STOP_WATCH       /* after an instruction that met a watch (cpc_machine_watch_hit) */
} CpcStop;

/* An SSM code a program asked for (Longshot's ScreenShot Management:
 * ED LL ED HH, two of the Z80's neutral ED opcodes in a row; code HHLL). */
typedef void (*CpcSsmFn)(void *user, unsigned code);

/* A character the Gate Array has read. */
typedef struct CpcFetched {
    bool    shown;                   /* the CRTC's display was on (else the border) */
    uint8_t bytes[2];
} CpcFetched;

typedef struct CpcMachine {
    Z80             z;
    const CpcModel *model;
    CpcCrtc         crtc;
    CpcGa           ga;
    Ppi8255          ppi;
    CpcMonitor      monitor;
    Ay              ay;
    EmuSched        sched;
    EmuSound        sound;
    uint8_t        *rom;             /* CPC_ROMS ROMs, 16 KB each */
    uint8_t        *ram;             /* the model's banks: bank n at n x 16 KB */
    uint8_t         upper_rom;       /* port DFxxh */
    uint8_t         ram_config;      /* the PAL's configuration (0-7) */
    uint8_t         bank_at[4];      /* the RAM bank at each CPU page */
    uint8_t         keys[CPC_KEY_ROWS];   /* bit set: the key is pressed */
    EmuTyping       typing;          /* cpc_machine_type */
    Tape            tape;            /* the cassette in the deck (the 464's own, the 6128's
                                      * socket) */
    bool            tape_pressed;    /* PLAY is down */
    bool            tape_motor;      /* the motor's relay (PPI port C bit 4) */
    bool            tape_traps;      /* fast load: the firmware's records at once */
    DiskUpd765      upd;             /* models with CPC_DEVICE_FDC: the 6128's */
    EmuTime         slice_start;     /* master time of the CPU's T-state 0 */
    uint32_t        video_t;         /* T-state of the next character to show */
    uint32_t        int_check;       /* T-state the interrupt may rise at, next */
    uint64_t        picture_fields;  /* the monitor's pictures when last looked at, ... */
    EmuTime         picture_at;      /* ... and the time it was (cpc_machine_picture_at) */
    CpcFetched      fetched;         /* the character the Gate Array shows next */
    CpcFetched      asic_fetched;    /* (types 3, 4) the one after it */
    struct {                         /* an ink written: it changes in the middle of a character */
        bool        pending;
        uint32_t    t;               /* that character's T-state */
        uint8_t     ink[CPC_GA_PENS + 1];   /* the inks before */
    } ink_change;
    bool            asic_hsync;      /* the CRTC's HSYNC a µs before (types 3, 4) */
    uint8_t         pixel_carry[2];  /* the last pixels of the character before (the Gate
                                      * Array shows them up to 2 pixels late, by mode and type) */
    uint8_t         breaks[65536 / 8];   /* breakpoints, a bit per address */
    EmuWatches      watch;           /* cpc_machine_set_watches */
    struct {                         /* cpc_machine_set_ssm */
        CpcSsmFn    fn;
        void       *user;
        bool        prefix;          /* the last opcode fetched was an ED prefix */
        bool        low;             /* the instruction before was ED LL: `code` holds LL */
        unsigned    code;
    } ssm;
} CpcMachine;

CpcMachine *cpc_machine_create(const CpcModel *model, unsigned crtc_type);
void        cpc_machine_destroy(CpcMachine *machine);

/* Reads ROM file `name` (core_alloc'd into `*data`). */
typedef CoreStatus (*CpcRomReader)(void *user, const char *name, char **data, size_t *size,
                                   CoreError *error);

/* The model's ROMs read by `read`; fails naming the file that is missing
 * or of a wrong size. */
CoreStatus cpc_machine_load_roms(CpcMachine *machine, CpcRomReader read, void *user,
                                 CoreError *error);

/* Power on: RAM cleared, every chip reset. */
void cpc_machine_power_on(CpcMachine *machine);

/* The reset (the CPU's and the chips'); RAM kept. */
void cpc_machine_reset(CpcMachine *machine);

CORE_INLINE EmuTime cpc_machine_now(const CpcMachine *machine)
{
    return machine->slice_start + machine->z.t;
}

/* Runs until master time `until`, or until something stops it. */
CpcStop cpc_machine_run(CpcMachine *machine, EmuTime until);

/* Runs a frame's time (CPC_FRAME_TSTATES). */
CpcStop cpc_machine_run_frame(CpcMachine *machine);

/* From a callback during a run: stops after the current instruction. */
void cpc_machine_request_stop(CpcMachine *machine);

/* The last complete picture (hardware colors, CPC_PICTURE_WIDTH x
 * CPC_PICTURE_HEIGHT rows of half lines), and how many there have been. */
CORE_INLINE const uint8_t *cpc_machine_picture(const CpcMachine *machine)
{
    return cpc_monitor_picture(&machine->monitor);
}

CORE_INLINE uint64_t cpc_machine_pictures(const CpcMachine *machine)
{
    return machine->monitor.fields;
}

/* Master time the last picture was complete by (within 256 µs after it ended: the video is
 * brought up to the CPU that often at least): where a front end's frames start. */
CORE_INLINE EmuTime cpc_machine_picture_at(const CpcMachine *machine)
{
    return machine->picture_at;
}

/* RAM bank `bank`'s 16 KB. */
CORE_INLINE uint8_t *cpc_machine_bank(const CpcMachine *machine, unsigned bank)
{
    return machine->ram + (size_t)bank * CPC_PAGE_SIZE;
}

void cpc_machine_set_key(CpcMachine *machine, CpcKey key, bool pressed);
void cpc_machine_release_keys(CpcMachine *machine);

/* Types `text` from master time `start` as a person would (emu_typing:
 * each character's keys held for 4 frames, then released for 4; capitals
 * and the symbols above the keys with SHIFT, cpc_keys_of_char). `done`
 * (may be NULL) after the last key is released. */
void cpc_machine_type(CpcMachine *machine, const char *text, EmuTime start, EmuTypedFn done,
                      void *user);

CORE_INLINE bool cpc_machine_typing(const CpcMachine *machine)
{
    return emu_typing_active(&machine->typing);
}

/* ---- Disks (models with CPC_DEVICE_FDC) ----------------------------------------- */

#define CPC_DRIVES DISK_UPD_DRIVES

CORE_INLINE bool cpc_machine_has_disks(const CpcMachine *machine)
{
    return (machine->model->devices & CPC_DEVICE_FDC) != 0;
}

/* Drive `drive` (0 A, 1 B) takes `disk` (left empty; the drive's disk
 * before is freed), the drive the disk is for: the 3" one, or a 3.5"
 * one (two heads, 83 cylinders) for a disk of more than 42 tracks or of
 * two sides; and empties. Nothing on a model without drives. */
void cpc_machine_insert_disk(CpcMachine *machine, unsigned drive, Disk *disk);
void cpc_machine_eject_disk(CpcMachine *machine, unsigned drive);

/* The disk in drive `drive` (none: disk_present false). */
CORE_INLINE Disk *cpc_machine_disk(CpcMachine *machine, unsigned drive)
{
    return &machine->upd.drives[drive % CPC_DRIVES].disk;
}

/* The disk image formats the CPC takes (DSK, standard and extended): the
 * one a file name's extension gives, or NULL. */
const DiskFormat *cpc_disk_format_of(const char *name);

/* ---- Tape ----------------------------------------------------------------------- */

/* Puts a tape (CDT or TZX; not a TAP, the Spectrum's) in the deck, rewound, PLAY down: it
 * turns when the firmware starts the motor (RUN", LOAD""). */
CoreStatus cpc_machine_insert_tape(CpcMachine *machine, const uint8_t *data, size_t size,
                                   CoreError *error);
void cpc_machine_eject_tape(CpcMachine *machine);

/* PLAY pressed or released (the tape turns while it is down and the
 * motor runs). */
void cpc_machine_press_play(CpcMachine *machine, bool down);

/* Fast load (on from cpc_machine_create): each record the firmware reads from the tape
 * (CAS READ's routine in the OS, the model's tape_read; headers and data, of BASIC and
 * binary files, a program's own loads through the firmware) goes to memory at once, the
 * tape on at the next block; blocks the firmware cannot read (a custom loader's) play as
 * pulses. Off: everything plays as pulses, as on the machine. */
void cpc_machine_set_tape_traps(CpcMachine *machine, bool on);

/* A program loading: typed in (cpc_machine_type: RUN", the tape's key) or the tape
 * turning. Front ends with fast load run at full speed meanwhile. */
CORE_INLINE bool cpc_machine_loading(const CpcMachine *machine)
{
    return machine->tape.playing || emu_typing_active(&machine->typing);
}

/* On a machine at BASIC's prompt: the tape's first file from where it is, if a binary one
 * (cpc_program_from_tape), started as RUN" does once it has loaded it: its bytes at its
 * address (in the 64 KB without banks paged), then the end of MC BOOT PROGRAM in the OS
 * (the model's start_program: the firmware set up again, the program entered at its entry,
 * without ROMs); the tape after it, for the files the program loads. Only what RUN" leaves
 * of itself differs: BASIC's line, its loader's registers, the stack below the program's.
 * False (nothing done) for another file: RUN" loads it. */
bool cpc_machine_start_tape_program(CpcMachine *machine);

/* The same with drive A's disk: the program RUN" runs from it (cpc_amsdos_read_program, if
 * binary code), started as RUN" does once it has loaded it; the program loads its other
 * files from the disk itself. False (nothing done) without one: RUN" runs it. */
bool cpc_machine_start_disk_program(CpcMachine *machine);

/* After the machine's state was set from outside (a snapshot): the
 * memory map from the Gate Array, the upper ROM and the PAL, the tape's
 * motor from the PPI. */
void cpc_machine_state_changed(CpcMachine *machine);

/* SSM codes (ED LL ED HH, LL and HH neutral ED opcodes) told to `fn` as
 * the CPU fetches HH; NULL: none (and nothing looked at). */
void cpc_machine_set_ssm(CpcMachine *machine, CpcSsmFn fn, void *user);

/* Breakpoints: a run stops before the instruction at one (CPC_STOP_BREAK);
 * the next run goes on from it after z80_skip_mark(&machine->z). */
void cpc_machine_set_breakpoint(CpcMachine *machine, uint16_t address, bool on);
bool cpc_machine_breakpoint(const CpcMachine *machine, uint16_t address);

/* The watches (copied; none: count 0; RAM bytes numbered bank x 16 KB +
 * offset). A run stops after the instruction that meets one
 * (CPC_STOP_WATCH). The interrupt is watched at 38h (IM 1) or 1FFh (IM 2:
 * the bus's FFh), RST n at n. */
void cpc_machine_set_watches(CpcMachine *machine, const EmuWatch *watches, unsigned count);
/* After CPC_STOP_WATCH: the watch met (false if none). */
bool cpc_machine_watch_hit(const CpcMachine *machine, unsigned *index);

/* ---- For a debugger ----------------------------------------------------------- */

/* Whether CPU page `page` reads a ROM (the lower at page 0, the upper at
 * page 3, when the Gate Array enables them); writes always reach RAM. */
bool cpc_machine_page_rom(const CpcMachine *machine, unsigned page);

/* A byte as the CPU reads it, written as the CPU writes it (to RAM), now,
 * without timing. */
CORE_INLINE uint8_t cpc_machine_peek(const CpcMachine *machine, uint16_t address)
{
    return machine->z.page[address >> Z80_PAGE_SHIFT].read[address & Z80_PAGE_MASK];
}
void cpc_machine_poke(CpcMachine *machine, uint16_t address, uint8_t value);

/* A port as IN would read it now, without effects (the FDC's data: FFh);
 * written as OUT does, now. */
uint8_t cpc_machine_peek_port(CpcMachine *machine, uint16_t port);
void    cpc_machine_out(CpcMachine *machine, uint16_t port, uint8_t value);

/* The paging written from outside: the Gate Array's mode register (its
 * ROM bits), the PAL's RAM configuration, the upper ROM. */
void cpc_machine_set_paging(CpcMachine *machine, uint8_t mode_register, uint8_t ram_config,
                            uint8_t upper_rom);

CORE_EXTERN_C_END

#endif /* EMU_CPC_CPC_MACHINE_H */
