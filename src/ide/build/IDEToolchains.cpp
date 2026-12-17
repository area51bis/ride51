#include "ide/build/IDEToolchains.h"

#include "core/path.h"
#include "fileformat/cpc/fmt_cpc_amsdos.h"
#include "fileformat/zx/fmt_zx_tap_disk.h"
#include "fileformat/zx/fmt_zx_tzx.h"
#include "ide/build/IDELibraries.h"
#include "ide/tools/IDECatalog.h"

#include <string.h>

/* ---- The platforms ---------------------------------------------------------------- */

/* A TR-DOS disk needs TR-DOS: the Pentagon's Beta 128 (D-060); a +3DOS disk the +3 (D-080). */
static const IDEToolchainRequirement SPECTRUM_REQUIREMENTS[] = {
    { "zx.output", "trd", "zx.machine", "pentagon",
      "a TR-DOS disk runs on Pentagon (its Beta 128 disk interface): choose Pentagon" },
    { "zx.output", "dsk", "zx.machine", "plus3",
      "a +3DOS disk runs on the +3 (its disk drive): choose the +3" },
    { NULL, NULL, NULL, NULL, NULL },
};

static const IDEToolchainRequirement NO_REQUIREMENTS[] = {
    { NULL, NULL, NULL, NULL, NULL },
};

static CoreStatus tapToTrd(const IDEConversionInput &in, uint8_t **out, size_t *size,
                           CoreError *error)
{
    return fmt_zx_tap_to_trd(in.data, in.size, out, size, error);
}

static CoreStatus tapToDsk(const IDEConversionInput &in, uint8_t **out, size_t *size,
                           CoreError *error)
{
    return fmt_zx_tap_to_dsk(in.data, in.size, out, size, error);
}

static CoreStatus tapToTzx(const IDEConversionInput &in, uint8_t **out, size_t *size,
                           CoreError *error)
{
    return fmt_zx_tap_to_tzx(in.data, in.size, out, size, error);
}

/* A binary as AMSDOS's program on a disk, started where it loads (the conversion's address). */
static CoreStatus binToAmsdos(const IDEConversionInput &in, uint8_t **out, size_t *size,
                              CoreError *error)
{
    return fmt_cpc_amsdos_dsk(in.name, in.data, in.size, (uint16_t)in.address,
                              (uint16_t)in.address, out, size, error);
}

/* The engines of conversions, by the id the catalog's files name. */
static const struct {
    const char  *id;
    IDEConvertFn convert;
} CONVERTERS[] = {
    { "tap-to-trd", tapToTrd },
    { "tap-to-dsk", tapToDsk },
    { "tap-to-tzx", tapToTzx },
    { "amsdos-disk", binToAmsdos },
};

/* The programs the IDE makes of every toolchain's of a platform: the Spectrum's TR-DOS or
 * +3DOS disk of its tape, and its tape as a TZX (D-117). */
static const IDEProgramConversion CONVERSIONS[] = {
    { "zxspectrum", "zx.output", "trd", "tap", "Making a TR-DOS disk", tapToTrd, NULL, 0 },
    { "zxspectrum", "zx.output", "dsk", "tap", "Making a +3DOS disk", tapToDsk, NULL, 0 },
    { "zxspectrum", "zx.output", "tzx", "tap", "Making a TZX tape", tapToTzx, NULL, 0 },
};

/* The platforms: each an emulator of the IDE's own, with its requirements and the editor's
 * language of its CPU's assembly (IDELanguages). */
