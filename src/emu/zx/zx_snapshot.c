/*
 * emu/zx/zx_snapshot.c - Snapshots (see zx_snapshot.h).
 *
 * Loading reads the file into a State first and applies it only when the
 * whole file made sense.
 */
#include "emu/zx/zx_snapshot.h"

#include "core/alloc.h"
#include "core/bytes.h"
#include "core/inflate.h"
#include "fileformat/zx/fmt_zx_sna.h"

#include <ctype.h>
#include <string.h>

#define RAM_48K      (3u * ZX_PAGE_SIZE)
#define SNA_HEADER   FMT_ZX_SNA_HEADER
#define Z80_V1       30u
#define Z80_V2_EXTRA 23u
#define Z80_V3_EXTRA 54u
#define Z80_RAW_PAGE 0xFFFFu
#define Z80_MODIFIED 0x80u   /* byte 37: a modified type (the 128K's is the +2) */
#define Z80_1FFD     86u     /* version 3 with 55 extra bytes: the last OUT to 1FFDh */

typedef struct State {
    const ZxModel *model;
    Z80Regs  regs;
    uint8_t  ram[ZX_MAX_BANKS * ZX_PAGE_SIZE];   /* bank n at n x 16 KB */
    uint8_t  border;
    uint8_t  port_7ffd;
    uint8_t  port_1ffd;
    uint8_t  ay_selected;
    uint8_t  ay[16];
    bool     has_tstate;
    uint32_t tstate;
    bool     kempston;
    bool     issue2;
    bool     has_szx;      /* what only SZX keeps: */
    bool     late;
    bool     halted;
    uint16_t memptr;
    bool     dos_paged;    /* TR-DOS's ROM paged in (SNA, SZX's B128) */
    bool     has_beta;     /* SZX's B128: the interface's registers */
    bool     has_plus3;    /* SZX's +3: its motor */
    bool     motor;
    bool     beta_step_in;
    uint8_t  beta[6];      /* system, track, sector, data, status (BETA_*) */
} State;

/* SZX's B128 (and State.beta): the registers after its flags dword. */
enum { BETA_SYSTEM, BETA_TRACK, BETA_SECTOR, BETA_DATA, BETA_STATUS };

static bool has_extension(const char *name, const char *extension)
{
    size_t n = strlen(name), e = strlen(extension), i;
    if (n < e) {
        return false;
    }
    for (i = 0; i < e; i++) {
        if (tolower((unsigned char)name[n - e + i]) != extension[i]) {
            return false;
        }
    }
    return true;
}

bool zx_snapshot_format_of(const char *name, ZxSnapshotFormat *format)
{
    if (has_extension(name, ".sna")) {
        *format = ZX_SNAPSHOT_SNA;
        return true;
    }
    if (has_extension(name, ".z80")) {
        *format = ZX_SNAPSHOT_Z80;
        return true;
    }
    if (has_extension(name, ".szx")) {
        *format = ZX_SNAPSHOT_SZX;
        return true;
    }
    return false;
}

/* The Z80 format's hardware types: a model by version (2, or 3 and
 * later). */
static const struct Z80Hardware {
    uint8_t        type;
    bool           v2;
    const ZxModel *model;
} Z80_HARDWARE[] = {
    { 0, true, &zx_model_48k },  { 1, true, &zx_model_48k },     /* 48K, with Interface 1 */
    { 3, true, &zx_model_128k }, { 4, true, &zx_model_128k },    /* 128K, with Interface 1 */
    { 7, true, &zx_model_plus3 }, { 8, true, &zx_model_plus3 },  /* +3 (8: as some wrote it) */
    { 0, false, &zx_model_48k }, { 1, false, &zx_model_48k },    /* 48K, with Interface 1 */
    { 3, false, &zx_model_48k },                                 /* 48K with MGT */
    { 4, false, &zx_model_128k }, { 5, false, &zx_model_128k },  /* 128K, with Interface 1 */
    { 6, false, &zx_model_128k }, { 12, false, &zx_model_128k }, /* 128K with MGT, +2 */
    { 9, false, &zx_model_pentagon },                            /* Pentagon 128 */
    { 7, false, &zx_model_plus3 }, { 8, false, &zx_model_plus3 },
    { 13, false, &zx_model_plus2a },                             /* +2A */
};

/* The bank a Z80 page holds for `model` (-1: not one of its banks): the
 * 48K's 4, 5, 8 are its banks at 8000h, C000h, 4000h; the 128K's 3-10
 * are banks 0-7. */
static int bank_of_page(const ZxModel *model, uint8_t page)
{
    if (model->bank_count == 3) {
        return page == 8 ? 0 : page == 4 ? 1 : page == 5 ? 2 : -1;
    }
    return page >= 3 && page < 3u + model->bank_count ? page - 3 : -1;
}

static uint8_t page_of_bank(const ZxModel *model, unsigned bank)
{
    static const uint8_t PAGES_48K[3] = { 8, 4, 5 };
    return model->bank_count == 3 ? PAGES_48K[bank] : (uint8_t)(bank + 3u);
}

/* ---- Z80 compression ------------------------------------------------------------ */

size_t zx_snapshot_compress_bound(size_t size)
{
    return 2 * size + 4;          /* worst case: pairs of ED, 4 bytes each */
}

