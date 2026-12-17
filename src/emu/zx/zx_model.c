/*
 * emu/zx/zx_model.c - The Spectrum models (see zx_model.h).
 *
 * The numbers are the ones the Spectrum's timing studies give and FUSE
 * (libspectrum's timings) uses, checked against the test programs real
 * machines were filmed running (06 §3, D-060):
 * - 48K: the first screen pixel shown at 14336, contended from 14335
 *   (6,5,4,3,2,1,0,0 per 8 T-states for 128 T-states of each of the 192
 *   screen lines), the first screen byte on the floating bus at 14338.
 * - 128K: 228 T-states a line and 311 lines; the first pixel at 14362,
 *   contended from 14361, the floating bus from 14364; /INT for 36
 *   T-states; banks 1, 3, 5 and 7 contended; the AY at half the CPU's
 *   clock (1773400 Hz).
 * - +2A (Amstrad, 1987; D-080), as Fuse (libspectrum's Amstrad ASIC
 *   timings) has it: 228 T-states a line and 311 lines, the first pixel
 *   at 14365, contended from 14361 (1,0,7,6,5,4,3,2 per 8 T-states, for 129
 *   T-states of each line: the next group's 1 after the last), only
 *   memory cycles contended (the gate array sees MREQ: not the CPU's
 *   internal T-states, not I/O), /INT for 32 T-states; banks 4-7
 *   contended; four ROMs (the editor, the syntax checker, +3DOS, the 48K
 *   BASIC); port 1FFDh; no snow, no 7FFDh read bug; the floating bus
 *   latched (the last byte of the screen's fetches or of the CPU's
 *   transfers with banks 4-7, read only at ports 0xxx xxxx xxxx xx01).
 * - +3 (Amstrad, 1987; D-080): the +2A with the µPD765A and its drives,
 *   version 4.0 of the ROMs by default (the first +3s').
 * - Pentagon 128 (the Russian clone, as its 1991 boards are): 224
 *   T-states a line and 320 lines (71680 a frame), the first pixel at
 *   17988 (80 lines and 68 T-states after /INT), /INT for 36 T-states, as
 *   libspectrum's timings give them; no contention (its own logic gives
 *   the CPU every cycle), no floating bus (an unattached port reads FFh),
 *   no snow, port 7FFDh without the 128K's read bug, no RS232/MIDI
 *   socket. The CPU at 3.5 MHz and the AY at 1.75 MHz (its 14 MHz crystal
 *   divided by 4 and 8: 48.83 frames a second; Fuse runs it at 3.584 MHz
 *   for 50). It runs the 128K's ROMs (D-060: as the first Pentagons
 *   were sold), and TR-DOS 5.03 for its built-in Beta 128 interface.
 * - Inves Spectrum+ (Investronica, Spain, 1986; D-070), as ZEsarUX
 *   emulates it (no Inves measured here): a 48K at 3.5 MHz with 228
 *   T-states a line and 311 lines (70908 a frame), /INT as the top border
 *   ends (the first pixel at once, the top border the previous frame's
 *   last 48 lines), nothing contended, no floating bus, 64 KB of RAM
 *   (16 KB under the ROM, written and never read), an OUT to the ULA
 *   ANDed with the RAM at the port's address, the speaker EAR XOR MIC,
 *   FFh written at I x 256 + R by each interrupt, its own ROM.
 * ROMs (D-070): the 48K Sinclair's or the Spanish one; the 128K
 * Sinclair's, the Spanish, or the +2's (English, Spanish, French: the +2
 * is a 128K with Amstrad's ROMs); the Pentagon the 128K's or its own,
 * with TR-DOS. Their 48K BASICs keep the tape routines where the 48K's
 * are (the traps').
 */
#include "emu/zx/zx_model.h"

#include <string.h>

/* What loads a tape (ZxRomSet.tape_keys): LOAD "" (J in K mode), the menu's first item
 * (Tape Loader, the +2's Loader, Cassette...), LOAD "" typed in 128 BASIC (its editor
 * takes keywords letter by letter). */
#define LOAD_IN_BASIC     "j\"\"\r"
#define TAPE_LOADER       "\r"
#define LOAD_IN_128_BASIC "load \"\"\r"

