/*
 * core/tar.c - Reading tar archives (see tar.h).
 *
 * A state machine over 512-byte blocks: a header is gathered whole, then
 * its data goes straight to the sink (or into a buffer for the GNU long
 * names and pax records that describe the next entry, or nowhere when
 * skipped), then the padding to the next block.
 */
#include "core/tar.h"

#include "core/alloc.h"

#include <string.h>

#define BLOCK      512u
#define META_MAX   (1u << 20)   /* the largest long name or pax header read */
#define NAME_LIMIT 4096u /* the longest path given */

typedef enum Seq {
    SEQ_HEADER,
    SEQ_DATA,                   /* a file's data, to the sink */
    SEQ_META,                   /* a long name or pax header, gathered */
    SEQ_SKIP,                   /* data of an entry not told */
    SEQ_PADDING,
    SEQ_END,
    SEQ_ERROR
} Seq;

typedef enum Meta {
    META_NONE,
    META_LONG_NAME,             /* GNU 'L' */
    META_LONG_LINK,             /* GNU 'K' */
    META_PAX,                   /* 'x', for the next entry */
    META_PAX_GLOBAL             /* 'g', ignored */
} Meta;

struct CoreTar {
    CoreTarSink sink;
    Seq         seq;
    CoreError   error;

    uint8_t     header[BLOCK];
    size_t      header_len;
    uint64_t    left;           /* data bytes still to come */
    size_t      padding;        /* bytes of padding after the data */
    bool        tell_end;       /* call sink.end after the padding */

    Meta        meta;
    uint8_t    *meta_buf;
    size_t      meta_len;

    /* what the headers before this entry said */
    char       *long_name;
    char       *long_link;
    char       *pax_path;
    char       *pax_link;
    bool        has_pax_size;
    uint64_t    pax_size;

    char        path[NAME_LIMIT + 1];
    char        link[NAME_LIMIT + 1];
};

static CoreStatus fail(CoreTar *t, CoreError *err, CoreStatus code, const char *what)
{
    t->seq = SEQ_ERROR;
    core_error_set(&t->error, code, "tar: %s", what);
    if (err) {
        *err = t->error;
    }
    return code;
}

/* A sink's failure: kept to be given again. */
static CoreStatus sink_failed(CoreTar *t, CoreStatus status, CoreError *err)
{
    t->seq = SEQ_ERROR;
    if (err) {
        t->error = *err;
    } else {
        core_error_set(&t->error, status, "tar: stopped");
    }
    return status;
}

static char *take_string(const uint8_t *p, size_t len)
{
    char *s;
    while (len > 0 && p[len - 1] == 0) {
        len--;
    }
    s = (char *)core_alloc(len + 1);
    memcpy(s, p, len);
    s[len] = 0;
    return s;
}

static void replace(char **slot, char *value)
{
    core_free(*slot);
    *slot = value;
}

static void forget_pending(CoreTar *t)
{
    replace(&t->long_name, NULL);
    replace(&t->long_link, NULL);
    replace(&t->pax_path, NULL);
    replace(&t->pax_link, NULL);
    t->has_pax_size = false;
}

/* A field's text: up to its first 0 or its whole width. */
static size_t field_len(const uint8_t *p, size_t width)
{
    size_t n = 0;
    while (n < width && p[n] != 0) {
        n++;
    }
    return n;
}

/* A number: octal (blanks around it) or GNU's base 256. */
static bool number(const uint8_t *p, size_t width, uint64_t *out)
{
    size_t i = 0;
    *out = 0;
    if (p[0] & 0x80u) {
        if (p[0] != 0x80u) {
            return false;   /* negative */
        }
        for (i = 1; i < width; i++) {
            if (*out >> 56) {
                return false;
            }
            *out = *out << 8 | p[i];
        }
        return true;
    }
    while (i < width && p[i] == ' ') {
        i++;
    }
    for (; i < width && p[i] >= '0' && p[i] <= '7'; i++) {
        if (*out >> 61) {
            return false;
        }
        *out = *out << 3 | (uint64_t)(p[i] - '0');
    }
    for (; i < width; i++) {
        if (p[i] != ' ' && p[i] != 0) {
            return false;
        }
    }
    return true;
}

