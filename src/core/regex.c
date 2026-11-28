/*
 * core/regex.c - Regular expressions: a parser to a tree, a compiler to a
 * program, and a Pike machine that runs it (see the header).
 */
#include "core/regex.h"

#include <string.h>

#include "core/alloc.h"
#include "core/array.h"

/* ---- Program ------------------------------------------------------------- */

typedef enum Op {
    OP_CHAR,     /* x: code point (folded when ignoring case) */
    OP_ANY,
    OP_CLASS,    /* x: class index */
    OP_BOL,
    OP_EOL,
    OP_WORDB,
    OP_NWORDB,
    OP_SPLIT,    /* to x first, then y */
    OP_JMP,      /* to x */
    OP_SAVE,     /* slot x = position */
    OP_MATCH
} Op;

typedef struct Inst {
    int op;
    int x, y;
} Inst;

typedef struct Range {
    uint32_t lo, hi;
} Range;

typedef struct Class {
    size_t first, count;   /* in ranges */
    bool   negate;
} Class;

/* ---- Tree ---------------------------------------------------------------- */

typedef enum Kind {
    N_CHAR, N_ANY, N_CLASS, N_BOL, N_EOL, N_WORDB, N_NWORDB, N_CAT, N_ALT, N_REPEAT, N_GROUP
} Kind;

typedef struct Node {
    Kind kind;
    int  value;          /* CHAR: code point; CLASS: index; GROUP: number or -1 */
    int  child, last;    /* first and last child (CAT, ALT, REPEAT, GROUP) */
    int  next;           /* next sibling */
    int  min, max;       /* REPEAT; max -1 = no limit */
    bool greedy;
} Node;

typedef struct Thread {
    int  pc;
    long caps[2 * CORE_REGEX_MAX_GROUPS];
} Thread;

struct CoreRegex {
    CoreArray program;   /* Inst */
    CoreArray classes;   /* Class */
    CoreArray ranges;    /* Range */
    int       groups;
    unsigned  flags;
    int       first_byte;   /* every match starts with this ASCII byte; -1: unknown */
    /* Scratch of the machine: two lists of threads and the generation in
     * which each instruction was last added. */
    Thread   *lists[2];
    unsigned *seen;
    unsigned  generation;
};

typedef struct Parser {
    const char *p;
    size_t      len, pos;
    CoreArray   nodes;   /* Node */
    CoreRegex  *re;
    CoreError  *err;
    bool        failed;
} Parser;

/* Predefined classes: \d \w \s and their complements (ranges in order). */
static const Range DIGIT[] = { { '0', '9' } };
static const Range NOT_DIGIT[] = { { 0, '0' - 1 }, { '9' + 1, 0x10FFFF } };
static const Range WORD[] = { { '0', '9' }, { 'A', 'Z' }, { '_', '_' }, { 'a', 'z' },
                              { 0x80, 0x10FFFF } };
static const Range NOT_WORD[] = { { 0, '0' - 1 }, { '9' + 1, 'A' - 1 }, { 'Z' + 1, '_' - 1 },
                                  { '_' + 1, 'a' - 1 }, { 'z' + 1, 0x7F } };
static const Range SPACE[] = { { '\t', '\r' }, { ' ', ' ' } };
static const Range NOT_SPACE[] = { { 0, '\t' - 1 }, { '\r' + 1, ' ' - 1 }, { ' ' + 1, 0x10FFFF } };

static const struct {
    char         letter;
    const Range *ranges;
    size_t       count;
} PREDEFINED[] = {
    { 'd', DIGIT, CORE_ARRAY_COUNT(DIGIT) },       { 'D', NOT_DIGIT, CORE_ARRAY_COUNT(NOT_DIGIT) },
    { 'w', WORD, CORE_ARRAY_COUNT(WORD) },         { 'W', NOT_WORD, CORE_ARRAY_COUNT(NOT_WORD) },
    { 's', SPACE, CORE_ARRAY_COUNT(SPACE) },       { 'S', NOT_SPACE, CORE_ARRAY_COUNT(NOT_SPACE) },
};

static int predefined(char c)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(PREDEFINED); i++) {
        if (PREDEFINED[i].letter == c) {
            return (int)i;
        }
    }
    return -1;
}

/* ASCII and Latin-1 letters to lower case, and back. */
static uint32_t fold(uint32_t cp)
{
    if ((cp >= 'A' && cp <= 'Z') || (cp >= 0xC0 && cp <= 0xDE && cp != 0xD7)) {
        return cp + 32;
    }
    return cp;
}