const ZxModel zx_model_48k = {
    "48k", "ZX Spectrum 48K",
    3500000, 69888, 224,
    14336, 14335, 14338, 32,
    { 6, 5, 4, 3, 2, 1, 0, 0 }, 128,
    1, 3, 0x01,              /* bank 0, at 4000h */
    { 0, 1, 2 }, { 0, 0 },
    ZX_DEVICE_SNOW | ZX_DEVICE_FLOATING_BUS, 0,
    { { ZX_ROMS_SINCLAIR, { "48.rom" }, LOAD_IN_BASIC },
      { ZX_ROMS_SPANISH, { "48es.rom" }, LOAD_IN_BASIC } }, 2,
    0, 0x056C, 0x05E2,       /* in LD-BYTES, after the border and the return to SA/LD-RET are set */
    150,                     /* the ROM clears and tests the memory first */
    ZX_LATE_INT_AFTER_M1,
    { ZX_ROM_BASIC48, ZX_ROM_BASIC48, ZX_ROM_BASIC48 },
    0,                       /* no Beta */
    NULL
};

const ZxModel zx_model_128k = {
    "128k", "ZX Spectrum 128K",
    3546900, 70908, 228,
    14362, 14361, 14364, 36,
    { 6, 5, 4, 3, 2, 1, 0, 0 }, 128,
    2, 8, 0xAA,              /* banks 1, 3, 5, 7 */
    { 5, 2, 0 }, { 5, 7 },
    ZX_DEVICE_PAGING | ZX_DEVICE_AY | ZX_DEVICE_7FFD_READ_WRITES | ZX_DEVICE_SNOW |
        ZX_DEVICE_SERIAL | ZX_DEVICE_FLOATING_BUS, 1773400,
    { { ZX_ROMS_SINCLAIR, { "128-0.rom", "128-1.rom" }, TAPE_LOADER },
      { ZX_ROMS_SPANISH, { "128s.rom" }, LOAD_IN_128_BASIC },   /* no menu: its BASIC */
      { ZX_ROMS_PLUS2, { "p2.rom" }, TAPE_LOADER },
      { ZX_ROMS_PLUS2_SPANISH, { "p2s.rom" }, TAPE_LOADER },
      { ZX_ROMS_PLUS2_FRENCH, { "p2f.rom" }, TAPE_LOADER } }, 5,
    1, 0x056C, 0x05E2,       /* ROM 1 is the 48K BASIC's, its loader where the 48K's is */
    150,
    ZX_LATE_ULA,
    { ZX_ROM_EDITOR128, ZX_ROM_BASIC48, ZX_ROM_BASIC48 },
    0,
    NULL
};

const ZxModel zx_model_plus2a = {
    "plus2a", "ZX Spectrum +2A",
    3546900, 70908, 228,
    14365, 14361, 14367, 32,
    { 1, 0, 7, 6, 5, 4, 3, 2 }, 129,  /* Rak's Timing Test on a +3: 1 at 14489 */
    4, 8, 0xF0,              /* banks 4-7 */
    { 5, 2, 0 }, { 5, 7 },
    ZX_DEVICE_PAGING | ZX_DEVICE_PAGING_1FFD | ZX_DEVICE_AY | ZX_DEVICE_SERIAL |
        ZX_DEVICE_MREQ_CONTENTION | ZX_DEVICE_LATCHED_BUS, 1773400,
    { { ZX_ROMS_PLUS3_41, { "p2a41.rom" }, TAPE_LOADER },        /* as the +2A was sold */
      { ZX_ROMS_PLUS3, { "p2a40.rom" }, TAPE_LOADER },
      { ZX_ROMS_PLUS3_SPANISH, { "p2as.rom" }, TAPE_LOADER } }, 3,
    3, 0x056C, 0x05E2,       /* ROM 3 is the 48K BASIC's */
    150,
    ZX_LATE_NONE,
    { ZX_ROM_EDITOR128, ZX_ROM_EDITOR128, ZX_ROM_DOS, ZX_ROM_BASIC48 },
    0,
    NULL
};