size_t zx_snapshot_compress(const uint8_t *in, size_t size, uint8_t *out)
{
    size_t i = 0, o = 0;
    while (i < size) {
        uint8_t b = in[i];
        size_t run = 1;
        while (i + run < size && in[i + run] == b && run < 255) {
            run++;
        }
        if (run >= 5 || (b == 0xED && run >= 2)) {
            out[o++] = 0xED;
            out[o++] = 0xED;
            out[o++] = (uint8_t)run;
            out[o++] = b;
            i += run;
        } else {
            out[o++] = b;
            i++;
            if (b == 0xED && i < size) {
                out[o++] = in[i++];       /* the byte after a lone ED is never a run */
            }
        }
    }
    return o;
}

bool zx_snapshot_expand(const uint8_t *in, size_t in_size, uint8_t *out, size_t size)
{
    size_t i = 0, o = 0;
    while (o < size) {
        if (i + 3 < in_size && in[i] == 0xED && in[i + 1] == 0xED) {
            size_t run = in[i + 2];
            if (o + run > size) {
                return false;
            }
            memset(out + o, in[i + 3], run);
            o += run;
            i += 4;
        } else if (i < in_size) {
            out[o++] = in[i++];
        } else {
            return false;
        }
    }
    return true;
}

/* ---- Loading ------------------------------------------------------------------------ */

/* The SNA's model by its size. */
static const ZxModel *sna_model(size_t size)
{
    if (size == FMT_ZX_SNA48_SIZE) {
        return &zx_model_48k;
    }
    if (size == FMT_ZX_SNA128_SIZE || size == FMT_ZX_SNA128_MAX) {
        return &zx_model_128k;
    }
    return NULL;
}

static void regs_from_sna(const FmtZxSnaRegs *h, State *s)
{
    Z80Regs *r = &s->regs;
    r->i = h->i;
    r->hl2.w = h->hl2;
    r->de2.w = h->de2;
    r->bc2.w = h->bc2;
    r->af2.w = h->af2;
    r->hl.w = h->hl;
    r->de.w = h->de;
    r->bc.w = h->bc;
    r->iy.w = h->iy;
    r->ix.w = h->ix;
    r->iff2 = h->iff2 ? 1u : 0u;
    r->iff1 = r->iff2;
    r->r = h->r;
    r->af.w = h->af;
    r->sp.w = h->sp;
    r->im = h->im;
    s->border = h->border;
}

/* The 128K's: banks 5, 2 and the paged one, PC, 7FFDh, then the others. */
static CoreStatus load_sna128(const uint8_t *d, size_t size, State *s, CoreError *error)
{
    size_t at = FMT_ZX_SNA48_SIZE;
    uint8_t paged;
    unsigned bank;
    s->regs.pc.w = core_get_le16(d + at);
    s->port_7ffd = d[at + 2];
    s->dos_paged = d[at + 3] != 0;
    paged = s->port_7ffd & 7u;
    memcpy(s->ram + 5u * ZX_PAGE_SIZE, d + SNA_HEADER, ZX_PAGE_SIZE);
    memcpy(s->ram + 2u * ZX_PAGE_SIZE, d + SNA_HEADER + ZX_PAGE_SIZE, ZX_PAGE_SIZE);
    memcpy(s->ram + paged * ZX_PAGE_SIZE, d + SNA_HEADER + 2u * ZX_PAGE_SIZE, ZX_PAGE_SIZE);
    at += 4;
    for (bank = 0; bank < 8; bank++) {
        if (bank == 5 || bank == 2 || bank == paged) {
            continue;
        }
        if (size - at < ZX_PAGE_SIZE) {
            return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                                  "SNA: %zu bytes for a 128K snapshot whose bank %u is paged",
                                  size, (unsigned)paged);
        }
        memcpy(s->ram + bank * ZX_PAGE_SIZE, d + at, ZX_PAGE_SIZE);
        at += ZX_PAGE_SIZE;
    }
    return CORE_STATUS_OK;
}

static CoreStatus load_sna(const ZxMachine *m, const uint8_t *d, size_t size, State *s,
                           CoreError *error)
{
    Z80Regs *r = &s->regs;
    FmtZxSnaRegs h;
    s->model = sna_model(size);
    if (s->model == NULL) {
        return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                              "SNA: %zu bytes; a 48K snapshot has %u, a 128K one %u or %u",
                              size, FMT_ZX_SNA48_SIZE, FMT_ZX_SNA128_SIZE,
                              FMT_ZX_SNA128_MAX);
    }
    fmt_zx_sna_read_header(d, &h);
    regs_from_sna(&h, s);
    if (s->model->bank_count == 8) {
        /* on a +2A, the 128K's ROMs are its ROM 0 (the editor) and 3 (the 48K BASIC) */
        if ((m->model->devices & ZX_DEVICE_PAGING_1FFD) && (d[FMT_ZX_SNA48_SIZE + 2] & 0x10u)) {
            s->port_1ffd = 0x04u;
        }
        return load_sna128(d, size, s, error);
    }
    memcpy(s->ram, d + SNA_HEADER, RAM_48K);
    /* RETN: PC from the stack */
    {
        uint16_t lo = r->sp.w, hi = (uint16_t)(r->sp.w + 1u);
        uint8_t pcl = lo >= ZX_PAGE_SIZE ? s->ram[lo - ZX_PAGE_SIZE] : m->rom[lo];
        uint8_t pch = hi >= ZX_PAGE_SIZE ? s->ram[hi - ZX_PAGE_SIZE] : m->rom[hi];
        r->pc.w = (uint16_t)(pcl | (pch << 8));
    }
    r->sp.w = (uint16_t)(r->sp.w + 2u);
    return CORE_STATUS_OK;
}

