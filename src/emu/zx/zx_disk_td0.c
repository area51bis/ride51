/*
 * emu/zx/zx_disk_td0.c - Teledisk images (see zx_disk_image.h).
 *
 * A 12-byte header: "TD" (or "td": what follows it is compressed), the
 * volume's sequence and check bytes, the version, the data rate (bit 7:
 * FM), the drive type, the stepping (bit 7: a comment follows), the DOS
 * mode, the sides, and the CRC of the 10 bytes before it. Then (after
 * the header, compressed in a "td") a comment if any (its CRC, length
 * (2 bytes), the date and time (6 bytes), the text), and the tracks: the
 * sector count (FFh: no more tracks), the cylinder, the side (bit 7: FM)
 * and the low byte of the CRC of those 3 (0: not checked, as some
 * writers leave it); each track's sectors: C, H, R,
 * N, the flags (02h a data CRC error, 04h a deleted mark, 10h data not
 * kept (filled with E5h), 20h no data field, 40h no ID) and the low byte
 * of the data's CRC; when it has data, a block: its length (2 bytes, the
 * method's byte included), the method and the data (0: as they are; 1:
 * a count (2 bytes) of a 2-byte pattern; 2: blocks, 00h and a length of
 * bytes as they are, or n and a count of the next 1 << n bytes
 * repeated). CRCs: polynomial A097h from 0, as Teledisk computes them.
 * Little-endian.
 *
 * The compression is LZHUF (Okumura and Yoshizaki, 1988): an LZSS window
 * of 4096 bytes (spaces at first, writing at 4036), matches of 3 to 60
 * bytes, the 314 symbols (256 bytes, 58 lengths) coded by an adaptive
 * Huffman tree halved at 8000h, a position's top 6 bits by a fixed code
 * of 3 to 8 bits and its low 6 bits as they are; bits read high first.
 */
#include "emu/zx/zx_disk_image.h"

#include "core/alloc.h"
#include "core/bytes.h"

#include <string.h>

#define HEADER       12u
#define COMMENT_HEAD 10u
static const ZxDiskLayout LAYOUT = { 60, false };   /* the WD1793's gaps */
#define FLAG_BAD_DATA 0x02u
#define FLAG_DELETED  0x04u
#define FLAG_NOT_KEPT 0x10u
#define FLAG_NO_DATA  0x20u
#define FLAG_NO_ID    0x40u
#define END_OF_TRACKS 0xFFu
#define FM            0x80u

/* ---- CRC ------------------------------------------------------------------------- */

static uint16_t td0_crc(uint16_t crc, const uint8_t *p, size_t size)
{
    unsigned i;
    while (size-- > 0) {
        crc ^= (uint16_t)(*p++ << 8);
        for (i = 0; i < 8; i++) {
            crc = (uint16_t)((crc & 0x8000u) ? ((unsigned)crc << 1) ^ 0xA097u
                                              : (unsigned)crc << 1);
        }
    }
    return crc;
}

/* ---- LZHUF ---------------------------------------------------------------------- */

#define LZ_N         4096u
#define LZ_F         60u
#define LZ_THRESHOLD 2u
#define LZ_CHARS     (256u - LZ_THRESHOLD + LZ_F)   /* 314 */
#define LZ_T         (LZ_CHARS * 2u - 1u)           /* the tree's nodes */
#define LZ_ROOT      (LZ_T - 1u)
#define LZ_MAX_FREQ  0x8000u

typedef struct Lzhuf {
    const uint8_t *in;
    size_t         size, at;
    uint32_t       bits;          /* read ahead, the next at bit 31 */
    unsigned       count;
    uint16_t       freq[LZ_T + 1];
    uint16_t       parent[LZ_T + LZ_CHARS];
    uint16_t       child[LZ_T];
    uint8_t        code[256], length[256];   /* a position's top 6 bits by its first byte */
} Lzhuf;

/* A bit; past the input's end, zeros. */
static unsigned lz_bit(Lzhuf *z)
{
    unsigned bit;
    if (z->count == 0) {
        z->bits = z->at < z->size ? (uint32_t)z->in[z->at++] << 24 : 0u;
        z->count = 8;
    }
    bit = z->bits >> 31;
    z->bits <<= 1;
    z->count--;
    return bit;
}

