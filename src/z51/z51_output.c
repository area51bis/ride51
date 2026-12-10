/*
 * z51/z51_output.c - The program's files: .sna, .bin, .tap, .cdt, .dsk, .rom, .cas, .sms.
 */
#include "z51/z51_internal.h"

#include "core/alloc.h"
#include "fileformat/cpc/fmt_cpc_amsdos.h"
#include "fileformat/cpc/fmt_cpc_cdt.h"
#include "fileformat/cpc/fmt_cpc_sna.h"
#include "fileformat/msx/fmt_msx_cas.h"
#include "fileformat/msx/fmt_msx_rom.h"
#include "fileformat/sms/fmt_sms_rom.h"
#include "fileformat/zx/fmt_zx_sna.h"
#include "fileformat/zx/fmt_zx_tap.h"

#include <stdio.h>
#include <string.h>

/* where the program starts: org, or past the interrupt's table and jump when they go first */
uint16_t z51_start(const Z51 *r)
{
    int32_t v;
    return r->as && z51_asm_symbol(r->as, "@start", &v) ? (uint16_t)v : r->org;
}
/* The CPC's: the 64K (with banks the 128K: the extra 4-7 after it), PC at the start-up past
 * the loading of banks (which sets the rest: the mode, the inks, the interrupt), the
 * firmware's CRTC, the PPI as the firmware leaves it, the model */
static void make_cpc_sna(const Z51 *r, uint8_t *out)
{
    static const uint8_t CRTC[18] = { 63, 40, 46, 0x8E, 38, 0, 25, 30, 0, 7, 0, 0, 0x30, 0 };
    FmtCpcSna s;
    int32_t take;
    memset(&s, 0, sizeof s);
    s.pc = z51_asm_symbol(r->as, "@take", &take) ? (uint16_t)take : z51_start(r);
    s.sp = 0xC000;
    s.im = 1;
    s.mode_register = 0x0D;        /* mode 1, both ROMs off */
    memcpy(s.crtc, CRTC, sizeof CRTC);
    s.ppi_control = 0x82;
    s.model = r->profile == z51_profile(Z51_CPC6128) ? 2 : 0;
    if (r->banks) {
        uint8_t *ram = (uint8_t *)core_alloc_zero(0x20000u);
        memcpy(ram, z51_asm_memory(r->as), 0x10000u);
        for (int b = 4; b < 8; b++) {
            memcpy(ram + 0x10000u + (size_t)(b - 4) * 0x4000u, z51_asm_bank(r->as, b), 0x4000u);
        }
        fmt_cpc_sna_write(&s, ram, 0x20000u, out);
        core_free(ram);
    } else {
        fmt_cpc_sna_write(&s, z51_asm_memory(r->as), 0x10000, out);
    }
}

void z51_make_sna(const Z51 *r, uint8_t *out)
{
    if (!r->as) {
        return;
    }
    if (r->profile->family == Z51_CPC) {
        make_cpc_sna(r, out);
    } else if (r->profile->banks) {
        z51_asm_make_sna128(r->as, z51_start(r), 0, out);
    } else {
        z51_asm_make_sna48(r->as, z51_start(r), out);
    }
}

/* the parts of the memory the program uses (gaps under 64 bytes joined): of the 64K (bank -1; with
 * banks, only under C000h) or of a bank (addresses from C000h) */
static int regions(const Z51 *r, int bank, uint16_t *lo, uint16_t *hi, int max)
{
    int n = 0;
    int32_t top = bank < 0 ? (r->banks ? 0xBFFF : 0xFFFF) : 0x3FFF;
    for (int32_t a = 0; a <= top; a++) {
        if (bank < 0 ? !z51_asm_used(r->as, (uint16_t)a)
                     : !z51_asm_bank_used(r->as, bank, (uint16_t)a)) {
            continue;
        }
        uint16_t at = (uint16_t)(bank < 0 ? a : 0xC000 + a);
        if (n && at - hi[n - 1] <= 64) {
            hi[n - 1] = at;
        } else if (n < max) {
            lo[n] = hi[n] = at, n++;
        }
    }
    return n;
}

