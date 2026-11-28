#include "core/json.h"

#include "core/array.h"
#include "core/assert.h"

#include <inttypes.h>
#include <locale.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ======================================================================== */
/* Parser                                                                   */
/* ======================================================================== */

typedef struct JsonParser {
    const char                 *text;
    size_t                      len;
    size_t                      pos;
    uint32_t                    line;
    size_t                      line_start;     /* offset of the current line */
    size_t                      depth;
    size_t                      max_depth;
    const CoreJsonParseOptions *options;
    CoreArena                  *arena;
    CoreError                  *err;
    bool                        failed;
    CoreArray                   value_stack;    /* CoreJsonValue*: children being collected */
    CoreArray                   member_stack;   /* CoreJsonMember: members being collected */
    CoreArray                   sort_scratch;   /* CoreJsonMember*: duplicate-key detection */
    CoreStrBuf                  string_buf;     /* decoded string with escapes */
} JsonParser;

static uint32_t current_column(const JsonParser *p)
{
    return (uint32_t)(p->pos - p->line_start + 1);
}

/* Records the first error, located at byte `offset` of the current line. */
static void fail_at(JsonParser *p, size_t offset, const char *reason)
{
    if (!p->failed) {
        p->failed = true;
        core_error_set(p->err, CORE_STATUS_PARSE_ERROR, "%u:%u: %s", p->line,
                       (uint32_t)(offset - p->line_start + 1), reason);
    }
}

static void fail(JsonParser *p, const char *reason)
{
    fail_at(p, p->pos, reason);
}

static bool at_end(const JsonParser *p) { return p->pos >= p->len; }
static char peek(const JsonParser *p) { return at_end(p) ? '\0' : p->text[p->pos]; }

static void advance_newline(JsonParser *p)
{
    p->pos++;
    p->line++;
    p->line_start = p->pos;
}

/* Skips a comment starting at p->pos ('/' already seen). Returns false on error. */
static bool skip_comment(JsonParser *p)
{
    char kind;

    if (p->pos + 1 >= p->len || (p->text[p->pos + 1] != '/' && p->text[p->pos + 1] != '*')) {
        fail(p, "unexpected '/'");
        return false;
    }
    kind = p->text[p->pos + 1];
    p->pos += 2;
    if (kind == '/') {
        while (!at_end(p) && peek(p) != '\n') {
            p->pos++;
        }
        return true;
    }
    for (;;) {
        if (at_end(p)) {
            fail(p, "unterminated comment");
            return false;
        }
        if (peek(p) == '\n') {
            advance_newline(p);
        } else if (peek(p) == '*' && p->pos + 1 < p->len && p->text[p->pos + 1] == '/') {
            p->pos += 2;
            return true;
        } else {
            p->pos++;
        }
    }
}

static bool skip_whitespace(JsonParser *p)
{
    while (!at_end(p)) {
        switch (peek(p)) {
        case ' ':
        case '\t':
        case '\r':
            p->pos++;
            break;
        case '\n':
            advance_newline(p);
            break;
        case '/':
            if (!p->options->allow_comments) {
                fail(p, "comments are not allowed");
                return false;
            }
            if (!skip_comment(p)) {
                return false;
            }
            break;
        default:
            return true;
        }
    }
    return true;
}

static CoreJsonValue *new_value(JsonParser *p, CoreJsonType type, uint32_t line, uint32_t column)
{
    CoreJsonValue *v = CORE_ARENA_NEW(p->arena, CoreJsonValue);
    v->type = type;
    v->line = line;
    v->column = column;
    return v;
}

static bool match_literal(JsonParser *p, const char *word, size_t word_len)
{
    if (p->len - p->pos < word_len || memcmp(p->text + p->pos, word, word_len) != 0) {
        return false;
    }
    p->pos += word_len;
    return true;
}

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* Reads 4 hex digits after "\u". Returns -1 on error. */
static int32_t read_hex4(JsonParser *p)
{
    int32_t value = 0;
    size_t i;

    if (p->len - p->pos < 4) {
        return -1;
    }
    for (i = 0; i < 4; i++) {
        int d = hex_digit(p->text[p->pos + i]);
        if (d < 0) {
            return -1;
        }
        value = (value << 4) | d;
    }
    p->pos += 4;
    return value;
}

