/*
 * emu/msx/msx_model.h - MSX models as data (16 §1-2, D-098).
 *
 * A model is a descriptor: what each slot (and secondary slot, where a
 * primary one is expanded) holds, page by page: ROM files, RAM (or the
 * MSX2's, behind its memory mapper), the cartridge slots; its VDP (the
 * TMS9918A at 60 Hz, the TMS9929A at 50); whether it has the MSX2's clock.
 *
 * C-BIOS's ROMs are shipped (data/msx), found by their files; a real
 * machine's are the user's (config/ride-msx/roms, 16 §8), found by their SHA-1
 * whatever their names (openMSX's, which lists the dumps known good): each
 * its own file, or a part of a whole dump of the machine's ROMs.
 *
 * Thread-safety: constant data.
 */
#ifndef EMU_MSX_MSX_MODEL_H
#define EMU_MSX_MSX_MODEL_H

#include "core/status.h"
#include "emu/msx/msx_disk.h"
#include "emu/msx/msx_keys.h"
#include "emu/tms9918/tms9918.h"

CORE_EXTERN_C_BEGIN

#define MSX_CPU_HZ        3579545u   /* the Z80's clock: T-states, the master clock */
#define MSX_AY_HZ         (MSX_CPU_HZ / 2u)
#define MSX_VDP_TICKS     6u         /* the VDP's master ticks a T-state */
#define MSX_LINE_TSTATES  228u
#define MSX_CARTRIDGES    2u

typedef enum MsxPartKind {
    MSX_PART_ROM,         /* a file, its size the pages' */
    MSX_PART_RAM,
    MSX_PART_MAPPER,      /* RAM behind the memory mapper (ports FCh-FFh, D-100): `pages` its
                           * 16 KB segments (a power of two), seen in the slot's four pages */
    MSX_PART_CARTRIDGE,   /* a cartridge slot: the whole (secondary) slot */
    MSX_PART_DISK         /* the disk interface built in (the model's `disk`): its ROM (as
                           * MSX_PART_ROM's) in `page` */
} MsxPartKind;

/* A dump of several of a machine's ROMs in one file (an EPROM's). */
typedef struct MsxDump {
    const char *file;     /* openMSX's name */
    const char *sha1;     /* its good dumps' SHA-1s, a space apart */
    uint8_t     pages;
} MsxDump;

/* Something in a slot. */
typedef struct MsxPart {
    MsxPartKind kind;
    uint8_t     slot;     /* primary, 0-3 */
    uint8_t     sub;      /* secondary, 0-3 (0 when the slot is not expanded) */
    uint8_t     page;     /* its first 16 KB page */
    uint8_t     pages;
    const char *file;     /* ROM: its file (the user's: openMSX's name, the external files') */
    const char *sha1;     /* ROM: the user's, its good dumps' SHA-1s (lowercase, a space
                           * apart); NULL: shipped */
    const MsxDump *dump;  /* ROM: else the pages from `dump_page` of this dump (NULL: none) */
    uint8_t     dump_page;
} MsxPart;

typedef struct MsxModel {
    const char    *id;          /* "cbios", for --machine */
    const char    *name;        /* "C-BIOS MSX1" */
    TmsChip        vdp;
    uint8_t        expanded;    /* bit n: primary slot n is expanded */
    const MsxPart *parts;
    unsigned       part_count;
    uint16_t       boot_frames; /* from power on until a cartridge or the prompt runs */
    bool           basic;       /* MSX-BASIC in ROM (C-BIOS has none) */
    MsxLayout      layout;      /* its keyboard's */
    bool           kana_50on;   /* its kana in 50-on order (the AY's port A bit 6 clear), not JIS */
    bool           clock;       /* the RP5C01 at B4h-B5h (the MSX2's) */
    bool           engine;      /* the S-3527 MSX-ENGINE's port mirrors: the VDP at 98h-9Fh, the
                                 * AY's ports again at A4h-A6h, the PPI at A8h-AFh */
    const MsxDiskStyle *disk;   /* the disk interface built in (its MSX_PART_DISK); NULL: none,
                                 * the NMS 1200 plugged into a cartridge slot */
} MsxModel;

extern const MsxModel msx_model_cbios;
extern const MsxModel msx_model_cbios_eu;
extern const MsxModel msx_model_cbios_br;
extern const MsxModel msx_model_cbios_jp;
extern const MsxModel msx_model_cbios2;
extern const MsxModel msx_model_cbios2_eu;
extern const MsxModel msx_model_cbios2_br;
extern const MsxModel msx_model_cbios2_jp;
extern const MsxModel msx_model_vg8020;
extern const MsxModel msx_model_nms8245;
extern const MsxModel msx_model_svi728_es;
extern const MsxModel msx_model_v20_fr;
extern const MsxModel msx_model_cf2700_de;
extern const MsxModel msx_model_cf2700_gb;

/* The model's RAM, bytes (its RAM or mapper part's). */
size_t msx_model_ram_size(const MsxModel *model);

/* Whether the model's ROMs are the user's (config/ride-msx/roms), not shipped. */
bool msx_model_user_roms(const MsxModel *model);

/* The disk interface's ROM (msx_disk.h): the Philips NMS 1200's, the user's. */
extern const MsxPart msx_disk_rom;

/* MSX-MUSIC's ROM (D-105): C-BIOS's, shipped ("APRLOPLL" at 4018h, where games look). */
extern const MsxPart msx_music_rom;

/* Whether `data` is ROM `part` (its size, its SHA-1 among the good ones), else false with why
 * (`owner`: whose ROM it is) in `error`. */
bool msx_rom_check(const MsxPart *part, const char *owner, const uint8_t *data, size_t size,
                   CoreError *error);

/* The model of an id, or NULL; the models in order (NULL past the last). */
const MsxModel *msx_model_find(const char *id);
const MsxModel *msx_model_at(unsigned index);

CORE_EXTERN_C_END

#endif /* EMU_MSX_MSX_MODEL_H */