static unsigned lz_byte(Lzhuf *z)
{
    unsigned value = 0, i;
    for (i = 0; i < 8; i++) {
        value = (value << 1) | lz_bit(z);
    }
    return value;
}

/* The table of a position's top 6 bits: 1 code of 3 bits, 3 of 4, 8 of
 * 5, 12 of 6, 24 of 7, 16 of 8, numbered in order; by the byte read
 * ahead (the code's bits first), its value and length. */
static void lz_tables(Lzhuf *z)
{
    static const uint8_t CODES[6] = { 1, 3, 8, 12, 24, 16 };
    unsigned bits, value = 0, at = 0, k;
    for (bits = 3; bits <= 8; bits++) {
        for (k = 0; k < CODES[bits - 3u]; k++, value++) {
            unsigned span = 1u << (8u - bits), j;
            for (j = 0; j < span; j++, at++) {
                z->code[at] = (uint8_t)value;
                z->length[at] = (uint8_t)bits;
            }
        }
    }
}

static void lz_start(Lzhuf *z)
{
    unsigned i, j;
    for (i = 0; i < LZ_CHARS; i++) {
        z->freq[i] = 1;
        z->child[i] = (uint16_t)(i + LZ_T);
        z->parent[i + LZ_T] = (uint16_t)i;
    }
    for (i = 0, j = LZ_CHARS; j <= LZ_ROOT; i += 2, j++) {
        z->freq[j] = (uint16_t)(z->freq[i] + z->freq[i + 1]);
        z->child[j] = (uint16_t)i;
        z->parent[i] = z->parent[i + 1] = (uint16_t)j;
    }
    z->freq[LZ_T] = 0xFFFFu;
    z->parent[LZ_ROOT] = 0;
    lz_tables(z);
}

/* The tree rebuilt from its leaves' halved frequencies. */
static void lz_rebuild(Lzhuf *z)
{
    unsigned i, j, k;
    for (i = 0, j = 0; i < LZ_T; i++) {
        if (z->child[i] >= LZ_T) {
            z->freq[j] = (uint16_t)((z->freq[i] + 1u) / 2u);
            z->child[j] = z->child[i];
            j++;
        }
    }
    for (i = 0, j = LZ_CHARS; j < LZ_T; i += 2, j++) {
        uint16_t f = (uint16_t)(z->freq[i] + z->freq[i + 1]);
        z->freq[j] = f;
        for (k = j; f < z->freq[k - 1u]; k--) {
        }
        memmove(&z->freq[k + 1], &z->freq[k], (j - k) * sizeof z->freq[0]);
        z->freq[k] = f;
        memmove(&z->child[k + 1], &z->child[k], (j - k) * sizeof z->child[0]);
        z->child[k] = (uint16_t)i;
    }
    for (i = 0; i < LZ_T; i++) {
        k = z->child[i];
        z->parent[k] = (uint16_t)i;
        if (k < LZ_T) {
            z->parent[k + 1] = (uint16_t)i;
        }
    }
}

/* Symbol `c` counted once more, the tree kept in order of frequency. */
static void lz_update(Lzhuf *z, unsigned c)
{
    unsigned node;
    if (z->freq[LZ_ROOT] == LZ_MAX_FREQ) {
        lz_rebuild(z);
    }
    node = z->parent[c + LZ_T];
    do {
        unsigned f = ++z->freq[node], l = node + 1u;
        if (f > z->freq[l]) {
            unsigned i, j;
            while (f > z->freq[++l]) {
            }
            l--;
            z->freq[node] = z->freq[l];
            z->freq[l] = (uint16_t)f;
            i = z->child[node];
            z->parent[i] = (uint16_t)l;
            if (i < LZ_T) {
                z->parent[i + 1] = (uint16_t)l;
            }
            j = z->child[l];
            z->child[l] = (uint16_t)i;
            z->parent[j] = (uint16_t)node;
            if (j < LZ_T) {
                z->parent[j + 1] = (uint16_t)node;
            }
            z->child[node] = (uint16_t)j;
            node = l;
        }
    } while ((node = z->parent[node]) != 0);
}