static uint32_t unfold(uint32_t cp)
{
    if ((cp >= 'a' && cp <= 'z') || (cp >= 0xE0 && cp <= 0xFE && cp != 0xF7)) {
        return cp - 32;
    }
    return cp;
}

static bool is_word(uint32_t cp)
{
    return cp == '_' || (cp >= '0' && cp <= '9') || (cp >= 'a' && cp <= 'z') ||
           (cp >= 'A' && cp <= 'Z') || cp >= 0x80;
}

/* ---- Parser -------------------------------------------------------------- */

static void fail(Parser *ps, const char *what)
{
    if (!ps->failed) {
        ps->failed = true;
        core_error_set(ps->err, CORE_STATUS_PARSE_ERROR, "%s at %lu", what,
                       (unsigned long)ps->pos);
    }
}

static int new_node(Parser *ps, Kind kind, int value)
{
    Node *n = (Node *)core_array_push(&ps->nodes);
    memset(n, 0, sizeof *n);
    n->kind = kind;
    n->value = value;
    n->child = n->last = n->next = -1;
    return (int)ps->nodes.count - 1;
}

static Node *node(Parser *ps, int index)
{
    return CORE_ARRAY_AT(&ps->nodes, Node, (size_t)index);
}

static void add_child(Parser *ps, int parent, int child)
{
    Node *p = node(ps, parent);
    if (p->last < 0) {
        p->child = child;
    } else {
        node(ps, p->last)->next = child;
    }
    node(ps, parent)->last = child;
}

static bool at_end(const Parser *ps)
{
    return ps->pos >= ps->len;
}

static char peek(const Parser *ps)
{
    return at_end(ps) ? '\0' : ps->p[ps->pos];
}

static uint32_t take_codepoint(Parser *ps)
{
    uint32_t cp;
    ps->pos += core_utf8_decode(ps->p + ps->pos, ps->len - ps->pos, &cp);
    return cp;
}

static int add_class(Parser *ps, bool negate)
{
    Class c;
    c.first = ps->re->ranges.count;
    c.count = 0;
    c.negate = negate;
    core_array_append(&ps->re->classes, &c);
    return (int)ps->re->classes.count - 1;
}

static void add_range(Parser *ps, int cls, uint32_t lo, uint32_t hi)
{
    Range r;
    r.lo = lo;
    r.hi = hi;
    core_array_append(&ps->re->ranges, &r);
    CORE_ARRAY_AT(&ps->re->classes, Class, (size_t)cls)->count++;
}

static void add_predefined(Parser *ps, int cls, int which)
{
    size_t i;
    for (i = 0; i < PREDEFINED[which].count; i++) {
        add_range(ps, cls, PREDEFINED[which].ranges[i].lo, PREDEFINED[which].ranges[i].hi);
    }
}

/* The character an escape stands for (after the '\'). */
static uint32_t escaped(Parser *ps)
{
    uint32_t cp = take_codepoint(ps);
    return cp == 't' ? '\t' : cp == 'n' ? '\n' : cp == 'r' ? '\r' : cp;
}

/* After '[': items up to ']'. */
static int parse_class(Parser *ps)
{
    bool negate = peek(ps) == '^';
    int  cls, first = 1;

    ps->pos += negate;
    cls = add_class(ps, negate);
    while (!at_end(ps) && (peek(ps) != ']' || first)) {
        uint32_t lo;
        first = 0;
        if (peek(ps) == '\\' && ps->pos + 1 < ps->len && predefined(ps->p[ps->pos + 1]) >= 0) {
            add_predefined(ps, cls, predefined(ps->p[ps->pos + 1]));
            ps->pos += 2;
            continue;
        }
        if (peek(ps) == '\\') {
            ps->pos++;
            lo = at_end(ps) ? 0 : escaped(ps);
        } else {
            lo = take_codepoint(ps);
        }
        if (peek(ps) == '-' && ps->pos + 1 < ps->len && ps->p[ps->pos + 1] != ']') {
            uint32_t hi;
            ps->pos++;
            if (peek(ps) == '\\') {
                ps->pos++;
                hi = at_end(ps) ? 0 : escaped(ps);
            } else {
                hi = take_codepoint(ps);
            }
            if (hi < lo) {
                fail(ps, "bad range in class");
            }
            add_range(ps, cls, lo, hi);
        } else {
            add_range(ps, cls, lo, lo);
        }
    }
    if (at_end(ps)) {
        fail(ps, "missing ]");
    }
    ps->pos++;
    return new_node(ps, N_CLASS, cls);
}

