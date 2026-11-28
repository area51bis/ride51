#include "font/ttf.h"

#include "core/alloc.h"

#include <math.h>
#include <stdlib.h>   /* qsort */
#include <string.h>

/* ---- Bytes of the file, every read checked --------------------------------------- */

/* A part of the file; reads outside it give 0. */
typedef struct TtfSpan {
    const uint8_t *p;
    size_t         n;
} TtfSpan;

static uint32_t span_u8(TtfSpan s, size_t off)
{
    return off < s.n ? s.p[off] : 0u;
}

static uint32_t span_u16(TtfSpan s, size_t off)
{
    return off + 2 <= s.n && off + 2 > off ? (uint32_t)(s.p[off] << 8 | s.p[off + 1]) : 0u;
}

static int32_t span_s16(TtfSpan s, size_t off)
{
    return (int16_t)span_u16(s, off);
}

static uint32_t span_u32(TtfSpan s, size_t off)
{
    return off + 4 <= s.n && off + 4 > off
               ? (uint32_t)s.p[off] << 24 | (uint32_t)s.p[off + 1] << 16 |
                     (uint32_t)s.p[off + 2] << 8 | s.p[off + 3]
               : 0u;
}

static TtfSpan span_sub(TtfSpan s, size_t off, size_t len)
{
    TtfSpan r = { NULL, 0 };
    if (off <= s.n && len <= s.n - off) {
        r.p = s.p + off;
        r.n = len;
    }
    return r;
}

static float f2dot14(TtfSpan s, size_t off)
{
    return (float)span_s16(s, off) / 16384.0f;
}

static int round_int(float v)
{
    return (int)floorf(v + 0.5f);
}

/* ---- Table directory --------------------------------------------------------------- */

#define TTF_TABLE_LIST(X) \
    X(HEAD, "head")       \
    X(HHEA, "hhea")       \
    X(MAXP, "maxp")       \
    X(CMAP, "cmap")       \
    X(LOCA, "loca")       \
    X(GLYF, "glyf")       \
    X(HMTX, "hmtx")       \
    X(NAME, "name")       \
    X(OS2, "OS/2")

typedef enum TtfTableId {
#define TTF_TABLE_ENUM(id, tag) TTF_##id,
    TTF_TABLE_LIST(TTF_TABLE_ENUM)
#undef TTF_TABLE_ENUM
    TTF_TABLE_COUNT
} TtfTableId;

static const char TABLE_TAGS[TTF_TABLE_COUNT][5] = {
#define TTF_TABLE_TAG(id, tag) tag,
    TTF_TABLE_LIST(TTF_TABLE_TAG)
#undef TTF_TABLE_TAG
};

/* Tables a face needs to be drawn. */
static const TtfTableId REQUIRED[] = { TTF_HEAD, TTF_HHEA, TTF_MAXP, TTF_CMAP,
                                       TTF_LOCA, TTF_GLYF, TTF_HMTX };

typedef struct TtfTable {
    uint32_t offset, length;   /* length 0: absent */
} TtfTable;

enum { TTF_MAX_TABLES = 512, TTF_MAX_FACES = 1024 };

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

uint32_t font_ttf_face_count(FontTtfReadFn read, void *user)
{
    uint8_t h[12];
    uint32_t version;
    if (!read(user, 0, h, sizeof h)) {
        return 0;
    }
    version = be32(h);
    if (version == 0x74746366u) {   /* "ttcf" */
        uint32_t n = be32(h + 8);
        return n <= TTF_MAX_FACES ? n : 0;
    }
    return version == 0x00010000u || version == 0x74727565u ? 1u : 0u;   /* or "true" */
}

/* The tables of face `face`; false if the file is not a font or a needed
 * table is missing. */
static bool read_directory(FontTtfReadFn read, void *user, uint32_t face,
                           TtfTable tables[TTF_TABLE_COUNT])
{
    uint8_t h[12], records[16 * TTF_MAX_TABLES];
    uint32_t base = 0, count, i;
    size_t k;

    memset(tables, 0, sizeof(TtfTable) * TTF_TABLE_COUNT);
    if (face >= font_ttf_face_count(read, user) || !read(user, 0, h, sizeof h)) {
        return false;
    }
    if (be32(h) == 0x74746366u) {
        uint8_t off[4];
        if (!read(user, 12 + 4 * (uint64_t)face, off, 4)) {
            return false;
        }
        base = be32(off);
        if (!read(user, base, h, sizeof h)) {
            return false;
        }
    }
    count = (uint32_t)(h[4] << 8 | h[5]);
    if (count > TTF_MAX_TABLES || !read(user, (uint64_t)base + 12, records, 16 * (size_t)count)) {
        return false;
    }
    for (i = 0; i < count; i++) {
        const uint8_t *rec = records + 16 * (size_t)i;
        for (k = 0; k < TTF_TABLE_COUNT; k++) {
            if (memcmp(rec, TABLE_TAGS[k], 4) == 0) {
                tables[k].offset = be32(rec + 8);
                tables[k].length = be32(rec + 12);
            }
        }
    }
    for (k = 0; k < CORE_ARRAY_COUNT(REQUIRED); k++) {
        if (tables[REQUIRED[k]].length == 0) {
            return false;
        }
    }
    return true;
}

/* ---- Character map ----------------------------------------------------------------- */

/* The cmap subtable used: format 12 (all of Unicode) or 4 (the BMP), of a Unicode encoding. */
typedef struct TtfCmap {
    TtfSpan  sub;
    uint32_t format;       /* 0: none */
    uint32_t num_glyphs;
} TtfCmap;

static bool cmap_init(TtfCmap *c, TtfSpan cmap, uint32_t num_glyphs)
{
    uint32_t n = span_u16(cmap, 2), i, chosen = 0;
    c->format = 0;
    c->num_glyphs = num_glyphs;
    for (i = 0; i < n; i++) {
        size_t r = 4 + 8 * (size_t)i;
        uint32_t platform = span_u16(cmap, r), encoding = span_u16(cmap, r + 2);
        uint32_t off = span_u32(cmap, r + 4), format = span_u16(cmap, off);
        bool unicode = platform == 0 || (platform == 3 && (encoding == 1 || encoding == 10));
        if (unicode && (format == 12 || (format == 4 && c->format != 12))) {
            chosen = off;
            c->format = format;
        }
    }
    c->sub = span_sub(cmap, chosen, cmap.n - CORE_MIN(chosen, (uint32_t)cmap.n));
    return c->format != 0;
}