static bool checksum_ok(const uint8_t *h)
{
    uint64_t stored;
    uint32_t sum_unsigned = 0;
    int32_t sum_signed = 0;
    size_t i;
    if (!number(h + 148, 8, &stored)) {
        return false;
    }
    for (i = 0; i < BLOCK; i++) {
        uint8_t b = (i >= 148 && i < 156) ? (uint8_t)' ' : h[i];
        sum_unsigned += b;
        sum_signed += (int8_t)b;
    }
    /* old archivers summed signed chars */
    return stored == sum_unsigned || (int64_t)stored == sum_signed;
}

static bool all_zero(const uint8_t *h)
{
    size_t i;
    for (i = 0; i < BLOCK; i++) {
        if (h[i] != 0) {
            return false;
        }
    }
    return true;
}

/* The pax records "<length> <key>=<value>\n" this reader uses. */
static bool read_pax(CoreTar *t, const uint8_t *p, size_t len)
{
    size_t at = 0;
    while (at < len) {
        size_t rec = 0, i = at, key, eq, end;
        while (i < len && p[i] >= '0' && p[i] <= '9') {
            rec = rec * 10 + (size_t)(p[i++] - '0');
            if (rec > len) {
                return false;
            }
        }
        if (i == at || i >= len || p[i] != ' ' || rec < i - at + 3 || at + rec > len ||
            p[at + rec - 1] != '\n') {
            return false;
        }
        key = i + 1;
        end = at + rec - 1;
        for (eq = key; eq < end && p[eq] != '='; eq++) {
        }
        if (eq == end) {
            return false;
        }
        if (eq - key == 4 && memcmp(p + key, "path", 4) == 0) {
            char *v = (char *)core_alloc(end - eq);
            memcpy(v, p + eq + 1, end - eq - 1);
            v[end - eq - 1] = 0;
            replace(&t->pax_path, v);
        } else if (eq - key == 8 && memcmp(p + key, "linkpath", 8) == 0) {
            char *v = (char *)core_alloc(end - eq);
            memcpy(v, p + eq + 1, end - eq - 1);
            v[end - eq - 1] = 0;
            replace(&t->pax_link, v);
        } else if (eq - key == 4 && memcmp(p + key, "size", 4) == 0) {
            uint64_t v = 0;
            size_t k;
            if (eq + 1 == end) {
                return false;
            }
            for (k = eq + 1; k < end; k++) {
                if (p[k] < '0' || p[k] > '9' || v > (UINT64_MAX - 9) / 10) {
                    return false;
                }
                v = v * 10 + (uint64_t)(p[k] - '0');
            }
            t->pax_size = v;
            t->has_pax_size = true;
        }
        at += rec;
    }
    return true;
}

/* Where an entry's data goes after its header. */
static void start_data(CoreTar *t, Seq seq, uint64_t size, bool tell_end)
{
    t->left = size;
    t->padding = (size_t)((BLOCK - size % BLOCK) % BLOCK);
    t->tell_end = tell_end;
    t->seq = size > 0 ? seq : SEQ_PADDING;
}

static CoreStatus copy_name(CoreTar *t, char *dest, const char *pending, const char *pax,
                            const uint8_t *field, size_t width, const uint8_t *prefix,
                            CoreError *err)
{
    const char *src = pax ? pax : pending;
    size_t len;
    if (src) {
        len = strlen(src);
        if (len > NAME_LIMIT) {
            return fail(t, err, CORE_STATUS_LIMIT_EXCEEDED, "a name too long");
        }
        memcpy(dest, src, len + 1);
        return CORE_STATUS_OK;
    }
    len = 0;
    if (prefix && prefix[0]) {
        size_t n = field_len(prefix, 155);
        memcpy(dest, prefix, n);
        dest[n] = '/';
        len = n + 1;
    }
    width = field_len(field, width);
    memcpy(dest + len, field, width);
    dest[len + width] = 0;
    return CORE_STATUS_OK;
}

