/*
 * emu/cpc/cpc_model.h - CPC models as data (15 §1-2, D-083).
 *
 * A model is a descriptor: its RAM (16 KB banks: 4 on the 464, 8 on the
 * 6128, the second 64 KB paged by the PAL), its ROM files (the OS and
 * BASIC in one 32 KB file; the 6128's AMSDOS, upper ROM 7), the CRTC type
 * it has by default, its devices.
 *
 * Thread-safety: constant data.
 */
#ifndef EMU_CPC_CPC_MODEL_H
#define EMU_CPC_CPC_MODEL_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define CPC_CPU_HZ   4000000u    /* the Z80's clock: T-states, the master clock */
#define CPC_AY_HZ    1000000u
#define CPC_MAX_BANKS 8

/* Devices a model has (CpcModel.devices). */
#define CPC_DEVICE_RAM_BANKING 0x01u   /* the PAL: port 7Fxxh's function 11 pages banks 4-7 */
#define CPC_DEVICE_FDC         0x02u   /* the µPD765A and its drive (15 §9 step 4) */

typedef struct CpcModel {
    const char *id;              /* "464", for --machine */
    const char *name;            /* "Amstrad CPC 464" */
    uint8_t     bank_count;      /* 16 KB RAM banks */
    const char *rom_file;        /* the OS (lower ROM) and BASIC (upper ROM 0), 32 KB */
    const char *dos_file;        /* upper ROM 7 (AMSDOS), or NULL */
    uint8_t     crtc_type;       /* its CRTC by default (0-4) */
    uint32_t    devices;         /* CPC_DEVICE_* */
    uint16_t    boot_frames;     /* from power on until BASIC takes keys */
    const char *tape_keys;       /* typed at BASIC's prompt to load a tape's first program */
    uint8_t     snapshot_model;  /* its number in SNA snapshots (version 2 on) */
    uint16_t    start_program;   /* in the OS: where MC BOOT PROGRAM goes once its loader
                                  * has loaded a program (HL its entry, C FFh: RAM, no ROM):
                                  * the firmware set up again, the program entered */
    uint16_t    tape_read;       /* in the OS: CAS READ's routine, every record the firmware
                                  * reads from tape (A its sync byte, HL where, DE how many
                                  * bytes; carry set: read): fast load from here */
    uint16_t    tape_wait;       /* in the OS: the wait for the motor's speed (BC hundredths
                                  * of a second, ESC breaking it; carry set: waited), done
                                  * at once with fast load */
} CpcModel;

extern const CpcModel cpc_model_464;
extern const CpcModel cpc_model_6128;

/* The model of an id ("464", "6128"), or NULL; the models in order. */
const CpcModel *cpc_model_find(const char *id);
const CpcModel *cpc_model_at(unsigned index);

CORE_EXTERN_C_END

#endif /* EMU_CPC_CPC_MODEL_H */