static CoreStatus load_z80_pages(const uint8_t *d, size_t size, size_t at, State *s,
                                 CoreError *error)
{
    const ZxModel *model = s->model;
    unsigned loaded = 0, bank;
    while (at < size) {
        uint16_t length;
        uint8_t page;
        int target;
        const uint8_t *data;
        size_t data_size;
        uint8_t *out;
        if (size - at < 3) {
            return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                                  "Z80: a page's header is cut at byte %zu", at);
        }
        length = core_get_le16(d + at);
        page = d[at + 2];
        at += 3;
        data_size = length == Z80_RAW_PAGE ? ZX_PAGE_SIZE : length;
        if (size - at < data_size) {
            return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                                  "Z80: page %u is cut (%zu of %zu bytes)", page, size - at,
                                  data_size);
        }
        data = d + at;
        at += data_size;
        target = bank_of_page(model, page);
        if (target < 0) {
            continue;                       /* ROM pages of interfaces */
        }
        out = s->ram + (size_t)target * ZX_PAGE_SIZE;
        if (length == Z80_RAW_PAGE) {
            memcpy(out, data, ZX_PAGE_SIZE);
        } else if (!zx_snapshot_expand(data, data_size, out, ZX_PAGE_SIZE)) {
            return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                                  "Z80: page %u does not expand to 16 KB", page);
        }
        loaded |= 1u << target;
    }
    for (bank = 0; bank < model->bank_count; bank++) {
        if (!(loaded & (1u << bank))) {
            return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                                  "Z80: page %u (the %s's bank %u) is not there",
                                  page_of_bank(model, bank), model->name, bank);
        }
    }
    return CORE_STATUS_OK;
}

/* The model of a version 2 or 3 file's hardware type, or NULL. */
static const ZxModel *z80_model(uint8_t type, bool v2, bool modified)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(Z80_HARDWARE); i++) {
        const struct Z80Hardware *h = &Z80_HARDWARE[i];
        if (h->type == type && h->v2 == v2) {
            /* a modified 48K is a 16K (not emulated); a modified 128K a +2 */
            return modified && h->model->bank_count == 3 ? NULL : h->model;
        }
    }
    return NULL;
}

/* Version 3's T-state counter: a count down within each quarter frame. */
static uint32_t tstate_from_z80(const ZxModel *model, uint16_t low, uint8_t high)
{
    uint32_t quarter = model->frame_tstates / 4u;
    return (((high + 1u) % 4u) + 1u) * quarter - (low + 1u);
}

static void tstate_to_z80(const ZxModel *model, uint32_t t, uint8_t *out)
{
    uint32_t quarter = model->frame_tstates / 4u;
    t %= model->frame_tstates;
    core_put_le16(out, (uint16_t)(quarter - (t % quarter) - 1u));
    out[2] = (uint8_t)((t / quarter + 3u) % 4u);
}

static CoreStatus load_z80(const uint8_t *d, size_t size, State *s, CoreError *error)
{
    Z80Regs *r = &s->regs;
    uint8_t flags;
    if (size < Z80_V1) {
        return core_error_set(error, CORE_STATUS_PARSE_ERROR, "Z80: %zu bytes, no header",
                              size);
    }
    flags = d[12] == 0xFF ? 1u : d[12];
    r->af.b.h = d[0];
    r->af.b.l = d[1];
    r->bc.w = core_get_le16(d + 2);
    r->hl.w = core_get_le16(d + 4);
    r->pc.w = core_get_le16(d + 6);
    r->sp.w = core_get_le16(d + 8);
    r->i = d[10];
    r->r = (uint8_t)((d[11] & 0x7Fu) | ((flags & 1u) << 7));
    s->border = (flags >> 1) & 7u;
    r->de.w = core_get_le16(d + 13);
    r->bc2.w = core_get_le16(d + 15);
    r->de2.w = core_get_le16(d + 17);
    r->hl2.w = core_get_le16(d + 19);
    r->af2.b.h = d[21];
    r->af2.b.l = d[22];
    r->iy.w = core_get_le16(d + 23);
    r->ix.w = core_get_le16(d + 25);
    r->iff1 = d[27] ? 1u : 0u;
    r->iff2 = d[28] ? 1u : 0u;
    r->im = d[29] & 3u;
    s->kempston = (d[29] >> 6) == 1u;
    s->issue2 = (d[29] & 0x04u) != 0;
    if (r->pc.w != 0) {                                     /* version 1 */
        const uint8_t *data = d + Z80_V1;
        s->model = &zx_model_48k;
        size_t data_size = size - Z80_V1;
        if (!(flags & 0x20u)) {
            if (data_size < RAM_48K) {
                return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                                      "Z80: version 1 memory is cut (%zu bytes)", data_size);
            }
            memcpy(s->ram, data, RAM_48K);
        } else if (!zx_snapshot_expand(data, data_size, s->ram, RAM_48K)) {
            return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                                  "Z80: version 1 memory does not expand to 48 KB");
        }
        return CORE_STATUS_OK;
    }
    {
        size_t extra, header;
        uint8_t hardware;
        bool v2;
        if (size < Z80_V1 + 2) {
            return core_error_set(error, CORE_STATUS_PARSE_ERROR, "Z80: header cut");
        }
        extra = core_get_le16(d + 30);
        header = Z80_V1 + 2 + extra;
        if ((extra != Z80_V2_EXTRA && extra != Z80_V3_EXTRA && extra != Z80_V3_EXTRA + 1) ||
            size < header) {
            return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                                  "Z80: extra header of %zu bytes", extra);
        }
        v2 = extra == Z80_V2_EXTRA;
        hardware = d[34];
        s->model = z80_model(hardware, v2, (d[37] & Z80_MODIFIED) != 0);
        if (s->model == NULL) {
            return core_error_set(error, CORE_STATUS_UNSUPPORTED,
                                  "Z80: hardware type %u%s is not a 48K, a 128K, a +2A, a +3 or "
                                  "a Pentagon",
                                  hardware, (d[37] & Z80_MODIFIED) ? " (modified)" : "");
        }
        r->pc.w = core_get_le16(d + 32);
        if (s->model->devices & ZX_DEVICE_PAGING) {
            s->port_7ffd = d[35];
        }
        if ((s->model->devices & ZX_DEVICE_PAGING_1FFD) && extra == Z80_V3_EXTRA + 1) {
            s->port_1ffd = d[Z80_1FFD];
        }
        if (s->model->devices & ZX_DEVICE_AY) {
            s->ay_selected = d[38];
            memcpy(s->ay, d + 39, sizeof s->ay);
        }
        if (!v2) {
            s->tstate = tstate_from_z80(s->model, core_get_le16(d + 55), d[57]);
            s->has_tstate = s->tstate < s->model->frame_tstates;
        }
        return load_z80_pages(d, size, header, s, error);
    }
}

