#include "core/str.h"

#include "core/alloc.h"
#include "core/assert.h"

#include <stdio.h>
#include <string.h>

/* ---- String view ------------------------------------------------------- */

CoreStr core_str_from_cstr(const char *cstr)
{
    return cstr ? core_str_make(cstr, strlen(cstr)) : core_str_make("", 0);
}

bool core_str_eq(CoreStr a, CoreStr b)
{
    return a.len == b.len && (a.len == 0 || memcmp(a.ptr, b.ptr, a.len) == 0);
}

bool core_str_eq_cstr(CoreStr a, const char *b)
{
    return core_str_eq(a, core_str_from_cstr(b));
}

bool core_str_eq_nocase(CoreStr a, CoreStr b)
{
    size_t i;
    if (a.len != b.len) {
        return false;
    }
    for (i = 0; i < a.len; i++) {
        char x = a.ptr[i], y = b.ptr[i];
        x = (char)(x >= 'A' && x <= 'Z' ? x + ('a' - 'A') : x);
        y = (char)(y >= 'A' && y <= 'Z' ? y + ('a' - 'A') : y);
        if (x != y) {
            return false;
        }
    }
    return true;
}

int core_str_cmp(CoreStr a, CoreStr b)
{
    size_t n = a.len < b.len ? a.len : b.len;
    int    c = n > 0 ? memcmp(a.ptr, b.ptr, n) : 0;
    if (c != 0) {
        return c;
    }
    return a.len < b.len ? -1 : a.len > b.len ? 1 : 0;
}

bool core_str_starts_with(CoreStr s, CoreStr prefix)
{
    return s.len >= prefix.len && memcmp(s.ptr, prefix.ptr, prefix.len) == 0;
}

bool core_str_ends_with(CoreStr s, CoreStr suffix)
{
    return s.len >= suffix.len && memcmp(s.ptr + s.len - suffix.len, suffix.ptr, suffix.len) == 0;
}

CoreStr core_str_trim(CoreStr s)
{
    while (s.len > 0 && (s.ptr[0] == ' ' || s.ptr[0] == '\t')) {
        s.ptr++;
        s.len--;
    }
    while (s.len > 0 && (s.ptr[s.len - 1] == ' ' || s.ptr[s.len - 1] == '\t')) {
        s.len--;
    }
    return s;
}

bool core_str_next_line(const char *text, size_t size, size_t *at, CoreStr *line)
{
    const char *nl;
    size_t len;
    if (*at >= size) {
        return false;
    }
    nl = (const char *)memchr(text + *at, '\n', size - *at);
    len = nl != NULL ? (size_t)(nl - (text + *at)) : size - *at;
    *line = core_str_make(text + *at, len > 0 && text[*at + len - 1] == '\r' ? len - 1 : len);
    *at += len + 1;
    return true;
}

/* ---- String builder ---------------------------------------------------- */

void core_strbuf_init(CoreStrBuf *sb)
{
    sb->data = NULL;
    sb->len = 0;
    sb->capacity = 0;
}

void core_strbuf_fini(CoreStrBuf *sb)
{
    core_free(sb->data);
    core_strbuf_init(sb);
}

void core_strbuf_clear(CoreStrBuf *sb)
{
    core_strbuf_truncate(sb, 0);
}

void core_strbuf_truncate(CoreStrBuf *sb, size_t len)
{
    CORE_ASSERT(len <= sb->len);
    sb->len = len;
    if (sb->data) {
        sb->data[len] = '\0';
    }
}

void core_strbuf_reserve(CoreStrBuf *sb, size_t len)
{
    size_t capacity;

    if (len == SIZE_MAX) {
        core_panic("string size overflow");
    }
    if (len + 1 <= sb->capacity) {
        return;
    }
    capacity = sb->capacity < 32 ? 32 : sb->capacity + sb->capacity / 2;
    if (capacity < len + 1) {
        capacity = len + 1;
    }
    sb->data = (char *)core_realloc(sb->data, capacity);
    sb->capacity = capacity;
}

void core_strbuf_append(CoreStrBuf *sb, const char *data, size_t len)
{
    if (len > SIZE_MAX - 1 - sb->len) {
        core_panic("string size overflow");
    }
    core_strbuf_reserve(sb, sb->len + len);
    if (len) {
        memcpy(sb->data + sb->len, data, len);
    }
    sb->len += len;
    sb->data[sb->len] = '\0';
}

void core_strbuf_append_str(CoreStrBuf *sb, CoreStr s)
{
    core_strbuf_append(sb, s.ptr, s.len);
}

