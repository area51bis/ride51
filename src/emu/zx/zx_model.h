/*
 * emu/zx/zx_model.h - Spectrum models as data (06 §1-2, D-052 step 2, D-060).
 *
 * A model is a descriptor, never a branch in the code: its clock, the
 * geometry of a frame in T-states, where the ULA starts reading the screen
 * (and so where contention and the floating bus are), the length of the
 * interrupt, its memory (ROMs, RAM banks, which banks are contended, where
 * they are after a reset, which one the ULA shows), its devices, and what
 * its ROM's tape loader is. The 48K, the 128K, the +2A, the +3, the
 * Pentagon 128 and the Inves are entries.
 *
 * Memory is counted in 16 KB banks of RAM: the 48K's three banks are 0, 1
 * and 2 (at 4000h, 8000h, C000h); the 128K's eight are paged by port 7FFDh
 * (5 at 4000h, 2 at 8000h, any at C000h; the screen in 5 or, shadowed, 7),
 * and so are the Pentagon's and the +2A's, whose port 1FFDh also chooses
 * the high bit of its ROM (four) or puts RAM everywhere (bank_at[0]).
 *
 * Thread-safety: constant data.
 */
#ifndef EMU_ZX_ZX_MODEL_H
#define EMU_ZX_ZX_MODEL_H

#include "core/defs.h"
#include "emu/zx/zx_keys.h"

CORE_EXTERN_C_BEGIN

#define ZX_MAX_ROMS  4
#define ZX_MAX_BANKS 8

