/*
 * emu/sms/sms_model.c - The models (see sms_model.h).
 */
#include "emu/sms/sms_model.h"

#include "core/str.h"

/* The BIOSes' SHA-1s (MAME's sms.cpp). */
#define BIOS13   "c315672807d8ddb8d91443729405c766dd95cae7"   /* v1.3 (1986), 8 KB */
#define BIOS20   "fc7eb9141f38c92bf98d9134816f64b45e811112"   /* v2.0, European, 8 KB */
#define HANGONSH "9e179392cd416af14024d8f31c981d9ee9a64517"   /* v2.4, Hang On, Safari Hunt */
#define HANGON   "51fd6d7990f62cd9d18c9ecfc62ed7936169107e"   /* v3.4, Hang On */
#define MISSILED "aa92ae576ca670b00855e278378d89e9f85e0351"   /* v4.4, Missile Defense 3-D */
#define V10      "29091ff60ef4c22b1ee17aa21e0e75bac6b36474"   /* v1.0, prototype */
#define M404     "4a06c8e66261611dce0305217c42138b71331701"   /* M404 prototype */
#define ALEXKIDD "3af7b66248d34eb26da40c92bf2fa4c73a46a051"   /* Alex Kidd in Miracle World */
#define SONIC    "6aca0e3dffe461ba1cb11a86cd4caf5b97e1b8df"   /* Sonic the Hedgehog */
#define JBIOS21  "a8c1b39a2e41137835eda6a5de6d46dd9fadbaf2"   /* Japanese v2.1, 8 KB */
#define MAJESCO  "914aa165e3d879f060be77870d345b60cfeb4ede"   /* the Game Gear's (Majesco), 1 KB */
/* The ColecoVision's OS 7 (MAME's coleco.cpp), 8 KB: the first, and the later one with thicker
 * characters. */
#define COLECO   "45bedc4cbdeac66c7df59e9e599195c778d86a92"
#define COLECOA  "99ba9be24ada3e86e5c17aeecb7a2d68c5edfe59"

#define GG_BIOS_WINDOW 0x400u
#define GG_LCD_WIDTH   160u
#define GG_LCD_HEIGHT  144u

/* id, name, VDP, clock; Japanese, card slot, reset button; BIOSes; the FM unit; the Game
 * Gear's ports, one pad, the BIOS's window, the screen. */
const SmsModel sms_model_sms = {
    "sms", "Master System", TMS_5124, SMS_NTSC_HZ, false, true, true,
    BIOS13 " " HANGONSH " " HANGON " " MISSILED " " V10 " " M404,
};
const SmsModel sms_model_sms_pal = {
    "sms-pal", "Master System (PAL)", TMS_5124_PAL, SMS_PAL_HZ, false, true, true,
    BIOS13 " " BIOS20 " " HANGONSH " " HANGON " " MISSILED,
};
const SmsModel sms_model_sms2 = {
    "sms2", "Master System II", TMS_5246, SMS_NTSC_HZ, false, false, false, ALEXKIDD,
};
const SmsModel sms_model_sms2_pal = {
    "sms2-pal", "Master System II (PAL)", TMS_5246_PAL, SMS_PAL_HZ, false, false, false,
    ALEXKIDD " " SONIC,
};
const SmsModel sms_model_sms_jp = {
    "sms-jp", "Master System (Japan)", TMS_5124, SMS_NTSC_HZ, true, true, true, JBIOS21, true,
};

const SmsModel sms_model_gg = {
    "gg", "Game Gear", TMS_5378, SMS_NTSC_HZ, false, false, false, MAJESCO, false,
    true, true, GG_BIOS_WINDOW, GG_LCD_WIDTH, GG_LCD_HEIGHT,
};
const SmsModel sms_model_gg_jp = {     /* no BIOS: only the export machines had one */
    "gg-jp", "Game Gear (Japan)", TMS_5378, SMS_NTSC_HZ, true, false, false, "", false,
    true, true, GG_BIOS_WINDOW, GG_LCD_WIDTH, GG_LCD_HEIGHT,
};

/* No BIOS (the SC-3000's BASIC is a cartridge); the SG-1000 Japanese only, the SC-3000 sold
 * in Europe and Oceania too (PAL: a TMS9929A, its CPU still at 3.58 MHz, its own crystal:
 * MAME's). */
const SmsModel sms_model_sg1000 = {
    "sg1000", "SG-1000", TMS_9918A, SMS_NTSC_HZ, true, false, false, "", false,
    false, false, 0, 0, 0, SMS_IO_SG1000,
};
const SmsModel sms_model_sc3000 = {
    "sc3000", "SC-3000", TMS_9918A, SMS_NTSC_HZ, true, false, false, "", false,
    false, false, 0, 0, 0, SMS_IO_SC3000,
};
const SmsModel sms_model_sc3000_pal = {
    "sc3000-pal", "SC-3000 (PAL)", TMS_9929A, SMS_NTSC_HZ, false, false, false, "", false,
    false, false, 0, 0, 0, SMS_IO_SC3000,
};

/* The ColecoVision (D-127): a TMS9928A (the 9918A's picture in RGB), a TMS9929A in Europe,
 * its CPU at 3.58 MHz either way (MAME's); its BIOS always looked for. */
const SmsModel sms_model_coleco = {
    "coleco", "ColecoVision", TMS_9918A, SMS_NTSC_HZ, false, false, false, COLECO " " COLECOA,
    false, false, false, 0, 0, 0, SMS_IO_COLECO,
};
const SmsModel sms_model_coleco_pal = {
    "coleco-pal", "ColecoVision (PAL)", TMS_9929A, SMS_NTSC_HZ, false, false, false,
    COLECO " " COLECOA, false, false, false, 0, 0, 0, SMS_IO_COLECO,
};

static const SmsModel *const MODELS[] = {
    &sms_model_sms, &sms_model_sms_pal, &sms_model_sms2, &sms_model_sms2_pal, &sms_model_sms_jp,
    &sms_model_gg, &sms_model_gg_jp, &sms_model_sg1000, &sms_model_sc3000, &sms_model_sc3000_pal,
    &sms_model_coleco, &sms_model_coleco_pal,
};

unsigned sms_model_ram_size(const SmsModel *model)
{
    static const unsigned SIZE[SMS_IO_COUNT] = { SMS_RAM_SIZE, 0x400u, 0x800u, 0x400u };
    return SIZE[model->io];
}

const SmsModel *sms_model_find(const char *id)
{
    unsigned i;
    for (i = 0; i < CORE_ARRAY_COUNT(MODELS); i++) {
        if (core_str_eq_nocase(core_str_from_cstr(MODELS[i]->id), core_str_from_cstr(id))) {
            return MODELS[i];
        }
    }
    return NULL;
}

const SmsModel *sms_model_at(unsigned index)
{
    return index < CORE_ARRAY_COUNT(MODELS) ? MODELS[index] : NULL;
}

const SmsModel *sms_model_for(const SmsModel *model, SmsFamily family)
{
    switch (family) {
    case SMS_FAMILY_GG:
        return sms_model_is_gg(model) ? model : model->japanese ? &sms_model_gg_jp
                                                                : &sms_model_gg;
    case SMS_FAMILY_SG:  return sms_model_is_sg(model) ? model : &sms_model_sg1000;
    case SMS_FAMILY_SC:  return sms_model_has_keyboard(model) ? model : &sms_model_sc3000;
    case SMS_FAMILY_COLECO:
        return sms_model_is_coleco(model) ? model : &sms_model_coleco;
    default:             return sms_model_is_tms(model) ? &sms_model_sms2 : model;
    }
}
