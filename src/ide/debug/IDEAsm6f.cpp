/*
 * ide/debug/IDEAsm6f.cpp - asm6f's listing (see IDEAsm6f.h).
 */
#include "ide/debug/IDEAsm6f.h"

#include "core/alloc.h"
#include "core/array.h"
#include "core/str.h"
#include "ide/debug/IDENesFile.h"
#include "m6502isa/m6502isa.h"
#include "plat/fs.h"

#include <ctype.h>
#include <string.h>

namespace {

enum {
    ADDRESS_DIGITS = 5,
    LIST_BYTES = 8,                          /* asm6f's LISTMAX */
    TEXT_AFTER = LIST_BYTES * 3 + 3,         /* the bytes and ".. " */
    MOST_DEPTH = 16,                         /* INCLUDEs within INCLUDEs followed */
    CHECKED_LINES = 3                        /* of an INCLUDE's file, to take it */
};

/* "NES" and 1Ah: the header's first bytes, when the source writes them itself. */
const uint8_t INES_MAGIC[4] = { 0x4E, 0x45, 0x53, 0x1A };

/* What a line's statement is, for the reader. */
enum Kind { OTHER, IF, ELSE, ENDIF, MACRO, REPT, ENDM, ENDR, INCLUDE };

/* asm6f's directives (also written with a '.' before). */
const struct {
    const char *name;
    Kind        kind;
} DIRECTIVES[] = {
    { "IF", IF },         { "IFDEF", IF },       { "IFNDEF", IF },      { "ELSEIF", ELSE },
    { "ELSE", ELSE },     { "ENDIF", ENDIF },    { "MACRO", MACRO },    { "REPT", REPT },
    { "ENDM", ENDM },     { "ENDR", ENDR },      { "INCLUDE", INCLUDE }, { "INCSRC", INCLUDE },
    { "EQU", OTHER },     { "ORG", OTHER },      { "BASE", OTHER },     { "PAD", OTHER },
    { "INCBIN", OTHER },  { "BIN", OTHER },      { "HEX", OTHER },      { "WORD", OTHER },
    { "DW", OTHER },      { "DCW", OTHER },      { "BYTE", OTHER },     { "DB", OTHER },
    { "DCB", OTHER },     { "DSW", OTHER },      { "DSB", OTHER },      { "ALIGN", OTHER },
    { "ENUM", OTHER },    { "ENDE", OTHER },     { "IGNORENL", OTHER }, { "ENDINL", OTHER },
    { "FILLVALUE", OTHER }, { "DL", OTHER },     { "DH", OTHER },       { "ERROR", OTHER },
    { "INESPRG", OTHER }, { "INESCHR", OTHER },  { "INESMIR", OTHER },  { "INESMAP", OTHER },
    { "NES2CHRRAM", OTHER }, { "NES2PRGRAM", OTHER }, { "NES2SUB", OTHER },
    { "NES2TV", OTHER },  { "NES2VS", OTHER },   { "NES2BRAM", OTHER }, { "NES2CHRBRAM", OTHER },
    { "UNSTABLE", OTHER }, { "HUNSTABLE", OTHER },
    { "AHX", OTHER },     { "XAA", OTHER },      /* asm6f's names of SHA and ANE */
};

/* A line of the listing. */
struct Record {
    bool     addressed;
    uint32_t address;
    unsigned bytes;
    uint8_t  first[4];   /* the first bytes it shows */
    bool     more;       /* it made more than it shows */
    CoreStr  text;
};

bool hex(char c)
{
    return isxdigit((unsigned char)c) != 0;
}

unsigned hexValue(char c)
{
    return isdigit((unsigned char)c) ? (unsigned)(c - '0') : (unsigned)((c | 0x20) - 'a' + 10);
}

/* `line` as a record; false for none (asm6f's "*** error" after a line). */
bool recordOf(CoreStr line, Record *r)
{
    size_t col, k;
    memset(r, 0, sizeof *r);
    if (line.len >= 2 && line.ptr[0] == '\t' && line.ptr[1] == ' ') {
        col = 2;
    } else {
        for (k = 0; k < ADDRESS_DIGITS; k++) {
            if (k >= line.len || !hex(line.ptr[k])) {
                return false;
            }
            r->address = r->address * 16 + hexValue(line.ptr[k]);
        }
        r->addressed = true;
        col = ADDRESS_DIGITS;
    }
    for (k = 0; k < LIST_BYTES; k++) {
        size_t p = col + k * 3;
        if (p + 3 > line.len || line.ptr[p] != ' ' || !hex(line.ptr[p + 1]) ||
            !hex(line.ptr[p + 2])) {
            break;
        }
        if (k < sizeof r->first) {
            r->first[k] = (uint8_t)(hexValue(line.ptr[p + 1]) * 16 + hexValue(line.ptr[p + 2]));
        }
        r->bytes++;
    }
    col += LIST_BYTES * 3;
    r->more = col + 2 <= line.len && line.ptr[col] == '.' && line.ptr[col + 1] == '.';
    col += 3;
    r->text = col < line.len ? core_str_make(line.ptr + col, line.len - col)
                             : core_str_make("", 0);
    return true;
}

/* The next record from *at; false at the listing's end. */
bool nextRecord(const char *text, size_t size, size_t *at, Record *r)
{
    CoreStr line;
    while (core_str_next_line(text, size, at, &line)) {
        if (recordOf(line, r)) {
            return true;
        }
    }
    return false;
}

/* The first word of `text` (after its blanks, up to a blank, ':', ';' or '='); *rest gets
 * what follows it (its ':' left out). */
CoreStr firstWord(CoreStr text, CoreStr *rest)
{
    size_t i = 0, start;
    while (i < text.len && (text.ptr[i] == ' ' || text.ptr[i] == '\t')) {
        i++;
    }
    start = i;
    while (i < text.len && text.ptr[i] != ' ' && text.ptr[i] != '\t' && text.ptr[i] != ':' &&
           text.ptr[i] != ';' && text.ptr[i] != '=') {
        i++;
    }
    CoreStr word = core_str_make(text.ptr + start, i - start);
    if (i < text.len && text.ptr[i] == ':') {
        i++;
    }
    *rest = core_str_make(text.ptr + i, text.len - i);
    return word;
}

/* Whether `word` is a directive (*kind) or an instruction. */
bool reserved(CoreStr word, Kind *kind)
{
    CoreStr name = word.len > 0 && word.ptr[0] == '.' ? core_str_make(word.ptr + 1, word.len - 1)
                                                      : word;
    *kind = OTHER;
    for (size_t i = 0; i < CORE_ARRAY_COUNT(DIRECTIVES); i++) {
        if (core_str_eq_nocase(name, core_str_from_cstr(DIRECTIVES[i].name))) {
            *kind = DIRECTIVES[i].kind;
            return true;
        }
    }
    return m6502isa_op_by_name(word.ptr, word.len) >= 0;
}

/* The lines of a file as asm6f reads them (fgets). */
uint32_t lineCount(const char *text, size_t size)
{
    uint32_t n = 0;
    for (size_t i = 0; i < size; i++) {
        n += text[i] == '\n';
    }
    return n + (size > 0 && text[size - 1] != '\n');
}

/* A file being listed. */
struct Level {
    int      file;
    uint32_t line, remaining;
};

/* A label not yet known to be assembled: in branch `branch` of an IF. */
struct Pending {
    RdpAddress at;
    size_t     branch;
};

/* An IF being listed: its pending labels from `first`, its branches from `firstBranch`. */
struct Group {
    size_t first, firstBranch;
};

struct Reader {
    IDESymbols  &s;
    const char  *text;
    size_t       size, at;
    Level        levels[MOST_DEPTH];
    int          depth;
    int          defining;      /* within MACRO or REPT definitions */
    UIStringList macros;
    UIStringList names;         /* the pending labels' */
    CoreArray    pending;       /* Pending, as names */
    CoreArray    branches;      /* bool: the branch made bytes; [0]: outside any IF */
    CoreArray    groups;        /* Group, the innermost last */
    UIString     global;        /* the last label not @local */
    bool         open;          /* a line made more bytes than it shows: up to the next */
    int          openFile, openLine;
    uint32_t     openAt;
    int64_t      openOffset;
    int          prg;           /* the target's PRG ROM space (D-110), or -1 */
    int64_t      written;       /* the bytes made so far: the file's offset */
    int64_t      prgStart;      /* where the PRG starts in them (past a header made) */
    int64_t      lineOffset;    /* the file's offset at the line being read */