size_t z51_make_bin(const Z51 *r, uint8_t *out, size_t cap, uint16_t *start)
{
    uint16_t lo, hi;
    if (!r->as || r->banks || !z51_asm_range(r->as, &lo, &hi) || (size_t)(hi - lo + 1) > cap) {
        return 0;
    }
    memcpy(out, z51_asm_memory(r->as) + lo, (size_t)(hi - lo + 1));
    if (start) {
        *start = lo;
    }
    return (size_t)(hi - lo + 1);
}

/* BASIC: a keyword token and VAL "n" */
static size_t bas_val(uint8_t *b, size_t k, unsigned v)
{
    b[k++] = 0xB0; /* VAL */
    return k + (size_t)snprintf((char *)b + k, 16, "\"%u\"", v);
}
/* : POKE VAL "23388",VAL "v": OUT VAL "32765",VAL "v" (the 128 ROM's BANKM, then the port) */
static size_t bas_page(uint8_t *b, size_t k, unsigned v)
{
    b[k++] = ':', b[k++] = 0xF4; /* POKE */
    k = bas_val(b, k, 23388);
    b[k++] = ',';
    k = bas_val(b, k, v);
    b[k++] = ':', b[k++] = 0xDF; /* OUT */
    k = bas_val(b, k, 32765);
    b[k++] = ',';
    return bas_val(b, k, v);
}

/* 10 CLEAR VAL "n": LOAD ""CODE: ... : RANDOMIZE USR VAL "start" (one LOAD "" CODE for each part of
 * the memory used), then the parts. With banks, each bank's parts after it is paged in (POKE 23388
 * and OUT 32765, as 128K loaders do), and bank 0 back before the start */
size_t z51_make_tap(const Z51 *r, const char *name, uint8_t *out, size_t cap)
{
    if (!r->as) {
        return 0;
    }
    enum { MAXR = 16 };
    uint16_t lo[9][MAXR], hi[9][MAXR]; /* [0]: the 64K; [1 + b]: bank b */
    int n[9] = { 0 };
    n[0] = regions(r, -1, lo[0], hi[0], MAXR);
    for (int b = 0; b < 8 && r->banks; b++) {
        if (b != 2 && b != 5) {
            n[1 + b] = regions(r, b, lo[1 + b], hi[1 + b], MAXR);
        }
    }
    uint16_t clear = r->org;
    for (int i = 0; i < n[0]; i++) {
        if (lo[0][i] >= 0x5E00 && lo[0][i] < clear) {
            clear = lo[0][i];
        }
    }
    uint8_t basic[1024];
    size_t k = 4;
    char num[16];
    basic[k++] = 0xFD; /* CLEAR */
    k = bas_val(basic, k, (unsigned)(clear - 1));
    for (int p = 0; p < 9; p++) {
        if (p && n[p]) {
            k = bas_page(basic, k, 0x10u | (unsigned)(p - 1));
        }
        for (int i = 0; i < n[p]; i++) {
            basic[k++] = ':', basic[k++] = 0xEF, basic[k++] = '"', basic[k++] = '"',
            basic[k++] = 0xAF;
        }
    }
    if (r->banks) {
        k = bas_page(basic, k, 0x10);
    }
    basic[k++] = ':', basic[k++] = 0xF9, basic[k++] = 0xC0,
    basic[k++] = 0xB0; /* RANDOMIZE USR VAL */
    snprintf(num, sizeof num, "\"%u\"", (unsigned)z51_start(r));
    memcpy(basic + k, num, strlen(num)), k += strlen(num);
    basic[k++] = 0x0D;
    basic[0] = 0, basic[1] = 10; /* line 10 */
    basic[2] = (uint8_t)(k - 4), basic[3] = (uint8_t)((k - 4) >> 8);
    size_t at = 0, b;
    if (!(b = fmt_zx_tap_header(out + at, cap - at, FMT_ZX_TAP_PROGRAM, name, (uint16_t)k, 10,
                                (uint16_t)k))) {
        return 0;
    }
    at += b;
    if (!(b = fmt_zx_tap_block(out + at, cap - at, FMT_ZX_TAP_FLAG_DATA, basic, k))) {
        return 0;
    }
    at += b;
    for (int p = 0; p < 9; p++) {
        for (int i = 0; i < n[p]; i++) {
            const uint8_t *src = p ? z51_asm_bank(r->as, p - 1) + (lo[p][i] - 0xC000)
                                   : z51_asm_memory(r->as) + lo[p][i];
            uint16_t len = (uint16_t)(hi[p][i] - lo[p][i] + 1);
            if (!(b = fmt_zx_tap_header(out + at, cap - at, FMT_ZX_TAP_CODE, name, len,
                                        lo[p][i], 32768))) {
                return 0;
            }
            at += b;
            if (!(b = fmt_zx_tap_block(out + at, cap - at, FMT_ZX_TAP_FLAG_DATA, src, len))) {
                return 0;
            }
            at += b;
        }
    }
    return at;
}

