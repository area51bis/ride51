/*
 * emu/sms/sms_model.h - The Master System's models as data (17 §1, §9,
 * D-099).
 *
 * A model says its VDP (the 315-5124 or 315-5246, NTSC or PAL: its frame
 * and its CPU's clock), its region (a Japanese machine does not read back
 * the controllers' TH outputs, 17 §6), whether it has the card slot and
 * the reset button, and the BIOSes it shipped with (the good dumps'
 * SHA-1s, MAME's sms.cpp: the user's, in config/ride-sms/roms; without one it
 * starts the medium itself, 17 §7). The Game Gear (17 §9, D-115) is
 * rows of the same table: its VDP, its ports 00h-06h (the Start button in
 * place of Pause, the region, the EXT and serial ports, the stereo), its
 * pad built in, its BIOS over the cartridge's first kilobyte and its
 * screen, a part of the picture. The SG-1000 and the SC-3000 (D-122) are
 * rows too, their bus (`io`) their own: a TMS9918A or 9929A, the PSG's
 * older noise, 1 or 2 KB of RAM, no memory control and no BIOS, the
 * SC-3000's ports by single address lines and its keyboard. The
 * ColecoVision (D-127) too: the TMS9918's, its own bus (the BIOS at 0000h,
 * 1 KB of RAM at 6000h, the cartridge at 8000h, its controllers' ports),
 * the VDP's interrupt its NMI.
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
#define SMS_RAM_SIZE     0x2000u      /* the most: the Master System's */

/* The bus: the Master System's (and the Game Gear's), the SG-1000's, the SC-3000's, the
 * ColecoVision's. */
typedef enum SmsIo {
    SMS_IO_SMS,
    SMS_IO_SG1000,
    SMS_IO_SC3000,
    SMS_IO_COLECO,
    SMS_IO_COUNT
} SmsIo;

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
    bool        gg_ports;      /* 00h-06h: Start (no Pause), the region, EXT, serial, stereo */
    bool        one_pad;       /* the pad built in: no pad 2, no Light Phaser */
    uint16_t    bios_window;   /* the BIOS's bytes over the cartridge's from 0000h (the Game
                                * Gear's 1 KB); 0: the BIOS in place of the media */
    uint16_t    lcd_width;     /* the screen: this much of the active area, centred (the */
    uint16_t    lcd_height;    /* Game Gear's 160 x 144); 0: the whole picture */
    SmsIo       io;
} SmsModel;

#define SMS_BIOS_MAX 0x40000u    /* the largest BIOS: 256 KB (Sonic's) */

extern const SmsModel sms_model_sms;
extern const SmsModel sms_model_sms_pal;
extern const SmsModel sms_model_sms2;
extern const SmsModel sms_model_sms2_pal;
extern const SmsModel sms_model_sms_jp;
extern const SmsModel sms_model_gg;
extern const SmsModel sms_model_gg_jp;
extern const SmsModel sms_model_sg1000;
extern const SmsModel sms_model_sc3000;
extern const SmsModel sms_model_sc3000_pal;
extern const SmsModel sms_model_coleco;
extern const SmsModel sms_model_coleco_pal;

/* The RAM's bytes: 8 KB (the Master System, the Game Gear), 1 KB (the SG-1000, the
 * ColecoVision), 2 KB (the SC-3000); each mirrored over C000h-FFFFh (the ColecoVision's over
 * 6000h-7FFFh). */
unsigned sms_model_ram_size(const SmsModel *model);

/* Whether a model has the TMS9918 (no mode 4, no memory control): the SG-1000's, the
 * SC-3000's, the ColecoVision's. */
CORE_INLINE bool sms_model_is_tms(const SmsModel *model)
{
    return model->io != SMS_IO_SMS;
}

/* Whether a model is the SG-1000's or SC-3000's. */
CORE_INLINE bool sms_model_is_sg(const SmsModel *model)
{
    return model->io == SMS_IO_SG1000 || model->io == SMS_IO_SC3000;
}

/* Whether a model is a ColecoVision. */
CORE_INLINE bool sms_model_is_coleco(const SmsModel *model)
{
    return model->io == SMS_IO_COLECO;
}

/* Whether a model has the SC-3000's keyboard. */
CORE_INLINE bool sms_model_has_keyboard(const SmsModel *model)
{
    return model->io == SMS_IO_SC3000;
}

/* Whether a model is a Game Gear (its media the .gg cartridges). */
CORE_INLINE bool sms_model_is_gg(const SmsModel *model)
{
    return model->gg_ports;
}

/* The machines a cartridge is made for. */
typedef enum SmsFamily {
    SMS_FAMILY_SMS,      /* the Master System's (a Game Gear runs it in its Master System mode) */
    SMS_FAMILY_GG,
    SMS_FAMILY_SG,       /* the SG-1000's (an SC-3000 runs it too) */
    SMS_FAMILY_SC,       /* the SC-3000's: its keyboard */
    SMS_FAMILY_COLECO    /* the ColecoVision's */
} SmsFamily;

/* `model` if it runs a cartridge of `family`, else the family's model (a Game Gear of
 * `model`'s region; the Master System, the SG-1000, the SC-3000, the ColecoVision). */
const SmsModel *sms_model_for(const SmsModel *model, SmsFamily family);

/* The model of an id (case-insensitive), or NULL; the models in order (NULL past the last). */
const SmsModel *sms_model_find(const char *id);
const SmsModel *sms_model_at(unsigned index);

CORE_EXTERN_C_END

#endif /* EMU_SMS_SMS_MODEL_H */
