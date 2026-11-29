/*
 * zxformat/zxformat_tap_disk.c - A tape's program as a disk that boots it
 * (see zxformat_tap_disk.h): the tape's files and loaders, then TR-DOS's
 * or +3DOS's disk of them.
 */
#include "zxformat/zxformat_tap_disk.h"

#include "core/alloc.h"
#include "core/bytes.h"
#include "zxformat/zxformat_plus3dos.h"
#include "zxformat/zxformat_scl.h"
#include "zxformat/zxformat_tap.h"
#include "zxformat/zxformat_trd.h"

#include <stdio.h>
#include <string.h>

#define HEADER_BYTES 17u      /* a header block's, without its flag and checksum */
#define TAPE_NAME    10u
#define DISK_NAME    8u
#define NO_LINE      32768u   /* a program's LINE when it has none */
#define LAST_LINE    9999u
#define BOOT_LINE    10u      /* a boot program made for CODE alone: its lines 10, 20... */
#define CLEAR_FLOOR  0x6000u  /* its CLEAR, below a first file above this */
#define MOST_SECTORS 255u     /* a catalogue entry's count is a byte */
#define DISK_SECTORS ((80u * 2u - 1u) * ZXFORMAT_TRD_SECTORS)   /* zxformat_scl's disk */

/* BASIC's bytes */
#define NUMBER    0x0Eu       /* the 5 bytes of a number's value follow */
#define NUMBER_BYTES 5u
#define QUOTE     0x22u
#define COLON     0x3Au
#define ENTER     0x0Du
#define SPACE     0x20u
#define SCREEN    0xAAu
#define CODE      0xAFu
#define VAL       0xB0u
#define USR       0xC0u
#define DATA      0xE4u
#define REM       0xEAu
#define LOAD      0xEFu
#define RANDOMIZE 0xF9u
#define CLEAR     0xFDu
#define PRINT     0xF5u
#define SEMICOLON 0x3Bu
#define TRDOS_TAIL 0x80u      /* after a program's bytes on the disk: 80h AAh and its LINE */
#define TRDOS_MARK 0xAAu
#define TAIL_BYTES 4u

/* What a LOAD statement adds at most: RANDOMIZE USR 15619 (5 digits and
 * a number's 6), :REM :LOAD "name" CODE, and a line's header and end. */
#define LOAD_GROWTH 48u

typedef struct File {
    uint8_t        type;             /* ZXFORMAT_TAP_PROGRAM or _CODE */
    uint8_t        tape_name[TAPE_NAME];
    char           name[DISK_NAME + 1];
    uint16_t       param1, param2;   /* the header's */
    const uint8_t *data;
    size_t         length;
    uint8_t       *basic;            /* a program as the disk has it (core_alloc) */
    size_t         basic_length;     /* its program, without the variables */
    size_t         basic_total;      /* with them */
} File;

typedef struct Tape {
    File     files[ZXFORMAT_SCL_MOST];
    unsigned count;
} Tape;

/* ---- The tape's files ------------------------------------------------------------- */

static CoreStatus read_tape(const uint8_t *tap, size_t size, Tape *tape, CoreError *error)
{
    size_t at = 0;
    while (at < size) {
        const uint8_t *header = tap + at;
        size_t length, data_length;
        File *f;
        if (size - at < 2u || (length = core_get_le16(header)) < 2u || size - at - 2u < length) {
            return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                                  "TAP: a block cut at byte %zu", at);
        }
        if (header[2] != ZXFORMAT_TAP_FLAG_HEADER || length != HEADER_BYTES + 2u) {
            return core_error_set(error, CORE_STATUS_UNSUPPORTED,
                                  "TAP: a block without a header at byte %zu (a custom "
                                  "loader's): only files with headers go on a disk", at);
        }
        at += 2u + length;
        if (size - at < 2u || (data_length = core_get_le16(tap + at)) < 2u ||
            size - at - 2u < data_length || tap[at + 2] == ZXFORMAT_TAP_FLAG_HEADER) {
            return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                                  "TAP: a header at byte %zu without its data", at - length - 2u);
        }
        if (tape->count == ZXFORMAT_SCL_MOST) {
            return core_error_set(error, CORE_STATUS_UNSUPPORTED,
                                  "TAP: more than %u files (a disk's catalogue)",
                                  ZXFORMAT_SCL_MOST);
        }
        f = &tape->files[tape->count++];
        f->type = header[3];
        memcpy(f->tape_name, header + 4, TAPE_NAME);
        f->length = core_get_le16(header + 14);
        f->param1 = core_get_le16(header + 16);
        f->param2 = core_get_le16(header + 18);
        f->data = tap + at + 3;
        if (f->type != ZXFORMAT_TAP_PROGRAM && f->type != ZXFORMAT_TAP_CODE) {
            return core_error_set(error, CORE_STATUS_UNSUPPORTED,
                                  "TAP: \"%.10s\" is an array (only programs and CODE go on a "
                                  "disk)", (const char *)f->tape_name);
        }
        if (data_length - 2u < f->length ||
            (f->type == ZXFORMAT_TAP_PROGRAM && f->param2 > f->length)) {
            return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                                  "TAP: \"%.10s\" is cut", (const char *)f->tape_name);
        }
        at += 2u + data_length;
    }
    return CORE_STATUS_OK;
}