static unsigned lz_symbol(Lzhuf *z)
{
    unsigned c = z->child[LZ_ROOT];
    while (c < LZ_T) {
        c = z->child[c + lz_bit(z)];
    }
    c -= LZ_T;
    lz_update(z, c);
    return c;
}

static unsigned lz_position(Lzhuf *z)
{
    unsigned first = lz_byte(z), i = first, n = z->length[first] - 2u;
    while (n-- > 0) {
        i = (i << 1) | lz_bit(z);
    }
    return ((unsigned)z->code[first] << 6) | (i & 0x3Fu);
}

/* Decompresses `in` whole; the bytes in `*out` (core_alloc). */
static size_t lz_decode(const uint8_t *in, size_t size, uint8_t **out)
{
    Lzhuf *z = (Lzhuf *)core_alloc_zero(sizeof *z);
    uint8_t window[LZ_N];
    size_t used = 0, room = size * 4u + 1024u;
    uint8_t *o = (uint8_t *)core_alloc(room);
    unsigned r = LZ_N - LZ_F;
    z->in = in;
    z->size = size;
    lz_start(z);
    memset(window, ' ', sizeof window);
    while (z->at < z->size || z->count > 0) {
        unsigned c = lz_symbol(z), n, from, k;
        if (c < 256u) {
            n = 1;
            from = r;
            window[r] = (uint8_t)c;
        } else {
            from = (r - lz_position(z) - 1u) & (LZ_N - 1u);
            n = c - 255u + LZ_THRESHOLD;
        }
        if (used + n > room) {
            room = room * 2u + n;
            o = (uint8_t *)core_realloc(o, room);
        }
        for (k = 0; k < n; k++) {
            uint8_t b = window[(from + k) & (LZ_N - 1u)];
            o[used++] = b;
            window[r] = b;
            r = (r + 1u) & (LZ_N - 1u);
        }
    }
    core_free(z);
    *out = o;
    return used;
}

/* ---- Reading --------------------------------------------------------------------- */

/* A data block at `p` (`left` bytes there) into `out` (`length` bytes);
 * its size in the file, 0 if it is wrong. */
static size_t unpack(const uint8_t *p, size_t left, uint8_t *out, size_t length)
{
    size_t block, at = 3, got = 0;
    if (left < 3 || (block = core_get_le16(p)) == 0 || left - 2u < block) {
        return 0;
    }
    switch (p[2]) {
    case 0:
        if (block - 1u != length) {
            return 0;
        }
        memcpy(out, p + 3, length);
        return block + 2u;
    case 1:
        while (at + 4u <= block + 2u) {
            unsigned count = core_get_le16(p + at);
            while (count-- > 0 && got + 2u <= length) {
                out[got++] = p[at + 2];
                out[got++] = p[at + 3];
            }
            at += 4;
        }
        return got == length ? block + 2u : 0u;
    case 2:
        while (at + 2u <= block + 2u) {
            unsigned kind = p[at], count = p[at + 1];
            size_t span = kind == 0 ? count : (size_t)1u << kind;
            if (kind > 8u || at + 2u + span > block + 2u ||
                got + (kind == 0 ? span : span * count) > length) {
                return 0;
            }
            if (kind == 0) {
                memcpy(out + got, p + at + 2, span);
                got += span;
            } else {
                while (count-- > 0) {
                    memcpy(out + got, p + at + 2, span);
                    got += span;
                }
            }
            at += 2u + span;
        }
        return got == length ? block + 2u : 0u;
    default:
        return 0;
    }
}