static uint32_t cmap_glyph(const TtfCmap *c, uint32_t cp)
{
    TtfSpan t = c->sub;
    uint32_t g = 0;
    if (c->format == 4) {
        uint32_t segs = span_u16(t, 6) / 2, lo = 0, hi = segs;
        size_t ends = 14, starts = ends + 2 * (size_t)segs + 2;
        size_t deltas = starts + 2 * (size_t)segs, ranges = deltas + 2 * (size_t)segs;
        if (cp > 0xFFFF) {
            return 0;
        }
        while (lo < hi) {
            uint32_t mid = (lo + hi) / 2;
            if (span_u16(t, ends + 2 * (size_t)mid) < cp) {
                lo = mid + 1;
            } else {
                hi = mid;
            }
        }
        if (lo < segs && span_u16(t, starts + 2 * (size_t)lo) <= cp) {
            uint32_t start = span_u16(t, starts + 2 * (size_t)lo);
            uint32_t delta = span_u16(t, deltas + 2 * (size_t)lo);
            uint32_t range = span_u16(t, ranges + 2 * (size_t)lo);
            if (range == 0) {
                g = (cp + delta) & 0xFFFFu;
            } else {
                g = span_u16(t, ranges + 2 * (size_t)lo + range + 2 * (size_t)(cp - start));
                g = g ? (g + delta) & 0xFFFFu : 0;
            }
        }
    } else if (c->format == 12) {
        uint32_t lo = 0, hi = span_u32(t, 12);
        while (lo < hi) {
            uint32_t mid = lo + (hi - lo) / 2;
            size_t r = 16 + 12 * (size_t)mid;
            if (span_u32(t, r + 4) < cp) {
                lo = mid + 1;
            } else if (span_u32(t, r) > cp) {
                hi = mid;
            } else {
                g = span_u32(t, r + 8) + (cp - span_u32(t, r));
                break;
            }
        }
    }
    return g < c->num_glyphs ? g : 0;
}

/* ---- Description ------------------------------------------------------------------- */

/* Appends code point `cp` as UTF-8 to `out` (capacity `cap`, kept NUL-terminated);
 * false when full. */
static bool append_utf8(char *out, size_t cap, size_t *len, uint32_t cp)
{
    char buf[4];
    size_t n, i;
    if (cp < 0x80) {
        buf[0] = (char)cp;
        n = 1;
    } else if (cp < 0x800) {
        buf[0] = (char)(0xC0 | cp >> 6);
        buf[1] = (char)(0x80 | (cp & 0x3F));
        n = 2;
    } else if (cp < 0x10000) {
        buf[0] = (char)(0xE0 | cp >> 12);
        buf[1] = (char)(0x80 | (cp >> 6 & 0x3F));
        buf[2] = (char)(0x80 | (cp & 0x3F));
        n = 3;
    } else {
        buf[0] = (char)(0xF0 | cp >> 18);
        buf[1] = (char)(0x80 | (cp >> 12 & 0x3F));
        buf[2] = (char)(0x80 | (cp >> 6 & 0x3F));
        buf[3] = (char)(0x80 | (cp & 0x3F));
        n = 4;
    }
    if (*len + n >= cap) {
        return false;
    }
    for (i = 0; i < n; i++) {
        out[(*len)++] = buf[i];
    }
    out[*len] = '\0';
    return true;
}

/* How good a name record is as the family's name (0: not one). The
 * typographic family (16) over the legacy one (1); Windows' Unicode
 * strings in US English first. */
static int name_score(uint32_t platform, uint32_t encoding, uint32_t language, uint32_t id)
{
    int score;
    if (id != 16 && id != 1) {
        return 0;
    }
    if (platform == 3 && (encoding == 1 || encoding == 10)) {
        score = language == 0x409 ? 6 : 4;
    } else if (platform == 0) {
        score = 3;
    } else if (platform == 1 && encoding == 0) {
        score = 2;
    } else {
        return 0;
    }
    return score * 2 + (id == 16 ? 1 : 0);
}

/* The record, of `count` at `records`, that best names the family; -1 if none does. */
static int best_name(TtfSpan records, uint32_t count)
{
    uint32_t i;
    int best = -1, best_score = 0;
    for (i = 0; i < count; i++) {
        size_t r = 12 * (size_t)i;
        int score = name_score(span_u16(records, r), span_u16(records, r + 2),
                               span_u16(records, r + 4), span_u16(records, r + 6));
        if (score > best_score) {
            best_score = score;
            best = (int)i;
        }
    }
    return best;
}

/* A name's string as UTF-8: UTF-16BE, or (Macintosh) bytes of which ASCII is kept. */
static bool decode_name(TtfSpan str, bool utf16, char *out, size_t cap)
{
    size_t off = 0, len = 0;
    out[0] = '\0';
    while (off < str.n) {
        uint32_t cp;
        if (utf16) {
            cp = span_u16(str, off);
            off += 2;
            if (cp >= 0xD800 && cp < 0xDC00 && off < str.n) {
                uint32_t lo = span_u16(str, off);
                off += 2;
                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
            }
        } else {
            cp = span_u8(str, off++);
            cp = cp < 0x80 ? cp : '?';
        }
        if (cp == 0 || !append_utf8(out, cap, &len, cp)) {
            break;
        }
    }
    return len > 0;
}

/* Reads a whole table (of at most `max` bytes) into memory owned by the
 * caller; an empty span if it is absent, too large or unreadable. */
static TtfSpan read_table(FontTtfReadFn read, void *user, TtfTable t, size_t max)
{
    TtfSpan s = { NULL, 0 };
    uint8_t *buf;
    if (t.length == 0 || t.length > max) {
        return s;
    }
    buf = (uint8_t *)core_alloc(t.length);
    if (!read(user, t.offset, buf, t.length)) {
        core_free(buf);
        return s;
    }
    s.p = buf;
    s.n = t.length;
    return s;
}

