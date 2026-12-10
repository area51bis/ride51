/*
 * core/str.h - String views, string builders and UTF-8 / UTF-16 conversion.
 *
 * All text is UTF-8 (12 §4). CoreStr is a non-owning view (pointer + length,
 * not necessarily NUL-terminated). CoreStrBuf is an owning, growable buffer that
 * is always NUL-terminated.
 *
 * UTF-16 exists only for OS boundaries that require it (Win32).
 *
 * Thread-safety: none (plain values).
 */
#ifndef CORE_STR_H
#define CORE_STR_H

#include "core/defs.h"

#include <stdarg.h>

CORE_EXTERN_C_BEGIN

/* ---- String view ------------------------------------------------------- */

typedef struct CoreStr {
    const char *ptr;
    size_t      len;
} CoreStr;

/* View of a string literal: CORE_STR_LIT("abc"). */
#define CORE_STR_LIT(s) core_str_make((s), sizeof(s) - 1)

CORE_INLINE CoreStr core_str_make(const char *ptr, size_t len)
{
    CoreStr s;
    s.ptr = ptr;
    s.len = len;
    return s;
}

CoreStr core_str_from_cstr(const char *cstr);       /* NULL gives an empty view */
bool core_str_eq(CoreStr a, CoreStr b);
bool core_str_eq_cstr(CoreStr a, const char *b);
/* Equal ignoring the case of ASCII letters ("INCLUDE", "include"). */
bool core_str_eq_nocase(CoreStr a, CoreStr b);
/* Byte order, a prefix first: < 0, 0 or > 0. */
int  core_str_cmp(CoreStr a, CoreStr b);
bool core_str_starts_with(CoreStr s, CoreStr prefix);
bool core_str_ends_with(CoreStr s, CoreStr suffix);
/* Without the blanks (spaces, tabs) at both ends. */
CoreStr core_str_trim(CoreStr s);
/* The line of `text` (`size` bytes) at *at, without its end ("\n" or "\r\n"), *at moved past
 * it; false when none is left. */
bool core_str_next_line(const char *text, size_t size, size_t *at, CoreStr *line);

/* ---- String builder ---------------------------------------------------- */

typedef struct CoreStrBuf {
    char  *data;      /* NUL-terminated; NULL until the first append */
    size_t len;
    size_t capacity;  /* bytes allocated, including the terminator */
} CoreStrBuf;

void core_strbuf_init(CoreStrBuf *sb);
void core_strbuf_fini(CoreStrBuf *sb);
void core_strbuf_clear(CoreStrBuf *sb);
/* Keeps the first `len` chars; `len` must not exceed the current length. */
void core_strbuf_truncate(CoreStrBuf *sb, size_t len);
void core_strbuf_reserve(CoreStrBuf *sb, size_t len);   /* room for `len` chars + NUL */

void core_strbuf_append(CoreStrBuf *sb, const char *data, size_t len);
void core_strbuf_append_str(CoreStrBuf *sb, CoreStr s);
void core_strbuf_append_cstr(CoreStrBuf *sb, const char *cstr);
void core_strbuf_append_char(CoreStrBuf *sb, char c);
void core_strbuf_append_codepoint(CoreStrBuf *sb, uint32_t cp);  /* encoded as UTF-8 */
void core_strbuf_append_fmt(CoreStrBuf *sb, const char *fmt, ...) CORE_PRINTF_FMT(2, 3);
void core_strbuf_append_vfmt(CoreStrBuf *sb, const char *fmt, va_list args);

/* Always valid: returns "" for an empty builder. */
const char *core_strbuf_cstr(const CoreStrBuf *sb);
CoreStr     core_strbuf_view(const CoreStrBuf *sb);

/* Transfers ownership of the buffer to the caller (free with core_free) and
 * resets the builder. Never returns NULL. */
char *core_strbuf_detach(CoreStrBuf *sb);

/* A copy of `cstr` to free with core_free; NULL for NULL. */
char *core_str_dup(const char *cstr);

/* ---- UTF-8 ------------------------------------------------------------- */

#define CORE_UNICODE_MAX         0x10FFFFu
#define CORE_UNICODE_REPLACEMENT 0xFFFDu

/* Decodes one code point from `s` (at most `len` bytes) and stores it in
 * `*cp`. Returns the number of bytes consumed (1..4). Invalid or truncated
 * sequences, overlongs and surrogates yield U+FFFD and consume 1 byte, so
 * decoding always makes progress. `len` must be > 0. */
size_t core_utf8_decode(const char *s, size_t len, uint32_t *cp);

/* Encodes `cp` into `out` (4 bytes). Returns the length, or 0 if `cp` is not
 * a Unicode scalar value. */
size_t core_utf8_encode(uint32_t cp, char out[4]);

/* Number of code points in `s` (bytes that are not continuation bytes). */
size_t core_utf8_count(const char *s, size_t len);

/* Returns true if `s` is valid UTF-8. On failure, stores the offset of the
 * first invalid byte in `*bad_offset` (if non-NULL). */
bool core_utf8_validate(const char *s, size_t len, size_t *bad_offset);

/* ---- UTF-16 (OS boundaries only) --------------------------------------- */

/* Converts UTF-8 to a newly allocated, NUL-terminated UTF-16 string
 * (free with core_free). Invalid input becomes U+FFFD. Sets *out_len (code
 * units, without the terminator) if non-NULL. */
uint16_t *core_utf8_to_utf16(const char *s, size_t len, size_t *out_len);

/* Converts NUL-terminated UTF-16 to a newly allocated, NUL-terminated UTF-8
 * string (free with core_free). Unpaired surrogates become U+FFFD. */
char *core_utf16_to_utf8(const uint16_t *s, size_t *out_len);

CORE_EXTERN_C_END

#endif /* CORE_STR_H */