size_t z51_sna_size(const Z51 *r)
{
    if (r->profile->family == Z51_CPC) {
        return FMT_CPC_SNA_HEADER + (r->banks ? 0x20000u : 0x10000u);
    }
    return r->profile->banks ? FMT_ZX_SNA128_SIZE : FMT_ZX_SNA48_SIZE;
}

/* ---- The outputs, by format ------------------------------------------------------- */

#define OUTPUT_CAP 0x30000u   /* the largest: a 128K .sna, a .tap of 128K */

static bool output_sna(const Z51 *r, const char *name, uint8_t **out, size_t *size, char *why,
                       size_t cap)
{
    CORE_UNUSED(name);
    if (r->profile->family == Z51_CPC && r->rom) {
        snprintf(why, cap, "a CPC program that imports \"rom\" runs from a tape or a disk: "
                           "a snapshot has not the firmware set up");
        return false;
    }
    *size = z51_sna_size(r);
    *out = (uint8_t *)core_alloc(*size);
    z51_make_sna(r, *out);
    return true;
}

static bool output_tap(const Z51 *r, const char *name, uint8_t **out, size_t *size, char *why,
                       size_t cap)
{
    char tape_name[11];
    snprintf(tape_name, sizeof tape_name, "%s", name);
    *out = (uint8_t *)core_alloc(OUTPUT_CAP);
    *size = z51_make_tap(r, tape_name, *out, OUTPUT_CAP);
    if (*size == 0) {
        snprintf(why, cap, "the tape does not fit in %u bytes", OUTPUT_CAP);
    }
    return *size != 0;
}

static bool output_bin(const Z51 *r, const char *name, uint8_t **out, size_t *size, char *why,
                       size_t cap)
{
    CORE_UNUSED(name);
    *out = (uint8_t *)core_alloc(0x10000u);
    *size = z51_make_bin(r, *out, 0x10000u, NULL);
    if (*size == 0) {
        snprintf(why, cap, "a .bin holds 64K, and this program has banks");
    }
    return *size != 0;
}

/* The CPC's files (D-087): the first RUN" loads, from the code's start, run at the start-up;
 * with banks, each bank (NAME.B4...: at 4000h) and its memory from 8000h (NAME.B2) after it,
 * which the start-up loads. */
typedef struct CpcFiles {
    char            name[FMT_CPC_AMSDOS_NAME + 1];
    char            names[6][16];      /* the tape's: NAME, NAME.B4..., NAME.B2 */
    char            exts[6][4];        /* the disk's: BIN, B4..., B2 */
    FmtCpcCdtFile file[6];
    unsigned        count;
} CpcFiles;

/* The last byte used in [from, to) of the 64K (bank -1) or a bank (at 4000h); -1 none. */
static int32_t last_used(const Z51 *r, int bank, int32_t from, int32_t to)
{
    for (int32_t a = to - 1; a >= from; a--) {
        if (bank < 0 ? z51_asm_used(r->as, (uint16_t)a)
                     : z51_asm_bank_used(r->as, bank, (uint16_t)(a - from))) {
            return a;
        }
    }
    return -1;
}

static void cpc_add(CpcFiles *f, const char *ext, uint16_t load, uint16_t exec,
                    const uint8_t *data, size_t length)
{
    unsigned i = f->count++;
    snprintf(f->exts[i], sizeof f->exts[i], "%s", ext);
    snprintf(f->names[i], sizeof f->names[i], i == 0 ? "%s" : "%s.%s", f->name, ext);
    f->file[i] = (FmtCpcCdtFile){ f->names[i], FMT_CPC_CDT_BINARY, load, exec, data, length };
}