/* The tracks after the header (and comment) into the disk. */
static CoreStatus read_tracks(ZxDisk *d, const uint8_t *p, size_t size, unsigned sides,
                              CoreError *error)
{
    size_t at = 0;
    uint8_t *datas = (uint8_t *)core_alloc((size_t)ZX_DISK_MOST_SECTORS * 16384u);
    CoreStatus status = CORE_STATUS_OK;
    zx_disk_create(d, 0, sides);
    while (status == CORE_STATUS_OK) {
        ZxDiskSector sectors[ZX_DISK_MOST_SECTORS];
        unsigned count, n = 0, i, cylinder, side;
        if (size - at < 1u || p[at] == END_OF_TRACKS) {
            break;
        }
        if (size - at < 4u || (p[at + 3] != 0 && (td0_crc(0, p + at, 3) & 0xFFu) != p[at + 3])) {
            status = core_error_set(error, CORE_STATUS_PARSE_ERROR,
                                    "TD0: a track's header is cut or its CRC is wrong");
            break;
        }
        count = p[at];
        cylinder = p[at + 1];
        side = p[at + 2] & 1u;
        if ((p[at + 2] & FM) || cylinder >= ZX_DISK_MAX_CYLINDERS || count > ZX_DISK_MOST_SECTORS) {
            status = core_error_set(error, CORE_STATUS_UNSUPPORTED,
                                    "TD0: track %u side %u (FM, past %u cylinders or over %u "
                                    "sectors) is not emulated", cylinder, side,
                                    ZX_DISK_MAX_CYLINDERS, ZX_DISK_MOST_SECTORS);
            break;
        }
        at += 4;
        for (i = 0; i < count && status == CORE_STATUS_OK; i++) {
            const uint8_t *h = p + at;
            ZxDiskSector *x = &sectors[n];
            uint8_t *data = datas + (size_t)n * 16384u;
            size_t length;
            bool stored;
            if (size - at < 6u) {
                status = core_error_set(error, CORE_STATUS_PARSE_ERROR, "TD0: a sector is cut");
                break;
            }
            at += 6;
            memset(x, 0, sizeof *x);
            x->track = h[0];
            x->side = h[1];
            x->sector = h[2];
            x->size_code = h[3];
            x->flags = (uint8_t)(((h[4] & FLAG_BAD_DATA) ? ZX_SECTOR_BAD_DATA : 0u) |
                                 ((h[4] & FLAG_DELETED) ? ZX_SECTOR_DELETED : 0u));
            x->data = data;
            length = zx_disk_sector_length(h[3]);
            stored = !(h[4] & (FLAG_NO_DATA | FLAG_NOT_KEPT)) && h[3] <= 7u;
            if ((h[4] & FLAG_NO_DATA) || h[3] > 7u) {
                x->flags |= ZX_SECTOR_NO_DATA;
            } else if (!stored) {
                memset(data, 0xE5, length);
            }
            if (stored) {
                size_t used = unpack(p + at, size - at, data, length);
                if (used == 0 || (td0_crc(0, data, length) & 0xFFu) != h[5]) {
                    status = core_error_set(error, CORE_STATUS_PARSE_ERROR,
                                            "TD0: track %u side %u: sector %u's data is wrong",
                                            cylinder, side, h[2]);
                    break;
                }
                at += used;
            }
            if (!(h[4] & FLAG_NO_ID)) {
                n++;                                /* a data field without an ID: unreadable */
            }
        }
        if (status == CORE_STATUS_OK &&
            !zx_disk_format_track(d, cylinder, side, sectors, n, &LAYOUT)) {
            status = core_error_set(error, CORE_STATUS_UNSUPPORTED,
                                    "TD0: track %u side %u's sectors do not fit in a track",
                                    cylinder, side);
        }
    }
    core_free(datas);
    return status;
}

