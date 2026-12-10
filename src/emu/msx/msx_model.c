/*
 * emu/msx/msx_model.c - The models (see msx_model.h).
 */
#include "emu/msx/msx_model.h"

#include "core/checksum.h"
#include "emu/common/emu_rom.h"
#include "core/str.h"
#include "emu/msx/msx_slot.h"

/* C-BIOS's MSX1 machine (its openMSX configuration): the BIOS in slot 0
 * at 0000h, its logo at 8000h; cartridges in slots 1 and 2; 64 KB of RAM
 * in slot 3. */
#define CBIOS_PARTS(main_file)                                    \
    {                                                             \
        { MSX_PART_ROM, 0, 0, 0, 2, main_file, NULL, NULL, 0 },            \
        { MSX_PART_ROM, 0, 0, 2, 1, "cbios_logo_msx1.rom", NULL, NULL, 0 },\
        { MSX_PART_CARTRIDGE, 1, 0, 0, 4, NULL, NULL, NULL, 0 },           \
        { MSX_PART_CARTRIDGE, 2, 0, 0, 4, NULL, NULL, NULL, 0 },           \
        { MSX_PART_RAM, 3, 0, 0, 4, NULL, NULL, NULL, 0 },                 \
    }

static const MsxPart CBIOS[] = CBIOS_PARTS("cbios_main_msx1.rom");
static const MsxPart CBIOS_EU[] = CBIOS_PARTS("cbios_main_msx1_eu.rom");
static const MsxPart CBIOS_BR[] = CBIOS_PARTS("cbios_main_msx1_br.rom");
static const MsxPart CBIOS_JP[] = CBIOS_PARTS("cbios_main_msx1_jp.rom");

/* C-BIOS's logo and a cartridge started take about 3 seconds; the keyboard is first read at
 * the 256th interrupt, about frame 265 (C-BIOS leaves SCNCNT, which counts down to each
 * scan, as the RAM holds it: 0 after power on). */
#define CBIOS_BOOT_FRAMES 270u

const MsxModel msx_model_cbios = {
    "cbios", "C-BIOS MSX1", TMS_9918A, 0, CBIOS, CORE_ARRAY_COUNT(CBIOS), CBIOS_BOOT_FRAMES,
    false, MSX_LAYOUT_INTERNATIONAL,
};

const MsxModel msx_model_cbios_eu = {
    "cbios-eu", "C-BIOS MSX1 (50 Hz)", TMS_9929A, 0, CBIOS_EU, CORE_ARRAY_COUNT(CBIOS_EU),
    CBIOS_BOOT_FRAMES, false, MSX_LAYOUT_INTERNATIONAL,
};

/* Brazil's: the international keyboard, its characters' variant (C-BIOS's main_msx1_br) */
const MsxModel msx_model_cbios_br = {
    "cbios-br", "C-BIOS MSX1 (Brazil)", TMS_9918A, 0, CBIOS_BR, CORE_ARRAY_COUNT(CBIOS_BR),
    CBIOS_BOOT_FRAMES, false, MSX_LAYOUT_INTERNATIONAL,
};

/* Japan's: the Japanese keyboard and characters, 60 Hz (C-BIOS's main_msx1_jp) */
const MsxModel msx_model_cbios_jp = {
    "cbios-jp", "C-BIOS MSX1 (Japan)", TMS_9918A, 0, CBIOS_JP, CORE_ARRAY_COUNT(CBIOS_JP),
    CBIOS_BOOT_FRAMES, false, MSX_LAYOUT_JAPANESE, true,
};

/* C-BIOS's MSX2 machine (its openMSX configuration, C-BIOS_MSX2.xml): the BIOS in slot 0 at
 * 0000h, its logo at 8000h; cartridges in slots 1 and 2; slot 3 expanded: the sub-ROM in 3-0,
 * 512 KB of RAM behind the mapper in 3-2; the V9938, the clock. */