/* Decodes one escape sequence (backslash already consumed) into string_buf.
 * Errors point at the backslash. */
static bool parse_escape(JsonParser *p)
{
    static const char simple_from[] = "\"\\/bfnrt";
    static const char simple_to[]   = "\"\\/\b\f\n\r\t";
    size_t start = p->pos - 1;
    const char *found;
    char c;
    int32_t unit, low;

    if (at_end(p)) {
        fail_at(p, start, "unterminated escape sequence");
        return false;
    }
    c = p->text[p->pos++];
    found = c ? strchr(simple_from, c) : NULL;
    if (found) {
        core_strbuf_append_char(&p->string_buf, simple_to[found - simple_from]);
        return true;
    }
    if (c != 'u') {
        fail_at(p, start, "invalid escape sequence");
        return false;
    }
    unit = read_hex4(p);
    if (unit < 0) {
        fail_at(p, start, "invalid \\u escape");
        return false;
    }
    if (unit >= 0xDC00 && unit <= 0xDFFF) {
        fail_at(p, start, "unpaired low surrogate in \\u escape");
        return false;
    }
    if (unit >= 0xD800 && unit <= 0xDBFF) {
        if (!match_literal(p, "\\u", 2) || (low = read_hex4(p)) < 0 ||
            low < 0xDC00 || low > 0xDFFF) {
            fail_at(p, start, "unpaired high surrogate in \\u escape");
            return false;
        }
        unit = 0x10000 + ((unit - 0xD800) << 10) + (low - 0xDC00);
    }
    core_strbuf_append_codepoint(&p->string_buf, (uint32_t)unit);
    return true;
}

/* Parses a string starting at the opening quote. The result lives in the arena. */
static bool parse_string_raw(JsonParser *p, CoreStr *out)
{
    size_t start;
    bool has_escapes = false;

    p->pos++;   /* opening quote */
    start = p->pos;
    core_strbuf_clear(&p->string_buf);

    for (;;) {
        unsigned char c;

        if (at_end(p)) {
            fail(p, "unterminated string");
            return false;
        }
        c = (unsigned char)p->text[p->pos];
        if (c == '"') {
            break;
        }
        if (c < 0x20) {
            fail(p, "control character in string");
            return false;
        }
        if (c == '\\') {
            if (!has_escapes) {
                core_strbuf_append(&p->string_buf, p->text + start, p->pos - start);
                has_escapes = true;
            }
            p->pos++;
            if (!parse_escape(p)) {
                return false;
            }
            continue;
        }
        if (c < 0x80) {
            if (has_escapes) {
                core_strbuf_append_char(&p->string_buf, (char)c);
            }
            p->pos++;
        } else {
            uint32_t cp;
            size_t n = core_utf8_decode(p->text + p->pos, p->len - p->pos, &cp);
            if (n == 1) {   /* multi-byte lead decoding to one byte = invalid */
                fail(p, "invalid UTF-8 in string");
                return false;
            }
            if (has_escapes) {
                core_strbuf_append(&p->string_buf, p->text + p->pos, n);
            }
            p->pos += n;
        }
    }

    if (has_escapes) {
        out->ptr = core_arena_strndup(p->arena, p->string_buf.data ? p->string_buf.data : "",
                                      p->string_buf.len);
        out->len = p->string_buf.len;
    } else {
        out->ptr = core_arena_strndup(p->arena, p->text + start, p->pos - start);
        out->len = p->pos - start;
    }
    p->pos++;   /* closing quote */
    return true;
}

static bool is_digit(char c) { return c >= '0' && c <= '9'; }

/* strtod honours LC_NUMERIC. JSON always uses '.', so it is replaced by the
 * locale's decimal point before converting. */