const ZxModel zx_model_plus3 = {
    "plus3", "ZX Spectrum +3",
    3546900, 70908, 228,
    14365, 14361, 14367, 32,
    { 1, 0, 7, 6, 5, 4, 3, 2 }, 129,
    4, 8, 0xF0,
    { 5, 2, 0 }, { 5, 7 },
    ZX_DEVICE_PAGING | ZX_DEVICE_PAGING_1FFD | ZX_DEVICE_AY | ZX_DEVICE_SERIAL |
        ZX_DEVICE_MREQ_CONTENTION | ZX_DEVICE_LATCHED_BUS | ZX_DEVICE_FDC765, 1773400,
    { { ZX_ROMS_PLUS3, { "p2a40.rom" }, TAPE_LOADER },
      { ZX_ROMS_PLUS3_41, { "p2a41.rom" }, TAPE_LOADER },
      { ZX_ROMS_PLUS3_SPANISH, { "p2as.rom" }, TAPE_LOADER } }, 3,
    3, 0x056C, 0x05E2,
    150,
    ZX_LATE_NONE,
    { ZX_ROM_EDITOR128, ZX_ROM_EDITOR128, ZX_ROM_DOS, ZX_ROM_BASIC48 },
    0,
    NULL
};

const ZxModel zx_model_pentagon = {
    "pentagon", "Pentagon 128",
    3500000, 71680, 224,
    17988, 17988, 17988, 36, /* nothing is contended and the bus never floats */
    { 0, 0, 0, 0, 0, 0, 0, 0 }, 0,
    3, 8, 0x00,
    { 5, 2, 0 }, { 5, 7 },
    ZX_DEVICE_PAGING | ZX_DEVICE_AY | ZX_DEVICE_BETA | ZX_DEVICE_TURBO_SOUND, 1750000,
    { { ZX_ROMS_SINCLAIR, { "128-0.rom", "128-1.rom", "trdos.rom" }, TAPE_LOADER },
      { ZX_ROMS_PENTAGON, { "pentagon.rom", "trdos.rom" }, TAPE_LOADER } }, 2,
    1, 0x056C, 0x05E2,
    150,
    ZX_LATE_NONE,
    { ZX_ROM_EDITOR128, ZX_ROM_BASIC48, ZX_ROM_DOS },
    2,                       /* TR-DOS's ROM */
    NULL
};

const ZxModel zx_model_inves = {
    "inves", "Inves Spectrum+",
    3500000, 70908, 228,
    0, 0, 0, 32,             /* /INT as the top border ends: the first pixel at once */
    { 0, 0, 0, 0, 0, 0, 0, 0 }, 0,
    1, 3, 0x00,              /* nothing contended */
    { 0, 1, 2 }, { 0, 0 },
    ZX_DEVICE_RAM_UNDER_ROM | ZX_DEVICE_ULA_AND_RAM | ZX_DEVICE_INT_WRITE |
        ZX_DEVICE_KEMPSTON_A5 | ZX_DEVICE_ISSUE3, 0,
    { { ZX_ROMS_INVES, { "inves.rom" }, LOAD_IN_BASIC } }, 1,
    0, 0x056C, 0x05E2,
    150,
    ZX_LATE_NONE,
    { ZX_ROM_BASIC48, ZX_ROM_BASIC48, ZX_ROM_BASIC48 },
    0,
    &zx_model_48k            /* snapshots know it as a 48K */
};

/* The ZX81's BASIC and the ZX80's (D-146): their system variables, their
 * characters (the ZX80's symbols in another order). */
const ZxBasic81 zx_basic81 = {
    0x4009, 0x4014, 0x0207, true,
    " ##########\"#$:?()><=+-*/;,.0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ", NULL,
    zx_keys_symbols81,
};

const ZxBasic81 zx_basic80 = {
    0x4000, 0x400A, 0x0283, false,
    " \"###########$:?()-+*/=><;,.0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ", "r\r",
    zx_keys_symbols80,
};

#define LOAD_ZX80 "w\r"   /* LOAD on W in K mode; no name */

/* The ZX81 and the ZX80 (D-146): 3.25 MHz, 207 T-states a line; the frame
 * the TV's (the nominal 312 lines here); the ROM at 0000h and 8000h, the
 * RAM pack at 4000h and C000h (zx_machine maps them), the user's ROM;
 * LOAD trapped where it starts waiting for the tape (the ZX81's after its
 * NAME, at 0347h; the ZX80's at 0207h, waiting for quiet). The ZX80 has no
 * NMI generator: with the ZX81's 8 KB ROM it runs only in FAST. */