static CoreStatus header(CoreTar *t, CoreError *err)
{
    const uint8_t *h = t->header;
    uint8_t type = h[156];
    uint64_t size, mode;
    bool ustar = memcmp(h + 257, "ustar\0", 6) == 0;
    CoreTarEntry e;
    CoreStatus status;

    if (all_zero(h)) {
        forget_pending(t);
        t->seq = SEQ_END;
        return CORE_STATUS_OK;
    }
    if (!checksum_ok(h)) {
        return fail(t, err, CORE_STATUS_PARSE_ERROR, "damaged header (checksum)");
    }
    if (!number(h + 124, 12, &size) || !number(h + 100, 8, &mode)) {
        return fail(t, err, CORE_STATUS_PARSE_ERROR, "damaged header");
    }
    switch (type) {
    case 'L':
    case 'K':
    case 'x':
    case 'g':
        if (size > META_MAX) {
            return fail(t, err, CORE_STATUS_LIMIT_EXCEEDED, "a header too long");
        }
        t->meta = type == 'L' ? META_LONG_NAME : type == 'K' ? META_LONG_LINK
                                               : type == 'x' ? META_PAX : META_PAX_GLOBAL;
        if (size == 0) {
            t->meta = META_NONE;    /* says nothing */
        } else {
            t->meta_buf = (uint8_t *)core_alloc((size_t)size);
            t->meta_len = 0;
        }
        start_data(t, SEQ_META, size, false);
        return CORE_STATUS_OK;
    case 'S':
        return fail(t, err, CORE_STATUS_UNSUPPORTED, "sparse files");
    default:
        break;
    }
    if (t->has_pax_size) {
        size = t->pax_size;
    }
    memset(&e, 0, sizeof e);
    if (type == '0' || type == 0 || type == '7') {
        e.type = CORE_TAR_FILE;
    } else if (type == '5') {
        e.type = CORE_TAR_DIR;
    } else if (type == '2') {
        e.type = CORE_TAR_SYMLINK;
    } else if (type == '1') {
        e.type = CORE_TAR_HARDLINK;
    } else {
        forget_pending(t);
        start_data(t, SEQ_SKIP, size, false);
        return CORE_STATUS_OK;
    }
    status = copy_name(t, t->path, t->long_name, t->pax_path, h, 100, ustar ? h + 345 : NULL,
                       err);
    if (status == CORE_STATUS_OK) {
        status = copy_name(t, t->link, t->long_link, t->pax_link, h + 157, 100, NULL, err);
    }
    forget_pending(t);
    if (status != CORE_STATUS_OK) {
        return status;
    }
    e.path = t->path;
    e.link = e.type == CORE_TAR_SYMLINK || e.type == CORE_TAR_HARDLINK ? t->link : "";
    e.mode = (uint32_t)(mode & 07777u);
    e.size = e.type == CORE_TAR_FILE ? size : 0;
    status = t->sink.entry(t->sink.user, &e, err);
    if (status != CORE_STATUS_OK) {
        return sink_failed(t, status, err);
    }
    if (e.type == CORE_TAR_FILE) {
        start_data(t, SEQ_DATA, size, true);
    } else {
        start_data(t, SEQ_SKIP, size, true);
    }
    return CORE_STATUS_OK;
}