static double parse_double_locale_independent(const char *s, size_t len)
{
    char buf[512];
    const char *decimal_point = localeconv()->decimal_point;
    size_t i;

    if (len >= sizeof buf) {
        len = sizeof buf - 1;   /* longer literals only lose digits beyond double precision */
    }
    memcpy(buf, s, len);
    buf[len] = '\0';
    if (decimal_point && decimal_point[0] != '.' && decimal_point[0] != '\0') {
        for (i = 0; i < len; i++) {
            if (buf[i] == '.') {
                buf[i] = decimal_point[0];
            }
        }
    }
    return strtod(buf, NULL);
}

static CoreJsonValue *parse_number(JsonParser *p, uint32_t line, uint32_t column)
{
    size_t start = p->pos;
    bool negative = false, integral = true, overflow = false;
    uint64_t magnitude = 0;
    CoreJsonValue *v;

    if (peek(p) == '-') {
        negative = true;
        p->pos++;
    }
    if (peek(p) == '0') {
        p->pos++;
    } else if (is_digit(peek(p))) {
        while (is_digit(peek(p))) {
            unsigned digit = (unsigned)(peek(p) - '0');
            if (magnitude > (UINT64_MAX - digit) / 10) {
                overflow = true;
            } else {
                magnitude = magnitude * 10 + digit;
            }
            p->pos++;
        }
    } else {
        fail(p, "invalid number");
        return NULL;
    }
    if (peek(p) == '.') {
        integral = false;
        p->pos++;
        if (!is_digit(peek(p))) {
            fail(p, "digit expected after decimal point");
            return NULL;
        }
        while (is_digit(peek(p))) {
            p->pos++;
        }
    }
    if (peek(p) == 'e' || peek(p) == 'E') {
        integral = false;
        p->pos++;
        if (peek(p) == '+' || peek(p) == '-') {
            p->pos++;
        }
        if (!is_digit(peek(p))) {
            fail(p, "digit expected in exponent");
            return NULL;
        }
        while (is_digit(peek(p))) {
            p->pos++;
        }
    }

    v = new_value(p, CORE_JSON_NUMBER, line, column);
    v->as.number.value = parse_double_locale_independent(p->text + start, p->pos - start);
    if (integral && !overflow &&
        magnitude <= (negative ? (uint64_t)INT64_MAX + 1u : (uint64_t)INT64_MAX)) {
        v->as.number.is_integer = true;
        v->as.number.integer = negative ? (int64_t)(0 - magnitude) : (int64_t)magnitude;
    }
    return v;
}

static CoreJsonValue *parse_value(JsonParser *p);

/* Copies the top `count` entries of `stack` (from `base`) into the arena. */
static void *take_from_stack(JsonParser *p, CoreArray *stack, size_t base, size_t align)
{
    size_t count = stack->count - base;
    void *items = NULL;

    if (count) {
        size_t bytes = core_arena_array_size(count, stack->elem_size);
        items = core_arena_alloc_aligned(p->arena, bytes, align);
        memcpy(items, core_array_at(stack, base), count * stack->elem_size);
    }
    stack->count = base;
    return items;
}

/*
 * Handles the separator after a container element. Returns 1 if another
 * element follows, 0 if the container closes, -1 on error.
 */
static int next_element(JsonParser *p, char close)
{
    if (!skip_whitespace(p)) {
        return -1;
    }
    if (peek(p) == close) {
        p->pos++;
        return 0;
    }
    if (peek(p) != ',') {
        fail(p, close == ']' ? "',' or ']' expected" : "',' or '}' expected");
        return -1;
    }
    p->pos++;
    if (!skip_whitespace(p)) {
        return -1;
    }
    if (peek(p) == close) {
        if (!p->options->allow_trailing_commas) {
            fail(p, "trailing comma");
            return -1;
        }
        p->pos++;
        return 0;
    }
    return 1;
}

static bool enter_container(JsonParser *p)
{
    if (++p->depth > p->max_depth) {
        fail(p, "nesting too deep");
        return false;
    }
    return true;
}