/* ---- SZX ------------------------------------------------------------------------------ */

#define SZX_HEADER     8u
#define SZX_Z80R       37u
#define SZX_SPCR       8u
#define SZX_AY         18u
#define SZX_COMPRESSED 0x01u   /* RAMP: the page is a zlib stream */
#define SZX_LATE       0x01u   /* header: late timings */
#define SZX_HALTED     0x02u   /* Z80R */
#define SZX_AY_128     0x02u   /* AY: the 128K's */
#define SZX_B128       10u     /* B128: flags, drives, the five registers */
#define SZX_PLUS3      2u      /* +3: the drives, the motor */
#define SZX_BETA_CONNECTED 0x01u
#define SZX_BETA_PAGED     0x04u
#define SZX_BETA_SEEKLOWER 0x10u

/* SZX's machine ids and our models (the +2 runs as a 128K; 4: the +2A,
 * 5: the +3; 7: the Pentagon 128). */
static const struct SzxMachine {
    uint8_t        id;
    const ZxModel *model;
} SZX_MACHINES[] = {
    { 1, &zx_model_48k }, { 2, &zx_model_128k }, { 3, &zx_model_128k },
    { 4, &zx_model_plus2a }, { 5, &zx_model_plus3 }, { 7, &zx_model_pentagon },
};

static const ZxModel *szx_model(const uint8_t *d, size_t size)
{
    size_t i;
    if (size < SZX_HEADER || memcmp(d, "ZXST", 4) != 0) {
        return NULL;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(SZX_MACHINES); i++) {
        if (SZX_MACHINES[i].id == d[6]) {
            return SZX_MACHINES[i].model;
        }
    }
    return NULL;
}

/* SZX numbers RAM as the 128K's banks: the 48K's are 5, 2 and 0. */
static int szx_bank(const ZxModel *model, uint8_t page)
{
    if (model->bank_count == 3) {
        return page == 5 ? 0 : page == 2 ? 1 : page == 0 ? 2 : -1;
    }
    return page < model->bank_count ? (int)page : -1;
}

static uint8_t szx_page(const ZxModel *model, unsigned bank)
{
    static const uint8_t PAGES_48K[3] = { 5, 2, 0 };
    return model->bank_count == 3 ? PAGES_48K[bank] : (uint8_t)bank;
}

static void szx_registers(const uint8_t *b, State *s)
{
    Z80Regs *r = &s->regs;
    uint32_t cycles = core_get_le32(b + 29);
    r->af.w = core_get_le16(b);
    r->bc.w = core_get_le16(b + 2);
    r->de.w = core_get_le16(b + 4);
    r->hl.w = core_get_le16(b + 6);
    r->af2.w = core_get_le16(b + 8);
    r->bc2.w = core_get_le16(b + 10);
    r->de2.w = core_get_le16(b + 12);
    r->hl2.w = core_get_le16(b + 14);
    r->ix.w = core_get_le16(b + 16);
    r->iy.w = core_get_le16(b + 18);
    r->sp.w = core_get_le16(b + 20);
    r->pc.w = core_get_le16(b + 22);
    r->i = b[24];
    r->r = b[25];
    r->iff1 = b[26] ? 1u : 0u;
    r->iff2 = b[27] ? 1u : 0u;
    r->im = b[28] & 3u;
    s->has_tstate = cycles < s->model->frame_tstates;
    s->tstate = cycles;
    s->halted = (b[34] & SZX_HALTED) != 0;
    s->memptr = core_get_le16(b + 35);
}

/* A RAMP block's page into its bank. */
static CoreStatus szx_page_load(const uint8_t *b, size_t length, State *s, unsigned *loaded,
                                CoreError *error)
{
    int bank = szx_bank(s->model, b[2]);
    uint8_t *out;
    size_t got = 0;
    if (bank < 0) {
        return CORE_STATUS_OK;                  /* not one of the model's */
    }
    out = s->ram + (size_t)bank * ZX_PAGE_SIZE;
    if (core_get_le16(b) & SZX_COMPRESSED) {
        if (core_zlib_inflate(b + 3, length - 3, out, ZX_PAGE_SIZE, &got, NULL) !=
                CORE_STATUS_OK || got != ZX_PAGE_SIZE) {
            return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                                  "SZX: page %u does not expand to 16 KB", b[2]);
        }
    } else if (length - 3 != ZX_PAGE_SIZE) {
        return core_error_set(error, CORE_STATUS_PARSE_ERROR, "SZX: page %u is %zu bytes",
                              b[2], length - 3);
    } else {
        memcpy(out, b + 3, ZX_PAGE_SIZE);
    }
    *loaded |= 1u << bank;
    return CORE_STATUS_OK;
}