static int parse_alt(Parser *ps);

static int parse_atom(Parser *ps)
{
    char c = peek(ps);
    int  n;

    switch (c) {
    case '(': {
        int number = -1;
        ps->pos++;
        if (ps->pos + 1 < ps->len && ps->p[ps->pos] == '?' && ps->p[ps->pos + 1] == ':') {
            ps->pos += 2;
        } else if (++ps->re->groups >= CORE_REGEX_MAX_GROUPS) {
            fail(ps, "too many groups");
        } else {
            number = ps->re->groups;
        }
        n = new_node(ps, N_GROUP, number);
        add_child(ps, n, parse_alt(ps));
        if (peek(ps) != ')') {
            fail(ps, "missing )");
        }
        ps->pos++;
        return n;
    }
    case '[':
        ps->pos++;
        return parse_class(ps);
    case '.':
        ps->pos++;
        return new_node(ps, N_ANY, 0);
    case '^':
        ps->pos++;
        return new_node(ps, N_BOL, 0);
    case '$':
        ps->pos++;
        return new_node(ps, N_EOL, 0);
    case '*':
    case '+':
    case '?':
    case '{':
        fail(ps, "nothing to repeat");
        ps->pos++;
        return new_node(ps, N_ANY, 0);
    case '\\': {
        int which;
        ps->pos++;
        if (at_end(ps)) {
            fail(ps, "pattern ends with \\");
            return new_node(ps, N_ANY, 0);
        }
        which = predefined(peek(ps));
        if (which >= 0) {
            int cls = add_class(ps, false);
            add_predefined(ps, cls, which);
            ps->pos++;
            return new_node(ps, N_CLASS, cls);
        }
        if (peek(ps) == 'b' || peek(ps) == 'B') {
            return new_node(ps, ps->p[ps->pos++] == 'b' ? N_WORDB : N_NWORDB, 0);
        }
        return new_node(ps, N_CHAR, (int)escaped(ps));
    }
    default:
        return new_node(ps, N_CHAR, (int)take_codepoint(ps));
    }
}

static int parse_number(Parser *ps)
{
    int n = 0;
    if (peek(ps) < '0' || peek(ps) > '9') {
        fail(ps, "number expected");
    }
    while (peek(ps) >= '0' && peek(ps) <= '9') {
        int digit = ps->p[ps->pos++] - '0';
        n = CORE_MIN(n * 10 + digit, (int)CORE_REGEX_MAX_PROGRAM);
    }
    return n;
}

static int parse_repeat(Parser *ps)
{
    int atom = parse_atom(ps);

    while (!ps->failed && (peek(ps) == '*' || peek(ps) == '+' || peek(ps) == '?' ||
                           peek(ps) == '{')) {
        char q = ps->p[ps->pos++];
        int  min = q == '+' ? 1 : 0, max = q == '?' ? 1 : -1, rep;
        if (q == '{') {
            min = max = parse_number(ps);
            if (peek(ps) == ',') {
                ps->pos++;
                max = peek(ps) == '}' ? -1 : parse_number(ps);
            }
            if (peek(ps) != '}' || (max >= 0 && max < min)) {
                fail(ps, "bad {n,m}");
            }
            ps->pos++;
        }
        rep = new_node(ps, N_REPEAT, 0);
        node(ps, rep)->min = min;
        node(ps, rep)->max = max;
        node(ps, rep)->greedy = peek(ps) != '?';
        ps->pos += !node(ps, rep)->greedy;
        add_child(ps, rep, atom);
        atom = rep;
    }
    return atom;
}

static int parse_cat(Parser *ps)
{
    int cat = new_node(ps, N_CAT, 0);
    while (!at_end(ps) && !ps->failed && peek(ps) != '|' && peek(ps) != ')') {
        add_child(ps, cat, parse_repeat(ps));
    }
    return cat;
}

static int parse_alt(Parser *ps)
{
    int first = parse_cat(ps), alt;
    if (peek(ps) != '|') {
        return first;
    }
    alt = new_node(ps, N_ALT, 0);
    add_child(ps, alt, first);
    while (!ps->failed && peek(ps) == '|') {
        ps->pos++;
        add_child(ps, alt, parse_cat(ps));
    }
    return alt;
}

/* ---- Compiler ------------------------------------------------------------ */