    Reader(IDESymbols &symbols, const uint8_t *data, size_t length)
        : s(symbols), text((const char *)data), size(length), at(0), depth(0), defining(0),
          open(false), openFile(0), openLine(0), openAt(0), openOffset(0),
          prg(symbols.bankSpace("prg", IDE_NES_PRG_BITS).space), written(0), prgStart(0),
          lineOffset(0)
    {
        bool none = false;
        core_array_init(&pending, sizeof(Pending));
        core_array_init(&branches, sizeof(bool));
        core_array_init(&groups, sizeof(Group));
        core_array_append(&branches, &none);
    }

    ~Reader()
    {
        core_array_fini(&pending);
        core_array_fini(&branches);
        core_array_fini(&groups);
    }

    bool *branch(size_t index) { return CORE_ARRAY_AT(&branches, bool, index); }

    /* Lists file `path` from the next record (an INCLUDE's: when the listing goes on as it
     * starts); false if it is not. */
    bool enter(const char *path, size_t length)
    {
        char  *data = NULL;
        size_t n = 0;
        int    file = s.addFile(path, length);
        bool   taken = false;
        if (depth < MOST_DEPTH &&
            plat_file_read_all(s.file(file).cStr(), &data, &n, NULL) == CORE_STATUS_OK) {
            taken = depth == 0 || startsAs(data, n);
            if (taken) {
                levels[depth].file = file;
                levels[depth].line = 0;
                levels[depth].remaining = lineCount(data, n);
                depth++;
            }
            core_free(data);
        }
        return taken;
    }