static bool cpc_files(const Z51 *r, CpcFiles *f, char *why, size_t cap)
{
    static const char *const EXT[] = { "B4", "B5", "B6", "B7" };
    uint16_t lo, hi;
    memset(f, 0, sizeof *f);
    fmt_cpc_amsdos_name(r->name, f->name);
    if (!z51_asm_range(r->as, &lo, &hi) || hi >= r->profile->loaded) {
        snprintf(why, cap, "the program goes past A5FFh, where the firmware still is while it "
                           "loads (put it lower with --org)");
        return false;
    }
    if (!r->banks) {
        cpc_add(f, "BIN", lo, z51_start(r), z51_asm_memory(r->as) + lo, (size_t)(hi + 1 - lo));
        return true;
    }
    int32_t low = last_used(r, -1, lo, 0x4000);
    int32_t high = last_used(r, -1, 0x8000, (int32_t)r->profile->loaded);
    cpc_add(f, "BIN", lo, z51_start(r), z51_asm_memory(r->as) + lo, (size_t)(low + 1 - lo));
    for (int b = 4; b < 8; b++) {
        int32_t last = last_used(r, b, 0x4000, 0x8000);
        if (last >= 0) {
            cpc_add(f, EXT[b - 4], 0x4000, 0, z51_asm_bank(r->as, b),
                    (size_t)(last + 1 - 0x4000));
        }
    }
    if (high >= 0) {
        cpc_add(f, "B2", 0x8000, 0, z51_asm_memory(r->as) + 0x8000, (size_t)(high + 1 - 0x8000));
    }
    return true;
}

static bool output_cdt(const Z51 *r, const char *name, uint8_t **out, size_t *size, char *why,
                       size_t cap)
{
    CpcFiles f;
    CORE_UNUSED(name);
    if (!cpc_files(r, &f, why, cap)) {
        return false;
    }
    *out = fmt_cpc_cdt_files(f.file, f.count, size);
    return true;
}

static bool output_dsk(const Z51 *r, const char *name, uint8_t **out, size_t *size, char *why,
                       size_t cap)
{
    CpcFiles f;
    FmtCpcAmsdosFile files[6];
    CoreError err;
    uint8_t *first;
    int32_t disk;
    bool ok = true;
    CORE_UNUSED(name);
    if (!cpc_files(r, &f, why, cap)) {
        return false;
    }
    /* the first file with @load.disk set: its start-up loads the rest with AMSDOS */
    first = (uint8_t *)core_alloc(f.file[0].length);
    memcpy(first, f.file[0].data, f.file[0].length);
    if (z51_asm_symbol(r->as, "@load.disk", &disk)) {
        first[disk - f.file[0].load] = 1;
    }
    f.file[0].data = first;
    for (unsigned i = 0; i < f.count; i++) {
        files[i] = (FmtCpcAmsdosFile){ f.exts[i], f.file[i].data, f.file[i].length,
                                         f.file[i].load, f.file[i].exec };
    }
    if (fmt_cpc_amsdos_dsk_files(f.name, files, f.count, out, size, &err) != CORE_STATUS_OK) {
        snprintf(why, cap, "%s", err.message);
        ok = false;
    }
    core_free(first);
    return ok;
}

/* The MSX's (16 §6): the memory used, from its first byte, below the BIOS's work area (which
 * loading uses) */
static bool msx_range(const Z51 *r, uint16_t *lo, uint16_t *hi, char *why, size_t cap)
{
    if (!z51_asm_range(r->as, lo, hi) || *hi >= r->profile->loaded) {
        snprintf(why, cap, "the program goes past %04Xh, the BIOS's work area",
                 (unsigned)r->profile->loaded - 1u);
        return false;
    }
    return true;
}

/* a cartridge whose start copies the program to the RAM */
static bool output_rom(const Z51 *r, const char *name, uint8_t **out, size_t *size, char *why,
                       size_t cap)
{
    uint16_t lo, hi;
    CORE_UNUSED(name);
    if (!msx_range(r, &lo, &hi, why, cap)) {
        return false;
    }
    *out = fmt_msx_rom_program(lo, z51_start(r), z51_asm_memory(r->as) + lo,
                               (size_t)(hi + 1 - lo), (uint16_t)r->profile->loaded, size);
    if (!*out) {
        snprintf(why, cap, "a cartridge's program runs from 8000h and its copy passes through the "
                           "RAM past its end: %u bytes from %04Xh do not fit (make a .cas)",
                 (unsigned)(hi + 1 - lo), (unsigned)lo);
        return false;
    }
    return true;
}