/* SZX's blocks read, by id (others are skipped). */
typedef CoreStatus (*SzxBlockFn)(const uint8_t *b, uint32_t length, State *s, unsigned *loaded,
                                 CoreError *error);

static CoreStatus szx_z80r(const uint8_t *b, uint32_t length, State *s, unsigned *loaded,
                           CoreError *error)
{
    CORE_UNUSED(length);
    CORE_UNUSED(loaded);
    CORE_UNUSED(error);
    szx_registers(b, s);
    return CORE_STATUS_OK;
}

static CoreStatus szx_spcr(const uint8_t *b, uint32_t length, State *s, unsigned *loaded,
                           CoreError *error)
{
    CORE_UNUSED(length);
    CORE_UNUSED(loaded);
    CORE_UNUSED(error);
    s->border = b[0] & 7u;
    s->port_7ffd = b[1];
    s->port_1ffd = (s->model->devices & ZX_DEVICE_PAGING_1FFD) ? b[2] : 0u;
    return CORE_STATUS_OK;
}

static CoreStatus szx_ramp(const uint8_t *b, uint32_t length, State *s, unsigned *loaded,
                           CoreError *error)
{
    return szx_page_load(b, length, s, loaded, error);
}

static CoreStatus szx_ay(const uint8_t *b, uint32_t length, State *s, unsigned *loaded,
                         CoreError *error)
{
    CORE_UNUSED(length);
    CORE_UNUSED(loaded);
    CORE_UNUSED(error);
    s->ay_selected = b[1];
    memcpy(s->ay, b + 2, sizeof s->ay);
    return CORE_STATUS_OK;
}

/* The Beta 128: whether TR-DOS is paged in, the seek's direction, the
 * registers (a custom ROM after them is not taken: the model's is). */
static CoreStatus szx_b128(const uint8_t *b, uint32_t length, State *s, unsigned *loaded,
                           CoreError *error)
{
    uint32_t flags = core_get_le32(b);
    CORE_UNUSED(length);
    CORE_UNUSED(loaded);
    CORE_UNUSED(error);
    s->has_beta = true;
    s->dos_paged = (flags & SZX_BETA_PAGED) != 0;
    s->beta_step_in = !(flags & SZX_BETA_SEEKLOWER);
    memcpy(s->beta, b + 5, 5);
    return CORE_STATUS_OK;
}

/* The +3's drives: its motor on (1FFDh's bit 3 says it too). */
static CoreStatus szx_plus3(const uint8_t *b, uint32_t length, State *s, unsigned *loaded,
                            CoreError *error)
{
    CORE_UNUSED(length);
    CORE_UNUSED(loaded);
    CORE_UNUSED(error);
    s->has_plus3 = true;
    s->motor = b[1] != 0;
    return CORE_STATUS_OK;
}

static const struct SzxBlock {
    char       id[4];
    uint32_t   least;          /* its shortest length */
    SzxBlockFn read;
} SZX_BLOCKS[] = {
    { { 'Z', '8', '0', 'R' }, SZX_Z80R, szx_z80r },
    { { 'S', 'P', 'C', 'R' }, SZX_SPCR, szx_spcr },
    { { 'R', 'A', 'M', 'P' }, 3, szx_ramp },
    { { 'A', 'Y', 0, 0 }, SZX_AY, szx_ay },
    { { 'B', '1', '2', '8' }, SZX_B128, szx_b128 },
    { { '+', '3', 0, 0 }, SZX_PLUS3, szx_plus3 },
};

static CoreStatus load_szx(const uint8_t *d, size_t size, State *s, CoreError *error)
{
    size_t at = SZX_HEADER, i;
    unsigned loaded = 0, bank;
    bool registers = false;
    CoreStatus status;
    s->model = szx_model(d, size);
    if (s->model == NULL) {
        return core_error_set(error, CORE_STATUS_UNSUPPORTED,
                              size >= SZX_HEADER && memcmp(d, "ZXST", 4) == 0 ?
                                  "SZX: machine %u is not a 48K, a 128K, a +2, a +2A, a +3 or a "
                                  "Pentagon" :
                                  "SZX: not a zx-state file", size >= SZX_HEADER ? d[6] : 0);
    }
    s->has_szx = true;
    s->late = (d[7] & SZX_LATE) != 0;
    while (at < size) {
        uint32_t length;
        if (size - at < 8 || size - at - 8 < (length = core_get_le32(d + at + 4))) {
            return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                                  "SZX: a block is cut at byte %zu", at);
        }
        for (i = 0; i < CORE_ARRAY_COUNT(SZX_BLOCKS); i++) {
            const struct SzxBlock *k = &SZX_BLOCKS[i];
            if (memcmp(d + at, k->id, 4) == 0 && length >= k->least) {
                if ((status = k->read(d + at + 8, length, s, &loaded, error)) != CORE_STATUS_OK) {
                    return status;
                }
                registers = registers || k->read == szx_z80r;
            }
        }
        at += 8u + length;
    }
    if (!registers) {
        return core_error_set(error, CORE_STATUS_PARSE_ERROR, "SZX: no Z80R block");
    }
    for (bank = 0; bank < s->model->bank_count; bank++) {
        if (!(loaded & (1u << bank))) {
            return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                                  "SZX: page %u (the %s's bank %u) is not there",
                                  szx_page(s->model, bank), s->model->name, bank);
        }
    }
    return CORE_STATUS_OK;
}

