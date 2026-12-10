/*
 * emu/sms/sms_model.h - The Master System's models as data (17 §1, §9,
 * D-099).
 *
 * A model says its VDP (the 315-5124 or 315-5246, NTSC or PAL: its frame
 * and its CPU's clock), its region (a Japanese machine does not read back
 * the controllers' TH outputs, 17 §6), whether it has the card slot and
 * the reset button, and the BIOSes it shipped with (the good dumps'
 * SHA-1s, MAME's sms.cpp: the user's, in config/sms51/roms; without one it
 * starts the medium itself, 17 §7). The Game Gear and the SG-1000 come
 * later as rows of the same table (17 §9).
 *
 * Thread-safety: constant data.
 */
#ifndef EMU_SMS_SMS_MODEL_H
#define EMU_SMS_SMS_MODEL_H

#include "emu/tms9918/tms9918.h"

CORE_EXTERN_C_BEGIN

#define SMS_NTSC_HZ      3579545u    /* the Z80's clock: T-states, the master clock */
#define SMS_PAL_HZ       3546893u
#define SMS_VDP_TICKS    6u          /* the VDP's ticks a T-state */
#define SMS_LINE_TSTATES 228u
#define SMS_RAM_SIZE     0x2000u

typedef struct SmsModel {
    const char *id;            /* "sms", for --machine */
    const char *name;          /* "Master System" */
    TmsChip     vdp;
    uint32_t    cpu_hz;
    bool        japanese;      /* TH's outputs not read back (region detection) */
    bool        card_slot;
    bool        reset_button;
    const char *bios;          /* its BIOSes' SHA-1s, space-separated (emu_rom_listed) */
    bool        fm;            /* the FM unit built in: the YM2413 at F0h-F1h, F2h's audio
                                * control (D-105) */
} SmsModel;

#define SMS_BIOS_MAX 0x40000u    /* the largest BIOS: 256 KB (Sonic's) */

extern const SmsModel sms_model_sms;
extern const SmsModel sms_model_sms_pal;
extern const SmsModel sms_model_sms2;
extern const SmsModel sms_model_sms2_pal;
extern const SmsModel sms_model_sms_jp;

/* The model of an id (case-insensitive), or NULL; the models in order (NULL past the last). */
const SmsModel *sms_model_find(const char *id);
const SmsModel *sms_model_at(unsigned index);

CORE_EXTERN_C_END

#endif /* EMU_SMS_SMS_MODEL_H */