/* a binary BLOAD"CAS:",R loads and runs */
static bool output_cas(const Z51 *r, const char *name, uint8_t **out, size_t *size, char *why,
                       size_t cap)
{
    uint16_t lo, hi;
    if (!msx_range(r, &lo, &hi, why, cap)) {
        return false;
    }
    *out = fmt_msx_cas_binary(name, lo, z51_start(r), z51_asm_memory(r->as) + lo,
                              (size_t)(hi + 1 - lo), size);
    return true;
}

/* A Master System cartridge: the ROM as the program made it (the code in the ROM), or one whose
 * code copies the program to the RAM, its vectors jumping to the program's handlers */
static bool output_sms(const Z51 *r, const char *name, uint8_t **out, size_t *size, char *why,
                       size_t cap)
{
    int32_t end, isr, nmi;
    CORE_UNUSED(name);
    if (r->in_rom) {
        if (!z51_asm_symbol(r->as, "@rom.end", &end) ||
            !(*out = fmt_sms_rom_image(z51_asm_memory(r->as), (size_t)end, size))) {
            snprintf(why, cap, "the ROM's code does not fit under its header (7FF0h)");
            return false;
        }
        return true;
    }
    if (!z51_asm_symbol(r->as, "@common.end", &end) || !z51_asm_symbol(r->as, "@isr", &isr) ||
        !z51_asm_symbol(r->as, "@nmi", &nmi) ||
        !(*out = fmt_sms_rom_program(r->org, z51_start(r), (uint16_t)isr, (uint16_t)nmi,
                                     z51_asm_memory(r->as) + r->org, (size_t)(end - r->org),
                                     size))) {
        snprintf(why, cap, "the program does not fit in the RAM (%04Xh-%04Xh, %u bytes for the "
                           "stack): put its code in the ROM (--code rom)",
                 (unsigned)r->org, (unsigned)r->profile->top - 1u, FMT_SMS_ROM_STACK);
        return false;
    }
    return true;
}

static const struct {
    const char *format;
    bool (*make)(const Z51 *r, const char *name, uint8_t **out, size_t *size, char *why,
                 size_t cap);
} OUTPUTS[] = {
    { "sna", output_sna }, { "tap", output_tap }, { "bin", output_bin },
    { "cdt", output_cdt }, { "dsk", output_dsk }, { "rom", output_rom }, { "cas", output_cas },
    { "sms", output_sms },
};

/* Whether `format` is in the profile's list (';' between). */
static bool profile_makes(const Z51Profile *p, const char *format)
{
    size_t length = strlen(format);
    const char *at = p->outputs;
    while (*at) {
        size_t n = strcspn(at, ";");
        if (n == length && !strncmp(at, format, n)) {
            return true;
        }
        at += n + (at[n] == ';');
    }
    return false;
}

bool z51_make_output(const Z51 *r, const char *format, const char *name, uint8_t **out,
                     size_t *size, char *why, size_t cap)
{
    *out = NULL;
    *size = 0;
    if (!r->as) {
        snprintf(why, cap, "the program was not built");
        return false;
    }
    for (size_t i = 0; i < CORE_ARRAY_COUNT(OUTPUTS); i++) {
        if (!strcmp(OUTPUTS[i].format, format) && profile_makes(r->profile, format)) {
            if (!OUTPUTS[i].make(r, name, out, size, why, cap)) {
                core_free(*out);
                *out = NULL;
                return false;
            }
            return true;
        }
    }
    {
        char list[64];
        size_t k = 0;
        for (const char *at = r->profile->outputs; *at && k + 4 < sizeof list; at++) {
            k += (size_t)snprintf(list + k, sizeof list - k, *at == ';' ? ", ." : "%c", *at);
        }
        snprintf(why, cap, "the extension says the format: %s makes .%s, not .%s",
                 r->profile->name, list, format);
    }
    return false;
}