#define CBIOS2_PARTS(main_file)                                    \
    {                                                              \
        { MSX_PART_ROM, 0, 0, 0, 2, main_file, NULL, NULL, 0 },             \
        { MSX_PART_ROM, 0, 0, 2, 1, "cbios_logo_msx2.rom", NULL, NULL, 0 }, \
        { MSX_PART_CARTRIDGE, 1, 0, 0, 4, NULL, NULL, NULL, 0 },            \
        { MSX_PART_CARTRIDGE, 2, 0, 0, 4, NULL, NULL, NULL, 0 },            \
        { MSX_PART_ROM, 3, 0, 0, 1, "cbios_sub.rom", NULL, NULL, 0 },       \
        { MSX_PART_MAPPER, 3, 2, 0, 32, NULL, NULL, NULL, 0 },              \
    }

static const MsxPart CBIOS2[] = CBIOS2_PARTS("cbios_main_msx2.rom");
static const MsxPart CBIOS2_EU[] = CBIOS2_PARTS("cbios_main_msx2_eu.rom");
static const MsxPart CBIOS2_BR[] = CBIOS2_PARTS("cbios_main_msx2_br.rom");
static const MsxPart CBIOS2_JP[] = CBIOS2_PARTS("cbios_main_msx2_jp.rom");

#define CBIOS2_MODEL(id, name, parts, layout, kana_50on)                                     \
    { id, name, TMS_V9938, 0x08, parts, CORE_ARRAY_COUNT(parts), CBIOS_BOOT_FRAMES, false, \
      layout, kana_50on, true }

const MsxModel msx_model_cbios2 = CBIOS2_MODEL("cbios-msx2", "C-BIOS MSX2", CBIOS2,
                                               MSX_LAYOUT_INTERNATIONAL, false);
const MsxModel msx_model_cbios2_eu = CBIOS2_MODEL("cbios-msx2-eu", "C-BIOS MSX2 (50 Hz)",
                                                  CBIOS2_EU, MSX_LAYOUT_INTERNATIONAL, false);
const MsxModel msx_model_cbios2_br = CBIOS2_MODEL("cbios-msx2-br", "C-BIOS MSX2 (Brazil)",
                                                  CBIOS2_BR, MSX_LAYOUT_INTERNATIONAL, false);
const MsxModel msx_model_cbios2_jp = CBIOS2_MODEL("cbios-msx2-jp", "C-BIOS MSX2 (Japan)",
                                                  CBIOS2_JP, MSX_LAYOUT_JAPANESE, true);

/* The Philips VG 8020/00 (openMSX's Philips_VG_8020.xml): the BIOS and MSX-BASIC in slot 0,
 * cartridges in slots 1 and 2, 64 KB of RAM in slot 3; the TMS9929A; the international
 * keyboard. */
static const MsxPart VG8020[] = {
    { MSX_PART_ROM, 0, 0, 0, 2, "vg8020_basic-bios1.rom",
      "829c00c3114f25b3dae5157c0a238b52a3ac37db", NULL, 0 },
    { MSX_PART_CARTRIDGE, 1, 0, 0, 4, NULL, NULL, NULL, 0 },
    { MSX_PART_CARTRIDGE, 2, 0, 0, 4, NULL, NULL, NULL, 0 },
    { MSX_PART_RAM, 3, 0, 0, 4, NULL, NULL, NULL, 0 },
};

/* BASIC's prompt after power on: measured, "Ok" at about 265 frames (5.3 s) on its ROM. */
#define VG8020_BOOT_FRAMES 270u

const MsxModel msx_model_vg8020 = {
    "vg8020", "Philips VG 8020", TMS_9929A, 0, VG8020, CORE_ARRAY_COUNT(VG8020),
    VG8020_BOOT_FRAMES, true, MSX_LAYOUT_INTERNATIONAL,
};

/* The Philips NMS 8245 (openMSX's Philips_NMS_8245.xml): the BIOS and MSX-BASIC in slot 0,
 * cartridges in slots 1 and 2; slot 3 expanded: the sub-ROM in 3-0, 128 KB of RAM behind the
 * mapper in 3-2, the disk interface in 3-3 (its ROM in page 1, its registers in pages 1 and
 * 2, one drive); the V9938, the clock, the S-3527's port mirrors; the international keyboard.
 * Its ROMs each their own file, or the EPROM's dump of the three (versions 1.08 and 1.06; its
 * parts the files' SHA-1s). */
