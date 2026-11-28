/*
 * core/json.h - JSON parser (DOM) and streaming writer (D-014).
 *
 * Parser:
 *   - Strict RFC 8259 by default. Options allow // and block comments and
 *     trailing commas, for files that users edit by hand.
 *   - Strings must be valid UTF-8. Escapes are decoded, including surrogate
 *     pairs. Lone surrogates are errors.
 *   - Duplicate keys in an object are errors.
 *   - Object member order is preserved, so files can be rewritten without
 *     reordering keys.
 *   - Every value records its line and column (1-based; the column counts
 *     bytes) so that config validation can point at the exact location.
 *   - Integers that fit in int64_t are kept exact (`is_integer`). All numbers
 *     also have a double value.
 *   - Nesting is limited (default 256 levels) so hostile input cannot
 *     exhaust the stack.
 *
 * Ownership: the whole document lives in the caller's arena.
 *
 * Writer: streaming, compact or indented. It escapes strings, writes doubles
 * with the shortest representation that round-trips, and is independent of
 * the C locale.
 *
 * Thread-safety: none (callers own their arenas and writers).
 */
#ifndef CORE_JSON_H
#define CORE_JSON_H

#include "core/arena.h"
#include "core/status.h"
#include "core/str.h"

CORE_EXTERN_C_BEGIN

typedef enum CoreJsonType {
    CORE_JSON_NULL,
    CORE_JSON_BOOL,
    CORE_JSON_NUMBER,
    CORE_JSON_STRING,
    CORE_JSON_ARRAY,
    CORE_JSON_OBJECT
} CoreJsonType;

typedef struct CoreJsonValue  CoreJsonValue;
typedef struct CoreJsonMember CoreJsonMember;

struct CoreJsonMember {
    CoreStr        key;     /* NUL-terminated in the arena */
    CoreJsonValue *value;
};

struct CoreJsonValue {
    CoreJsonType type;
    uint32_t     line;
    uint32_t     column;
    union {
        bool boolean;
        struct {
            double  value;
            int64_t integer;     /* valid when is_integer */
            bool    is_integer;
        } number;
        CoreStr string;             /* NUL-terminated in the arena; may contain \0 */
        struct {
            CoreJsonValue **items;
            size_t          count;
        } array;
        struct {
            CoreJsonMember *members;
            size_t          count;
        } object;
    } as;
};

typedef struct CoreJsonParseOptions {
    bool   allow_comments;
    bool   allow_trailing_commas;
    size_t max_depth;            /* 0 selects CORE_JSON_DEFAULT_MAX_DEPTH */
} CoreJsonParseOptions;

#define CORE_JSON_DEFAULT_MAX_DEPTH 256

/* Parses `text`. Returns the root value, or NULL with `err` set to
 * CORE_STATUS_PARSE_ERROR and a message of the form "line:column: reason".
 * `options` may be NULL (strict). */
CoreJsonValue *core_json_parse(CoreArena *arena, const char *text, size_t len,
                               const CoreJsonParseOptions *options, CoreError *err);

const char *core_json_type_name(CoreJsonType type);

/* Member lookup in an object; NULL if `obj` is not an object or the key is
 * missing. Linear search (objects in config files are small). */
const CoreJsonValue *core_json_object_get(const CoreJsonValue *obj, const char *key);

/* A deep copy of `value` (its line and column kept) in `arena`. */
CoreJsonValue *core_json_copy(CoreArena *arena, const CoreJsonValue *value);

/* ---- Writer ------------------------------------------------------------ */

#define CORE_JSON_WRITER_MAX_DEPTH 128

typedef struct CoreJsonWriter {
    CoreStrBuf *out;
    int         indent;                              /* spaces per level; 0 = compact */
    uint32_t    depth;
    bool        after_key;                              /* a key was written, a value must follow */
    bool        has_items[CORE_JSON_WRITER_MAX_DEPTH];  /* per level: something written already */
    bool        is_object[CORE_JSON_WRITER_MAX_DEPTH];
} CoreJsonWriter;

void core_json_writer_init(CoreJsonWriter *w, CoreStrBuf *out, int indent);

void core_json_write_begin_object(CoreJsonWriter *w);
void core_json_write_end_object(CoreJsonWriter *w);
void core_json_write_begin_array(CoreJsonWriter *w);
void core_json_write_end_array(CoreJsonWriter *w);
void core_json_write_key(CoreJsonWriter *w, CoreStr key);
void core_json_write_string(CoreJsonWriter *w, CoreStr value);
void core_json_write_integer(CoreJsonWriter *w, int64_t value);
void core_json_write_number(CoreJsonWriter *w, double value);   /* NaN/Inf are written as null */
void core_json_write_bool(CoreJsonWriter *w, bool value);
void core_json_write_null(CoreJsonWriter *w);

/* Writes a parsed value (and its children) through the same writer. */
void core_json_write_value(CoreJsonWriter *w, const CoreJsonValue *value);

CORE_EXTERN_C_END

#endif /* CORE_JSON_H */