/* The family's name from the 'name' table at `t`, reading only its records and the one
 * string chosen. */
static bool read_family(FontTtfReadFn read, void *user, TtfTable t, char *out, size_t cap)
{
    enum { MAX_RECORDS = 4096, MAX_STRING = 256 };
    uint8_t h[6];
    uint32_t count, strings;
    TtfTable sub;
    TtfSpan records, str;
    int best;
    bool ok = false;

    if (t.length < 6 || !read(user, t.offset, h, sizeof h)) {
        return false;
    }
    count = (uint32_t)(h[2] << 8 | h[3]);
    strings = (uint32_t)(h[4] << 8 | h[5]);
    sub.offset = t.offset + 6;
    sub.length = 12 * CORE_MIN(count, (uint32_t)MAX_RECORDS);
    records = read_table(read, user, sub, 12 * MAX_RECORDS);
    best = best_name(records, count);
    if (best >= 0) {
        size_t r = 12 * (size_t)best;
        sub.offset = t.offset + strings + span_u16(records, r + 10);
        sub.length = CORE_MIN(span_u16(records, r + 8), (uint32_t)MAX_STRING);
        str = read_table(read, user, sub, MAX_STRING);
        ok = decode_name(str, span_u16(records, r) != 1, out, cap);
        core_free((void *)str.p);
    }
    core_free((void *)records.p);
    return ok;
}

/* Whether a few characters' advances are all one, letters among them: what monospaced means
 * here (the font's own flags say so of some proportional fonts, and of fonts of symbols). */
static bool same_advances(FontTtfReadFn read, void *user, const TtfTable *tables)
{
    enum { MAX_CMAP = 4 << 20 };
    enum { REQUIRED_CPS = 2 };   /* the first ones: a font for text has them */
    static const uint32_t CPS[] = { 'H', 'l', ' ', '.', '0', 'M', 'W', 'i' };
    TtfSpan cmap = read_table(read, user, tables[TTF_CMAP], MAX_CMAP);
    TtfSpan hhea = read_table(read, user, tables[TTF_HHEA], 64);
    TtfSpan maxp = read_table(read, user, tables[TTF_MAXP], 64);
    uint32_t metrics = span_u16(hhea, 34), advance = 0, i;
    TtfCmap c;
    bool ok = metrics > 0 && cmap_init(&c, cmap, span_u16(maxp, 4));
    for (i = 0; ok && i < CORE_ARRAY_COUNT(CPS); i++) {
        uint32_t g = cmap_glyph(&c, CPS[i]), a;
        uint8_t b[2];
        if (g == 0) {
            ok = i >= REQUIRED_CPS;   /* another it lacks: not compared */
            continue;
        }
        ok = read(user, tables[TTF_HMTX].offset + 4 * (uint64_t)CORE_MIN(g, metrics - 1), b, 2);
        a = (uint32_t)(b[0] << 8 | b[1]);
        ok = ok && a != 0 && (advance == 0 || a == advance);
        advance = a;
    }
    core_free((void *)cmap.p);
    core_free((void *)hhea.p);
    core_free((void *)maxp.p);
    return ok;
}

bool font_ttf_describe(FontTtfReadFn read, void *user, uint32_t face, FontTtfDescription *out)
{
    TtfTable tables[TTF_TABLE_COUNT];
    TtfSpan os2, head;
    bool ok;

    memset(out, 0, sizeof *out);
    if (!read_directory(read, user, face, tables)) {
        return false;
    }
    os2 = read_table(read, user, tables[TTF_OS2], 4096);
    head = read_table(read, user, tables[TTF_HEAD], 4096);
    ok = read_family(read, user, tables[TTF_NAME], out->family, sizeof out->family) &&
         head.n >= 54;
    out->weight = (uint16_t)(os2.n >= 6 ? span_u16(os2, 4) : 400);
    out->weight = (uint16_t)(out->weight >= 1 && out->weight <= 1000 ? out->weight : 400);
    out->italic = (os2.n >= 64 && (span_u16(os2, 62) & 1)) || (span_u16(head, 44) & 2);
    out->monospaced = ok && same_advances(read, user, tables);
    core_free((void *)os2.p);
    core_free((void *)head.p);
    return ok;
}

/* ---- The face ---------------------------------------------------------------------- */

typedef struct TtfPoint {
    float   x, y;
    uint8_t on;   /* on the curve (else a quadratic control point) */
} TtfPoint;

/* A horizontal edge of an outline (hinting). */
typedef struct TtfEdge {
    float y;                /* font units */
    float x0, x1;           /* its extent */
    int   top;              /* the ink is below it (1) or above it (0) */
    int   pair;             /* the edge across its stroke, or -1 */
    bool  targeted;
    float target;           /* pixels above the baseline */
} TtfEdge;

/* A height of the font that edges snap to (hinting). */
typedef struct TtfZone {
    float flat;   /* where flat tops (bottoms) are */
    float over;   /* where round ones reach (overshoot) */
    int   top;
} TtfZone;

typedef struct TtfStemCandidate {
    int   bottom, top;   /* edges */
    float width;
} TtfStemCandidate;

typedef struct TtfMap {
    float from, to;   /* font units -> pixels */
} TtfMap;

enum { TTF_ZONE_MAX = 5, TTF_MAX_DEPTH = 8, TTF_MAX_POINTS = 1 << 16 };

struct FontTtf {
    TtfSpan file;
    TtfSpan head, hhea, maxp, loca, glyf, hmtx;
    TtfCmap cmap;
    int upem, loc_long, num_glyphs, num_hmetrics;
    int ascender, descender, advance;
    bool reversed;   /* contours counterclockwise (outer ones) */
    TtfZone zones[TTF_ZONE_MAX];
    int zone_count;

    /* Scratch of the glyph being rasterized. */
    TtfPoint *points;
    size_t point_count, point_cap;
    uint32_t *ends;   /* last point of each contour */
    size_t end_count, end_cap;
    TtfEdge *edges;
    size_t edge_count, edge_cap;
    TtfStemCandidate *stems;
    size_t stem_cap;
    TtfMap *map;
    size_t map_cap;
    float *acc;
    size_t acc_cap;
};