#define ZX8X_MODEL(ID, NAME, DEVICES, FILE, KEYS, TRAP, KIND, BASIC)                    \
    {                                                                                   \
        ID, NAME,                                                                       \
        3250000, 312 * 207, 207,                                                        \
        0, 0, 0, 0,                                                                     \
        { 0, 0, 0, 0, 0, 0, 0, 0 }, 0,                                                  \
        1, 1, 0x00,                                                                     \
        { 0, 0, 0 }, { 0, 0 },                                                          \
        ZX_DEVICE_ULA81 | (DEVICES), 0,                                                 \
        { { ZX_ROMS_SINCLAIR, { FILE }, KEYS, true } }, 1,                              \
        0, TRAP, 0,                                                                     \
        150,                                                                            \
        ZX_LATE_NONE,                                                                   \
        { KIND },                                                                       \
        0,                                                                              \
        NULL,                                                                           \
        &(BASIC)                                                                        \
    }
#define ZX81_MODEL(ID, NAME, DEVICES)                                                   \
    ZX8X_MODEL(ID, NAME, ZX_DEVICE_NMI_GENERATOR | (DEVICES), "zx81.rom", LOAD_IN_BASIC, \
               0x0347, ZX_ROM_ZX81, zx_basic81)

const ZxModel zx_model_zx81 = ZX81_MODEL("zx81", "ZX81", 0);
const ZxModel zx_model_zx81_1k = ZX81_MODEL("zx81-1k", "ZX81 (1 KB)", ZX_DEVICE_RAM_1K);
const ZxModel zx_model_zx80 = ZX8X_MODEL("zx80", "ZX80", 0, "zx80.rom", LOAD_ZX80, 0x0207,
                                         ZX_ROM_ZX80, zx_basic80);
const ZxModel zx_model_zx80_1k = ZX8X_MODEL("zx80-1k", "ZX80 (1 KB)", ZX_DEVICE_RAM_1K,
                                            "zx80.rom", LOAD_ZX80, 0x0207, ZX_ROM_ZX80,
                                            zx_basic80);
const ZxModel zx_model_zx80_8k = ZX8X_MODEL("zx80-8k", "ZX80 (8 KB ROM)", 0, "zx81.rom",
                                            LOAD_IN_BASIC, 0x0347, ZX_ROM_ZX81, zx_basic81);

static const ZxModel *const MODELS[] = { &zx_model_48k, &zx_model_128k, &zx_model_plus2a,
                                         &zx_model_plus3, &zx_model_pentagon, &zx_model_inves,
                                         &zx_model_zx81, &zx_model_zx81_1k, &zx_model_zx80,
                                         &zx_model_zx80_1k, &zx_model_zx80_8k };

static const struct {
    const char *id;
    const char *name;
} ROMS[ZX_ROMS_COUNT] = {
    { "sinclair", "Sinclair (English)" },
    { "spanish", "Sinclair (Spanish)" },
    { "plus2", "+2 (English)" },
    { "plus2-spanish", "+2 (Spanish)" },
    { "plus2-french", "+2 (French)" },
    { "pentagon", "Pentagon's (TR-DOS in the menu)" },
    { "inves", "Investronica's (the Inves)" },
    { "plus3", "+3 v4.0 (English)" },
    { "plus3-41", "+3 v4.1 (English)" },
    { "plus3-spanish", "+3 (Spanish)" },
};

const char *zx_roms_id(ZxRoms roms)
{
    return (unsigned)roms < ZX_ROMS_COUNT ? ROMS[roms].id : "";
}

const char *zx_roms_name(ZxRoms roms)
{
    return (unsigned)roms < ZX_ROMS_COUNT ? ROMS[roms].name : "";
}

bool zx_roms_of(const char *id, ZxRoms *roms)
{
    unsigned i;
    for (i = 0; i < ZX_ROMS_COUNT; i++) {
        if (strcmp(ROMS[i].id, id) == 0) {
            *roms = (ZxRoms)i;
            return true;
        }
    }
    return false;
}

const ZxRomSet *zx_model_rom_set(const ZxModel *model, ZxRoms roms)
{
    unsigned i;
    for (i = 0; i < model->rom_set_count; i++) {
        if (model->rom_sets[i].roms == roms) {
            return &model->rom_sets[i];
        }
    }
    return NULL;
}

const ZxModel *zx_model_find(const char *id)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(MODELS); i++) {
        if (strcmp(MODELS[i]->id, id) == 0) {
            return MODELS[i];
        }
    }
    return NULL;
}

unsigned zx_model_count(void)
{
    return (unsigned)CORE_ARRAY_COUNT(MODELS);
}

const ZxModel *zx_model_at(unsigned index)
{
    return index < CORE_ARRAY_COUNT(MODELS) ? MODELS[index] : NULL;
}