static uint8_t *szx_block(uint8_t *at, const char *id, uint32_t length)
{
    memcpy(at, id, 4);
    core_put_le32(at + 4, length);
    return at + 8;
}

static CoreStatus save_szx(const ZxMachine *m, uint8_t **out, size_t *size)
{
    const ZxModel *model = m->model;
    const Z80Regs *r = &m->z.r;
    size_t i, total = SZX_HEADER + 8 + SZX_Z80R + 8 + SZX_SPCR +
                      model->bank_count * (8 + 3 + ZX_PAGE_SIZE) + 8 + SZX_AY + 8 + SZX_B128 +
                      8 + SZX_PLUS3;
    uint8_t *d = (uint8_t *)core_alloc_zero(total), *b, *at;
    unsigned bank;
    memcpy(d, "ZXST", 4);
    d[4] = 1;
    d[5] = 4;
    for (i = 0; i < CORE_ARRAY_COUNT(SZX_MACHINES); i++) {
        if (SZX_MACHINES[i].model == zx_model_snapshot(model)) {
            d[6] = SZX_MACHINES[i].id;
            break;
        }
    }
    d[7] = m->ula.late ? SZX_LATE : 0;
    b = szx_block(d + SZX_HEADER, "Z80R", SZX_Z80R);
    core_put_le16(b, r->af.w);
    core_put_le16(b + 2, r->bc.w);
    core_put_le16(b + 4, r->de.w);
    core_put_le16(b + 6, r->hl.w);
    core_put_le16(b + 8, r->af2.w);
    core_put_le16(b + 10, r->bc2.w);
    core_put_le16(b + 12, r->de2.w);
    core_put_le16(b + 14, r->hl2.w);
    core_put_le16(b + 16, r->ix.w);
    core_put_le16(b + 18, r->iy.w);
    core_put_le16(b + 20, r->sp.w);
    core_put_le16(b + 22, r->pc.w);
    b[24] = r->i;
    b[25] = r->r;
    b[26] = r->iff1;
    b[27] = r->iff2;
    b[28] = r->im;
    core_put_le32(b + 29, m->z.t % model->frame_tstates);
    b[33] = (uint8_t)model->int_tstates;
    b[34] = r->halted ? SZX_HALTED : 0;
    core_put_le16(b + 35, r->wz.w);
    b = szx_block(b + SZX_Z80R, "SPCR", SZX_SPCR);
    b[0] = m->ula.border;
    b[1] = m->port_7ffd;
    b[2] = m->port_1ffd;
    b[3] = m->ula.out;
    at = b + SZX_SPCR;
    for (bank = 0; bank < model->bank_count; bank++) {
        b = szx_block(at, "RAMP", 3 + ZX_PAGE_SIZE);
        b[2] = szx_page(model, bank);                       /* flags 0: raw */
        memcpy(b + 3, zx_machine_bank(m, bank), ZX_PAGE_SIZE);
        at = b + 3 + ZX_PAGE_SIZE;
    }
    if (model->devices & ZX_DEVICE_AY) {
        b = szx_block(at, "AY\0\0", SZX_AY);
        b[0] = SZX_AY_128;
        b[1] = m->ay[0].selected;
        memcpy(b + 2, m->ay[0].regs, sizeof m->ay[0].regs);
        at = b + SZX_AY;
    }
    if (model->devices & ZX_DEVICE_BETA) {
        const DiskWd1793 *f = &m->beta.fdc;
        b = szx_block(at, "B128", SZX_B128);
        core_put_le32(b, SZX_BETA_CONNECTED | (m->beta.paged ? SZX_BETA_PAGED : 0u) |
                     (f->step_in ? 0u : SZX_BETA_SEEKLOWER));
        b[4] = DISK_WD_DRIVES;
        b[5 + BETA_SYSTEM] = m->beta.system;
        b[5 + BETA_TRACK] = f->track;
        b[5 + BETA_SECTOR] = f->sector;
        b[5 + BETA_DATA] = f->data;
        b[5 + BETA_STATUS] = (uint8_t)(f->status | (f->busy ? DISK_WD_BUSY : 0u));
        at = b + SZX_B128;
    }
    if (model->devices & ZX_DEVICE_FDC765) {
        b = szx_block(at, "+3\0\0", SZX_PLUS3);
        b[0] = DISK_UPD_DRIVES;
        b[1] = m->upd.motor ? 1u : 0u;
        at = b + SZX_PLUS3;
    }
    *out = d;
    *size = (size_t)(at - d);
    return CORE_STATUS_OK;
}

const ZxModel *zx_snapshot_model(ZxSnapshotFormat format, const uint8_t *d, size_t size)
{
    size_t extra;
    if (format == ZX_SNAPSHOT_SNA) {
        return sna_model(size);
    }
    if (format == ZX_SNAPSHOT_SZX) {
        return szx_model(d, size);
    }
    if (size < Z80_V1 + 2) {
        return NULL;
    }
    if (core_get_le16(d + 6) != 0) {
        return &zx_model_48k;                               /* version 1 */
    }
    extra = core_get_le16(d + 30);
    if (size < Z80_V1 + 2 + extra || extra < 6) {
        return NULL;
    }
    return z80_model(d[34], extra == Z80_V2_EXTRA, (d[37] & Z80_MODIFIED) != 0);
}