static CoreJsonValue *parse_array(JsonParser *p, uint32_t line, uint32_t column)
{
    size_t base = p->value_stack.count;
    CoreJsonValue *v;
    int more;

    if (!enter_container(p)) {
        return NULL;
    }
    p->pos++;   /* '[' */
    if (!skip_whitespace(p)) {
        return NULL;
    }
    more = 1;
    if (peek(p) == ']') {
        p->pos++;
        more = 0;
    }
    while (more == 1) {
        CoreJsonValue *item = parse_value(p);
        if (!item) {
            return NULL;
        }
        core_array_append(&p->value_stack, &item);
        more = next_element(p, ']');
    }
    if (more < 0) {
        return NULL;
    }
    p->depth--;
    v = new_value(p, CORE_JSON_ARRAY, line, column);
    v->as.array.count = p->value_stack.count - base;
    v->as.array.items = (CoreJsonValue **)take_from_stack(p, &p->value_stack, base,
                                                          CORE_ALIGNOF(CoreJsonValue *));
    return v;
}

static int compare_member_keys(const void *a, const void *b)
{
    const CoreJsonMember *ma = *(const CoreJsonMember *const *)a;
    const CoreJsonMember *mb = *(const CoreJsonMember *const *)b;
    size_t n = CORE_MIN(ma->key.len, mb->key.len);
    int c = memcmp(ma->key.ptr, mb->key.ptr, n);
    if (c != 0) {
        return c;
    }
    return (ma->key.len > mb->key.len) - (ma->key.len < mb->key.len);
}

/* Sorting pointers to the members (O(n log n)) keeps hostile input with
 * huge objects from becoming quadratic. */
static const CoreJsonMember *find_duplicate_key(JsonParser *p, const CoreJsonMember *members,
                                                size_t count)
{
    const CoreJsonMember **sorted;
    size_t i;

    if (count < 2) {
        return NULL;
    }
    core_array_resize(&p->sort_scratch, count);
    sorted = CORE_ARRAY_DATA(&p->sort_scratch, const CoreJsonMember *);
    for (i = 0; i < count; i++) {
        sorted[i] = &members[i];
    }
    qsort(sorted, count, sizeof *sorted, compare_member_keys);
    for (i = 1; i < count; i++) {
        if (core_str_eq(sorted[i - 1]->key, sorted[i]->key)) {
            /* Report the later occurrence in document order. */
            return sorted[i - 1] > sorted[i] ? sorted[i - 1] : sorted[i];
        }
    }
    return NULL;
}

static CoreJsonValue *parse_object(JsonParser *p, uint32_t line, uint32_t column)
{
    size_t base = p->member_stack.count;
    const CoreJsonMember *dup;
    CoreJsonValue *v;
    int more;

    if (!enter_container(p)) {
        return NULL;
    }
    p->pos++;   /* '{' */
    if (!skip_whitespace(p)) {
        return NULL;
    }
    more = 1;
    if (peek(p) == '}') {
        p->pos++;
        more = 0;
    }
    while (more == 1) {
        CoreJsonMember member;

        if (peek(p) != '"') {
            fail(p, "string key expected");
            return NULL;
        }
        if (!parse_string_raw(p, &member.key) || !skip_whitespace(p)) {
            return NULL;
        }
        if (peek(p) != ':') {
            fail(p, "':' expected after key");
            return NULL;
        }
        p->pos++;
        member.value = parse_value(p);
        if (!member.value) {
            return NULL;
        }
        core_array_append(&p->member_stack, &member);
        more = next_element(p, '}');
    }
    if (more < 0) {
        return NULL;
    }
    p->depth--;
    v = new_value(p, CORE_JSON_OBJECT, line, column);
    v->as.object.count = p->member_stack.count - base;
    v->as.object.members = (CoreJsonMember *)take_from_stack(p, &p->member_stack, base,
                                                             CORE_ALIGNOF(CoreJsonMember));
    dup = find_duplicate_key(p, v->as.object.members, v->as.object.count);
    if (dup) {
        p->failed = true;
        core_error_set(p->err, CORE_STATUS_PARSE_ERROR, "%u:%u: duplicate key \"%s\"",
                       dup->value->line, dup->value->column, dup->key.ptr);
        return NULL;
    }
    return v;
}