CoreStatus zx_disk_open_td0(ZxDisk *d, const uint8_t *data, size_t size, CoreError *error)
{
    bool packed;
    uint8_t *body = NULL;
    size_t body_size, at = 0;
    unsigned sides;
    CoreStatus status;
    if (size < HEADER || (memcmp(data, "TD", 2) != 0 && memcmp(data, "td", 2) != 0)) {
        return core_error_set(error, CORE_STATUS_PARSE_ERROR, "TD0: not a Teledisk image");
    }
    if (td0_crc(0, data, 10) != core_get_le16(data + 10)) {
        return core_error_set(error, CORE_STATUS_PARSE_ERROR, "TD0: its header's CRC is wrong");
    }
    if (data[2] != 0) {
        return core_error_set(error, CORE_STATUS_UNSUPPORTED,
                              "TD0: volume %u of a set (only whole images are read)", data[2]);
    }
    sides = data[9] == 1u ? 1u : 2u;
    packed = data[0] == 't';
    if (packed) {
        body_size = lz_decode(data + HEADER, size - HEADER, &body);
    } else {
        body_size = size - HEADER;
        body = (uint8_t *)core_alloc(body_size + 1u);
        memcpy(body, data + HEADER, body_size);
    }
    if (data[7] & 0x80u) {
        if (body_size < COMMENT_HEAD ||
            body_size - COMMENT_HEAD < (size_t)core_get_le16(body + 2)) {
            core_free(body);
            return core_error_set(error, CORE_STATUS_PARSE_ERROR, "TD0: its comment is cut");
        }
        at = COMMENT_HEAD + core_get_le16(body + 2);
    }
    status = read_tracks(d, body + at, body_size - at, sides, error);
    core_free(body);
    return status;
}

/* ---- Writing (uncompressed, data as it is) ---------------------------------------- */

CoreStatus zx_disk_save_td0(const ZxDisk *d, uint8_t **out, size_t *size, CoreError *error)
{
    ZxDiskFound found[ZX_DISK_MOST_SECTORS];
    unsigned c, s, i, n;
    size_t total = HEADER + 1u, at;
    uint8_t *t;
    CORE_UNUSED(error);
    for (c = 0; c < d->cylinders; c++) {
        for (s = 0; s < d->sides; s++) {
            n = zx_disk_scan(d, c, s, found, ZX_DISK_MOST_SECTORS);
            total += 4u;
            for (i = 0; i < n; i++) {
                total += 6u;
                if (!(found[i].flags & ZX_SECTOR_NO_DATA)) {
                    total += 3u + zx_disk_sector_length(found[i].size_code);
                }
            }
        }
    }
    t = (uint8_t *)core_alloc_zero(total);
    memcpy(t, "TD", 2);
    t[4] = 0x15;                                               /* Teledisk 1.5's */
    t[6] = 3;                                                  /* a 3.5" 720K drive */
    t[9] = (uint8_t)d->sides;
    core_put_le16(t + 10, td0_crc(0, t, 10));
    at = HEADER;
    for (c = 0; c < d->cylinders; c++) {
        for (s = 0; s < d->sides; s++) {
            n = zx_disk_scan(d, c, s, found, ZX_DISK_MOST_SECTORS);
            t[at] = (uint8_t)n;
            t[at + 1] = (uint8_t)c;
            t[at + 2] = (uint8_t)s;
            t[at + 3] = (uint8_t)td0_crc(0, t + at, 3);
            at += 4;
            for (i = 0; i < n; i++) {
                const ZxDiskFound *x = &found[i];
                size_t length = zx_disk_sector_length(x->size_code);
                uint8_t *h = t + at;
                h[0] = x->track;
                h[1] = x->side;
                h[2] = x->sector;
                h[3] = x->size_code;
                h[4] = (uint8_t)(((x->flags & ZX_SECTOR_BAD_DATA) ? FLAG_BAD_DATA : 0u) |
                                 ((x->flags & ZX_SECTOR_DELETED) ? FLAG_DELETED : 0u) |
                                 ((x->flags & ZX_SECTOR_NO_DATA) ? FLAG_NO_DATA : 0u));
                at += 6;
                if (!(x->flags & ZX_SECTOR_NO_DATA)) {
                    core_put_le16(t + at, (uint16_t)(length + 1u));
                    t[at + 2] = 0;
                    zx_disk_read(d, c, s, x->data_at, t + at + 3, length);
                    h[5] = (uint8_t)td0_crc(0, t + at + 3, length);
                    at += 3u + length;
                }
            }
        }
    }
    t[at] = END_OF_TRACKS;
    *out = t;
    *size = total;
    return CORE_STATUS_OK;
}