/* Devices a model has (ZxModel.devices). */
#define ZX_DEVICE_PAGING  0x01u   /* port 7FFDh: banks, shadow screen, ROM, lock */
#define ZX_DEVICE_AY      0x02u   /* the AY-3-8912 at FFFDh and BFFDh */
#define ZX_DEVICE_7FFD_READ_WRITES 0x04u   /* a read of 7FFDh's address writes 7FFDh
                                            * with what was read (the 128K's bug) */
#define ZX_DEVICE_SNOW    0x08u   /* the ULA's fetch meets the CPU's refresh while I
                                   * points at contended memory (snow) */
#define ZX_DEVICE_SERIAL  0x10u   /* the RS232/MIDI socket on the AY's port A (zx_serial) */
#define ZX_DEVICE_FLOATING_BUS 0x20u   /* an unattached port reads what the ULA fetches
                                        * (else FFh, as on the Pentagon) */
#define ZX_DEVICE_BETA    0x40u   /* the Beta 128 disk interface (zx_beta): TR-DOS's ROM
                                   * is ROM dos_rom */
#define ZX_DEVICE_TURBO_SOUND 0x80u   /* (with ZX_DEVICE_AY) Turbo Sound: a second AY, the
                                       * chip chosen by FEh or FFh written to FFFDh */
/* The Inves Spectrum+'s oddities (D-070), as ZEsarUX emulates them: */
#define ZX_DEVICE_RAM_UNDER_ROM 0x100u   /* 16 KB of RAM under the ROM: written by the CPU,
                                          * never read; all its RAM FFh, 00h... at power on */
#define ZX_DEVICE_ULA_AND_RAM   0x200u   /* an OUT to the ULA's port ANDed with the RAM at
                                          * the port's address; the speaker EAR XOR MIC */
#define ZX_DEVICE_INT_WRITE     0x400u   /* each interrupt writes FFh at I x 256 + R */
#define ZX_DEVICE_KEMPSTON_A5   0x800u   /* the Kempston answers any port with A5 low */
#define ZX_DEVICE_ISSUE3        0x1000u  /* port FEh as issue 3's, whatever the setting */
/* The +2A/+3's gate array (D-080): */
#define ZX_DEVICE_PAGING_1FFD   0x2000u  /* (with ZX_DEVICE_PAGING) port 1FFDh: the ROM's high
                                          * bit or RAM everywhere, the disk motor, the printer's
                                          * strobe; 7FFDh decoded with A14 high */
#define ZX_DEVICE_MREQ_CONTENTION 0x4000u   /* only memory cycles are contended: not the CPU's
                                             * internal T-states, not I/O */
#define ZX_DEVICE_LATCHED_BUS   0x8000u  /* an unattached port with A15-A12 and A1 low, A0
                                          * high reads, while the paging is not locked, the
                                          * last byte the ULA fetched or the CPU moved to or
                                          * from a contended bank (bit 0 set); others FFh */
#define ZX_DEVICE_FDC765        0x10000u /* the +3's µPD765A and drives (disk_upd765): its
                                          * status at 2FFDh, its data at 3FFDh */
/* The ZX81 and the ZX80 (D-146): */
#define ZX_DEVICE_ULA81         0x20000u /* the ZX81's ULA or the ZX80's logic (zx_ula81): the
                                          * CPU makes the picture; the ROM at 0000h and
                                          * 8000h, the RAM at 4000h and C000h; HSYNC, VSYNC */
#define ZX_DEVICE_RAM_1K        0x40000u /* (with ZX_DEVICE_ULA81) 1 KB of RAM, seen sixteen
                                          * times in its 16 KB */
#define ZX_DEVICE_NMI_GENERATOR 0x80000u /* (with ZX_DEVICE_ULA81) the ZX81's NMI generator
                                          * (SLOW): not on the ZX80 */

/* What late timings are on a model (as many machines are when cold). */
typedef enum ZxLate {
    ZX_LATE_NONE,         /* none: its timings do not drift (the Pentagon's logic) */
    ZX_LATE_ULA,          /* the ULA a T-state later than /INT: its picture, contention and
                           * floating bus (the 128K and +2: /INT a T-state early) */
    ZX_LATE_INT_AFTER_M1  /* the Z80 sees /INT half a T-state later when an instruction
                           * ends with an opcode fetch: one ending a T-state before
                           * /INT takes it at once (the 48K; MartianGirl, 2025) */
} ZxLate;

/* What a ROM's restarts do, for a debugger's step over (zx_debug): the
 * 48K BASIC's RST 08h reports an error and never comes back, its RST 28h
 * runs the calculator's literals after it up to end-calc (38h); the 128K
 * editor's RST 08h is its error, its RST 28h calls the ROM 1 routine at
 * the word after it. Their other restarts return as calls do. */
typedef enum ZxRomKind {
    ZX_ROM_BASIC48,
    ZX_ROM_EDITOR128,     /* the 128K's editor, and the +2A's ROMs 0 and 1 */
    ZX_ROM_DOS,           /* a disk system's (TR-DOS, +3DOS): its restarts return as calls do */
    ZX_ROM_ZX81,          /* the ZX81's BASIC: RST 08h its error; RST 28h's calculator (its
                           * own literals) is stepped into */
    ZX_ROM_ZX80           /* the ZX80's BASIC: its restarts return as calls do */
} ZxRomKind;

/* What a ZX80's or a ZX81's BASIC keeps where (D-146): a program as its
 * tapes hold it, its characters, the symbols on its keys. */
typedef struct ZxBasic81 {
    uint16_t           program;   /* a tape's program loads from here (4009h, the ZX80's 4000h) */
    uint16_t           e_line;    /* E_LINE, up to which it loads (4014h, 400Ah) */
    uint16_t           loaded;    /* where its LOAD goes on with the program in */
    bool               named;     /* a tape's program follows its name (the ZX81's) */
    const char        *chars;     /* characters 00h-3Fh as text (graphics '#') */
    const char        *run;       /* typed to run a program loaded (the ZX80's RUN: its
                                   * tapes cannot); NULL: it runs itself as saved */
    const ZxKeySymbol *symbols;   /* typed with SHIFT */
} ZxBasic81;

extern const ZxBasic81 zx_basic81;
extern const ZxBasic81 zx_basic80;

/* The ROMs a model can run (D-070): which a machine of the model has is
 * its owner's choice, as Spectrums were sold with several; each model
 * offers some, its first the default. */
typedef enum ZxRoms {
    ZX_ROMS_SINCLAIR,       /* Sinclair's own, in English */
    ZX_ROMS_SPANISH,        /* Sinclair's Spanish (Investronica's 48K and 128K) */
    ZX_ROMS_PLUS2,          /* Amstrad's +2, English */
    ZX_ROMS_PLUS2_SPANISH,
    ZX_ROMS_PLUS2_FRENCH,
    ZX_ROMS_PENTAGON,       /* the Pentagon's: the 128K's with TR-DOS in its menu */
    ZX_ROMS_INVES,          /* Investronica's, the Inves Spectrum+'s */
    ZX_ROMS_PLUS3,          /* Amstrad's +2A/+3, version 4.0 (English) */
    ZX_ROMS_PLUS3_41,       /* version 4.1 (English) */
    ZX_ROMS_PLUS3_SPANISH,
    ZX_ROMS_COUNT
} ZxRoms;

/* A model's ROMs of one kind: files in data/zx/ (the user's in
 * config/ride-zx/roms/), each one 16 KB ROM or several (a 32 KB file
 * holds two), or a smaller one seen again through its 16 KB (the ZX81's
 * 8 KB), filling its ROMs in order. */
typedef struct ZxRomSet {
    ZxRoms      roms;
    const char *files[ZX_MAX_ROMS];   /* NULL after the last */
    const char *tape_keys;            /* typed after power on to load a tape */
    bool        users;                /* the user's, not shipped (D-146: Sinclair's ZX81's) */
} ZxRomSet;

#define ZX_MAX_ROM_SETS 5

typedef struct ZxModel {
    const char *id;                 /* "48k", for --machine */
    const char *name;               /* "ZX Spectrum 48K" */
    uint32_t    cpu_hz;             /* 3500000 */
    uint32_t    frame_tstates;      /* 69888 */
    uint32_t    line_tstates;       /* 224 */
    uint32_t    screen_tstate;      /* T-state the first screen pixel is shown at (14336) */
    uint32_t    contention_tstate;  /* T-state of the first contended cycle (14335) */
    uint32_t    floating_tstate;    /* T-state the ULA puts the first screen byte on the bus */
    uint32_t    int_tstates;        /* length of /INT from the frame's start (32) */
    uint8_t     contention[8];      /* wait states by T-state within an 8 T-state group */
    uint8_t     contended_tstates;  /* T-states contended in each screen line from
                                     * contention_tstate (128; the +2A 129: the next
                                     * group's first wait after the last group) */
    uint8_t     rom_count;          /* 16 KB ROMs */
    uint8_t     bank_count;         /* 16 KB RAM banks */
    uint8_t     contended_banks;    /* bit n: RAM bank n is contended */
    uint8_t     banks[3];           /* the banks at 4000h, 8000h and C000h after a reset */
    uint8_t     screen_banks[2];    /* the bank the ULA shows: normal, shadow (7FFDh bit 3) */
    uint32_t    devices;            /* ZX_DEVICE_* */
    uint32_t    ay_hz;              /* the AY's clock (0: none) */
    ZxRomSet    rom_sets[ZX_MAX_ROM_SETS];   /* what it runs, the default first */
    uint8_t     rom_set_count;
    uint8_t     tape_rom;           /* the ROM with the 48K BASIC's tape loader */
    uint16_t    tape_trap;          /* its LD-START: fast load from here */
    uint16_t    tape_trap_return;   /* the RET that ends LD-BYTES (carry: loaded) */
    uint16_t    boot_frames;        /* from power on until its ROM takes keys */
    ZxLate      late;               /* what its late timings are */
    uint8_t     rom_kinds[ZX_MAX_ROMS];   /* ZxRomKind of each ROM */
    uint8_t     dos_rom;            /* ZX_DEVICE_BETA: the ROM that is TR-DOS's */
    const struct ZxModel *snapshot_as;   /* the model snapshot formats know it as (the
                                          * Inves: a 48K); NULL: itself */
    const ZxBasic81 *basic81;       /* ZX_DEVICE_ULA81: its BASIC's (NULL on a Spectrum) */
} ZxModel;

extern const ZxModel zx_model_48k;
extern const ZxModel zx_model_128k;
extern const ZxModel zx_model_plus2a;
extern const ZxModel zx_model_plus3;
extern const ZxModel zx_model_pentagon;
extern const ZxModel zx_model_inves;
extern const ZxModel zx_model_zx81;
extern const ZxModel zx_model_zx81_1k;
extern const ZxModel zx_model_zx80;
extern const ZxModel zx_model_zx80_1k;
extern const ZxModel zx_model_zx80_8k;

/* The model snapshot formats know `model` as. */
CORE_INLINE const ZxModel *zx_model_snapshot(const ZxModel *model)
{
    return model->snapshot_as != NULL ? model->snapshot_as : model;
}

/* The ROMs' names ("sinclair", for --roms) and what they are ("Sinclair
 * (English)"); the ROMs of a name. */
const char *zx_roms_id(ZxRoms roms);
const char *zx_roms_name(ZxRoms roms);
bool        zx_roms_of(const char *id, ZxRoms *roms);

/* `model`'s set of `roms`, or NULL when it runs none such. */
const ZxRomSet *zx_model_rom_set(const ZxModel *model, ZxRoms roms);

/* The model with this id, or NULL. */
const ZxModel *zx_model_find(const char *id);

/* The models, in order (for menus and messages). */
unsigned       zx_model_count(void);
const ZxModel *zx_model_at(unsigned index);

CORE_EXTERN_C_END

#endif /* EMU_ZX_ZX_MODEL_H */
