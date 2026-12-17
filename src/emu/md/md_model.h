/*
 * emu/md/md_model.h - The Mega Drive's models as data (21 §3, D-149).
 *
 * A model is its master clock (EmuTime's ticks a second), its frame's
 * lines and what its version register says: the region (Japan or
 * overseas) and the video standard. A line is 3420 master cycles
 * (md_machine.h's timing).
 */
#ifndef EMU_MD_MD_MODEL_H
#define EMU_MD_MD_MODEL_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

/* The regions a cartridge's header names (its new-style code's bits). */
#define MD_REGION_JAPAN    0x01u
#define MD_REGION_AMERICAS 0x04u
#define MD_REGION_EUROPE   0x08u

typedef struct MdModel {
    const char *id;          /* "genesis", for --machine */
    const char *name;        /* "Genesis (NTSC)" */
    uint32_t    master_hz;   /* the master clock: EmuTime's ticks a second */
    uint16_t    lines;       /* a frame's, without interlace */
    bool        pal;         /* the version register's bit 6 */
    bool        overseas;    /* its bit 7: not Japan's */
    unsigned    region;      /* MD_REGION_*: the one its games are for */
} MdModel;

extern const MdModel md_model_genesis;
extern const MdModel md_model_pal;
extern const MdModel md_model_japan;

/* The model of an id (case-insensitive), or NULL; the models in order (NULL past the last). */
const MdModel *md_model_find(const char *id);
const MdModel *md_model_at(unsigned index);

CORE_EXTERN_C_END

#endif /* EMU_MD_MD_MODEL_H */