    /* Whether the listing's next records start as `file`'s lines do (by their first words:
     * asm6f lists a line with its EQU names replaced). */
    bool startsAs(const char *file, size_t n) const
    {
        size_t  ahead = at, inFile = 0;
        CoreStr line, rest;
        Record  r;
        for (int k = 0; k < CHECKED_LINES && core_str_next_line(file, n, &inFile, &line); k++) {
            if (!nextRecord(text, size, &ahead, &r) ||
                !core_str_eq(firstWord(r.text, &rest), firstWord(line, &rest))) {
                return false;
            }
        }
        return true;
    }

    /* What the CPU runs at `address`, made at the file's `offset`: the PRG ROM's byte there
     * when the target has its space and the CPU sees the ROM there (D-110). */
    RdpAddress place(uint32_t address, int64_t offset) const
    {
        RdpAddress a;
        memset(&a, 0, sizeof(a));
        a.offset = address;
        if (prg >= 0 && address >= IDE_NES_PRG_FROM && offset >= prgStart) {
            a.space = (uint8_t)prg;
            a.offset = (uint64_t)(offset - prgStart);
        }
        return a;
    }

    void addLine(int file, int line, uint32_t start, uint32_t end, int64_t offset)
    {
        RdpAddress a = place(start, offset);
        if (start <= 0xFFFFu) {
            s.addLine(file, line, a, a.offset + (end - start));
        }
    }

    /* Record `r`'s code, and the file's offset past it. A header the source makes itself
     * ("NES" and 1Ah, before any address) is before the PRG, and so is a trainer (code at
     * 7000h where the PRG would start: 512 bytes). */
    void code(const Record &r, int file, int line)
    {
        if (open && r.addressed) {
            uint32_t end = r.address > openAt ? r.address : openAt + LIST_BYTES;
            addLine(openFile, openLine, openAt, end, openOffset);
            written += end - openAt;
            open = false;
        }
        lineOffset = written;
        if (r.bytes == 0) {
            return;
        }
        if (!r.addressed) {
            bool header = written == 0 && r.bytes >= sizeof INES_MAGIC &&
                          memcmp(r.first, INES_MAGIC, sizeof INES_MAGIC) == 0;
            prgStart = header ? (int64_t)IDE_INES_HEADER : prgStart;
            written += header && r.more ? (int64_t)IDE_INES_HEADER : (int64_t)r.bytes;
            return;
        }
        if (r.address == IDE_INES_TRAINER_AT && written == prgStart) {
            prgStart += IDE_INES_TRAINER;
        }
        if (r.address <= 0xFFFFu) {
            *branch(branches.count - 1) = true;
        }
        if (r.more) {
            open = true;
            openFile = file, openLine = line, openAt = r.address, openOffset = written;
        } else {
            addLine(file, line, r.address, r.address + r.bytes, written);
            written += r.bytes;
        }
    }

    void label(CoreStr word, uint32_t address)
    {
        RdpAddress where = place(address, lineOffset);
        CoreStrBuf name;
        core_strbuf_init(&name);
        if (word.ptr[0] == '@') {
            core_strbuf_append_cstr(&name, global.cStr());
        }
        core_strbuf_append_str(&name, word);
        if (word.ptr[0] != '@') {
            global.set(core_strbuf_cstr(&name), name.len);
        }
        if (groups.count == 0) {
            s.add(core_strbuf_cstr(&name), name.len, where);
        } else {
            Pending p;
            p.at = where;
            p.branch = branches.count - 1;
            names.add(core_strbuf_cstr(&name));
            core_array_append(&pending, &p);
        }
        core_strbuf_fini(&name);
    }

    void startGroup()
    {
        Group g;
        bool  none = false;
        g.first = pending.count;
        g.firstBranch = branches.count;
        core_array_append(&groups, &g);
        core_array_append(&branches, &none);
    }