static const MsxDump NMS8245_DUMP = {
    "NMS8245SystemROM1.08.bin",
    "cc57c1dcd7249ea9f8e2547244592e7d97308ed0 b746192dc333eaf2a725a44777303808a3649d63", 4,
};

static const MsxPart NMS8245[] = {
    { MSX_PART_ROM, 0, 0, 0, 2, "nms8245_basic-bios2.rom",
      "6103b39f1e38d1aa2d84b1c3219c44f1abb5436e", &NMS8245_DUMP, 0 },
    { MSX_PART_CARTRIDGE, 1, 0, 0, 4, NULL, NULL, NULL, 0 },
    { MSX_PART_CARTRIDGE, 2, 0, 0, 4, NULL, NULL, NULL, 0 },
    { MSX_PART_ROM, 3, 0, 0, 1, "nms8245_msx2sub.rom",
      "5c1f9c7fb655e43d38e5dd1fcc6b942b2ff68b02 e7905d16d2ccd57a013c122dc432106cd59ef52c",
      &NMS8245_DUMP, 2 },
    { MSX_PART_MAPPER, 3, 2, 0, 8, NULL, NULL, NULL, 0 },
    { MSX_PART_DISK, 3, 3, 1, 1, "nms8245_disk.rom",
      "6acd4261795b6ce5f6a5ea432610d1d1d1d8b091 c3f3ca454d66a0bc791f1d4b60e6857b44eb8755 "
      "58ba1887e8fd21c912b6859cae6514bd874ffcca", &NMS8245_DUMP, 3 },
};

/* BASIC's prompt after power on: measured, "Ok" at about 668 frames (13.4 s) without a disk, 647
 * with one (the Disk ROM looks for a second drive: 255 steps for its track 0). */
#define NMS8245_BOOT_FRAMES 680u

const MsxModel msx_model_nms8245 = {
    "nms8245", "Philips NMS 8245", TMS_V9938, 0x08, NMS8245, CORE_ARRAY_COUNT(NMS8245),
    NMS8245_BOOT_FRAMES, true, MSX_LAYOUT_INTERNATIONAL, false, true, true, &msx_disk_nms8245,
};

/* A model for each other layout (openMSX's machines, their ROMs' SHA-1s): the BIOS and
 * MSX-BASIC in slot 0, 64 KB of RAM and two cartridge slots; 50 Hz (the TMS9129 and TMS9929A
 * alike); BASIC's prompt as the VG 8020's, an estimate (their ROMs not measured). */
#define BASIC_ROM(file, sha1) { MSX_PART_ROM, 0, 0, 0, 2, file, sha1, NULL, 0 }
#define RAM_IN(slot) { MSX_PART_RAM, slot, 0, 0, 4, NULL, NULL, NULL, 0 }
#define CARTRIDGE_IN(slot) { MSX_PART_CARTRIDGE, slot, 0, 0, 4, NULL, NULL, NULL, 0 }

/* Spectravideo SVI-728 (ES): RAM in slot 1, cartridges in 2 and 3 */
static const MsxPart SVI728_ES[] = {
    BASIC_ROM("svi-728es_basic-bios1.rom", "82415ee031721d1954bfa42e1c6dd79d71c692d6"),
    RAM_IN(1), CARTRIDGE_IN(2), CARTRIDGE_IN(3),
};

/* Canon V-20 (FR): cartridges in slots 1 and 2, RAM in 3 */
static const MsxPart V20_FR[] = {
    BASIC_ROM("v-20fr_basic-bios1.rom", "d3af963e2529662eae63f04a2530454685a1989f"),
    CARTRIDGE_IN(1), CARTRIDGE_IN(2), RAM_IN(3),
};

/* Panasonic CF-2700 (DE, GB): RAM in slot 1, cartridges in 2 and 3 */
static const MsxPart CF2700_DE[] = {
    BASIC_ROM("cf-2700_basic-bios1_german.rom", "69bf27b610e11437dad1f7a1c37a63179a293d12"),
    RAM_IN(1), CARTRIDGE_IN(2), CARTRIDGE_IN(3),
};