/* ---- Names on the disk ------------------------------------------------------------ */

static bool same_name(const Tape *tape, unsigned i, const char *name)
{
    unsigned j;
    for (j = 0; j < i; j++) {
        if (tape->files[j].type == tape->files[i].type && strcmp(tape->files[j].name, name) == 0) {
            return true;
        }
    }
    return false;
}

/* ---- The disk systems ---------------------------------------------------------- */

typedef struct Writer Writer;

/* What the disk system wants of the files and their loaders. */
typedef struct Dos {
    const char *boot;             /* the program it starts: its name */
    bool        capitals;         /* names in capitals, "_" for what they cannot hold */
    bool        load_ends_line;   /* its load statement takes the rest of the line */
    void      (*put_load)(Writer *w, const char *name, bool code);
} Dos;

/* A tape name's character `c` in a name of the disk system's. */
static char name_char(const Dos *dos, uint8_t c)
{
    static const char PLUS3DOS_CANNOT[] = " <>.,;:=?*[]\"|/";
    if (c < SPACE || c >= 0x7Fu) {
        return '_';
    }
    if (dos->capitals) {
        return strchr(PLUS3DOS_CANNOT, c) != NULL ? '_'
               : (c >= 'a' && c <= 'z')                       ? (char)(c - 'a' + 'A')
                                                               : (char)c;
    }
    return (char)c;
}

/* File i's: the first program the disk system's boot program, the others their tape names
 * (trailing blanks taken away, 8 characters, as the disk system's names take them), a
 * number at the end of one already taken. */
static void name_file(Tape *tape, unsigned i, bool boot, const Dos *dos)
{
    File *f = &tape->files[i];
    char base[DISK_NAME + 1];
    unsigned n, k = 0;
    if (boot) {
        strcpy(base, dos->boot);
    } else {
        for (n = 0; n < DISK_NAME; n++) {
            base[n] = name_char(dos, f->tape_name[n]);
        }
        for (k = DISK_NAME; k > 0 && f->tape_name[k - 1] == SPACE; k--) {
        }
        base[k] = '\0';
        if (k == 0) {
            strcpy(base, dos->capitals ? "FILE" : "file");
        }
    }
    strcpy(f->name, base);
    for (n = 2; same_name(tape, i, f->name); n++) {
        char digits[8];
        int d = snprintf(digits, sizeof digits, "%u", n);
        size_t keep = CORE_MIN(strlen(base), DISK_NAME - (size_t)d);
        memcpy(f->name, base, keep);
        memcpy(f->name + keep, digits, (size_t)d + 1u);
    }
}

/* ---- The loaders ------------------------------------------------------------------ */

struct Writer {
    const Dos *dos;
    uint8_t *out;
    size_t   at;
    size_t   line_at;     /* the current line's header */
    unsigned number;      /* its number */
    unsigned next;        /* the next line's number in the program (or past the last) */
    bool     open;        /* a line is being written */
    bool     statements;  /* it has a statement already */
    bool     reopen;      /* a TR-DOS load came last: the next line opens channel S first */
};

static void put(Writer *w, const uint8_t *bytes, size_t n)
{
    memcpy(w->out + w->at, bytes, n);
    w->at += n;
}

static void put_byte(Writer *w, uint8_t b)
{
    w->out[w->at++] = b;
}