    void nextBranch()
    {
        bool none = false;
        if (groups.count > 0) {
            core_array_append(&branches, &none);
        }
    }

    /* The innermost IF ends: the labels of its branches that made bytes (all if none did)
     * are the branch's around it, which made bytes if one of them did. */
    void endGroup()
    {
        Group  g;
        bool   any = false;
        size_t i, to;
        if (groups.count == 0) {
            return;
        }
        g = *CORE_ARRAY_AT(&groups, Group, groups.count - 1);
        groups.count--;
        for (i = g.firstBranch; i < branches.count; i++) {
            any = any || *branch(i);
        }
        for (i = to = g.first; i < pending.count; i++) {
            Pending p = *CORE_ARRAY_AT(&pending, Pending, i);
            if (!any || *branch(p.branch)) {
                p.branch = g.firstBranch - 1;
                names.set((int)to, names.at((int)i).cStr());
                *CORE_ARRAY_AT(&pending, Pending, to++) = p;
            }
        }
        branches.count = g.firstBranch;
        *branch(g.firstBranch - 1) = *branch(g.firstBranch - 1) || any;
        if (groups.count == 0) {   /* known now */
            for (i = 0; i < to; i++) {
                s.add(names.at((int)i).cStr(), names.at((int)i).length(),
                      CORE_ARRAY_AT(&pending, Pending, i)->at);
            }
            to = 0;
        }
        pending.count = to;
        while (names.count() > (int)to) {
            names.removeAt(names.count() - 1);
        }
    }

    /* The statement of record `r`: its label, the IFs, the definitions and the INCLUDEs. */
    void statement(const Record &r)
    {
        CoreStr rest, word = firstWord(r.text, &rest), next;
        Kind    kind;
        if (word.len == 0) {
            return;
        }
        if (!reserved(word, &kind) && macros.find(UIString(word.ptr, word.len).cStr()) < 0) {
            CoreStr second = firstWord(rest, &next);
            CoreStr after = core_str_trim(rest);
            bool    constant = (after.len > 0 && after.ptr[0] == '=') ||
                               core_str_eq_nocase(second, CORE_STR_LIT("equ"));
            if (defining == 0 && r.addressed && r.address <= 0xFFFFu && !constant &&
                (isalpha((unsigned char)word.ptr[0]) || word.ptr[0] == '_' ||
                 word.ptr[0] == '@')) {
                label(word, r.address);
            }
            if (second.len == 0 || !reserved(second, &kind)) {
                return;
            }
            rest = next;
        }
        if (defining > 0) {   /* only the definitions' ends count */
            defining += kind == MACRO || kind == REPT;
            defining -= kind == ENDM || kind == ENDR;
            return;
        }
        switch (kind) {
        case MACRO: {
            CoreStr name = firstWord(rest, &next);
            macros.add(UIString(name.ptr, name.len).cStr());
            defining++;
            break;
        }
        case REPT:
            defining++;
            break;
        case IF:
            startGroup();
            break;
        case ELSE:
            nextBranch();
            break;
        case ENDIF:
            endGroup();
            break;
        case INCLUDE: {
            const char *semicolon = (const char *)memchr(rest.ptr, ';', rest.len);
            CoreStr     name = core_str_trim(core_str_make(
                rest.ptr, semicolon != NULL ? (size_t)(semicolon - rest.ptr) : rest.len));
            if (name.len > 0) {
                enter(name.ptr, name.len);
            }
            break;
        }
        default:
            break;
        }
    }

    void read()
    {
        Record r;
        while (depth > 0 && nextRecord(text, size, &at, &r)) {
            Level &top = levels[depth - 1];
            top.line++;
            top.remaining--;
            code(r, top.file, (int)top.line);
            statement(r);
            while (depth > 0 && levels[depth - 1].remaining == 0) {
                depth--;
            }
        }
        if (open) {
            addLine(openFile, openLine, openAt, openAt + LIST_BYTES, openOffset);
        }
        while (groups.count > 0) {
            endGroup();
        }
    }
};

}   // namespace

bool ideReadAsm6fListing(IDESymbols &s, const uint8_t *data, size_t size, UIString *why)
{
    Reader r(s, data, size);
    if (s.mainSource()[0] == '\0') {
        why->set("asm6f's listing is read with the source it was made of");
        return false;
    }
    if (!r.enter(s.mainSource(), strlen(s.mainSource()))) {
        CoreStrBuf text;
        core_strbuf_init(&text);
        core_strbuf_append_fmt(&text, "cannot read %s", s.mainSource());
        why->set(core_strbuf_cstr(&text), text.len);
        core_strbuf_fini(&text);
        return false;
    }
    r.read();
    return true;
}