static const MsxPart CF2700_GB[] = {
    BASIC_ROM("cf-2700_basic-bios1_gb.rom", "5e6b1306a30bbb46af61487d1a3cc1b0a69004c3"),
    RAM_IN(1), CARTRIDGE_IN(2), CARTRIDGE_IN(3),
};

#define BASIC_MODEL(id, name, parts, layout) \
    { id, name, TMS_9929A, 0, parts, CORE_ARRAY_COUNT(parts), VG8020_BOOT_FRAMES, true, layout }

const MsxModel msx_model_svi728_es =
    BASIC_MODEL("svi728-es", "Spectravideo SVI-728 (Spain)", SVI728_ES, MSX_LAYOUT_SPANISH);
const MsxModel msx_model_v20_fr =
    BASIC_MODEL("v20-fr", "Canon V-20 (France)", V20_FR, MSX_LAYOUT_FRENCH);
const MsxModel msx_model_cf2700_de =
    BASIC_MODEL("cf2700-de", "Panasonic CF-2700 (Germany)", CF2700_DE, MSX_LAYOUT_GERMAN);
const MsxModel msx_model_cf2700_gb =
    BASIC_MODEL("cf2700-gb", "Panasonic CF-2700 (UK)", CF2700_GB, MSX_LAYOUT_UK);

static const MsxModel *const MODELS[] = {
    &msx_model_cbios,     &msx_model_cbios_eu, &msx_model_cbios_br,  &msx_model_cbios_jp,
    &msx_model_vg8020,    &msx_model_svi728_es, &msx_model_v20_fr,   &msx_model_cf2700_de,
    &msx_model_cf2700_gb, &msx_model_cbios2,   &msx_model_cbios2_eu, &msx_model_cbios2_br,
    &msx_model_cbios2_jp, &msx_model_nms8245,
};

/* The NMS 1200's Disk ROM, versions 6 and 4 (openMSX's Philips_NMS_1200.xml). */
const MsxPart msx_disk_rom = {
    MSX_PART_ROM, 2, 0, 1, 1, "nms1200_6.rom",
    "f0e0447a0872a2f09d7b28d9599fdd183acb5cb2 0b63e9cf99bc2a3d7f21cabf1cb668a6ca71ad2d", NULL, 0,
};

const MsxPart msx_music_rom = {
    MSX_PART_ROM, 2, 0, 1, 1, "cbios_music.rom", NULL, NULL, 0,
};

bool msx_rom_check(const MsxPart *part, const char *owner, const uint8_t *data, size_t size,
                   CoreError *error)
{
    size_t expected = (size_t)part->pages * 0x4000u;
    char sha1[EMU_SHA1_HEX];
    if (size != expected) {
        core_error_set(error, CORE_STATUS_PARSE_ERROR, "%s: %zu bytes, not %zu", part->file,
                       size, expected);
        return false;
    }
    if (part->sha1 == NULL || emu_rom_listed(part->sha1, data, size, sha1)) {
        return true;
    }
    core_error_set(error, CORE_STATUS_PARSE_ERROR, "%s: not the %s's (its SHA-1 is %s)",
                   part->file, owner, sha1);
    return false;
}

size_t msx_model_ram_size(const MsxModel *model)
{
    unsigned i;
    for (i = 0; i < model->part_count; i++) {
        if (model->parts[i].kind == MSX_PART_RAM || model->parts[i].kind == MSX_PART_MAPPER) {
            return (size_t)model->parts[i].pages * MSX_PAGE_SIZE;
        }
    }
    return 0;
}

bool msx_model_user_roms(const MsxModel *model)
{
    unsigned i;
    for (i = 0; i < model->part_count; i++) {
        if (model->parts[i].sha1 != NULL) {
            return true;
        }
    }
    return false;
}

const MsxModel *msx_model_find(const char *id)
{
    unsigned i;
    for (i = 0; i < CORE_ARRAY_COUNT(MODELS); i++) {
        if (core_str_eq_nocase(core_str_from_cstr(MODELS[i]->id), core_str_from_cstr(id))) {
            return MODELS[i];
        }
    }
    return NULL;
}

const MsxModel *msx_model_at(unsigned index)
{
    return index < CORE_ARRAY_COUNT(MODELS) ? MODELS[index] : NULL;
}