/* Grows `*buf` (elements of `size`) to hold `need`. */
static void reserve(void **buf, size_t *cap, size_t need, size_t size)
{
    if (need > *cap) {
        size_t n = *cap ? *cap : 64;
        while (n < need) {
            n *= 2;
        }
        *buf = core_realloc(*buf, n * size);
        *cap = n;
    }
}

typedef struct TtfMemory {
    const uint8_t *data;
    size_t         size;
} TtfMemory;

static bool memory_read(void *user, uint64_t offset, void *buffer, size_t size)
{
    const TtfMemory *m = (const TtfMemory *)user;
    if (offset > m->size || size > m->size - (size_t)offset) {
        return false;
    }
    memcpy(buffer, m->data + offset, size);
    return true;
}

static TtfSpan table_span(const FontTtf *f, TtfTable t)
{
    return span_sub(f->file, t.offset, t.length);
}

static uint32_t glyph_index(const FontTtf *f, uint32_t cp)
{
    return cmap_glyph(&f->cmap, cp);
}

static int glyph_advance(const FontTtf *f, uint32_t g)
{
    uint32_t i = g < (uint32_t)f->num_hmetrics ? g : (uint32_t)f->num_hmetrics - 1;
    return (int)span_u16(f->hmtx, 4 * (size_t)i);
}

/* The glyph's outline data (empty for a glyph without one). */
static TtfSpan glyph_data(const FontTtf *f, uint32_t g)
{
    uint32_t a, b;
    if (f->loc_long) {
        a = span_u32(f->loca, 4 * (size_t)g);
        b = span_u32(f->loca, 4 * (size_t)g + 4);
    } else {
        a = 2 * span_u16(f->loca, 2 * (size_t)g);
        b = 2 * span_u16(f->loca, 2 * (size_t)g + 2);
    }
    return b > a ? span_sub(f->glyf, a, b - a) : span_sub(f->glyf, 0, 0);
}

/* ---- Outlines ---------------------------------------------------------------------- */

/* A 2x3 matrix: x' = a x + c y + e, y' = b x + d y + f. */
typedef struct TtfMatrix {
    float a, b, c, d, e, f;
} TtfMatrix;

static void add_point(FontTtf *f, const TtfMatrix *m, float x, float y, uint8_t on)
{
    TtfPoint *p;
    reserve((void **)&f->points, &f->point_cap, f->point_count + 1, sizeof(TtfPoint));
    p = &f->points[f->point_count++];
    p->x = m->a * x + m->c * y + m->e;
    p->y = m->b * x + m->d * y + m->f;
    p->on = on;
}

/* A coordinate's delta: one byte (with its sign in the flags) or two, or
 * none (the same as before). */
static int32_t read_delta(TtfSpan s, size_t *off, uint32_t flags, uint32_t short_bit,
                          uint32_t same_bit)
{
    int32_t v = 0;
    if (flags & short_bit) {
        v = (int32_t)span_u8(s, *off);
        v = (flags & same_bit) ? v : -v;
        *off += 1;
    } else if (!(flags & same_bit)) {
        v = span_s16(s, *off);
        *off += 2;
    }
    return v;
}

static bool load_simple(FontTtf *f, TtfSpan s, int contours, const TtfMatrix *m)
{
    enum { ON = 1, X_SHORT = 2, Y_SHORT = 4, REPEAT = 8, X_SAME = 16, Y_SAME = 32 };
    size_t base = f->point_count, off, yoff, i, n;
    uint32_t last = 0, flag = 0;
    int c, x = 0, y = 0;
    uint8_t *flags;

    for (c = 0; c < contours; c++) {
        uint32_t end = span_u16(s, 10 + 2 * (size_t)c);
        if ((c > 0 && end <= last) || 10 + 2 * (size_t)contours > s.n) {
            return false;
        }
        last = end;
    }
    n = (size_t)last + 1;
    if (base + n > TTF_MAX_POINTS) {
        return false;
    }
    off = 10 + 2 * (size_t)contours;
    off += 2 + span_u16(s, off);   /* the instructions, not run */
    /* The flags first, then the x's, then the y's. */
    flags = (uint8_t *)core_alloc(n);
    for (i = 0; i < n;) {
        uint32_t repeat = 0;
        if (off >= s.n) {
            core_free(flags);
            return false;
        }
        flag = span_u8(s, off++);
        if (flag & REPEAT) {
            repeat = span_u8(s, off++);
        }
        flags[i++] = (uint8_t)flag;
        while (repeat-- > 0 && i < n) {
            flags[i++] = (uint8_t)flag;
        }
    }
    yoff = off;
    for (i = 0; i < n; i++) {   /* where the y's start: after the x's */
        yoff += (flags[i] & X_SHORT) ? 1 : (flags[i] & X_SAME) ? 0 : 2;
    }
    for (i = 0; i < n && yoff <= s.n; i++) {
        x += read_delta(s, &off, flags[i], X_SHORT, X_SAME);
        y += read_delta(s, &yoff, flags[i], Y_SHORT, Y_SAME);
        add_point(f, m, (float)x, (float)y, (uint8_t)(flags[i] & ON));
    }
    core_free(flags);
    if (yoff > s.n) {
        f->point_count = base;
        return false;
    }
    for (c = 0; c < contours; c++) {
        reserve((void **)&f->ends, &f->end_cap, f->end_count + 1, sizeof(uint32_t));
        f->ends[f->end_count++] = (uint32_t)(base + span_u16(s, 10 + 2 * (size_t)c));
    }
    return true;
}

static bool load_glyph(FontTtf *f, uint32_t g, const TtfMatrix *m, int depth);

static TtfMatrix compose(const TtfMatrix *p, const TtfMatrix *c)
{
    TtfMatrix r;
    r.a = p->a * c->a + p->c * c->b;
    r.b = p->b * c->a + p->d * c->b;
    r.c = p->a * c->c + p->c * c->d;
    r.d = p->b * c->c + p->d * c->d;
    r.e = p->a * c->e + p->c * c->f + p->e;
    r.f = p->b * c->e + p->d * c->f + p->f;
    return r;
}