static CoreStatus open_line(Writer *w, unsigned number, CoreError *error)
{
    if (number >= w->next || number > LAST_LINE) {
        return core_error_set(error, CORE_STATUS_UNSUPPORTED,
                              "TAP: the loader's line %u has more loads than lines up to %u",
                              w->number, w->next);
    }
    w->line_at = w->at;
    w->number = number;
    put_byte(w, (uint8_t)(number >> 8));
    put_byte(w, (uint8_t)number);
    w->at += 2u;                                                  /* its length, at close */
    w->open = true;
    w->statements = w->reopen;
    if (w->reopen) {   /* PRINT ;: the upper screen's channel, as a tape's LOAD leaves it */
        put_byte(w, PRINT);
        put_byte(w, SEMICOLON);
        w->reopen = false;
    }
    return CORE_STATUS_OK;
}

static void close_line(Writer *w)
{
    put_byte(w, ENTER);
    core_put_le16(w->out + w->line_at + 2u, (uint16_t)(w->at - w->line_at - 4u));
    w->open = false;
}

/* A colon after a statement of the line. */
static void next_statement(Writer *w)
{
    if (w->statements) {
        put_byte(w, COLON);
    }
    w->statements = true;
}

/* A statement's start: on a new line (numbered on from `base`) if none is open. */
static CoreStatus begin_statement(Writer *w, unsigned base, unsigned *lines, CoreError *error)
{
    if (!w->open) {
        CoreStatus status = open_line(w, base + (*lines)++, error);
        if (status != CORE_STATUS_OK) {
            return status;
        }
    }
    next_statement(w);
    return CORE_STATUS_OK;
}

/* RANDOMIZE USR 15619: REM : LOAD "name" [CODE]: TR-DOS's command, the line's last. */
static void put_trdos_load(Writer *w, const char *name, bool code)
{
    static const uint8_t CALL[] = { RANDOMIZE, USR, '1', '5', '6', '1', '9', NUMBER, 0, 0,
                                    (uint8_t)(ZXFORMAT_TRDOS_ENTRY & 0xFFu),
                                    (uint8_t)(ZXFORMAT_TRDOS_ENTRY >> 8), 0, COLON, REM, COLON,
                                    LOAD, QUOTE };
    put(w, CALL, sizeof CALL);
    put(w, (const uint8_t *)name, strlen(name));
    put_byte(w, QUOTE);
    if (code) {
        put_byte(w, CODE);
    }
    w->reopen = true;
}

/* LOAD "name" [CODE]: +3 BASIC's, from the default drive. */
static void put_plus3dos_load(Writer *w, const char *name, bool code)
{
    put_byte(w, LOAD);
    put_byte(w, QUOTE);
    put(w, (const uint8_t *)name, strlen(name));
    put_byte(w, QUOTE);
    if (code) {
        put_byte(w, CODE);
    }
}

static const Dos TRDOS = { "boot", false, true, put_trdos_load };
static const Dos PLUS3DOS = { "DISK", true, false, put_plus3dos_load };

/* VAL "n": a number as its text, BASIC's way that needs no hidden value. */
static void put_val(Writer *w, unsigned n)
{
    char digits[8];
    int  k = snprintf(digits, sizeof digits, "%u", n);
    put_byte(w, VAL);
    put_byte(w, QUOTE);
    put(w, (const uint8_t *)digits, (size_t)k);
    put_byte(w, QUOTE);
}

/* A tape of CODE alone: a boot program first that loads each file and starts the first. */
static CoreStatus make_boot(Tape *tape, const Dos *dos, CoreError *error)
{
    File    *boot;
    Writer   w;
    unsigned i, start, line = BOOT_LINE;
    if (tape->count == ZXFORMAT_SCL_MOST) {
        return core_error_set(error, CORE_STATUS_UNSUPPORTED,
                              "TAP: %u files and a \"%s\" (a disk's catalogue has %u)",
                              tape->count, dos->boot, ZXFORMAT_SCL_MOST);
    }
    memmove(&tape->files[1], &tape->files[0], tape->count * sizeof tape->files[0]);
    tape->count++;
    boot = &tape->files[0];
    memset(boot, 0, sizeof *boot);
    boot->type = ZXFORMAT_TAP_PROGRAM;
    strcpy(boot->name, dos->boot);
    boot->param1 = BOOT_LINE;
    start = tape->files[1].param1;
    memset(&w, 0, sizeof w);
    w.dos = dos;
    w.out = (uint8_t *)core_alloc((size_t)tape->count * LOAD_GROWTH + LOAD_GROWTH);
    w.next = LAST_LINE + 1u;
    boot->basic = w.out;
    for (i = 1; i < tape->count; i++, line += BOOT_LINE) {
        open_line(&w, line, error);
        if (i == 1 && start > CLEAR_FLOOR) {
            next_statement(&w);
            put_byte(&w, CLEAR);
            put_val(&w, start - 1u);
        }
        next_statement(&w);
        dos->put_load(&w, tape->files[i].name, true);
        close_line(&w);
    }
    open_line(&w, line, error);
    next_statement(&w);
    put_byte(&w, RANDOMIZE);
    put_byte(&w, USR);
    put_val(&w, start);
    close_line(&w);
    boot->basic_length = boot->basic_total = w.at;
    return CORE_STATUS_OK;
}