static const struct {
    const char                    *id;
    const char                    *shortName;   /* its settings', libraries' and folders' */
    const char                    *name;
    const IDEToolchainRequirement *requirements;
    const char                    *assembly;
} PLATFORMS[] = {
    { "msdos", "dos", "MS-DOS", NO_REQUIREMENTS, "x86asm" },
    { "zxspectrum", "zx", "ZX Spectrum", SPECTRUM_REQUIREMENTS, "z80asm" },
    { "zx81", "zx81", "ZX81", NO_REQUIREMENTS, "z80asm" },
    { "zx80", "zx80", "ZX80", NO_REQUIREMENTS, "z80asm" },
    { "amstradcpc", "cpc", "Amstrad CPC", NO_REQUIREMENTS, "z80asm" },
    { "msx", "msx", "MSX", NO_REQUIREMENTS, "z80asm" },
    { "sms", "sms", "Master System", NO_REQUIREMENTS, "z80asm" },
    { "gg", "gg", "Game Gear", NO_REQUIREMENTS, "z80asm" },
    { "sg1000", "sg", "SG-1000", NO_REQUIREMENTS, "z80asm" },
    { "coleco", "coleco", "ColecoVision", NO_REQUIREMENTS, "z80asm" },
    { "nes", "nes", "NES", NO_REQUIREMENTS, "6502asm" },
    { "c64", "c64", "Commodore 64", NO_REQUIREMENTS, "6502asm" },
    { "atari", "atari", "Atari 8-bit", NO_REQUIREMENTS, "6502asm" },
    { "snes", "snes", "SNES", NO_REQUIREMENTS, "65816asm" },
    { "megadrive", "md", "Mega Drive", NO_REQUIREMENTS, "68kasm" },
    { "gb", "gb", "Game Boy", NO_REQUIREMENTS, "sm83asm" },
};

/* ---- Platforms ------------------------------------------------------------------ */

/* Platform `id`'s index, or -1. */
static int findPlatform(const char *id)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(PLATFORMS); i++) {
        if (strcmp(PLATFORMS[i].id, id) == 0) {
            return (int)i;
        }
    }
    return -1;
}

bool IDEToolchains::inList(const char *list, const char *platform)
{
    size_t length = strlen(platform);
    const char *p = list;
    while (*p) {
        size_t n = strcspn(p, ";");
        if (n == length && strncmp(p, platform, n) == 0) {
            return true;
        }
        p += n + (p[n] == ';');
    }
    return false;
}

const char *IDEToolchains::platformName(const char *id)
{
    int i = findPlatform(id);
    return i >= 0 ? PLATFORMS[i].name : id;
}

const char *IDEToolchains::platformShortName(const char *id)
{
    int i = findPlatform(id);
    return i >= 0 ? PLATFORMS[i].shortName : id;
}

const char *IDEToolchains::platformAssembly(const char *id)
{
    int i = findPlatform(id);
    return i >= 0 ? PLATFORMS[i].assembly : NULL;
}

bool IDEToolchains::isPlatform(const char *id)
{
    return findPlatform(id) >= 0;
}

int IDEToolchains::platformCount()
{
    return (int)CORE_ARRAY_COUNT(PLATFORMS);
}

const char *IDEToolchains::platformId(int index)
{
    CORE_ASSERT(index >= 0 && index < platformCount());
    return PLATFORMS[index].id;
}

const IDEToolchainRequirement *IDEToolchains::platformRequirements(const char *platform)
{
    int i = findPlatform(platform);
    return i >= 0 ? PLATFORMS[i].requirements : NO_REQUIREMENTS;
}

IDEConvertFn IDEToolchains::converter(const char *id)
{
    for (size_t i = 0; i < CORE_ARRAY_COUNT(CONVERTERS); i++) {
        if (strcmp(CONVERTERS[i].id, id) == 0) {
            return CONVERTERS[i].convert;
        }
    }
    return NULL;
}

int IDEToolchains::platformToolchains(const char *platform, const IDEToolchain **out, int max)
{
    int i, n = 0;
    for (i = 0; i < count() && n < max; i++) {
        if (strcmp(at(i).platform, platform) == 0) {
            out[n++] = &at(i);
        }
    }
    return n;
}

/* Appends `item` to `out` (`n` of `max` there) unless it is there. */
static int addOnce(const char **out, int n, int max, const char *item)
{
    int j;
    for (j = 0; j < n; j++) {
        if (strcmp(out[j], item) == 0) {
            return n;
        }
    }
    if (n < max) {
        out[n++] = item;
    }
    return n;
}