static bool load_composite(FontTtf *f, TtfSpan s, const TtfMatrix *m, int depth)
{
    enum {
        WORDS = 0x1, XY_VALUES = 0x2, SCALE = 0x8, MORE = 0x20, XY_SCALE = 0x40,
        TWO_BY_TWO = 0x80, SCALED_OFFSET = 0x800
    };
    size_t off = 10, first = f->point_count;
    uint32_t flags;
    do {
        TtfMatrix c = { 1, 0, 0, 1, 0, 0 }, full;
        uint32_t sub;
        int32_t arg1, arg2;
        size_t sub_first;
        if (off + 4 > s.n) {
            return false;
        }
        flags = span_u16(s, off);
        sub = span_u16(s, off + 2);
        off += 4;
        if (flags & WORDS) {
            arg1 = span_s16(s, off);
            arg2 = span_s16(s, off + 2);
            off += 4;
        } else {
            arg1 = (flags & XY_VALUES) ? (int8_t)span_u8(s, off) : (int32_t)span_u8(s, off);
            arg2 = (flags & XY_VALUES) ? (int8_t)span_u8(s, off + 1)
                                       : (int32_t)span_u8(s, off + 1);
            off += 2;
        }
        if (flags & SCALE) {
            c.a = c.d = f2dot14(s, off);
            off += 2;
        } else if (flags & XY_SCALE) {
            c.a = f2dot14(s, off);
            c.d = f2dot14(s, off + 2);
            off += 4;
        } else if (flags & TWO_BY_TWO) {
            c.a = f2dot14(s, off);
            c.b = f2dot14(s, off + 2);
            c.c = f2dot14(s, off + 4);
            c.d = f2dot14(s, off + 6);
            off += 8;
        }
        if (flags & XY_VALUES) {
            float ox = (float)arg1, oy = (float)arg2;
            if (flags & SCALED_OFFSET) {
                c.e = c.a * ox + c.c * oy;
                c.f = c.b * ox + c.d * oy;
            } else {
                c.e = ox;
                c.f = oy;
            }
        }
        full = compose(m, &c);
        sub_first = f->point_count;
        if (!load_glyph(f, sub, &full, depth + 1)) {
            return false;
        }
        if (!(flags & XY_VALUES)) {
            /* Point matching: the component's point arg2 onto our point arg1. */
            size_t parent = first + (size_t)arg1, child = sub_first + (size_t)arg2, i;
            float dx, dy;
            if (parent >= sub_first || child >= f->point_count) {
                return false;
            }
            dx = f->points[parent].x - f->points[child].x;
            dy = f->points[parent].y - f->points[child].y;
            for (i = sub_first; i < f->point_count; i++) {
                f->points[i].x += dx;
                f->points[i].y += dy;
            }
        }
    } while (flags & MORE);
    return true;
}

/* Appends glyph `g`'s outline, transformed by `m`, to the scratch. */
static bool load_glyph(FontTtf *f, uint32_t g, const TtfMatrix *m, int depth)
{
    TtfSpan s;
    int32_t contours;
    if (depth > TTF_MAX_DEPTH || g >= (uint32_t)f->num_glyphs) {
        return false;
    }
    s = glyph_data(f, g);
    if (s.n == 0) {
        return true;   /* a space */
    }
    contours = span_s16(s, 0);
    if (contours >= 0) {
        return contours == 0 || load_simple(f, s, contours, m);
    }
    return load_composite(f, s, m, depth);
}

static bool load_outline(FontTtf *f, uint32_t g)
{
    static const TtfMatrix IDENTITY = { 1, 0, 0, 1, 0, 0 };
    f->point_count = 0;
    f->end_count = 0;
    if (!load_glyph(f, g, &IDENTITY, 0)) {
        f->point_count = 0;
        f->end_count = 0;
        return false;
    }
    return true;
}

/* The on-curve extent of a character's outline; false if it has none. */
static bool char_extent(FontTtf *f, uint32_t cp, float *ymin, float *ymax)
{
    size_t i;
    bool any = false;
    uint32_t g = glyph_index(f, cp);
    if (g == 0 || !load_outline(f, g)) {
        return false;
    }
    for (i = 0; i < f->point_count; i++) {
        if (f->points[i].on) {
            float y = f->points[i].y;
            *ymin = any ? CORE_MIN(*ymin, y) : y;
            *ymax = any ? CORE_MAX(*ymax, y) : y;
            any = true;
        }
    }
    return any;
}

/* Twice the signed area of the contour with the largest one (positive:
 * counterclockwise). */
static float outer_area(const FontTtf *f)
{
    size_t c, start = 0, i;
    float best = 0.0f;
    for (c = 0; c < f->end_count; c++) {
        float a = 0.0f;
        for (i = start; i <= f->ends[c]; i++) {
            const TtfPoint *p = &f->points[i];
            const TtfPoint *q = &f->points[i < f->ends[c] ? i + 1 : start];
            a += p->x * q->y - q->x * p->y;
        }
        if (fabsf(a) > fabsf(best)) {
            best = a;
        }
        start = f->ends[c] + 1;
    }
    return best;
}

/* The font's heights, measured on its letters (the zones edges snap to),
 * and which way its contours turn. */
static void measure_font(FontTtf *f)
{
    /* Each zone: where flat ends are (the letter's top or bottom; the
     * baseline is 0) and the letter whose round end overshoots it. */
    static const struct {
        char flat;    /* 0: the baseline */
        char round;   /* 0: none */
        int  top;
    } ZONES[] = {
        { 0, 'o', 0 },     /* the baseline */
        { 'p', 0, 0 },     /* descenders */
        { 'x', 'o', 1 },   /* the x-height */
        { 'H', 'O', 1 },   /* capitals */
        { 'l', 'd', 1 },   /* ascenders */
    };
    size_t i;
    float lo = 0, hi = 0;

    f->zone_count = 0;
    for (i = 0; i < CORE_ARRAY_COUNT(ZONES); i++) {
        TtfZone *z = &f->zones[f->zone_count];
        z->top = ZONES[i].top;
        if (ZONES[i].flat == 0) {
            z->flat = 0.0f;
        } else if (char_extent(f, (uint32_t)ZONES[i].flat, &lo, &hi)) {
            z->flat = z->top ? hi : lo;
        } else {
            continue;
        }
        z->over = z->flat;
        if (ZONES[i].round && char_extent(f, (uint32_t)ZONES[i].round, &lo, &hi)) {
            float r = z->top ? hi : lo;
            /* an overshoot goes beyond the flat end, by little */
            if ((z->top ? r > z->flat : r < z->flat) &&
                fabsf(r - z->flat) < (float)f->upem / 20.0f) {
                z->over = r;
            }
        }
        f->zone_count++;
    }
    /* TrueType's outer contours turn clockwise; some fonts' the other way. */
    f->reversed = (char_extent(f, 'o', &lo, &hi) || char_extent(f, 'O', &lo, &hi)) &&
                  outer_area(f) > 0.0f;
}