/* Where statement `from` of a line's body ends (a colon, the line's end; a REM runs to the
 * end), past strings and numbers' values. */
static size_t statement_end(const uint8_t *body, size_t length, size_t from)
{
    size_t i = from;
    bool quoted = false;
    while (i < length && body[i] != ENTER) {
        uint8_t c = body[i];
        if (c == QUOTE) {
            quoted = !quoted;
        } else if (!quoted && c == NUMBER) {
            i += NUMBER_BYTES;
        } else if (!quoted && c == REM) {
            for (; i < length && body[i] != ENTER; i++) {
            }
            return i;
        } else if (!quoted && c == COLON) {
            return i;
        }
        i++;
    }
    return CORE_MIN(i, length);
}

static size_t skip_spaces(const uint8_t *s, size_t i, size_t end)
{
    while (i < end && s[i] == SPACE) {
        i++;
    }
    return i;
}

/* The file a LOAD of `kind` named `name` (`n` characters; 0: any) gets: the next of its
 * kind from `*cursor` on, then past it; -1 if none. */
static int find_file(const Tape *tape, unsigned *cursor, uint8_t kind, const uint8_t *name,
                     size_t n)
{
    unsigned j;
    for (j = *cursor; j < tape->count; j++) {
        const File *f = &tape->files[j];
        uint8_t padded[TAPE_NAME];
        memset(padded, ' ', TAPE_NAME);
        memcpy(padded, name, CORE_MIN(n, (size_t)TAPE_NAME));
        if (f->type == kind && (n == 0 || memcmp(f->tape_name, padded, TAPE_NAME) == 0)) {
            *cursor = j + 1u;
            return (int)j;
        }
    }
    return -1;
}

/* Statement [from, end) of line `base` written, its LOAD as the disk system's. */
static CoreStatus put_statement(Writer *w, const Tape *tape, unsigned *cursor,
                                const uint8_t *body, size_t from, size_t end, unsigned base,
                                unsigned *lines, CoreError *error)
{
    size_t i = skip_spaces(body, from, end), name_from, name_end;
    uint8_t kind = ZXFORMAT_TAP_PROGRAM;
    CoreStatus status = begin_statement(w, base, lines, error);
    int file;
    if (status != CORE_STATUS_OK) {
        return status;
    }
    if (i >= end || body[i] != LOAD ||
        (i = skip_spaces(body, i + 1u, end)) >= end || body[i] != QUOTE) {
        put(w, body + from, end - from);                          /* not a tape's LOAD */
        return CORE_STATUS_OK;
    }
    name_from = i + 1u;
    for (name_end = name_from; name_end < end && body[name_end] != QUOTE; name_end++) {
    }
    if (name_end == end) {
        put(w, body + from, end - from);                          /* a name never closed */
        return CORE_STATUS_OK;
    }
    i = skip_spaces(body, name_end + 1u, end);
    if (i < end && (body[i] == CODE || body[i] == SCREEN)) {
        kind = ZXFORMAT_TAP_CODE;
        i++;
    } else if (i < end && body[i] == DATA) {
        return core_error_set(error, CORE_STATUS_UNSUPPORTED,
                              "TAP: LOAD ... DATA at line %u (arrays do not go on a disk)", base);
    }
    file = find_file(tape, cursor, kind, body + name_from, name_end - name_from);
    if (file < 0) {
        return core_error_set(error, CORE_STATUS_UNSUPPORTED,
                              "TAP: line %u loads \"%.*s\", which is not after it on the tape",
                              base, (int)(name_end - name_from), (const char *)body + name_from);
    }
    w->dos->put_load(w, tape->files[file].name, kind == ZXFORMAT_TAP_CODE);
    put(w, body + i, end - i);                                    /* CODE's address... */
    if (w->dos->load_ends_line) {
        close_line(w);
    }
    return CORE_STATUS_OK;
}