int IDEToolchains::platformAssemblers(const char *platform, const char **out, int max)
{
    const IDEToolchain *mine[16];
    int i, s, n = 0, count = platformToolchains(platform, mine, (int)CORE_ARRAY_COUNT(mine));
    for (i = 0; i < count; i++) {
        for (s = 0; s < mine[i]->stepCount; s++) {
            if (mine[i]->steps[s].assembler) {
                n = addOnce(out, n, max, mine[i]->steps[s].assembler);
            }
        }
    }
    return n;
}

int IDEToolchains::platformTools(const char *platform, const IDEToolInfo **out, int max)
{
    int i, n = 0;
    for (i = 0; i < IDETools::count() && n < max; i++) {
        if (IDETools::buildsFor(IDETools::at(i), platform)) {
            out[n++] = &IDETools::at(i);
        }
    }
    return n;
}

/* ---- Profiles ------------------------------------------------------------------- */

int IDEToolchains::count()
{
    return IDECatalog::instance().toolchainCount();
}

const IDEToolchain &IDEToolchains::at(int index)
{
    CORE_ASSERT(index >= 0 && index < count());
    return IDECatalog::instance().toolchain(index);
}

const IDEToolchain *IDEToolchains::find(const char *platform, const char *id)
{
    int i;
    for (i = 0; i < count(); i++) {
        if (strcmp(at(i).platform, platform) == 0 && strcmp(at(i).id, id) == 0) {
            return &at(i);
        }
    }
    return NULL;
}

const IDEToolchain *IDEToolchains::ofTool(const IDEToolInfo &tool)
{
    int i, s;
    for (i = 0; i < count(); i++) {
        if (strcmp(at(i).id, tool.id) == 0) {
            return &at(i);
        }
    }
    for (i = 0; i < count(); i++) {
        for (s = 0; s < at(i).stepCount; s++) {
            if (strcmp(at(i).steps[s].tool, tool.id) == 0) {
                return &at(i);
            }
        }
    }
    return NULL;
}

bool IDEToolchains::builds(const IDEToolchain &toolchain, const char *path)
{
    for (int i = 0; i < toolchain.stepCount; i++) {
        if (toolchain.steps[i].sources && matches(toolchain.steps[i].sources, path)) {
            return true;
        }
    }
    return false;
}

/* Whether a profile of `platform` takes `path`. */
static bool platformBuilds(const char *platform, const char *path)
{
    for (int i = 0; i < IDEToolchains::count(); i++) {
        const IDEToolchain &t = IDEToolchains::at(i);
        if (strcmp(t.platform, platform) == 0 && IDEToolchains::builds(t, path)) {
            return true;
        }
    }
    return false;
}

const char *IDEToolchains::platformFor(const char *path, const char *preferred)
{
    if (platformBuilds(preferred, path)) {
        return preferred;
    }
    for (int i = 0; i < platformCount(); i++) {
        if (platformBuilds(platformId(i), path)) {
            return platformId(i);
        }
    }
    return preferred;
}

bool IDEToolchains::matches(const char *patterns, const char *path)
{
    CoreStr     name = core_path_filename(core_str_from_cstr(path));
    const char *p = patterns;

    while (*p) {
        const char *end = strchr(p, ';');
        size_t      len = end ? (size_t)(end - p) : strlen(p);
        if (core_path_match(core_str_make(p, len), name, true)) {
            return true;
        }
        p += end ? len + 1 : len;
    }
    return false;
}

bool IDEToolchains::optionTakes(const IDEToolchainOption &row, const CoreJsonValue &value)
{
    if (!row.value) {
        return true;
    }
    if (value.type == CORE_JSON_BOOL) {
        return strcmp(row.value, value.as.boolean ? "true" : "false") == 0;
    }
    return value.type == CORE_JSON_STRING && strcmp(row.value, value.as.string.ptr) == 0;
}