CoreStatus font_ttf_create(const uint8_t *data, size_t size, uint32_t face, FontTtf **out,
                           CoreError *err)
{
    TtfMemory mem;
    TtfTable tables[TTF_TABLE_COUNT];
    FontTtf *f;
    uint32_t g;

    *out = NULL;
    mem.data = data;
    mem.size = size;
    if (!read_directory(memory_read, &mem, face, tables)) {
        return core_error_set(err, CORE_STATUS_PARSE_ERROR,
                              "not a TrueType font with outlines (glyf)");
    }
    f = CORE_NEW(FontTtf);
    f->file.p = data;
    f->file.n = size;
    f->head = table_span(f, tables[TTF_HEAD]);
    f->hhea = table_span(f, tables[TTF_HHEA]);
    f->maxp = table_span(f, tables[TTF_MAXP]);
    f->loca = table_span(f, tables[TTF_LOCA]);
    f->glyf = table_span(f, tables[TTF_GLYF]);
    f->hmtx = table_span(f, tables[TTF_HMTX]);
    f->upem = (int)span_u16(f->head, 18);
    f->loc_long = span_s16(f->head, 50) != 0;
    f->num_glyphs = (int)span_u16(f->maxp, 4);
    f->ascender = span_s16(f->hhea, 4);
    f->descender = span_s16(f->hhea, 6);
    f->num_hmetrics = (int)span_u16(f->hhea, 34);
    if (f->head.n < 54 || f->hhea.n < 36 || f->maxp.n < 6 || f->upem < 16 || f->upem > 16384 ||
        f->num_glyphs == 0 || f->num_hmetrics == 0 || f->hmtx.n < 4 * (size_t)f->num_hmetrics ||
        f->loca.n < (size_t)(f->num_glyphs + 1) * (f->loc_long ? 4u : 2u) ||
        !cmap_init(&f->cmap, table_span(f, tables[TTF_CMAP]), (uint32_t)f->num_glyphs)) {
        font_ttf_destroy(f);
        return core_error_set(err, CORE_STATUS_PARSE_ERROR, "a broken TrueType font");
    }
    g = glyph_index(f, '0');
    g = g ? g : glyph_index(f, 'M');
    f->advance = glyph_advance(f, g);
    if (f->advance <= 0 || f->ascender <= f->descender) {
        font_ttf_destroy(f);
        return core_error_set(err, CORE_STATUS_PARSE_ERROR, "a TrueType font without metrics");
    }
    measure_font(f);
    *out = f;
    return CORE_STATUS_OK;
}

void font_ttf_destroy(FontTtf *font)
{
    if (font) {
        core_free(font->points);
        core_free(font->ends);
        core_free(font->edges);
        core_free(font->stems);
        core_free(font->map);
        core_free(font->acc);
        core_free(font);
    }
}

void font_ttf_metrics(const FontTtf *font, FontTtfMetrics *out)
{
    out->units_per_em = font->upem;
    out->ascender = font->ascender;
    out->descender = font->descender;
    out->advance = font->advance;
}

bool font_ttf_has_glyph(const FontTtf *font, uint32_t cp)
{
    return glyph_index(font, cp) != 0;
}

/* ---- Hinting: heights and horizontal strokes on whole pixels ----------------------- */

static void add_edge(FontTtf *f, float y, float x0, float x1, int top)
{
    TtfEdge *e;
    reserve((void **)&f->edges, &f->edge_cap, f->edge_count + 1, sizeof(TtfEdge));
    e = &f->edges[f->edge_count++];
    e->y = y;
    e->x0 = CORE_MIN(x0, x1);
    e->x1 = CORE_MAX(x0, x1);
    e->top = top;
    e->pair = -1;
    e->targeted = false;
    e->target = 0.0f;
}

static int compare_edges(const void *a, const void *b)
{
    const TtfEdge *x = (const TtfEdge *)a, *y = (const TtfEdge *)b;
    if (x->y != y->y) {
        return x->y < y->y ? -1 : 1;
    }
    return x->top - y->top;
}

/* The outline's horizontal edges: flat runs between two points, and the
 * on-curve points where a contour turns up or down. Edges at the same height
 * and of the same kind are one. */
static void find_edges(FontTtf *f)
{
    float flat = (float)f->upem / 256.0f, min_len = (float)f->upem / 64.0f;
    size_t c, start = 0, i, n = 0;
    f->edge_count = 0;
    for (c = 0; c < f->end_count; c++) {
        size_t end = f->ends[c], count = end - start + 1;
        for (i = start; i <= end && count >= 2; i++) {
            const TtfPoint *p = &f->points[i];
            const TtfPoint *q = &f->points[i < end ? i + 1 : start];
            const TtfPoint *o = &f->points[i > start ? i - 1 : end];
            if (fabsf(q->y - p->y) <= flat && fabsf(q->x - p->x) >= min_len) {
                int top = (q->x > p->x) != f->reversed;   /* the ink at the right */
                add_edge(f, (p->y + q->y) / 2.0f, p->x, q->x, top);
            } else if (p->on && o->y < p->y - flat && q->y < p->y - flat) {
                add_edge(f, p->y, p->x, p->x, 1);
            } else if (p->on && o->y > p->y + flat && q->y > p->y + flat) {
                add_edge(f, p->y, p->x, p->x, 0);
            }
        }
        start = end + 1;
    }
    if (f->edge_count == 0) {
        return;
    }
    qsort(f->edges, f->edge_count, sizeof(TtfEdge), compare_edges);
    for (i = 1; i < f->edge_count; i++) {
        TtfEdge *last = &f->edges[n], *e = &f->edges[i];
        if (e->top == last->top && e->y - last->y <= 2.0f * flat) {
            last->x0 = CORE_MIN(last->x0, e->x0);
            last->x1 = CORE_MAX(last->x1, e->x1);
        } else {
            f->edges[++n] = *e;
        }
    }
    f->edge_count = n + 1;
}