bool zx_snapshot_fits(ZxSnapshotFormat format, const uint8_t *d, size_t size,
                      const ZxModel *model)
{
    const ZxModel *own = zx_snapshot_model(format, d, size);
    return own == NULL || own == zx_model_snapshot(model) ||
           (format == ZX_SNAPSHOT_SNA && own->bank_count == model->bank_count &&
            (model->devices & ZX_DEVICE_PAGING) != 0);
}

CoreStatus zx_snapshot_load(ZxMachine *m, ZxSnapshotFormat format, const uint8_t *data,
                            size_t size, CoreError *error)
{
    const ZxModel *model = zx_snapshot_model(format, data, size);
    State *s;
    CoreStatus status;
    unsigned i;
    if (!zx_snapshot_fits(format, data, size, m->model)) {
        return core_error_set(error, CORE_STATUS_UNSUPPORTED, "a snapshot of the %s in a %s",
                              model->name, m->model->name);
    }
    s = (State *)core_alloc_zero(sizeof *s);
    switch (format) {
    case ZX_SNAPSHOT_SNA: status = load_sna(m, data, size, s, error); break;
    case ZX_SNAPSHOT_Z80: status = load_z80(data, size, s, error); break;
    default:              status = load_szx(data, size, s, error); break;
    }
    if (status == CORE_STATUS_OK) {
        memcpy(m->ram, s->ram, m->model->bank_count * ZX_PAGE_SIZE);
        s->regs.halted = s->halted;
        s->regs.q = 0;
        s->regs.wz.w = s->has_szx ? s->memptr : m->z.r.wz.w;  /* SZX keeps MEMPTR */
        m->z.r = s->regs;
        if (s->late) {
            zx_machine_set_late_timings(m, true);    /* an SZX taken with late timings */
        }
        if (s->has_tstate) {
            m->z.t = s->tstate;
        }
        zx_machine_set_paging(m, s->port_7ffd, s->port_1ffd);
        if (s->has_plus3 && (m->model->devices & ZX_DEVICE_FDC765)) {
            disk_upd_set_motor(&m->upd, s->motor, zx_machine_now(m));
        }
        zx_machine_page_dos(m, s->dos_paged);
        if (s->has_beta && (m->model->devices & ZX_DEVICE_BETA)) {
            DiskWd1793 *f = &m->beta.fdc;
            zx_beta_write(&m->beta, 0xFF, s->beta[BETA_SYSTEM], zx_machine_now(m));
            f->track = s->beta[BETA_TRACK];
            f->sector = s->beta[BETA_SECTOR];
            f->data = s->beta[BETA_DATA];
            f->status = (uint8_t)(s->beta[BETA_STATUS] & (DISK_WD_NOT_FOUND | DISK_WD_CRC_ERROR));
            f->step_in = s->beta_step_in;
        }
        if (m->model->devices & ZX_DEVICE_AY) {
            for (i = 1; i < zx_machine_ay_count(m); i++) {
                ay_reset(&m->ay[i], zx_machine_now(m));           /* Turbo Sound's: in none */
            }
            m->ay_chip = 0;
            for (i = 0; i < 16; i++) {
                zx_machine_set_ay_reg(m, 0, i, s->ay[i]);
            }
            ay_select(&m->ay[0], s->ay_selected);
        }
        m->kempston = m->kempston || s->kempston;
        m->ula.issue2 = m->ula.issue2 || s->issue2;
        zx_ula_write(&m->ula, m->z.t, s->border);
        m->ula.changes++;
        zx_beeper_set(&m->beeper, zx_machine_now(m), s->border);
    }
    core_free(s);
    return status;
}

/* ---- Saving --------------------------------------------------------------------------- */

static void regs_to_sna(const ZxMachine *m, uint16_t sp, FmtZxSnaRegs *h)
{
    const Z80Regs *r = &m->z.r;
    h->i = r->i;
    h->hl2 = r->hl2.w;
    h->de2 = r->de2.w;
    h->bc2 = r->bc2.w;
    h->af2 = r->af2.w;
    h->hl = r->hl.w;
    h->de = r->de.w;
    h->bc = r->bc.w;
    h->iy = r->iy.w;
    h->ix = r->ix.w;
    h->iff2 = r->iff2 != 0;
    h->r = r->r;
    h->af = r->af.w;
    h->sp = sp;
    h->im = r->im;
    h->border = m->ula.border;
}

/* The 128K's: PC and port 7FFDh stored as they are. */
static CoreStatus save_sna128(const ZxMachine *m, uint8_t **out, size_t *size)
{
    const uint8_t *banks[8];
    FmtZxSnaRegs h;
    uint8_t *d = (uint8_t *)core_alloc(FMT_ZX_SNA128_MAX);
    unsigned i;
    for (i = 0; i < 8; i++) {
        banks[i] = zx_machine_bank(m, i);
    }
    regs_to_sna(m, m->z.r.sp.w, &h);
    *size = fmt_zx_sna128_write(&h, m->z.r.pc.w, m->port_7ffd, banks, d);
    d[FMT_ZX_SNA48_SIZE + 3] = m->beta.paged ? 1u : 0u;      /* TR-DOS paged in */
    *out = d;
    return CORE_STATUS_OK;
}