static void too_large(Parser *ps)
{
    if (!ps->failed) {
        ps->failed = true;
        core_error_set(ps->err, CORE_STATUS_LIMIT_EXCEEDED, "expression too large");
    }
}

static int emit(Parser *ps, int op, int x, int y)
{
    Inst *in;
    if (ps->re->program.count >= CORE_REGEX_MAX_PROGRAM) {
        too_large(ps);
        return 0;
    }
    in = (Inst *)core_array_push(&ps->re->program);
    in->op = op;
    in->x = x;
    in->y = y;
    return (int)ps->re->program.count - 1;
}

static Inst *inst(Parser *ps, int pc)
{
    return CORE_ARRAY_AT(&ps->re->program, Inst, (size_t)pc);
}

static int here(Parser *ps)
{
    return (int)ps->re->program.count;
}

static void compile(Parser *ps, int n);

/* A SPLIT whose preferred branch is the next instruction (greedy) or the
 * one patched later (lazy); returns it to patch. */
static int split_here(Parser *ps, bool greedy)
{
    int pc = emit(ps, OP_SPLIT, 0, 0);
    if (!ps->failed) {
        if (greedy) {
            inst(ps, pc)->x = pc + 1;
        } else {
            inst(ps, pc)->y = pc + 1;
        }
    }
    return pc;
}

static void patch_exit(Parser *ps, int pc, bool greedy, int to)
{
    if (!ps->failed) {
        if (greedy) {
            inst(ps, pc)->y = to;
        } else {
            inst(ps, pc)->x = to;
        }
    }
}

static void compile_repeat(Parser *ps, const Node *n)
{
    int i, child = n->child;
    int pending[CORE_REGEX_MAX_PROGRAM / 4], count = 0;

    for (i = 0; i < n->min && !ps->failed; i++) {
        compile(ps, child);
    }
    if (n->max < 0) {
        int loop = split_here(ps, n->greedy);
        compile(ps, child);
        emit(ps, OP_JMP, loop, 0);
        patch_exit(ps, loop, n->greedy, here(ps));
        return;
    }
    for (i = n->min; i < n->max && !ps->failed; i++) {
        if (count >= (int)CORE_ARRAY_COUNT(pending)) {
            too_large(ps);
            return;
        }
        pending[count++] = split_here(ps, n->greedy);
        compile(ps, child);
    }
    for (i = 0; i < count; i++) {
        patch_exit(ps, pending[i], n->greedy, here(ps));
    }
}

static void compile(Parser *ps, int index)
{
    const Node *n;
    int         c;

    if (ps->failed || index < 0) {
        return;
    }
    n = node(ps, index);
    switch (n->kind) {
    case N_CHAR:
        emit(ps, OP_CHAR,
             (int)((ps->re->flags & CORE_REGEX_IGNORE_CASE) ? fold((uint32_t)n->value)
                                                             : (uint32_t)n->value), 0);
        break;
    case N_ANY:
        emit(ps, OP_ANY, 0, 0);
        break;
    case N_CLASS:
        emit(ps, OP_CLASS, n->value, 0);
        break;
    case N_BOL:
        emit(ps, OP_BOL, 0, 0);
        break;
    case N_EOL:
        emit(ps, OP_EOL, 0, 0);
        break;
    case N_WORDB:
        emit(ps, OP_WORDB, 0, 0);
        break;
    case N_NWORDB:
        emit(ps, OP_NWORDB, 0, 0);
        break;
    case N_CAT:
        for (c = n->child; c >= 0; c = node(ps, c)->next) {
            compile(ps, c);
        }
        break;
    case N_ALT: {
        /* SPLIT to this branch or the next; every branch jumps to the end. */
        int jumps[CORE_REGEX_MAX_PROGRAM / 4], count = 0, i;
        for (c = n->child; c >= 0 && !ps->failed; c = node(ps, c)->next) {
            int split = node(ps, c)->next >= 0 ? split_here(ps, true) : -1;
            compile(ps, c);
            if (split >= 0) {
                if (count >= (int)CORE_ARRAY_COUNT(jumps)) {
                    too_large(ps);
                    return;
                }
                jumps[count++] = emit(ps, OP_JMP, 0, 0);
                patch_exit(ps, split, true, here(ps));
            }
        }
        for (i = 0; i < count && !ps->failed; i++) {
            inst(ps, jumps[i])->x = here(ps);
        }
        break;
    }
    case N_REPEAT:
        compile_repeat(ps, n);
        break;
    case N_GROUP:
        if (n->value > 0) {
            emit(ps, OP_SAVE, 2 * n->value, 0);
        }
        compile(ps, n->child);
        if (n->value > 0) {
            emit(ps, OP_SAVE, 2 * n->value + 1, 0);
        }
        break;
    }
}