/* Edges in one of the font's heights go to that height's pixel; an
 * overshoot stays only when it reaches half a pixel. */
static void snap_to_zones(FontTtf *f, float s)
{
    float tol = (float)f->upem / 50.0f;
    size_t i;
    int z;
    for (i = 0; i < f->edge_count; i++) {
        TtfEdge *e = &f->edges[i];
        for (z = 0; z < f->zone_count && !e->targeted; z++) {
            const TtfZone *zone = &f->zones[z];
            float lo = CORE_MIN(zone->flat, zone->over) - tol;
            float hi = CORE_MAX(zone->flat, zone->over) + tol;
            if (zone->top == e->top && e->y >= lo && e->y <= hi) {
                e->target = (float)(round_int(zone->flat * s) + round_int((e->y - zone->flat) * s));
                e->targeted = true;
            }
        }
    }
}

static int compare_stems(const void *a, const void *b)
{
    const TtfStemCandidate *x = (const TtfStemCandidate *)a, *y = (const TtfStemCandidate *)b;
    return x->width < y->width ? -1 : x->width > y->width ? 1 : 0;
}

/* Horizontal strokes: a bottom edge (ink above) and the nearest top edge
 * above it over the same columns. Each keeps its thickness, rounded, at
 * least a pixel; a stroke with an edge in a zone hangs from it, the others
 * are centred where they were. */
static void snap_strokes(FontTtf *f, float s)
{
    float max_width = (float)f->upem * 0.2f;
    size_t i, j, n = 0;
    for (i = 0; i < f->edge_count; i++) {
        const TtfEdge *b = &f->edges[i];
        for (j = i + 1; j < f->edge_count && !b->top; j++) {
            const TtfEdge *t = &f->edges[j];
            if (t->y - b->y > max_width) {
                break;   /* sorted by height: the rest are further */
            }
            if (t->top && t->y > b->y && t->x0 <= b->x1 && b->x0 <= t->x1) {
                reserve((void **)&f->stems, &f->stem_cap, n + 1, sizeof(TtfStemCandidate));
                f->stems[n].bottom = (int)i;
                f->stems[n].top = (int)j;
                f->stems[n].width = t->y - b->y;
                n++;
            }
        }
    }
    if (n > 1) {
        qsort(f->stems, n, sizeof(TtfStemCandidate), compare_stems);
    }
    for (i = 0; i < n; i++) {
        TtfEdge *b = &f->edges[f->stems[i].bottom], *t = &f->edges[f->stems[i].top];
        float w;
        if (b->pair >= 0 || t->pair >= 0) {
            continue;
        }
        b->pair = f->stems[i].top;
        t->pair = f->stems[i].bottom;
        w = (float)CORE_MAX(round_int(f->stems[i].width * s), 1);
        if (b->targeted && !t->targeted) {
            t->target = b->target + w;
            t->targeted = true;
        } else if (t->targeted && !b->targeted) {
            b->target = t->target - w;
            b->targeted = true;
        } else if (!b->targeted) {
            b->target = (float)round_int((b->y + t->y) * 0.5f * s - w * 0.5f);
            t->target = b->target + w;
            b->targeted = t->targeted = true;
        }
    }
}

/* The heights where every point goes: the snapped edges, in order, each
 * no lower than the one below it (an edge that would cross one is left
 * out). */
static size_t build_map(FontTtf *f)
{
    size_t i, n = 0;
    reserve((void **)&f->map, &f->map_cap, f->edge_count + 1, sizeof(TtfMap));
    for (i = 0; i < f->edge_count; i++) {
        const TtfEdge *e = &f->edges[i];
        if (!e->targeted) {
            continue;
        }
        if (n > 0 && (e->y <= f->map[n - 1].from || e->target < f->map[n - 1].to)) {
            continue;
        }
        f->map[n].from = e->y;
        f->map[n].to = e->target;
        n++;
    }
    return n;
}

/* Where height `y` (font units) goes, in pixels above the baseline:
 * between two snapped edges, in proportion; beyond them, scaled. */