void core_strbuf_append_cstr(CoreStrBuf *sb, const char *cstr)
{
    core_strbuf_append(sb, cstr, strlen(cstr));
}

void core_strbuf_append_char(CoreStrBuf *sb, char c)
{
    core_strbuf_append(sb, &c, 1);
}

void core_strbuf_append_codepoint(CoreStrBuf *sb, uint32_t cp)
{
    char buf[4];
    size_t n = core_utf8_encode(cp, buf);
    if (n == 0) {
        n = core_utf8_encode(CORE_UNICODE_REPLACEMENT, buf);
    }
    core_strbuf_append(sb, buf, n);
}

void core_strbuf_append_vfmt(CoreStrBuf *sb, const char *fmt, va_list args)
{
    va_list copy;
    int needed;

    va_copy(copy, args);
    needed = vsnprintf(NULL, 0, fmt, copy);
    va_end(copy);
    if (needed < 0) {
        core_panic("invalid format string: %s", fmt);
    }
    core_strbuf_reserve(sb, sb->len + (size_t)needed);
    vsnprintf(sb->data + sb->len, (size_t)needed + 1, fmt, args);
    sb->len += (size_t)needed;
}

void core_strbuf_append_fmt(CoreStrBuf *sb, const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    core_strbuf_append_vfmt(sb, fmt, args);
    va_end(args);
}

const char *core_strbuf_cstr(const CoreStrBuf *sb)
{
    return sb->data ? sb->data : "";
}

CoreStr core_strbuf_view(const CoreStrBuf *sb)
{
    return core_str_make(core_strbuf_cstr(sb), sb->len);
}

char *core_strbuf_detach(CoreStrBuf *sb)
{
    char *data;
    core_strbuf_reserve(sb, sb->len);   /* guarantees a buffer even when empty */
    sb->data[sb->len] = '\0';
    data = sb->data;
    core_strbuf_init(sb);
    return data;
}

char *core_str_dup(const char *cstr)
{
    size_t len;
    char *copy;
    if (cstr == NULL) {
        return NULL;
    }
    len = strlen(cstr);
    copy = (char *)core_alloc(len + 1);
    memcpy(copy, cstr, len + 1);
    return copy;
}

/* ---- UTF-8 ------------------------------------------------------------- */

/*
 * Table-driven decoder (Unicode Table 3-7). Each lead byte maps to a class.
 * The class gives the sequence length (0 = invalid lead) and the valid range
 * of the second byte, which rejects overlongs, surrogates and values above
 * U+10FFFF in a single check.
 */
typedef struct Utf8Class {
    uint8_t length;
    uint8_t second_min;
    uint8_t second_max;
} Utf8Class;

enum {
    U8_INVALID, U8_ASCII, U8_TWO, U8_E0, U8_THREE, U8_ED, U8_F0, U8_FOUR, U8_F4
};

static const Utf8Class g_utf8_classes[] = {
    /* U8_INVALID */ { 0, 0x00, 0x00 },
    /* U8_ASCII   */ { 1, 0x00, 0x00 },
    /* U8_TWO     */ { 2, 0x80, 0xBF },
    /* U8_E0      */ { 3, 0xA0, 0xBF },
    /* U8_THREE   */ { 3, 0x80, 0xBF },
    /* U8_ED      */ { 3, 0x80, 0x9F },
    /* U8_F0      */ { 4, 0x90, 0xBF },
    /* U8_FOUR    */ { 4, 0x80, 0xBF },
    /* U8_F4      */ { 4, 0x80, 0x8F },
};

#define X2(c)  c, c
#define X4(c)  X2(c), X2(c)
#define X8(c)  X4(c), X4(c)
#define X16(c) X8(c), X8(c)

static const uint8_t g_utf8_lead_class[256] = {
    X16(U8_ASCII), X16(U8_ASCII), X16(U8_ASCII), X16(U8_ASCII),     /* 00-3F */
    X16(U8_ASCII), X16(U8_ASCII), X16(U8_ASCII), X16(U8_ASCII),     /* 40-7F */
    X16(U8_INVALID), X16(U8_INVALID), X16(U8_INVALID), X16(U8_INVALID), /* 80-BF */
    X2(U8_INVALID), X8(U8_TWO), X4(U8_TWO), X2(U8_TWO),             /* C0-CF */
    X16(U8_TWO),                                                    /* D0-DF */
    U8_E0, X8(U8_THREE), X4(U8_THREE), U8_ED, X2(U8_THREE),         /* E0-EF */
    U8_F0, X2(U8_FOUR), U8_FOUR, U8_F4, X8(U8_INVALID), X2(U8_INVALID), U8_INVALID /* F0-FF */
};