CoreRegex *core_regex_compile(const char *pattern, size_t len, unsigned flags, CoreError *err)
{
    CoreRegex *re = (CoreRegex *)core_alloc(sizeof *re);
    Parser     ps;
    int        root;

    memset(re, 0, sizeof *re);
    core_array_init(&re->program, sizeof(Inst));
    core_array_init(&re->classes, sizeof(Class));
    core_array_init(&re->ranges, sizeof(Range));
    re->flags = flags;
    memset(&ps, 0, sizeof ps);
    ps.p = pattern;
    ps.len = len;
    ps.re = re;
    ps.err = err;
    core_array_init(&ps.nodes, sizeof(Node));
    root = parse_alt(&ps);
    if (!ps.failed && !at_end(&ps)) {
        fail(&ps, "unmatched )");
    }
    emit(&ps, OP_SAVE, 0, 0);
    compile(&ps, root);
    emit(&ps, OP_SAVE, 1, 0);
    emit(&ps, OP_MATCH, 0, 0);
    core_array_fini(&ps.nodes);
    if (ps.failed) {
        core_regex_destroy(re);
        return NULL;
    }
    re->lists[0] = (Thread *)core_alloc(re->program.count * sizeof(Thread));
    re->lists[1] = (Thread *)core_alloc(re->program.count * sizeof(Thread));
    re->seen = (unsigned *)core_alloc(re->program.count * sizeof(unsigned));
    re->first_byte = -1;
    {
        /* SAVE 0, then a character every match must start with. */
        const Inst *first = CORE_ARRAY_AT(&re->program, Inst, 1);
        bool letter = (first->x >= 'a' && first->x <= 'z') || (first->x >= 'A' && first->x <= 'Z');
        if (first->op == OP_CHAR && first->x < 0x80 &&
            !(letter && (flags & CORE_REGEX_IGNORE_CASE))) {
            re->first_byte = first->x;
        }
    }
    memset(re->seen, 0, re->program.count * sizeof(unsigned));
    return re;
}

void core_regex_destroy(CoreRegex *re)
{
    if (!re) {
        return;
    }
    core_array_fini(&re->program);
    core_array_fini(&re->classes);
    core_array_fini(&re->ranges);
    core_free(re->lists[0]);
    core_free(re->lists[1]);
    core_free(re->seen);
    core_free(re);
}

int core_regex_groups(const CoreRegex *re)
{
    return re->groups;
}

/* ---- Machine ------------------------------------------------------------- */

typedef struct Run {
    CoreRegex  *re;
    const Inst *prog;
    const char *text;
    size_t      len;
} Run;

static bool in_class(const CoreRegex *re, int index, uint32_t cp)
{
    const Class *c = CORE_ARRAY_AT(&re->classes, Class, (size_t)index);
    const Range *r = CORE_ARRAY_DATA(&re->ranges, Range) + c->first;
    size_t       i;
    bool         found = false;

    for (i = 0; i < c->count && !found; i++) {
        found = cp >= r[i].lo && cp <= r[i].hi;
    }
    return found != c->negate;
}

static bool class_matches(const CoreRegex *re, int index, uint32_t cp)
{
    if (re->flags & CORE_REGEX_IGNORE_CASE) {
        return in_class(re, index, fold(cp)) || in_class(re, index, unfold(cp)) ||
               in_class(re, index, cp);
    }
    return in_class(re, index, cp);
}

/* The code point before byte `pos` (0 at the start). */
static uint32_t before(const Run *run, size_t pos)
{
    size_t   start = pos;
    uint32_t cp = 0;
    if (pos == 0) {
        return 0;
    }
    do {
        start--;
    } while (start > 0 && ((uint8_t)run->text[start] & 0xC0) == 0x80);
    core_utf8_decode(run->text + start, pos - start, &cp);
    return cp;
}

static bool at_boundary(const Run *run, size_t pos)
{
    uint32_t next = 0;
    if (pos < run->len) {
        core_utf8_decode(run->text + pos, run->len - pos, &next);
    }
    return (pos > 0 && is_word(before(run, pos))) != (pos < run->len && is_word(next));
}

/* Follows the instructions that consume nothing from `pc`, adding the
 * threads that wait for a character (or match) to `list`. */