static CoreJsonValue *parse_value(JsonParser *p)
{
    uint32_t line, column;
    CoreJsonValue *v;

    if (!skip_whitespace(p)) {
        return NULL;
    }
    line = p->line;
    column = current_column(p);

    switch (peek(p)) {
    case '{':
        return parse_object(p, line, column);
    case '[':
        return parse_array(p, line, column);
    case '"':
        v = new_value(p, CORE_JSON_STRING, line, column);
        return parse_string_raw(p, &v->as.string) ? v : NULL;
    case 't':
        if (match_literal(p, "true", 4)) {
            v = new_value(p, CORE_JSON_BOOL, line, column);
            v->as.boolean = true;
            return v;
        }
        break;
    case 'f':
        if (match_literal(p, "false", 5)) {
            v = new_value(p, CORE_JSON_BOOL, line, column);
            v->as.boolean = false;
            return v;
        }
        break;
    case 'n':
        if (match_literal(p, "null", 4)) {
            return new_value(p, CORE_JSON_NULL, line, column);
        }
        break;
    case '-':
    case '0': case '1': case '2': case '3': case '4':
    case '5': case '6': case '7': case '8': case '9':
        return parse_number(p, line, column);
    case '\0':
        if (at_end(p)) {
            fail(p, "unexpected end of input");
            return NULL;
        }
        break;
    default:
        break;
    }
    fail(p, "unexpected character");
    return NULL;
}

CoreJsonValue *core_json_parse(CoreArena *arena, const char *text, size_t len,
                               const CoreJsonParseOptions *options, CoreError *err)
{
    static const CoreJsonParseOptions strict = { false, false, 0 };
    JsonParser p;
    CoreArenaMark mark = core_arena_mark(arena);
    CoreJsonValue *root;

    memset(&p, 0, sizeof p);
    p.text = text;
    p.len = len;
    p.line = 1;
    p.options = options ? options : &strict;
    p.max_depth = p.options->max_depth ? p.options->max_depth : CORE_JSON_DEFAULT_MAX_DEPTH;
    p.arena = arena;
    p.err = err;
    core_array_init(&p.value_stack, sizeof(CoreJsonValue *));
    core_array_init(&p.member_stack, sizeof(CoreJsonMember));
    core_array_init(&p.sort_scratch, sizeof(const CoreJsonMember *));
    core_strbuf_init(&p.string_buf);

    /* A UTF-8 byte order mark is tolerated at the start of the document. */
    if (len >= 3 && memcmp(text, "\xEF\xBB\xBF", 3) == 0) {
        p.pos = 3;
        p.line_start = 3;
    }

    root = parse_value(&p);
    if (root && skip_whitespace(&p) && !at_end(&p)) {
        fail(&p, "unexpected data after the document");
    }
    if (p.failed) {
        root = NULL;
        core_arena_reset_to_mark(arena, mark);   /* drop partial results */
    }

    core_array_fini(&p.value_stack);
    core_array_fini(&p.member_stack);
    core_array_fini(&p.sort_scratch);
    core_strbuf_fini(&p.string_buf);
    return root;
}

const char *core_json_type_name(CoreJsonType type)
{
    static const char *const names[] = { "null", "bool", "number", "string", "array", "object" };
    return (unsigned)type < CORE_ARRAY_COUNT(names) ? names[type] : "invalid";
}

const CoreJsonValue *core_json_object_get(const CoreJsonValue *obj, const char *key)
{
    CoreStr k;
    size_t i;

    if (!obj || obj->type != CORE_JSON_OBJECT) {
        return NULL;
    }
    k = core_str_from_cstr(key);
    for (i = 0; i < obj->as.object.count; i++) {
        if (core_str_eq(obj->as.object.members[i].key, k)) {
            return obj->as.object.members[i].value;
        }
    }
    return NULL;
}

static CoreStr copy_str(CoreArena *arena, CoreStr s)
{
    return core_str_make(core_arena_strndup(arena, s.ptr, s.len), s.len);
}