/* Whether the condition `term` of a `when` holds for `config`. */
static bool termHolds(const char *term, size_t len, const IDEResolvedConfig &config)
{
    static const char TRAIT[] = "trait:";
    const char *equals = (const char *)memchr(term, '=', len), *value;
    bool        other = len > 0 && term[0] == '!';
    char        key[64];
    if (len > sizeof TRAIT - 1 + other &&
        memcmp(term + other, TRAIT, sizeof TRAIT - 1) == 0) {   /* [!]trait:name */
        size_t n = len - (sizeof TRAIT - 1) - other;
        if (n >= sizeof key) {
            return false;
        }
        memcpy(key, term + other + sizeof TRAIT - 1, n);
        key[n] = '\0';
        return IDELibraries::hasTrait(config, key) != other;
    }
    len = equals ? (size_t)(equals - term) : 0;
    if (len == 0 || len >= sizeof key) {
        return false;
    }
    memcpy(key, term, len);
    key[len] = '\0';
    value = config.value(key) ? config.string(key) : NULL;
    other = equals[1] == '!';   /* "!none": anything but none */
    len = strcspn(equals + 1, " ") - (other ? 1 : 0);
    return value && (strlen(value) == len && memcmp(value, equals + 1 + other, len) == 0) !=
                        other;
}

bool IDEToolchains::holds(const char *when, const IDEResolvedConfig *config)
{
    const char *p = when;
    if (!when || !config) {
        return true;
    }
    while (*p) {
        size_t len = strcspn(p, " ");
        if (len > 0 && !termHolds(p, len, *config)) {
            return false;
        }
        p += len + (p[len] == ' ');
    }
    return true;
}

bool IDEToolchains::applies(const IDEToolchainOption &row, const IDEResolvedConfig &config)
{
    const CoreJsonValue *value = config.value(row.setting);
    return value && optionTakes(row, *value) && holds(row.when, &config);
}

const IDEToolchainStep *IDEToolchains::compileStep(const IDEToolchain &toolchain,
                                                   const char *path, const char *assembler,
                                                   const IDEResolvedConfig *config)
{
    int i;
    for (i = 0; i < toolchain.stepCount; i++) {
        const IDEToolchainStep &s = toolchain.steps[i];
        if (s.kind == IDE_STEP_COMPILE && matches(s.sources, path) &&
            (!s.assembler || (assembler && strcmp(s.assembler, assembler) == 0)) &&
            holds(s.when, config)) {
            return &s;
        }
    }
    return NULL;
}

/* Whether `config` gives `c`'s setting its value. */
static bool converts(const IDEProgramConversion &c, const IDEResolvedConfig &config)
{
    const char *value = config.value(c.setting) ? config.string(c.setting) : NULL;
    return value != NULL && strcmp(value, c.value) == 0;
}

const IDEProgramConversion *IDEToolchains::conversion(const IDEToolchain &toolchain,
                                                      const IDEResolvedConfig &config)
{
    for (int i = 0; i < toolchain.conversionCount; i++) {   /* the profile's own first */
        if (converts(toolchain.conversions[i], config)) {
            return &toolchain.conversions[i];
        }
    }
    for (size_t i = 0; i < CORE_ARRAY_COUNT(CONVERSIONS); i++) {
        if (strcmp(CONVERSIONS[i].platform, toolchain.platform) == 0 &&
            converts(CONVERSIONS[i], config)) {
            return &CONVERSIONS[i];
        }
    }
    return NULL;
}

bool IDEToolchains::usesMain(const IDEToolchain &toolchain, const IDEResolvedConfig *config)
{
    return !toolchain.entry && step(toolchain, IDE_STEP_PROGRAM, config) != NULL;
}

const IDEToolchainStep *IDEToolchains::step(const IDEToolchain &toolchain, IDEStepKind kind,
                                            const IDEResolvedConfig *config)
{
    int i;
    for (i = 0; i < toolchain.stepCount; i++) {
        if (toolchain.steps[i].kind == kind && holds(toolchain.steps[i].when, config)) {
            return &toolchain.steps[i];
        }
    }
    return NULL;
}