/* File i (a program) as the disk has it: its loads the disk system's, its variables after. */
static CoreStatus rewrite_program(Tape *tape, unsigned i, const Dos *dos, CoreError *error)
{
    File *f = &tape->files[i];
    const uint8_t *p = f->data;
    size_t at = 0, loads = 0, k;
    unsigned cursor = i + 1u;
    Writer w;
    for (k = 0; k < f->param2; k++) {
        loads += p[k] == LOAD;
    }
    memset(&w, 0, sizeof w);
    w.dos = dos;
    w.out = (uint8_t *)core_alloc(f->length + loads * LOAD_GROWTH + 1u);
    f->basic = w.out;
    while (at < f->param2) {
        size_t length, from = 0;
        unsigned base, lines = 0;
        const uint8_t *body;
        if (f->param2 - at < 4u || f->param2 - at - 4u < (length = core_get_le16(p + at + 2))) {
            return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                                  "TAP: \"%s\"'s line at byte %zu is cut", f->name, at);
        }
        base = (unsigned)p[at] << 8 | p[at + 1];
        body = p + at + 4;
        at += 4u + length;
        w.next = at + 2u <= f->param2 ? ((unsigned)p[at] << 8 | p[at + 1]) : LAST_LINE + 1u;
        do {
            size_t end = statement_end(body, length, from);
            CoreStatus status = put_statement(&w, tape, &cursor, body, from, end, base, &lines,
                                              error);
            if (status != CORE_STATUS_OK) {
                return status;
            }
            from = end + 1u;
        } while (from < length && body[from - 1u] == COLON);
        if (w.open) {
            close_line(&w);
        }
    }
    f->basic_length = w.at;
    put(&w, p + f->param2, f->length - f->param2);                /* the variables */
    f->basic_total = w.at;
    return CORE_STATUS_OK;
}

/* ---- TR-DOS's disk ------------------------------------------------------------------ */

static size_t sectors_of(size_t bytes)
{
    return (bytes + ZXFORMAT_TRD_SECTOR_SIZE - 1u) / ZXFORMAT_TRD_SECTOR_SIZE;
}

/* File f's bytes on the disk: a program's with 80h AAh and its LINE. */
static size_t disk_bytes(const File *f)
{
    return f->type == ZXFORMAT_TAP_PROGRAM ? f->basic_total + TAIL_BYTES : f->length;
}

static CoreStatus make_scl(const Tape *tape, uint8_t **scl, size_t *size, CoreError *error)
{
    size_t data = 9u + (size_t)tape->count * ZXFORMAT_SCL_ENTRY, sectors = 0, at;
    uint32_t sum = 0;
    unsigned i;
    uint8_t *s;
    for (i = 0; i < tape->count; i++) {
        size_t n = sectors_of(disk_bytes(&tape->files[i]));
        if (n > MOST_SECTORS) {
            return core_error_set(error, CORE_STATUS_UNSUPPORTED,
                                  "TAP: \"%s\" is too long for a TR-DOS file",
                                  tape->files[i].name);
        }
        sectors += n;
    }
    if (sectors > DISK_SECTORS) {
        return core_error_set(error, CORE_STATUS_UNSUPPORTED,
                              "TAP: %zu sectors of files (a disk holds %u)", sectors,
                              DISK_SECTORS);
    }
    *size = data + sectors * ZXFORMAT_TRD_SECTOR_SIZE + 4u;
    s = (uint8_t *)core_alloc_zero(*size);
    memcpy(s, "SINCLAIR", 8);
    s[8] = (uint8_t)tape->count;
    at = data;
    for (i = 0; i < tape->count; i++) {
        const File *f = &tape->files[i];
        uint8_t *e = s + 9u + i * ZXFORMAT_SCL_ENTRY;
        bool program = f->type == ZXFORMAT_TAP_PROGRAM;
        memset(e, ' ', DISK_NAME);
        memcpy(e, f->name, strlen(f->name));
        e[8] = program ? 'B' : 'C';
        core_put_le16(e + 9, program ? (uint16_t)f->basic_total : f->param1);
        core_put_le16(e + 11, program ? (uint16_t)f->basic_length : (uint16_t)f->length);
        e[13] = (uint8_t)sectors_of(disk_bytes(f));
        if (program) {
            memcpy(s + at, f->basic, f->basic_total);
            s[at + f->basic_total] = TRDOS_TAIL;
            s[at + f->basic_total + 1u] = TRDOS_MARK;
            core_put_le16(s + at + f->basic_total + 2u, f->param1);
        } else {
            memcpy(s + at, f->data, f->length);
        }
        at += (size_t)e[13] * ZXFORMAT_TRD_SECTOR_SIZE;
    }
    for (at = 0; at < *size - 4u; at++) {
        sum += s[at];
    }
    core_put_le32(s + *size - 4u, sum);
    *scl = s;
    return CORE_STATUS_OK;
}