static float map_y(const TtfMap *map, size_t n, float y, float s)
{
    size_t lo = 0, hi = n;
    if (n == 0) {
        return y * s;
    }
    if (y <= map[0].from) {
        return map[0].to + (y - map[0].from) * s;
    }
    if (y >= map[n - 1].from) {
        return map[n - 1].to + (y - map[n - 1].from) * s;
    }
    while (hi - lo > 1) {   /* map[lo].from <= y < map[hi].from */
        size_t mid = (lo + hi) / 2;
        if (map[mid].from <= y) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    return map[lo].to +
           (y - map[lo].from) * (map[hi].to - map[lo].to) / (map[hi].from - map[lo].from);
}

/* ---- Rasterizing: exact area coverage --------------------------------------------- */

/* The accumulation buffer: each row holds width + 2 cells, the signed area
 * the outline adds to each pixel and to those at its right. */
typedef struct TtfRaster {
    float *acc;
    int    width, height, stride;
} TtfRaster;

static void raster_line(const TtfRaster *r, float x0, float y0, float x1, float y1)
{
    float dir, dxdy, x;
    int y, y_end;
    if (y0 == y1) {
        return;
    }
    /* Clipped at the sides: what lies left of the cell counts in its first
     * column, what lies right of it in no pixel. */
    x0 = CORE_CLAMP(x0, 0.0f, (float)r->width);
    x1 = CORE_CLAMP(x1, 0.0f, (float)r->width);
    dir = 1.0f;
    if (y0 > y1) {
        float t;
        dir = -1.0f;
        t = x0;
        x0 = x1;
        x1 = t;
        t = y0;
        y0 = y1;
        y1 = t;
    }
    dxdy = (x1 - x0) / (y1 - y0);
    x = x0;
    y = (int)floorf(y0);
    if (y < 0) {
        x -= y0 * dxdy;
        y = 0;
    }
    y_end = CORE_MIN((int)ceilf(y1), r->height);
    for (; y < y_end; y++) {
        float *row = r->acc + (size_t)y * (size_t)r->stride;
        float top = CORE_MAX(y0, (float)y), bottom = CORE_MIN(y1, (float)(y + 1));
        float dy = bottom - top, xn = x + dxdy * dy, d = dy * dir;
        float a = CORE_MIN(x, xn), b = CORE_MAX(x, xn), af = floorf(a);
        int ai = (int)af, bi = (int)ceilf(b);
        if (bi <= ai + 1) {
            float xm = 0.5f * (x + xn) - af;
            row[ai] += d - d * xm;
            row[ai + 1] += d * xm;
        } else {
            float inv = 1.0f / (b - a), a0f = a - af, b1f = b - (float)bi + 1.0f;
            float a0 = 0.5f * inv * (1.0f - a0f) * (1.0f - a0f);
            float am = 0.5f * inv * b1f * b1f;
            int xi;
            row[ai] += d * a0;
            if (bi == ai + 2) {
                row[ai + 1] += d * (1.0f - a0 - am);
            } else {
                float a1 = inv * (1.5f - a0f), a2 = a1 + (float)(bi - ai - 3) * inv;
                row[ai + 1] += d * (a1 - a0);
                for (xi = ai + 2; xi < bi - 1; xi++) {
                    row[xi] += d * inv;
                }
                row[bi - 1] += d * (1.0f - a2 - am);
            }
            row[bi] += d * am;
        }
        x = xn;
    }
}

static void raster_quad(const TtfRaster *r, float x0, float y0, float cx, float cy, float x1,
                        float y1)
{
    float dd = fabsf(x0 - 2.0f * cx + x1) + fabsf(y0 - 2.0f * cy + y1);
    int n = CORE_MIN(1 + (int)sqrtf(dd * 3.0f), 64), i;
    float px = x0, py = y0;
    for (i = 1; i <= n; i++) {
        float t = (float)i / (float)n, u = 1.0f - t;
        float qx = u * u * x0 + 2.0f * u * t * cx + t * t * x1;
        float qy = u * u * y0 + 2.0f * u * t * cy + t * t * y1;
        raster_line(r, px, py, qx, qy);
        px = qx;
        py = qy;
    }
}

/* Draws every contour of the scratch (in pixels), on-curve points joined
 * by lines, off-curve ones as quadratic controls (two in a row imply an
 * on-curve point between them). */
static void raster_outline(const FontTtf *f, const TtfRaster *r)
{
    size_t c, start = 0, k;
    for (c = 0; c < f->end_count; c++) {
        size_t end = f->ends[c], n = end - start + 1, first = n;
        const TtfPoint *pts = f->points + start;
        float sx, sy, lx, ly, cx = 0, cy = 0;
        bool control = false;
        for (k = 0; k < n; k++) {
            if (pts[k].on) {
                first = k;
                break;
            }
        }
        if (n < 2) {
            start = end + 1;
            continue;
        }
        if (first == n) {   /* no on-curve point: start between the first two, at the second */
            sx = 0.5f * (pts[0].x + pts[1].x);
            sy = 0.5f * (pts[0].y + pts[1].y);
            first = 1;
        } else {
            sx = pts[first].x;
            sy = pts[first].y;
            first++;
        }
        lx = sx;
        ly = sy;
        for (k = 0; k < n; k++) {
            const TtfPoint *p = &pts[(first + k) % n];
            if (p->on) {
                if (control) {
                    raster_quad(r, lx, ly, cx, cy, p->x, p->y);
                } else {
                    raster_line(r, lx, ly, p->x, p->y);
                }
                lx = p->x;
                ly = p->y;
                control = false;
            } else {
                if (control) {
                    float mx = 0.5f * (cx + p->x), my = 0.5f * (cy + p->y);
                    raster_quad(r, lx, ly, cx, cy, mx, my);
                    lx = mx;
                    ly = my;
                }
                cx = p->x;
                cy = p->y;
                control = true;
            }
        }
        if (control) {
            raster_quad(r, lx, ly, cx, cy, sx, sy);
        } else {
            raster_line(r, lx, ly, sx, sy);
        }
        start = end + 1;
    }
}

bool font_ttf_render(FontTtf *font, const FontTtfCell *cell, uint32_t cp, uint8_t *alpha)
{
    FontTtf *f = font;
    uint32_t g = glyph_index(f, cp);
    float s, sx, ox;
    size_t i, map_count = 0, cells;
    TtfRaster r;
    int x, y;

    if (g == 0 || cell->width <= 0 || cell->height <= 0) {
        return false;
    }
    memset(alpha, 0, (size_t)cell->width * (size_t)cell->height);
    if (!load_outline(f, g) || f->point_count == 0) {
        return true;   /* blank (a space), or an outline we cannot read */
    }
    s = cell->size / (float)f->upem;
    sx = (float)cell->width / (float)f->advance;
    ox = ((float)f->advance - (float)glyph_advance(f, g)) * 0.5f * sx;   /* other widths centred */
    if (cell->hinted) {
        find_edges(f);
        snap_to_zones(f, s);
        snap_strokes(f, s);
        map_count = build_map(f);
    }
    for (i = 0; i < f->point_count; i++) {
        TtfPoint *p = &f->points[i];
        p->y = (float)cell->baseline - map_y(f->map, map_count, p->y, s);
        p->x = p->x * sx + ox;
    }
    r.width = cell->width;
    r.height = cell->height;
    r.stride = cell->width + 2;
    cells = (size_t)r.stride * (size_t)r.height;
    reserve((void **)&f->acc, &f->acc_cap, cells, sizeof(float));
    r.acc = f->acc;
    memset(r.acc, 0, cells * sizeof(float));
    raster_outline(f, &r);
    for (y = 0; y < r.height; y++) {
        const float *row = r.acc + (size_t)y * (size_t)r.stride;
        uint8_t *out = alpha + (size_t)y * (size_t)cell->width;
        float sum = 0.0f;
        for (x = 0; x < r.width; x++) {
            float a;
            sum += row[x];
            a = fabsf(sum);
            out[x] = (uint8_t)(a >= 1.0f ? 255 : (int)(a * 255.0f + 0.5f));
        }
    }
    return true;
}