static void add_thread(Run *run, Thread *list, size_t *count, int pc, long *caps, size_t pos)
{
    const Inst *in = &run->prog[pc];
    long        old;

    if (run->re->seen[pc] == run->re->generation) {
        return;
    }
    run->re->seen[pc] = run->re->generation;
    switch (in->op) {
    case OP_JMP:
        add_thread(run, list, count, in->x, caps, pos);
        break;
    case OP_SPLIT:
        add_thread(run, list, count, in->x, caps, pos);
        add_thread(run, list, count, in->y, caps, pos);
        break;
    case OP_SAVE:
        old = caps[in->x];
        caps[in->x] = (long)pos;
        add_thread(run, list, count, pc + 1, caps, pos);
        caps[in->x] = old;
        break;
    case OP_BOL:
        if (pos == 0) {
            add_thread(run, list, count, pc + 1, caps, pos);
        }
        break;
    case OP_EOL:
        if (pos == run->len) {
            add_thread(run, list, count, pc + 1, caps, pos);
        }
        break;
    case OP_WORDB:
    case OP_NWORDB:
        if (at_boundary(run, pos) == (in->op == OP_WORDB)) {
            add_thread(run, list, count, pc + 1, caps, pos);
        }
        break;
    default:
        list[*count].pc = pc;
        memcpy(list[*count].caps, caps, sizeof list[*count].caps);
        ++*count;
        break;
    }
}

static bool consumes(const Run *run, const Inst *in, uint32_t cp)
{
    switch (in->op) {
    case OP_CHAR:
        return (uint32_t)in->x == ((run->re->flags & CORE_REGEX_IGNORE_CASE) ? fold(cp) : cp);
    case OP_ANY:
        return cp != '\n';
    case OP_CLASS:
        return class_matches(run->re, in->x, cp);
    default:
        return false;
    }
}

/* A new mark for the instructions added to the list being built; when
 * the counter wraps around, old marks are cleared so none looks new. */
static void next_generation(CoreRegex *re)
{
    if (++re->generation == 0) {
        memset(re->seen, 0, re->program.count * sizeof(unsigned));
        re->generation = 1;
    }
}

bool core_regex_search(CoreRegex *re, const char *text, size_t len, size_t from,
                       CoreRegexMatch *match)
{
    Run    run;
    size_t counts[2] = { 0, 0 }, pos = from, i;
    int    cur = 0;
    bool   matched = false;
    long   caps[2 * CORE_REGEX_MAX_GROUPS];

    run.re = re;
    run.prog = CORE_ARRAY_DATA(&re->program, Inst);
    run.text = text;
    run.len = len;
    next_generation(re);
    for (;;) {
        uint32_t cp = 0;
        size_t   n = 0;
        int      nxt = 1 - cur;

        if (!matched && counts[cur] == 0 && re->first_byte >= 0) {
            /* Nothing alive: skip to where a match can start. */
            const char *at = pos < len ? (const char *)memchr(text + pos, re->first_byte,
                                                               len - pos)
                                       : NULL;
            if (!at) {
                break;
            }
            pos = (size_t)(at - text);
        }
        if (!matched) {
            /* A new attempt here, after (below) the older ones. */
            for (i = 0; i < CORE_ARRAY_COUNT(caps); i++) {
                caps[i] = -1;
            }
            add_thread(&run, re->lists[cur], &counts[cur], 0, caps, pos);
        }
        if (pos < len) {
            n = core_utf8_decode(text + pos, len - pos, &cp);
        }
        if (counts[cur] == 0) {
            if (matched || pos >= len) {
                break;
            }
            pos += n;   /* nothing alive here: try the next position */
            next_generation(re);
            continue;
        }
        next_generation(re);
        counts[nxt] = 0;
        for (i = 0; i < counts[cur]; i++) {
            Thread     *t = &re->lists[cur][i];
            const Inst *in = &run.prog[t->pc];
            if (in->op == OP_MATCH) {
                int g;
                matched = true;
                for (g = 0; g < CORE_REGEX_MAX_GROUPS; g++) {
                    match->start[g] = t->caps[2 * g];
                    match->end[g] = t->caps[2 * g + 1];
                }
                break;   /* lower-priority threads are dropped */
            }
            if (pos < len && consumes(&run, in, cp)) {
                add_thread(&run, re->lists[nxt], &counts[nxt], t->pc + 1, t->caps, pos + n);
            }
        }
        cur = nxt;
        if (pos >= len) {
            break;   /* the threads at the end were all tried above */
        }
        pos += n;
    }
    return matched;
}