/* ---- +3DOS's disk -------------------------------------------------------------------- */

static CoreStatus make_plus3dos(const Tape *tape, uint8_t **dsk, size_t *size, CoreError *error)
{
    ZxFormatPlus3File files[ZXFORMAT_SCL_MOST];
    unsigned i;
    for (i = 0; i < tape->count; i++) {
        const File *f = &tape->files[i];
        ZxFormatPlus3File *p = &files[i];
        bool program = f->type == ZXFORMAT_TAP_PROGRAM;
        strcpy(p->name, f->name);
        p->type = f->type;
        p->param1 = f->param1;
        p->param2 = program ? (uint16_t)f->basic_length : f->param2;
        p->data = program ? f->basic : f->data;
        p->length = program ? f->basic_total : f->length;
    }
    return zxformat_plus3dos_dsk(files, tape->count, dsk, size, error);
}

/* ---- The tape as a disk ------------------------------------------------------------- */

/* The tape's files named and their loaders rewritten for `dos`. */
static CoreStatus prepare(const uint8_t *tap, size_t size, const Dos *dos, Tape *tape,
                          CoreError *error)
{
    CoreStatus status = read_tape(tap, size, tape, error);
    bool boot = true;
    unsigned i;
    for (i = 0; status == CORE_STATUS_OK && i < tape->count; i++) {
        bool program = tape->files[i].type == ZXFORMAT_TAP_PROGRAM;
        name_file(tape, i, program && boot, dos);
        boot = boot && !program;
    }
    if (status == CORE_STATUS_OK && tape->count == 0) {
        status = core_error_set(error, CORE_STATUS_PARSE_ERROR, "TAP: the tape is empty");
    }
    if (status == CORE_STATUS_OK && boot) {
        status = make_boot(tape, dos, error);                  /* CODE alone */
    }
    for (i = 0; status == CORE_STATUS_OK && i < tape->count; i++) {
        if (tape->files[i].type == ZXFORMAT_TAP_PROGRAM && tape->files[i].basic == NULL) {
            status = rewrite_program(tape, i, dos, error);
        }
    }
    return status;
}

static void free_tape(Tape *tape)
{
    unsigned i;
    for (i = 0; i < tape->count; i++) {
        core_free(tape->files[i].basic);
    }
    core_free(tape);
}

CoreStatus zxformat_tap_to_trd(const uint8_t *tap, size_t size, uint8_t **trd, size_t *trd_size,
                               CoreError *error)
{
    Tape *tape = (Tape *)core_alloc_zero(sizeof *tape);
    uint8_t *scl = NULL;
    size_t scl_size = 0;
    CoreStatus status = prepare(tap, size, &TRDOS, tape, error);
    if (status == CORE_STATUS_OK) {
        status = make_scl(tape, &scl, &scl_size, error);
    }
    if (status == CORE_STATUS_OK) {
        status = zxformat_scl_to_trd(scl, scl_size, trd, trd_size, error);
    }
    core_free(scl);
    free_tape(tape);
    return status;
}

CoreStatus zxformat_tap_to_dsk(const uint8_t *tap, size_t size, uint8_t **dsk, size_t *dsk_size,
                               CoreError *error)
{
    Tape *tape = (Tape *)core_alloc_zero(sizeof *tape);
    CoreStatus status = prepare(tap, size, &PLUS3DOS, tape, error);
    if (status == CORE_STATUS_OK) {
        status = make_plus3dos(tape, dsk, dsk_size, error);
    }
    free_tape(tape);
    return status;
}