/* The 48K's: PC pushed into the file's copy of the memory. */
static CoreStatus save_sna(const ZxMachine *m, uint8_t **out, size_t *size, CoreError *error)
{
    const Z80Regs *r = &m->z.r;
    uint16_t sp = (uint16_t)(r->sp.w - 2u);
    FmtZxSnaRegs h;
    uint8_t *d;
    if (m->port_1ffd != ((m->port_7ffd & 0x10u) ? 0x04u : 0x00u) &&
        (m->model->devices & ZX_DEVICE_PAGING_1FFD)) {
        /* the 128K's: ROM 0 or 3, as loading takes them */
        return core_error_set(error, CORE_STATUS_UNSUPPORTED,
                              "SNA: no room for port 1FFDh (%02Xh); Z80 or SZX keep it",
                              m->port_1ffd);
    }
    if (m->model->bank_count == 8) {
        return save_sna128(m, out, size);
    }
    if (sp < ZX_PAGE_SIZE || sp == 0xFFFFu) {
        return core_error_set(error, CORE_STATUS_UNSUPPORTED,
                              "SNA: the stack (SP %04Xh) has no room in RAM for PC", r->sp.w);
    }
    d = (uint8_t *)core_alloc(SNA_HEADER + RAM_48K);
    regs_to_sna(m, sp, &h);
    fmt_zx_sna_write_header(&h, d);
    memcpy(d + SNA_HEADER, m->ram, RAM_48K);
    core_put_le16(d + SNA_HEADER + (sp - ZX_PAGE_SIZE), r->pc.w);
    *out = d;
    *size = SNA_HEADER + RAM_48K;
    return CORE_STATUS_OK;
}

/* Version 3's hardware type for a model. */
static uint8_t z80_type(const ZxModel *model)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(Z80_HARDWARE); i++) {
        if (!Z80_HARDWARE[i].v2 && Z80_HARDWARE[i].model == zx_model_snapshot(model)) {
            return Z80_HARDWARE[i].type;
        }
    }
    return 0;
}

static CoreStatus save_z80(const ZxMachine *m, uint8_t **out, size_t *size)
{
    const ZxModel *model = m->model;
    const Z80Regs *r = &m->z.r;
    size_t extra = Z80_V3_EXTRA + ((model->devices & ZX_DEVICE_PAGING_1FFD) ? 1u : 0u);
    size_t header = Z80_V1 + 2 + extra, at;
    unsigned bank, i;
    uint8_t *d = (uint8_t *)core_alloc_zero(
        header + model->bank_count * (3 + zx_snapshot_compress_bound(ZX_PAGE_SIZE)));
    d[0] = r->af.b.h;
    d[1] = r->af.b.l;
    core_put_le16(d + 2, r->bc.w);
    core_put_le16(d + 4, r->hl.w);
    core_put_le16(d + 8, r->sp.w);                                  /* PC 0: version 2 or later */
    d[10] = r->i;
    d[11] = r->r & 0x7Fu;
    d[12] = (uint8_t)((r->r >> 7) | (m->ula.border << 1));
    core_put_le16(d + 13, r->de.w);
    core_put_le16(d + 15, r->bc2.w);
    core_put_le16(d + 17, r->de2.w);
    core_put_le16(d + 19, r->hl2.w);
    d[21] = r->af2.b.h;
    d[22] = r->af2.b.l;
    core_put_le16(d + 23, r->iy.w);
    core_put_le16(d + 25, r->ix.w);
    d[27] = r->iff1;
    d[28] = r->iff2;
    d[29] = (uint8_t)(r->im | (m->ula.issue2 ? 0x04u : 0u) | (m->kempston ? 0x40u : 0u));
    core_put_le16(d + 30, (uint16_t)extra);
    core_put_le16(d + 32, r->pc.w);
    d[34] = z80_type(model);
    d[35] = m->port_7ffd;
    if (extra > Z80_V3_EXTRA) {
        d[Z80_1FFD] = m->port_1ffd;
    }
    if (model->devices & ZX_DEVICE_AY) {
        d[38] = m->ay[0].selected;
        for (i = 0; i < 16; i++) {
            d[39 + i] = m->ay[0].regs[i];
        }
    }
    tstate_to_z80(model, m->z.t, d + 55);
    at = header;
    for (bank = 0; bank < model->bank_count; bank++) {
        const uint8_t *page = zx_machine_bank(m, bank);
        size_t length = zx_snapshot_compress(page, ZX_PAGE_SIZE, d + at + 3);
        if (length >= ZX_PAGE_SIZE) {
            memcpy(d + at + 3, page, ZX_PAGE_SIZE);
            length = ZX_PAGE_SIZE;
            core_put_le16(d + at, Z80_RAW_PAGE);
        } else {
            core_put_le16(d + at, (uint16_t)length);
        }
        d[at + 2] = page_of_bank(model, bank);
        at += 3 + length;
    }
    *out = d;
    *size = at;
    return CORE_STATUS_OK;
}

CoreStatus zx_snapshot_save(const ZxMachine *m, ZxSnapshotFormat format, uint8_t **out,
                            size_t *size, CoreError *error)
{
    if (m->model->devices & ZX_DEVICE_ULA81) {
        return core_error_set(error, CORE_STATUS_UNSUPPORTED,
                              "the %s's state is no Spectrum snapshot (not saved yet)",
                              m->model->name);
    }
    switch (format) {
    case ZX_SNAPSHOT_SNA: return save_sna(m, out, size, error);
    case ZX_SNAPSHOT_Z80: return save_z80(m, out, size);
    default:              return save_szx(m, out, size);
    }
}