#undef X2
#undef X4
#undef X8
#undef X16

CORE_STATIC_ASSERT(sizeof(g_utf8_lead_class) == 256, utf8_lead_table_size);

size_t core_utf8_decode(const char *s, size_t len, uint32_t *cp)
{
    const unsigned char *p = (const unsigned char *)s;
    const Utf8Class *cls;
    uint32_t value;
    size_t i;

    CORE_ASSERT(len > 0);
    if (p[0] < 0x80) {
        *cp = p[0];
        return 1;
    }
    cls = &g_utf8_classes[g_utf8_lead_class[p[0]]];
    if (cls->length == 0 || len < cls->length ||
        p[1] < cls->second_min || p[1] > cls->second_max) {
        *cp = CORE_UNICODE_REPLACEMENT;
        return 1;
    }
    value = p[0] & (0xFFu >> (cls->length + 1));
    value = (value << 6) | (p[1] & 0x3Fu);
    for (i = 2; i < cls->length; i++) {
        if ((p[i] & 0xC0u) != 0x80u) {
            *cp = CORE_UNICODE_REPLACEMENT;
            return 1;
        }
        value = (value << 6) | (p[i] & 0x3Fu);
    }
    *cp = value;
    return cls->length;
}

size_t core_utf8_encode(uint32_t cp, char out[4])
{
    if (cp < 0x80) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp >= 0xD800 && cp <= 0xDFFF) {
        return 0;   /* surrogates are not scalar values */
    }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    if (cp <= CORE_UNICODE_MAX) {
        out[0] = (char)(0xF0 | (cp >> 18));
        out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[3] = (char)(0x80 | (cp & 0x3F));
        return 4;
    }
    return 0;
}

size_t core_utf8_count(const char *s, size_t len)
{
    size_t i, n = 0;
    for (i = 0; i < len; i++) {
        if (((unsigned char)s[i] & 0xC0u) != 0x80u) {
            n++;
        }
    }
    return n;
}

bool core_utf8_validate(const char *s, size_t len, size_t *bad_offset)
{
    size_t i = 0;

    while (i < len) {
        uint32_t cp;
        size_t n;

        if ((unsigned char)s[i] < 0x80) {   /* fast path for ASCII */
            i++;
            continue;
        }
        n = core_utf8_decode(s + i, len - i, &cp);
        if (cp == CORE_UNICODE_REPLACEMENT && n == 1) {
            /* A genuine U+FFFD is 3 bytes long, so n == 1 means invalid input. */
            if (bad_offset) {
                *bad_offset = i;
            }
            return false;
        }
        i += n;
    }
    return true;
}

/* ---- UTF-16 ------------------------------------------------------------ */

uint16_t *core_utf8_to_utf16(const char *s, size_t len, size_t *out_len)
{
    /* Each UTF-8 byte yields at most one UTF-16 unit, so `len` units suffice. */
    uint16_t *out = (uint16_t *)core_alloc_array_at(len + 1, sizeof(uint16_t), false,
                                                    __FILE__, __LINE__);
    size_t i = 0, o = 0;

    while (i < len) {
        uint32_t cp;
        i += core_utf8_decode(s + i, len - i, &cp);
        if (cp >= 0x10000) {
            cp -= 0x10000;
            out[o++] = (uint16_t)(0xD800 + (cp >> 10));
            out[o++] = (uint16_t)(0xDC00 + (cp & 0x3FF));
        } else {
            out[o++] = (uint16_t)cp;
        }
    }
    out[o] = 0;
    if (out_len) {
        *out_len = o;
    }
    return out;
}

char *core_utf16_to_utf8(const uint16_t *s, size_t *out_len)
{
    CoreStrBuf sb;
    size_t i = 0;
    char *result;

    core_strbuf_init(&sb);
    while (s[i] != 0) {
        uint32_t cp = s[i++];
        if (cp >= 0xD800 && cp <= 0xDBFF && s[i] >= 0xDC00 && s[i] <= 0xDFFF) {
            cp = 0x10000 + ((cp - 0xD800) << 10) + (s[i++] - 0xDC00u);
        } else if (cp >= 0xD800 && cp <= 0xDFFF) {
            cp = CORE_UNICODE_REPLACEMENT;
        }
        core_strbuf_append_codepoint(&sb, cp);
    }
    if (out_len) {
        *out_len = sb.len;
    }
    result = core_strbuf_detach(&sb);
    return result;
}
