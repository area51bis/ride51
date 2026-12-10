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

/* id, name, VDP, clock; Japanese, card slot, reset button; BIOSes; the FM unit. */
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

static const SmsModel *const MODELS[] = {
    &sms_model_sms, &sms_model_sms_pal, &sms_model_sms2, &sms_model_sms2_pal, &sms_model_sms_jp,
};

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