CoreJsonValue *core_json_copy(CoreArena *arena, const CoreJsonValue *value)
{
    CoreJsonValue *copy = CORE_ARENA_NEW(arena, CoreJsonValue);
    size_t i;

    *copy = *value;
    switch (value->type) {
    case CORE_JSON_STRING:
        copy->as.string = copy_str(arena, value->as.string);
        break;
    case CORE_JSON_ARRAY:
        copy->as.array.items = CORE_ARENA_NEW_ARRAY(arena, CoreJsonValue *, value->as.array.count);
        for (i = 0; i < value->as.array.count; i++) {
            copy->as.array.items[i] = core_json_copy(arena, value->as.array.items[i]);
        }
        break;
    case CORE_JSON_OBJECT:
        copy->as.object.members =
            CORE_ARENA_NEW_ARRAY(arena, CoreJsonMember, value->as.object.count);
        for (i = 0; i < value->as.object.count; i++) {
            copy->as.object.members[i].key = copy_str(arena, value->as.object.members[i].key);
            copy->as.object.members[i].value =
                core_json_copy(arena, value->as.object.members[i].value);
        }
        break;
    default:
        break;
    }
    return copy;
}

/* ======================================================================== */
/* Writer                                                                   */
/* ======================================================================== */

void core_json_writer_init(CoreJsonWriter *w, CoreStrBuf *out, int indent)
{
    memset(w, 0, sizeof *w);
    w->out = out;
    w->indent = indent;
}

static void write_newline_indent(CoreJsonWriter *w)
{
    uint32_t i;
    if (w->indent <= 0) {
        return;
    }
    core_strbuf_append_char(w->out, '\n');
    for (i = 0; i < w->depth * (uint32_t)w->indent; i++) {
        core_strbuf_append_char(w->out, ' ');
    }
}

/* Emits the separator before a value or key at the current level. */
static void before_item(CoreJsonWriter *w, bool is_key)
{
    if (w->after_key) {
        CORE_ASSERT(!is_key);   /* a key must be followed by a value */
        w->after_key = false;
        return;
    }
    if (w->depth == 0) {
        CORE_ASSERT(!is_key);   /* a key needs an enclosing object */
        return;                 /* top-level value */
    }
    CORE_ASSERT(w->is_object[w->depth] == is_key);   /* objects take keys, arrays values */
    if (w->has_items[w->depth]) {
        core_strbuf_append_char(w->out, ',');
    }
    w->has_items[w->depth] = true;
    write_newline_indent(w);
}

static void begin_container(CoreJsonWriter *w, bool is_object)
{
    before_item(w, false);
    core_strbuf_append_char(w->out, is_object ? '{' : '[');
    CORE_VERIFY(w->depth + 1 < CORE_JSON_WRITER_MAX_DEPTH);
    w->depth++;
    w->has_items[w->depth] = false;
    w->is_object[w->depth] = is_object;
}

static void end_container(CoreJsonWriter *w, bool is_object)
{
    bool had_items;

    CORE_ASSERT(w->depth > 0 && w->is_object[w->depth] == is_object && !w->after_key);
    had_items = w->has_items[w->depth];
    w->depth--;
    if (had_items) {
        write_newline_indent(w);
    }
    core_strbuf_append_char(w->out, is_object ? '}' : ']');
}

void core_json_write_begin_object(CoreJsonWriter *w) { begin_container(w, true); }
void core_json_write_end_object(CoreJsonWriter *w)   { end_container(w, true); }
void core_json_write_begin_array(CoreJsonWriter *w)  { begin_container(w, false); }
void core_json_write_end_array(CoreJsonWriter *w)    { end_container(w, false); }