static CoreStatus meta_done(CoreTar *t, CoreError *err)
{
    bool ok = true;
    switch (t->meta) {
    case META_LONG_NAME:
        replace(&t->long_name, take_string(t->meta_buf, t->meta_len));
        break;
    case META_LONG_LINK:
        replace(&t->long_link, take_string(t->meta_buf, t->meta_len));
        break;
    case META_PAX:
        ok = read_pax(t, t->meta_buf, t->meta_len);
        break;
    default:
        break;
    }
    core_free(t->meta_buf);
    t->meta_buf = NULL;
    t->meta = META_NONE;
    return ok ? CORE_STATUS_OK : fail(t, err, CORE_STATUS_PARSE_ERROR, "damaged pax header");
}

CoreTar *core_tar_create(const CoreTarSink *sink)
{
    CoreTar *t = (CoreTar *)core_alloc(sizeof *t);
    memset(t, 0, sizeof *t);
    t->sink = *sink;
    t->seq = SEQ_HEADER;
    return t;
}

void core_tar_destroy(CoreTar *t)
{
    if (t) {
        forget_pending(t);
        core_free(t->meta_buf);
        core_free(t);
    }
}

CoreStatus core_tar_feed(CoreTar *t, const uint8_t *data, size_t size, CoreError *err)
{
    size_t at = 0;
    while (at < size) {
        size_t n = size - at;
        CoreStatus status = CORE_STATUS_OK;
        switch (t->seq) {
        case SEQ_HEADER:
            if (n > BLOCK - t->header_len) {
                n = BLOCK - t->header_len;
            }
            memcpy(t->header + t->header_len, data + at, n);
            t->header_len += n;
            at += n;
            if (t->header_len == BLOCK) {
                t->header_len = 0;
                status = header(t, err);
            }
            break;
        case SEQ_DATA:
        case SEQ_META:
        case SEQ_SKIP:
            if (n > t->left) {
                n = (size_t)t->left;
            }
            if (t->seq == SEQ_DATA) {
                status = t->sink.data(t->sink.user, data + at, n, err);
                if (status != CORE_STATUS_OK) {
                    return sink_failed(t, status, err);
                }
            } else if (t->seq == SEQ_META) {
                memcpy(t->meta_buf + t->meta_len, data + at, n);
                t->meta_len += n;
            }
            at += n;
            t->left -= n;
            if (t->left == 0) {
                if (t->seq == SEQ_META) {
                    status = meta_done(t, err);
                }
                if (t->seq != SEQ_ERROR) {
                    t->seq = SEQ_PADDING;
                }
            }
            break;
        case SEQ_PADDING:
            if (n > t->padding) {
                n = t->padding;
            }
            at += n;
            t->padding -= n;
            break;
        case SEQ_END:
            return CORE_STATUS_OK;
        case SEQ_ERROR:
            if (err) {
                *err = t->error;
            }
            return t->error.code;
        }
        if (status != CORE_STATUS_OK) {
            return status;
        }
        if (t->seq == SEQ_PADDING && t->padding == 0) {
            t->seq = SEQ_HEADER;
            if (t->tell_end) {
                t->tell_end = false;
                status = t->sink.end(t->sink.user, err);
                if (status != CORE_STATUS_OK) {
                    return sink_failed(t, status, err);
                }
            }
        }
    }
    if (t->seq == SEQ_ERROR) {
        if (err) {
            *err = t->error;
        }
        return t->error.code;
    }
    return CORE_STATUS_OK;
}

CoreStatus core_tar_finish(CoreTar *t, CoreError *err)
{
    if (t->seq == SEQ_ERROR) {
        if (err) {
            *err = t->error;
        }
        return t->error.code;
    }
    if (t->seq == SEQ_END || (t->seq == SEQ_HEADER && t->header_len == 0 &&
                              t->long_name == NULL && t->long_link == NULL &&
                              t->pax_path == NULL && t->pax_link == NULL && !t->has_pax_size)) {
        return CORE_STATUS_OK;
    }
    return fail(t, err, CORE_STATUS_PARSE_ERROR, "cut short");
}