static void write_escaped(CoreStrBuf *out, CoreStr s)
{
    static const char hex[] = "0123456789abcdef";
    size_t i = 0;

    core_strbuf_append_char(out, '"');
    while (i < s.len) {
        unsigned char c = (unsigned char)s.ptr[i];
        if (c >= 0x80) {
            /* Copy valid UTF-8 as is; replace invalid bytes with U+FFFD. */
            uint32_t cp;
            size_t n = core_utf8_decode(s.ptr + i, s.len - i, &cp);
            if (n == 1) {
                core_strbuf_append_codepoint(out, CORE_UNICODE_REPLACEMENT);
            } else {
                core_strbuf_append(out, s.ptr + i, n);
            }
            i += n;
            continue;
        }
        switch (c) {
        case '"':  core_strbuf_append(out, "\\\"", 2); break;
        case '\\': core_strbuf_append(out, "\\\\", 2); break;
        case '\b': core_strbuf_append(out, "\\b", 2); break;
        case '\f': core_strbuf_append(out, "\\f", 2); break;
        case '\n': core_strbuf_append(out, "\\n", 2); break;
        case '\r': core_strbuf_append(out, "\\r", 2); break;
        case '\t': core_strbuf_append(out, "\\t", 2); break;
        default:
            if (c < 0x20) {
                char esc[6] = { '\\', 'u', '0', '0', hex[c >> 4], hex[c & 15] };
                core_strbuf_append(out, esc, 6);
            } else {
                core_strbuf_append_char(out, (char)c);
            }
            break;
        }
        i++;
    }
    core_strbuf_append_char(out, '"');
}

void core_json_write_key(CoreJsonWriter *w, CoreStr key)
{
    before_item(w, true);
    write_escaped(w->out, key);
    core_strbuf_append(w->out, w->indent > 0 ? ": " : ":", w->indent > 0 ? 2 : 1);
    w->after_key = true;
}

void core_json_write_string(CoreJsonWriter *w, CoreStr value)
{
    before_item(w, false);
    write_escaped(w->out, value);
}

void core_json_write_integer(CoreJsonWriter *w, int64_t value)
{
    before_item(w, false);
    core_strbuf_append_fmt(w->out, "%" PRId64, value);
}

/* Formats `value` with the fewest significant digits (15..17) that parse
 * back to the same double, independent of the C locale. */
static void format_double(double value, char *buf, size_t size)
{
    const char *decimal_point = localeconv()->decimal_point;
    int precision;
    size_t i;

    for (precision = 15; precision <= 17; precision++) {
        snprintf(buf, size, "%.*g", precision, value);
        if (strtod(buf, NULL) == value) {
            break;
        }
    }
    if (decimal_point && decimal_point[0] != '.' && decimal_point[0] != '\0') {
        for (i = 0; buf[i]; i++) {
            if (buf[i] == decimal_point[0]) {
                buf[i] = '.';
            }
        }
    }
}

void core_json_write_number(CoreJsonWriter *w, double value)
{
    char buf[64];

    if (isnan(value) || isinf(value)) {
        core_json_write_null(w);   /* not representable in JSON */
        return;
    }
    before_item(w, false);
    format_double(value, buf, sizeof buf);
    core_strbuf_append_cstr(w->out, buf);
}

void core_json_write_bool(CoreJsonWriter *w, bool value)
{
    before_item(w, false);
    core_strbuf_append_cstr(w->out, value ? "true" : "false");
}

void core_json_write_null(CoreJsonWriter *w)
{
    before_item(w, false);
    core_strbuf_append(w->out, "null", 4);
}

void core_json_write_value(CoreJsonWriter *w, const CoreJsonValue *value)
{
    size_t i;

    switch (value->type) {
    case CORE_JSON_NULL:
        core_json_write_null(w);
        break;
    case CORE_JSON_BOOL:
        core_json_write_bool(w, value->as.boolean);
        break;
    case CORE_JSON_NUMBER:
        if (value->as.number.is_integer) {
            core_json_write_integer(w, value->as.number.integer);
        } else {
            core_json_write_number(w, value->as.number.value);
        }
        break;
    case CORE_JSON_STRING:
        core_json_write_string(w, value->as.string);
        break;
    case CORE_JSON_ARRAY:
        core_json_write_begin_array(w);
        for (i = 0; i < value->as.array.count; i++) {
            core_json_write_value(w, value->as.array.items[i]);
        }
        core_json_write_end_array(w);
        break;
    case CORE_JSON_OBJECT:
        core_json_write_begin_object(w);
        for (i = 0; i < value->as.object.count; i++) {
            core_json_write_key(w, value->as.object.members[i].key);
            core_json_write_value(w, value->as.object.members[i].value);
        }
        core_json_write_end_object(w);
        break;
    }
}
