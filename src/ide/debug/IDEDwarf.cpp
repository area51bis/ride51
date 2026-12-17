/*
 * ide/debug/IDEDwarf.cpp - Open Watcom's and DJGPP's DWARF (see IDEDwarf.h).
 */
#include "ide/debug/IDEDwarf.h"

#include "ide/debug/IDEElf.h"

#include "core/alloc.h"
#include "core/array.h"
#include "core/path.h"
#include "ide/debug/IDECoff.h"
#include "ide/debug/IDEWatcomAsm.h"
#include "plat/fs.h"

#include <stdio.h>
#include <string.h>

/* ---- Bytes ---------------------------------------------------------------------------- */

/* Numbers (little-endian, or big-endian: `big`, DWARF of a big-endian ELF image) and
 * LEB128 inside [0, size); past it `bad`. */
struct ByteReader {
    const uint8_t *data;
    size_t         size;
    size_t         at;
    bool           bad;
    bool           big;

    unsigned u8()
    {
        if (at >= size) {
            bad = true;
            return 0;
        }
        return data[at++];
    }
    unsigned u16() { return (unsigned)value(2); }
    uint32_t u32() { return value(4); }
    uint32_t value(unsigned bytes)
    {
        uint32_t v = 0;
        unsigned i;
        for (i = 0; i < bytes; i++) {
            uint32_t b = u8();
            v = big ? v << 8 | b : v | b << (8 * i);
        }
        return v;
    }
    uint64_t uleb()
    {
        uint64_t v = 0;
        unsigned shift = 0, b;
        do {
            b = u8();
            if (shift < 64) {
                v |= (uint64_t)(b & 0x7F) << shift;
            }
            shift += 7;
        } while ((b & 0x80) && !bad);
        return v;
    }
    int64_t sleb()
    {
        int64_t v = 0;
        unsigned shift = 0, b;
        do {
            b = u8();
            if (shift < 64) {
                v |= (int64_t)(b & 0x7F) << shift;
            }
            shift += 7;
        } while ((b & 0x80) && !bad);
        if (shift < 64 && (b & 0x40)) {
            v -= (int64_t)1 << shift;
        }
        return v;
    }
    const char *string()
    {
        const char *s = (const char *)data + at;
        while (u8() != 0 && !bad) {
        }
        return bad ? "" : s;
    }
};

/* ---- .debug_line ---------------------------------------------------------------------- */

/* Whether a file's name is a whole path ("/p/a.c", "\\p\\a.c", "c:/p/a.c"). */
static bool absolute(const char *name)
{
    return name[0] == '/' || name[0] == '\\' || (name[0] != '\0' && name[1] == ':');
}

/* A row of a line program as it came, an empty one too (a line whose code is none: GCC's
 * opening brace of a function without a prologue). */
struct LineRow {
    uint32_t segment, address;
    int      line;
};

/* The rows of a line program, made entries: each row's code goes to the
 * next row's address (the sequence's end for the last); every row also kept in `rows`. */
struct LineState {
    IDESymbols   *s;
    CoreArray    *rows;   /* LineRow */
    int           files[256];   /* the program's file numbers (from 1) -> ours */
    IDEWatcomAsm *asmLines[256];   /* Open Watcom's: its lines after inline assembly, or NULL */
    unsigned      fileCount;
    bool          pending;
    int           file, line;
    RdpAddress    at;

    /* The program's next file, `path`; Open Watcom's (`watcom`) read for its inline
     * assembly. */
    void define(const char *path, size_t length, bool watcom)
    {
        char  *text = NULL;
        size_t size = 0;
        if (fileCount >= CORE_ARRAY_COUNT(files)) {
            return;
        }
        asmLines[fileCount] = NULL;
        files[fileCount] = s->addFile(path, length);
        if (watcom && plat_file_read_all(s->file(files[fileCount]).cStr(), &text, &size, NULL) ==
                          CORE_STATUS_OK) {
            IDEWatcomAsm *lines = new IDEWatcomAsm;
            lines->read(text, size);
            if (lines->extras() > 0) {
                asmLines[fileCount] = lines;
            } else {
                delete lines;
            }
            core_free(text);
        }
        fileCount++;
    }
    void release()
    {
        for (unsigned i = 0; i < fileCount; i++) {
            delete asmLines[i];
        }
        fileCount = 0;
    }

    void row(uint32_t segment, uint32_t address, unsigned dwarfFile, int dwarfLine)
    {
        if (dwarfFile >= 1 && dwarfFile <= fileCount && asmLines[dwarfFile - 1] != NULL) {
            dwarfLine = asmLines[dwarfFile - 1]->real(dwarfLine);
        }
        LineRow kept = { segment, address, dwarfLine };
        core_array_append(rows, &kept);
        if (pending && address > at.offset) {
            s->addLine(file, line, at, address);
        }
        pending = dwarfFile >= 1 && dwarfFile <= fileCount;
        file = pending ? files[dwarfFile - 1] : -1;
        line = dwarfLine;
        at.space = 0;
        at.segment = segment;
        at.offset = address;
    }
    void endSequence(uint32_t address)
    {
        if (pending && address > at.offset) {
            s->addLine(file, line, at, address);
        }
        pending = false;
    }
};

/* One unit of .debug_line (DWARF 2), with Open Watcom's extended opcode 4
 * that sets the segment of the addresses (`watcom`; for GCC it is DWARF 4's
 * discriminator, which changes nothing here). */
static bool lineProgram(IDESymbols &s, ByteReader &r, bool watcom, CoreArray *rows,
                        const char *compDir)
{
    LineState st;
    uint32_t length = r.u32();
    size_t end = r.at + length, programAt;
    unsigned version, minLength, lineRange, opcodeBase, i;
    int lineBase;
    const char *dirs[64];
    unsigned dirCount = 0;
    uint32_t address = 0, segment = 0;
    unsigned file = 1;
    int line = 1;
    memset(&st, 0, sizeof(st));
    st.s = &s;
    st.rows = rows;
    if (end > r.size || length < 10) {
        return false;
    }
    version = r.u16();
    programAt = r.u32();
    programAt += r.at;
    minLength = r.u8();
    r.u8();   /* default is_stmt */
    lineBase = (int8_t)r.u8();
    lineRange = r.u8();
    opcodeBase = r.u8();
    if (version < 2 || version > 3 || lineRange == 0 || opcodeBase == 0) {
        r.at = end;   /* (DWARF 4's header has another field; 5's another layout) */
        return !r.bad;
    }
    for (i = 1; i < opcodeBase; i++) {
        r.u8();
    }
    for (;;) {
        const char *dir = r.string();
        if (*dir == '\0' || r.bad) {
            break;
        }
        if (dirCount < CORE_ARRAY_COUNT(dirs)) {
            dirs[dirCount++] = dir;
        }
    }
    for (;;) {
        const char *name = r.string();
        uint64_t dir;
        if (*name == '\0' || r.bad) {
            break;
        }
        dir = r.uleb();
        r.uleb();
        r.uleb();
        if (st.fileCount < CORE_ARRAY_COUNT(st.files)) {
            CoreStrBuf path;
            core_strbuf_init(&path);
            if (dir > 0 && dir <= dirCount && !absolute(name)) {
                core_strbuf_append_fmt(&path, "%s/", dirs[dir - 1]);
            }
            core_strbuf_append_cstr(&path, name);
            if (compDir != NULL && compDir[0] != '\0' && !absolute(path.data)) {
                /* relative to the unit's directory (DW_AT_comp_dir) */
                CoreStrBuf full;
                core_strbuf_init(&full);
                core_strbuf_append_cstr(&full, compDir);
                core_path_append(&full, core_strbuf_view(&path));
                core_path_normalize(&full);
                core_strbuf_clear(&path);
                core_strbuf_append_str(&path, core_strbuf_view(&full));
                core_strbuf_fini(&full);
            }
            st.define(path.data, path.len, watcom);
            core_strbuf_fini(&path);
        }
    }
    r.at = programAt;
    while (r.at < end && !r.bad) {
        unsigned op = r.u8();
        if (op >= opcodeBase) {   /* special */
            unsigned adjusted = op - opcodeBase;
            address += adjusted / lineRange * minLength;
            line += lineBase + (int)(adjusted % lineRange);
            st.row(segment, address, file, line);
            continue;
        }
        switch (op) {
        case 0: {   /* extended */
            uint64_t n = r.uleb();
            size_t next = r.at + (size_t)n;
            unsigned sub = n > 0 ? r.u8() : 0;
            if (sub == 1) {
                st.endSequence(address);
                address = 0;
                segment = 0;
                file = 1;
                line = 1;
            } else if (sub == 2) {
                address = r.value((unsigned)n - 1);
            } else if (sub == 3) {
                const char *name = r.string();
                st.define(name, strlen(name), watcom);
            } else if (sub == 4 && watcom) {   /* Open Watcom: the segment */
                segment = r.value((unsigned)n - 1);
            }
            r.at = next;
            break;
        }
        case 1: st.row(segment, address, file, line); break;
        case 2: address += (uint32_t)r.uleb() * minLength; break;
        case 3: line += (int)r.sleb(); break;
        case 4: file = (unsigned)r.uleb(); break;
        case 5: r.uleb(); break;
        case 6: case 7: break;
        case 8: address += (255u - opcodeBase) / lineRange * minLength; break;
        case 9: address += r.u16(); break;
        default:   /* an opcode this reader does not know: skip its operands */
            r.at = end;
            break;
        }
    }
    st.endSequence(address);
    st.release();
    r.at = end;
    return !r.bad;
}

/* ---- .debug_abbrev ------------------------------------------------------------------- */

enum {
    TAG_ARRAY = 0x01, TAG_ENUMERATION = 0x04, TAG_FORMAL_PARAMETER = 0x05, TAG_LEXICAL_BLOCK = 0x0B,
    TAG_MEMBER = 0x0D, TAG_POINTER = 0x0F, TAG_COMPILE_UNIT = 0x11, TAG_STRUCTURE = 0x13,
    TAG_SUBROUTINE_TYPE = 0x15, TAG_TYPEDEF = 0x16, TAG_UNION = 0x17, TAG_SUBRANGE = 0x21,
    TAG_BASE = 0x24, TAG_CONST = 0x26, TAG_ENUMERATOR = 0x28, TAG_SUBPROGRAM = 0x2E,
    TAG_VARIABLE = 0x34, TAG_VOLATILE = 0x35
};

enum {
    AT_SIBLING = 0x01, AT_LOCATION = 0x02, AT_NAME = 0x03, AT_BYTE_SIZE = 0x0B,
    AT_BIT_OFFSET = 0x0C, AT_BIT_SIZE = 0x0D, AT_LOW_PC = 0x11, AT_HIGH_PC = 0x12,
    AT_CONST_VALUE = 0x1C, AT_UPPER_BOUND = 0x2F, AT_ADDRESS_CLASS = 0x33, AT_ARTIFICIAL = 0x34,
    AT_COUNT = 0x37, AT_MEMBER_LOCATION = 0x38, AT_DECLARATION = 0x3C, AT_ENCODING = 0x3E,
    AT_FRAME_BASE = 0x40, AT_RETURN_ADDR = 0x2A, AT_SEGMENT = 0x46, AT_START_SCOPE = 0x2C,
    AT_TYPE = 0x49, AT_COMP_DIR = 0x1B
};

enum {
    FORM_ADDR = 0x01, FORM_BLOCK2 = 0x03, FORM_BLOCK4 = 0x04, FORM_DATA2 = 0x05,
    FORM_DATA4 = 0x06, FORM_DATA8 = 0x07, FORM_STRING = 0x08, FORM_BLOCK = 0x09,
    FORM_BLOCK1 = 0x0A, FORM_DATA1 = 0x0B, FORM_FLAG = 0x0C, FORM_SDATA = 0x0D,
    FORM_STRP = 0x0E, FORM_UDATA = 0x0F, FORM_REF_ADDR = 0x10, FORM_REF1 = 0x11,
    FORM_REF2 = 0x12, FORM_REF4 = 0x13, FORM_REF8 = 0x14, FORM_REF_UDATA = 0x15,
    FORM_INDIRECT = 0x16
};

struct AttrSpec {
    unsigned name, form;
};

struct Abbrev {
    uint64_t code;
    unsigned tag;
    bool     children;
    size_t   firstSpec;   /* in Dwarf::specs */
    unsigned specs;
};

/* An attribute's value: a number (constants, flags, addresses, references as section
 * offsets), a block or a string. */
struct Attr {
    unsigned       name;
    bool           isBlock, isRef, isSigned;
    uint64_t       value;
    const uint8_t *block;
    size_t         length;
    const char    *text;
};

/* A debugging information entry; its children as a list. */
struct Die {
    size_t   offset;      /* in .debug_info */
    unsigned tag;
    int      parent, firstChild, next;
    int      firstAttr, attrs;
    int      type;        /* the IDE's type made of it, or -1 */
    bool     finished;    /* its type's size and alias are final */
};

/* A processor's DWARF: its registers by number, the columns of the frame register and the
 * stack pointer in .debug_frame, the segment registers of the frame's addresses and of a near
 * pointer's to code and to data (NULL: flat). */
struct DwarfCpu {
    unsigned           elfMachine;   /* e_machine */
    const char *const *registers;
    unsigned           registerCount;
    unsigned           frameColumn, stackColumn;
    const char        *frameSegment, *codeSegment, *dataSegment;
};

/* The i386's numbers, and Open Watcom's after them. */
static const char *const X86_REGISTERS[] = {
    "eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi", "eip", "eflags", "trapno",
    "st0", "st1", "st2", "st3", "st4", "st5", "st6", "st7",
    "al", "ah", "bl", "bh", "cl", "ch", "dl", "dh",
    "ax", "bx", "cx", "dx", "si", "di", "bp", "sp",
    "cs", "ss", "ds", "es", "fs", "gs",
};

/* GCC's for the 68000: A6 the frame register, A7 the stack pointer. */
static const char *const M68K_REGISTERS[] = {
    "d0", "d1", "d2", "d3", "d4", "d5", "d6", "d7",
    "a0", "a1", "a2", "a3", "a4", "a5", "a6", "a7",
};

static const DwarfCpu CPUS[] = {
    { 3, X86_REGISTERS, CORE_ARRAY_COUNT(X86_REGISTERS), 5, 4, "ss", "cs", "ds" },
    { 4, M68K_REGISTERS, CORE_ARRAY_COUNT(M68K_REGISTERS), 14, 15, NULL, NULL, NULL },
};
static const DwarfCpu &X86 = CPUS[0];

/* What the reader is given: the sections, and whose DWARF it is. */
struct CodeImage;
struct DwarfInput {
    const uint8_t   *line, *info, *abbrev, *str, *loc, *frame;
    size_t           lineSize, infoSize, abbrevSize, strSize, locSize, frameSize;
    bool             watcom;   /* Open Watcom's: its segments, frames read from its code */
    bool             big;      /* big-endian (the 68000's) */
    const DwarfCpu  *cpu;
    const CodeImage *code;     /* Open Watcom's program's code */
};

/* A function's entry in .debug_frame (DWARF 2's call frame information). */
struct Fde {
    uint32_t low, high;
    size_t   cie;              /* its CIE's offset in .debug_frame */
    size_t   program, end;     /* its instructions */
};

struct Dwarf {
    const uint8_t *info, *abbrev, *str, *loc, *frame;
    size_t         infoSize, abbrevSize, strSize, locSize, frameSize;
    bool           watcom;
    bool           big;
    const DwarfCpu *cpu;
    unsigned       addressSize;
    CoreArray      fdes;      /* Fde */
    CoreArray      abbrevs;   /* Abbrev of the unit */
    CoreArray      specs;     /* AttrSpec */
    CoreArray      dies;      /* Die of the unit */
    CoreArray      attrs;     /* Attr */

    Die        &die(int i) { return *CORE_ARRAY_AT(&dies, Die, (size_t)i); }
    const Attr *attr(int d, unsigned name)
    {
        const Die &e = die(d);
        for (int i = 0; i < e.attrs; i++) {
            const Attr *a = CORE_ARRAY_AT(&attrs, Attr, (size_t)(e.firstAttr + i));
            if (a->name == name) {
                return a;
            }
        }
        return NULL;
    }
    uint64_t number(int d, unsigned name, uint64_t otherwise)
    {
        const Attr *a = attr(d, name);
        return a != NULL && !a->isBlock && a->text == NULL ? a->value : otherwise;
    }
    const char *name(int d)
    {
        const Attr *a = attr(d, AT_NAME);
        return a != NULL && a->text != NULL ? a->text : "";
    }
    /* The entry at section offset `offset`, or -1. */
    int at(uint64_t offset)
    {
        size_t lo = 0, hi = dies.count;
        while (lo < hi) {
            size_t mid = (lo + hi) / 2;
            if (die((int)mid).offset < offset) {
                lo = mid + 1;
            } else {
                hi = mid;
            }
        }
        return lo < dies.count && die((int)lo).offset == offset ? (int)lo : -1;
    }
    /* The entry `name` refers to, or -1. */
    int ref(int d, unsigned name)
    {
        const Attr *a = attr(d, name);
        return a != NULL && a->isRef ? at(a->value) : -1;
    }
};

static bool readAbbrevs(Dwarf &w, size_t from)
{
    ByteReader r = { w.abbrev, w.abbrevSize, from, false, w.big };
    core_array_clear(&w.abbrevs);
    core_array_clear(&w.specs);
    for (;;) {
        Abbrev a;
        a.code = r.uleb();
        if (a.code == 0 || r.bad) {
            return !r.bad;
        }
        a.tag = (unsigned)r.uleb();
        a.children = r.u8() != 0;
        a.firstSpec = w.specs.count;
        a.specs = 0;
        for (;;) {
            AttrSpec spec;
            spec.name = (unsigned)r.uleb();
            spec.form = (unsigned)r.uleb();
            if ((spec.name == 0 && spec.form == 0) || r.bad) {
                break;
            }
            core_array_append(&w.specs, &spec);
            a.specs++;
        }
        core_array_append(&w.abbrevs, &a);
    }
}

static const Abbrev *findAbbrev(Dwarf &w, uint64_t code)
{
    for (size_t i = 0; i < w.abbrevs.count; i++) {
        const Abbrev *a = CORE_ARRAY_AT(&w.abbrevs, Abbrev, i);
        if (a->code == code) {
            return a;
        }
    }
    return NULL;
}

/* ---- .debug_info ------------------------------------------------------------------------ */

/* One attribute's value of form `form`; references made section offsets (`unit` the unit's). */
static bool readValue(Dwarf &w, ByteReader &r, unsigned form, size_t unit, Attr *a)
{
    a->isBlock = a->isRef = a->isSigned = false;
    a->value = 0;
    a->block = NULL;
    a->length = 0;
    a->text = NULL;
    switch (form) {
    case FORM_ADDR:   a->value = r.value(w.addressSize); break;
    case FORM_DATA1:
    case FORM_FLAG:   a->value = r.u8(); break;
    case FORM_DATA2:  a->value = r.u16(); break;
    case FORM_DATA4:  a->value = r.u32(); break;
    case FORM_DATA8:  a->value = r.u32(); a->value |= (uint64_t)r.u32() << 32; break;
    case FORM_SDATA:  a->value = (uint64_t)r.sleb(); a->isSigned = true; break;
    case FORM_UDATA:  a->value = r.uleb(); break;
    case FORM_STRING: a->text = r.string(); break;
    case FORM_STRP: {
        uint32_t at = r.u32();
        a->text = at < w.strSize ? (const char *)w.str + at : "";
        break;
    }
    case FORM_REF_ADDR: a->value = r.value(w.addressSize); a->isRef = true; break;
    case FORM_REF1:     a->value = unit + r.u8(); a->isRef = true; break;
    case FORM_REF2:     a->value = unit + r.u16(); a->isRef = true; break;
    case FORM_REF4:     a->value = unit + r.u32(); a->isRef = true; break;
    case FORM_REF8:     a->value = unit + r.u32(); r.u32(); a->isRef = true; break;
    case FORM_REF_UDATA: a->value = unit + r.uleb(); a->isRef = true; break;
    case FORM_BLOCK1:
    case FORM_BLOCK2:
    case FORM_BLOCK4:
    case FORM_BLOCK: {
        size_t n = form == FORM_BLOCK1 ? r.u8() : form == FORM_BLOCK2 ? r.u16()
                 : form == FORM_BLOCK4 ? r.u32() : (size_t)r.uleb();
        if (r.at + n > r.size) {
            r.bad = true;
            return false;
        }
        a->isBlock = true;
        a->block = r.data + r.at;
        a->length = n;
        r.at += n;
        break;
    }
    case FORM_INDIRECT: return readValue(w, r, (unsigned)r.uleb(), unit, a);
    default:
        r.bad = true;
        return false;
    }
    return !r.bad;
}

/* The entries of the unit at `unit` (its header read up to `r`), up to `end`. Open Watcom
 * closes the unit's children early and goes on with entries outside it: they are taken as the
 * unit's. */
static bool readDies(Dwarf &w, ByteReader &r, size_t unit, size_t end)
{
    int parents[64], last[64];
    int depth = 0;
    core_array_clear(&w.dies);
    core_array_clear(&w.attrs);
    parents[0] = -1;
    last[0] = -1;
    while (r.at < end && !r.bad) {
        size_t   offset = r.at;
        uint64_t code = r.uleb();
        if (code == 0) {
            depth = depth > 1 ? depth - 1 : depth;   /* stray ends stay at the unit's level */
            continue;
        }
        const Abbrev *a = findAbbrev(w, code);
        if (a == NULL) {
            return false;
        }
        Die d;
        d.offset = offset;
        d.tag = a->tag;
        d.parent = parents[depth];
        d.firstChild = d.next = -1;
        d.firstAttr = (int)w.attrs.count;
        d.attrs = (int)a->specs;
        d.type = -1;
        d.finished = false;
        for (unsigned i = 0; i < a->specs; i++) {
            const AttrSpec *spec = CORE_ARRAY_AT(&w.specs, AttrSpec, a->firstSpec + i);
            Attr value;
            if (!readValue(w, r, spec->form, unit, &value)) {
                return false;
            }
            value.name = spec->name;
            core_array_append(&w.attrs, &value);
        }
        int index = (int)w.dies.count;
        core_array_append(&w.dies, &d);
        if (last[depth] >= 0) {
            w.die(last[depth]).next = index;
        } else if (d.parent >= 0) {
            w.die(d.parent).firstChild = index;
        }
        last[depth] = index;
        if (a->children && depth + 1 < (int)CORE_ARRAY_COUNT(parents)) {
            depth++;
            parents[depth] = index;
            last[depth] = -1;
        }
    }
    return !r.bad;
}

/* ---- Locations ------------------------------------------------------------------------ */

/* A location or constant expression, evaluated as far as the debugger needs: an address
 * (DW_OP_addr), the frame (DW_OP_fbreg), a register (DW_OP_reg*), a register plus an offset
 * (DW_OP_breg*), maybe the pointer there (then DW_OP_deref: GCC's frame base of a function
 * that realigned its stack), or a constant (members' offsets, segments: evaluated from
 * `start`). */
struct Location {
    enum Kind { NONE, ADDRESS, FRAME, REGISTER, BASED, CONSTANT, CFA, OTHER } kind;
    uint64_t value;    /* ADDRESS, CONSTANT */
    int64_t  offset;   /* FRAME, BASED */
    unsigned reg;      /* REGISTER, BASED */
    bool     deref;    /* BASED: the pointer at reg + offset */
};

static Location evaluate(const Attr *a, unsigned addressSize, uint64_t start, bool big)
{
    Location l = { Location::NONE, 0, 0, 0, false };
    uint64_t stack[16];
    unsigned depth = 0;
    if (a == NULL || !a->isBlock) {
        if (a != NULL) {   /* a plain constant (DW_AT_data_member_location as data) */
            l.kind = Location::CONSTANT;
            l.value = a->value;
        }
        return l;
    }
    ByteReader r = { a->block, a->length, 0, false, big };
    stack[depth++] = start;
    while (r.at < r.size && !r.bad) {
        unsigned op = r.u8();
        uint64_t push = 0;
        bool     pushes = true;
        if (op >= 0x30 && op <= 0x4F) {          /* DW_OP_lit0..31 */
            push = op - 0x30;
        } else if (op >= 0x50 && op <= 0x6F) {   /* DW_OP_reg0..31 */
            l.kind = Location::REGISTER;
            l.reg = op - 0x50;
            pushes = false;
        } else if ((op >= 0x70 && op <= 0x8F) || op == 0x92) {   /* DW_OP_breg0..31, bregx */
            l.kind = Location::BASED;
            l.reg = op == 0x92 ? (unsigned)r.uleb() : op - 0x70;
            l.offset = r.sleb();
            if (r.at < r.size && r.data[r.at] == 0x06) {   /* DW_OP_deref */
                l.deref = true;
                r.at++;
            }
            if (r.at < r.size) {
                l.kind = Location::OTHER;   /* more than this */
            }
            return l;
        } else {
            switch (op) {
            case 0x03: l.kind = Location::ADDRESS; l.value = r.value(addressSize); return l;
            case 0x08: push = r.u8(); break;
            case 0x09: push = (uint64_t)(int64_t)(int8_t)r.u8(); break;
            case 0x0A: push = r.u16(); break;
            case 0x0B: push = (uint64_t)(int64_t)(int16_t)r.u16(); break;
            case 0x0C: push = r.u32(); break;
            case 0x0D: push = (uint64_t)(int64_t)(int32_t)r.u32(); break;
            case 0x10: push = r.uleb(); break;
            case 0x11: push = (uint64_t)r.sleb(); break;
            case 0x22:   /* DW_OP_plus */
                if (depth >= 2) {
                    depth--;
                    stack[depth - 1] += stack[depth];
                }
                pushes = false;
                break;
            case 0x23: stack[depth - 1] += r.uleb(); pushes = false; break;
            case 0x90:
                l.kind = Location::REGISTER;
                l.reg = (unsigned)r.uleb();
                pushes = false;
                break;
            case 0x91: l.kind = Location::FRAME; l.offset = r.sleb(); pushes = false; break;
            case 0x9C: l.kind = Location::CFA; pushes = false; break;   /* call_frame_cfa */
            default:
                l.kind = Location::OTHER;   /* pieces, other registers' bases, ... */
                return l;
            }
        }
        if (pushes && depth < CORE_ARRAY_COUNT(stack)) {
            stack[depth++] = push;
        }
    }
    if (l.kind == Location::NONE && !r.bad) {
        l.kind = Location::CONSTANT;
        l.value = stack[depth - 1];
    }
    return l;
}

static const char *registerName(const Dwarf &w, unsigned n)
{
    return n < w.cpu->registerCount ? w.cpu->registers[n] : NULL;
}

/* ---- Types -------------------------------------------------------------------------------- */

/* Open Watcom's DW_AT_address_class. */
enum { ADDR_NONE, ADDR_NEAR16, ADDR_FAR16, ADDR_HUGE16, ADDR_NEAR32, ADDR_FAR32 };

static bool isType(unsigned tag)
{
    switch (tag) {
    case TAG_ARRAY: case TAG_ENUMERATION: case TAG_POINTER: case TAG_STRUCTURE:
    case TAG_SUBROUTINE_TYPE: case TAG_TYPEDEF: case TAG_UNION: case TAG_BASE:
    case TAG_CONST: case TAG_VOLATILE:
        return true;
    default:
        return false;
    }
}

/* A base type by its encoding (DW_ATE_*); _Bool is Open Watcom's unsigned. */
static void baseType(Dwarf &w, int d, IDEType *t)
{
    unsigned encoding = (unsigned)w.number(d, AT_ENCODING, 0);
    t->kind = IDE_TYPE_INTEGER;
    t->size = (unsigned)w.number(d, AT_BYTE_SIZE, 0);
    switch (encoding) {
    case 2: t->kind = IDE_TYPE_BOOL; break;
    case 4: t->kind = IDE_TYPE_FLOAT; break;
    case 5: t->isSigned = true; break;
    case 6: t->kind = IDE_TYPE_CHAR; t->isSigned = true; break;
    case 8: t->kind = IDE_TYPE_CHAR; break;
    default: break;
    }
    if (strcmp(t->name, "_Bool") == 0 || strcmp(t->name, "bool") == 0) {
        t->kind = IDE_TYPE_BOOL;
    }
}

/* What a pointer's address class makes of it. */
static void pointerType(Dwarf &w, int d, IDEType *t)
{
    unsigned cls = (unsigned)w.number(d, AT_ADDRESS_CLASS, ADDR_NONE);
    int      to = w.ref(d, AT_TYPE);
    bool     code = to >= 0 && w.die(to).tag == TAG_SUBROUTINE_TYPE;
    t->kind = IDE_TYPE_POINTER;
    switch (cls) {
    case ADDR_NEAR16:
        t->size = 2;
        t->segment = code ? w.cpu->codeSegment : w.cpu->dataSegment;
        break;
    case ADDR_FAR16:
    case ADDR_HUGE16: t->size = 4; t->far = true; break;
    case ADDR_FAR32:  t->size = 6; break;
    default:   /* near: in the segment of its code or its data (a selector's, 32-bit) */
        t->size = cls == ADDR_NEAR32 ? 4 : w.addressSize;
        t->segment = code ? w.cpu->codeSegment : w.cpu->dataSegment;
        break;
    }
    t->size = (unsigned)w.number(d, AT_BYTE_SIZE, t->size);
}

/* C's name of a struct, union or enum: "struct pt"; "struct" alone without one. */
static const char *taggedName(IDEVariables &v, const char *keyword, const char *name)
{
    char text[200];
    snprintf(text, sizeof(text), name[0] ? "%s %s" : "%s", keyword, name);
    return v.keep(text, strlen(text));
}

/* Every type entry of the unit becomes a type (its members and sizes come later). */
static void makeTypes(Dwarf &w, IDEVariables &v)
{
    for (int d = 0; d < (int)w.dies.count; d++) {
        unsigned tag = w.die(d).tag;
        if (!isType(tag)) {
            continue;
        }
        IDEType t;
        memset(&t, 0, sizeof(t));
        t.name = v.keep(w.name(d), strlen(w.name(d)));
        t.element = -1;
        t.size = (unsigned)w.number(d, AT_BYTE_SIZE, 0);
        switch (tag) {
        case TAG_BASE:      baseType(w, d, &t); break;
        case TAG_POINTER:   pointerType(w, d, &t); break;
        case TAG_ARRAY:     t.kind = IDE_TYPE_ARRAY; break;
        case TAG_STRUCTURE:
            t.kind = IDE_TYPE_STRUCT;
            t.name = taggedName(v, "struct", t.name);
            break;
        case TAG_UNION:
            t.kind = IDE_TYPE_STRUCT;
            t.name = taggedName(v, "union", t.name);
            break;
        case TAG_ENUMERATION:
            t.kind = IDE_TYPE_ENUM;
            t.name = taggedName(v, "enum", t.name);
            t.isSigned = true;
            break;
        case TAG_SUBROUTINE_TYPE: t.kind = IDE_TYPE_VOID; t.size = 0; t.name = "function"; break;
        case TAG_CONST:     t.name = "const"; break;
        case TAG_VOLATILE:  t.name = "volatile"; break;
        default:            break;   /* a typedef: an alias */
        }
        w.die(d).type = v.addType(t);
    }
}

/* The type entry `d` refers to (DW_AT_type) as the IDE's type; void without one. */
static int typeOf(Dwarf &w, IDEVariables &v, int d, int *voidType)
{
    int to = w.ref(d, AT_TYPE);
    if (to >= 0 && w.die(to).type >= 0) {
        return w.die(to).type;
    }
    if (*voidType < 0) {
        IDEType t;
        memset(&t, 0, sizeof(t));
        t.kind = IDE_TYPE_VOID;
        t.name = "void";
        t.element = -1;
        *voidType = v.addType(t);
    }
    return *voidType;
}

/* An array's dimensions: subranges (upper bound + 1, or count), or its own DW_AT_count. Arrays
 * of several are arrays of arrays: the inner ones made here. */
static void arrayType(Dwarf &w, IDEVariables &v, int d, int *voidType)
{
    unsigned dims[8], n = 0;
    for (int c = w.die(d).firstChild; c >= 0 && n < CORE_ARRAY_COUNT(dims); c = w.die(c).next) {
        if (w.die(c).tag == TAG_SUBRANGE) {
            uint64_t upper = w.number(c, AT_UPPER_BOUND, (uint64_t)-1);
            dims[n++] = (unsigned)w.number(c, AT_COUNT, upper + 1);
        }
    }
    if (n == 0) {
        dims[n++] = (unsigned)w.number(d, AT_COUNT, 0);
    }
    int element = typeOf(w, v, d, voidType);
    for (unsigned i = n; i > 1; i--) {   /* the inner dimensions */
        IDEType t;
        memset(&t, 0, sizeof(t));
        t.kind = IDE_TYPE_ARRAY;
        t.name = "";
        t.element = element;
        t.count = dims[i - 1];
        element = v.addType(t);
    }
    IDEType &t = v.editType(w.die(d).type);
    t.element = element;
    t.count = dims[0];
}

/* Elements of pointers, arrays and aliases; struct fields and enum values. */
static void linkTypes(Dwarf &w, IDEVariables &v, int *voidType)
{
    for (int d = 0; d < (int)w.dies.count; d++) {
        int type = w.die(d).type;
        if (type < 0) {
            continue;
        }
        switch (w.die(d).tag) {
        case TAG_ARRAY:
            arrayType(w, v, d, voidType);
            break;
        case TAG_STRUCTURE:
        case TAG_UNION:
            v.membersOf(type);
            for (int c = w.die(d).firstChild; c >= 0; c = w.die(c).next) {
                if (w.die(c).tag != TAG_MEMBER) {
                    continue;
                }
                Location at = evaluate(w.attr(c, AT_MEMBER_LOCATION), w.addressSize, 0, w.big);
                int      ft = typeOf(w, v, c, voidType);
                unsigned bits = (unsigned)w.number(c, AT_BIT_SIZE, 0);
                unsigned storage = (unsigned)w.number(c, AT_BYTE_SIZE, v.type(ft).size);
                /* DWARF 2 counts a bit field's offset from the most significant bit */
                unsigned high = (unsigned)w.number(c, AT_BIT_OFFSET, 0);
                unsigned low = bits > 0 && storage * 8 >= high + bits ? storage * 8 - high - bits
                                                                       : 0;
                unsigned offset = at.kind == Location::CONSTANT ? (unsigned)at.value : 0;
                v.addField(v.keep(w.name(c), strlen(w.name(c))), ft, offset, bits, low);
            }
            break;
        case TAG_ENUMERATION: {
            bool negative = false;
            v.membersOf(type);
            for (int c = w.die(d).firstChild; c >= 0; c = w.die(c).next) {
                const Attr *value = w.attr(c, AT_CONST_VALUE);
                if (w.die(c).tag == TAG_ENUMERATOR && value != NULL) {
                    int64_t n = value->isSigned ? (int64_t)value->value
                                                : (int64_t)value->value;
                    negative = negative || n < 0;
                    v.addValue(v.keep(w.name(c), strlen(w.name(c))), n);
                }
            }
            v.editType(type).isSigned = negative;
            break;
        }
        case TAG_POINTER:
        case TAG_TYPEDEF:
        case TAG_CONST:
        case TAG_VOLATILE: {
            /* (first: making void may move the types, and the reference with them) */
            int element = typeOf(w, v, d, voidType);
            v.editType(type).element = element;
            break;
        }
        default:
            break;
        }
    }
}

/* Makes `d`'s type final: an alias a copy of what it names (made final first), an array's
 * size from its element's. `depth` guards against loops of aliases. */
static void finishType(Dwarf &w, IDEVariables &v, int d, int depth)
{
    Die &e = w.die(d);
    if (e.type < 0 || e.finished || depth > 32) {
        return;
    }
    e.finished = true;
    unsigned tag = e.tag;
    int      type = e.type;
    int      target = v.type(type).element;
    int      to = w.ref(d, AT_TYPE);
    if (to >= 0) {
        finishType(w, v, to, depth + 1);
    }
    if (tag == TAG_TYPEDEF || tag == TAG_CONST || tag == TAG_VOLATILE) {
        const char *name = v.type(type).name;
        if (tag != TAG_TYPEDEF) {   /* "const char" */
            UIString of;
            v.typeName(target, &of);
            size_t n = strlen(name);
            /* a const array is an array of const elements (GCC says both): said once */
            bool said = strncmp(of.cStr(), name, n) == 0 && of.cStr()[n] == ' ';
            char text[200];
            snprintf(text, sizeof(text), "%s%s%s", said ? "" : name, said ? "" : " ", of.cStr());
            name = v.keep(text, strlen(text));
        }
        v.alias(type, target);
        v.editType(type).name = name;
    } else if (tag == TAG_ARRAY && v.type(type).size == 0) {
        /* inner dimensions first (they are arrays of the element) */
        int inner[8], n = 0;
        for (int t = target; t >= 0 && v.type(t).kind == IDE_TYPE_ARRAY && v.type(t).name[0] == 0 &&
                             v.type(t).size == 0 && n < 8;
             t = v.type(t).element) {
            inner[n++] = t;
        }
        for (int i = n - 1; i >= 0; i--) {
            IDEType &t = v.editType(inner[i]);
            t.size = t.count * v.type(t.element).size;
        }
        IDEType &t = v.editType(type);
        t.size = t.count * v.type(t.element).size;
    }
}

/* ---- Functions and variables ------------------------------------------------------------- */

/* A segment from DW_AT_segment (a constant); 0 without one. */
static uint32_t segmentOf(Dwarf &w, int d)
{
    Location l = evaluate(w.attr(d, AT_SEGMENT), w.addressSize, 0, w.big);
    return l.kind == Location::CONSTANT ? (uint32_t)l.value : 0;
}

/* Where a function's variables in the frame count from (DW_AT_frame_base over its body):
 * register `reg` plus `offset`, or the pointer saved there (`deref`). */
struct FrameBase {
    bool     known;
    unsigned reg;
    int64_t  offset;
    bool     deref;
};

/* A variable or parameter `d` (of a function whose frame base is `frame`, or NULL: a
 * global). */
static bool makeVariable(Dwarf &w, IDEVariables &v, int d, int *voidType,
                         const FrameBase *frame, IDEVariable *out)
{
    if (w.number(d, AT_ARTIFICIAL, 0) != 0 || w.number(d, AT_DECLARATION, 0) != 0 ||
        w.name(d)[0] == '\0') {
        return false;   /* .return, extern declarations */
    }
    memset(out, 0, sizeof(*out));
    out->name = v.keep(w.name(d), strlen(w.name(d)));
    out->type = typeOf(w, v, d, voidType);
    out->parameter = w.die(d).tag == TAG_FORMAL_PARAMETER;
    const Attr *at = w.attr(d, AT_LOCATION);
    Location    l = evaluate(at, w.addressSize, 0, w.big);
    switch (at != NULL && !at->isBlock ? Location::OTHER : l.kind) {   /* data: a location list */
    case Location::ADDRESS:
        out->where = IDE_IN_MEMORY;
        out->at.segment = segmentOf(w, d);
        out->at.offset = l.value;
        break;
    case Location::FRAME:   /* from the frame base */
        out->gone = frame == NULL || !frame->known;
        out->where = IDE_IN_FRAME;
        out->frameOffset = l.offset + (frame != NULL && !frame->deref ? frame->offset : 0);
        out->baseIndirect = frame != NULL && frame->deref;
        out->baseAt = frame != NULL ? frame->offset : 0;
        break;
    case Location::BASED:   /* from the frame register (GCC's main) */
        out->gone = frame == NULL || !frame->known || l.reg != frame->reg || l.deref;
        out->where = IDE_IN_FRAME;
        out->frameOffset = l.offset;
        break;
    case Location::REGISTER:
        out->where = IDE_IN_REGISTER;
        out->reg = registerName(w, l.reg);
        out->gone = out->reg == NULL;
        break;
    default:
        out->gone = true;
        break;
    }
    return true;
}

/* The code of the program's image, to read the functions' prologues and epilogues: an MZ
 * executable's image after its header, or a .COM's from 100h. */
struct CodeImage {
    const uint8_t *data;
    size_t         size;
    size_t         start;    /* where the image is in the file */
    uint32_t       origin;   /* the image's first address (100h for a .COM) */

    /* The `n` bytes at segment:offset of the image, or NULL. */
    const uint8_t *at(uint32_t segment, uint64_t offset, size_t n) const
    {
        uint64_t linear = (uint64_t)segment * 16u + offset;
        if (linear < origin || start + (linear - origin) + n > size) {
            return NULL;
        }
        return data + start + (linear - origin);
    }
};

static CodeImage codeImage(const uint8_t *data, size_t size)
{
    CodeImage c = { data, size, 0, 0x100 };
    if (size >= 0x1C && data[0] == 'M' && data[1] == 'Z') {
        c.start = (size_t)(data[8] | data[9] << 8) * 16u;
        c.origin = 0;
    }
    return c;
}

/* Bytes an instruction of Open Watcom's prologues takes from the stack (pushes, pops), and its
 * length; 0 when it is none of them. mov bp,sp ends the prologue (*frame). */
static uint32_t prologueStep(const uint8_t *b, uint32_t left, uint32_t slot, int32_t *pushes,
                             bool *frame)
{
    uint8_t op = b[0];
    *pushes = 0;
    *frame = false;
    if (op >= 0x50 && op <= 0x57) {          /* push r */
        *pushes = (int32_t)slot;
        return 1;
    }
    if (op >= 0x58 && op <= 0x5F) {          /* pop r */
        *pushes = -(int32_t)slot;
        return 1;
    }
    if ((op >= 0xB8 && op <= 0xBF) || op == 0xE8) {   /* mov r,imm; call __STK, __CHK */
        return 1 + slot;
    }
    if (left >= 2 && ((op == 0x89 && b[1] == 0xE5) || (op == 0x8B && b[1] == 0xEC))) {
        *frame = true;                        /* mov bp,sp */
        return 2;
    }
    return 0;
}

static void addRow(IDEVariables &v, int scope, uint32_t low, uint32_t high, bool fromFrame,
                   int32_t returnAt, int32_t callerAt)
{
    IDEUnwind row = { low, high, fromFrame, returnAt, callerAt };
    v.addUnwind(scope, row);
}

/* The unwinding of a function with Open Watcom's frame, from its code: the prologue's
 * instructions one by one until mov bp,sp (the return address and the caller's BP from SP),
 * the body from the frame, and the epilogue's pop bp and pops (from SP again) to the ret.
 * False when the prologue is not of that shape; the body to the end without the epilogue. */
static bool unwindFrame(IDEVariables &v, int scope, const CodeImage &code)
{
    const IDEScope &f = v.scope(scope);
    uint32_t        length = (uint32_t)(f.high - f.low.offset), slot = f.slot, at = 0;
    const uint8_t  *b = code.at(f.low.segment, f.low.offset, length);
    int32_t         pushed = 0, bpAt = -1;
    bool            frame = false;
    if (b == NULL || length < 4) {
        return false;
    }
    while (at < length && !frame) {
        int32_t  pushes;
        uint32_t size = prologueStep(b + at, length - at, slot, &pushes, &frame);
        if (size == 0) {
            return false;   /* not Open Watcom's prologue */
        }
        addRow(v, scope, at, at + size, false, pushed, bpAt >= 0 ? pushed - bpAt : -1);
        pushed += pushes;
        if (b[at] == 0x55) {   /* push bp */
            bpAt = pushed;
        }
        at += size;
    }
    if (!frame || bpAt != pushed) {
        return false;   /* bp is not where the frame starts */
    }
    /* the epilogue: mov sp,bp, pop bp, pops, and ret (ret n, retf) at the end */
    uint32_t retSize = b[length - 1] == 0xC3 || b[length - 1] == 0xCB ? 1 : 0, pops = 0;
    if (length >= 3 && (b[length - 3] == 0xC2 || b[length - 3] == 0xCA)) {
        retSize = 3;
    }
    uint32_t p = length - retSize;
    while (retSize > 0 && p > at && b[p - 1] >= 0x58 && b[p - 1] <= 0x5F && b[p - 1] != 0x5D &&
           pops < 8) {
        p--, pops++;
    }
    bool epilogue = retSize > 0 && p >= at + 3 && b[p - 1] == 0x5D &&
                    ((b[p - 3] == 0x89 && b[p - 2] == 0xEC) ||
                     (b[p - 3] == 0x8B && b[p - 2] == 0xE5)) &&
                    pushed == (int32_t)(slot * (pops + 1));
    uint32_t end = epilogue ? p - 1 : length;   /* mov sp,bp is still in the frame */
    addRow(v, scope, at, end, true, pushed, 0);
    if (!epilogue) {
        return true;
    }
    for (uint32_t i = 0; i <= pops; i++) {   /* pop bp, then each pop */
        addRow(v, scope, end + i, end + i + 1, false, pushed - (int32_t)(slot * i),
               i == 0 ? 0 : -1);
    }
    addRow(v, scope, length - retSize, length, false, 0, -1);
    return true;
}

/* ---- GCC's frames: the frame base and .debug_frame ------------------------------------ */

/* The location of a location list (at `at` in .debug_loc) over the most code: a function's
 * frame base in its body (GCC's lists change it in the prologue and the epilogue). */
static Location widestLocation(Dwarf &w, uint64_t at)
{
    Location   best = { Location::NONE, 0, 0, 0, false };
    uint64_t   widest = 0, selector = w.addressSize == 2 ? 0xFFFFu : 0xFFFFFFFFu;
    ByteReader r = { w.loc, w.locSize, (size_t)at, at >= w.locSize, w.big };
    while (!r.bad) {
        uint64_t low = r.value(w.addressSize), high = r.value(w.addressSize);
        if (low == 0 && high == 0) {
            break;
        }
        if (low == selector) {
            continue;   /* a new base address: the widths stay */
        }
        Attr e;
        memset(&e, 0, sizeof(e));
        e.length = r.u16();
        if (r.bad || r.at + e.length > r.size) {
            break;
        }
        e.isBlock = true;
        e.block = r.data + r.at;
        r.at += e.length;
        if (high > low && high - low > widest) {
            widest = high - low;
            best = evaluate(&e, w.addressSize, 0, w.big);
        }
    }
    return best;
}

static bool bodyCfa(Dwarf &w, uint64_t low, unsigned *reg, int64_t *offset);

/* A function's frame base: DW_AT_frame_base, an expression (Open Watcom's register; GCC's
 * CFA for the 68000, which over the body is the frame register plus an offset) or a location
 * list (DJGPP's GCC's: the frame register plus an offset over the body). */
static FrameBase frameBaseOf(Dwarf &w, int d)
{
    FrameBase   fb = { false, 0, 0, false };
    const Attr *a = w.attr(d, AT_FRAME_BASE);
    if (a == NULL) {
        return fb;
    }
    Location l = a->isBlock ? evaluate(a, w.addressSize, 0, w.big) : widestLocation(w, a->value);
    if (l.kind == Location::REGISTER || l.kind == Location::BASED) {
        fb.known = registerName(w, l.reg) != NULL;
        fb.reg = l.reg;
        fb.offset = l.kind == Location::BASED ? l.offset : 0;
        fb.deref = l.kind == Location::BASED && l.deref;
    } else if (l.kind == Location::CFA && bodyCfa(w, w.number(d, AT_LOW_PC, 0), &fb.reg,
                                                  &fb.offset)) {
        fb.known = registerName(w, fb.reg) != NULL;
    }
    return fb;
}

/* The entries of .debug_frame for functions (FDEs); CIEs are read when one names them. */
static void readFdes(Dwarf &w)
{
    ByteReader r = { w.frame, w.frameSize, 0, false, w.big };
    while (r.at + 8 <= r.size && !r.bad) {
        uint32_t length = r.u32();
        size_t   end = r.at + length;
        if (length == 0xFFFFFFFFu || end > r.size) {
            break;   /* 64-bit DWARF, or broken */
        }
        uint32_t cie = r.u32();
        if (cie != 0xFFFFFFFFu && length >= 4 + 2 * w.addressSize) {
            Fde f;
            f.cie = cie;
            f.low = r.value(w.addressSize);
            f.high = f.low + r.value(w.addressSize);
            f.program = r.at;
            f.end = end;
            core_array_append(&w.fdes, &f);
        }
        r.at = end;
    }
}

/* What a CIE says of the code it describes. */
struct Cie {
    uint64_t codeAlign;
    int64_t  dataAlign;
    unsigned returnColumn;
    size_t   program, end;   /* the initial instructions */
};

static bool readCie(Dwarf &w, size_t at, Cie *out)
{
    ByteReader r = { w.frame, w.frameSize, at, false, w.big };
    uint32_t   length = r.u32();
    size_t     end = r.at + length;
    if (end > r.size || r.u32() != 0xFFFFFFFFu) {
        return false;
    }
    unsigned version = r.u8();
    if (*r.string() != '\0') {
        return false;   /* an augmentation: not DWARF 2's plain CIE */
    }
    out->codeAlign = r.uleb();
    out->dataAlign = r.sleb();
    out->returnColumn = version == 1 ? r.u8() : (unsigned)r.uleb();
    out->program = r.at;
    out->end = end;
    return !r.bad;
}



/* A register's rule, for the return address and the frame register: still in the register,
 * saved at the CFA plus `offset`, saved at the frame register's own address (GCC's main: the
 * frame chain kept although the CFA is computed), or something else. */
struct CfiRule {
    enum Kind { SAME, SAVED, AT_FRAME, OTHER } kind;
    int64_t offset;
};

/* The CFA (the stack pointer before the call) and the rules, at a place in the code. */
struct CfiState {
    unsigned cfaRegister;
    int64_t  cfaOffset;
    bool     cfaComputed;   /* DW_CFA_def_cfa_expression */
    CfiRule  ret, frame;
};

/* The row of IDEUnwind for code where the state is `st`: the return address and the
 * caller's frame register from the stack pointer (the CFA is it plus an offset), from the
 * frame register (the CFA is it plus an offset, or the frame chain where the CFA is
 * computed); false where neither is known (the frame register's place in a stack being
 * realigned: the call stack looks for the return address then). */
static bool unwindRow(const DwarfCpu &cpu, const CfiState &st, unsigned slot, IDEUnwind *row)
{
    if (st.ret.kind != CfiRule::SAVED && !(st.cfaComputed && st.frame.kind == CfiRule::AT_FRAME)) {
        return false;
    }
    if (!st.cfaComputed && st.cfaRegister == cpu.stackColumn && st.frame.kind != CfiRule::OTHER &&
        st.frame.kind != CfiRule::AT_FRAME) {
        row->fromFrame = false;
        row->returnAt = (int32_t)(st.cfaOffset + st.ret.offset);
        row->callerAt = st.frame.kind == CfiRule::SAVED
                            ? (int32_t)(st.cfaOffset + st.frame.offset) : -1;
        return true;
    }
    if (!st.cfaComputed && st.cfaRegister == cpu.frameColumn && st.frame.kind == CfiRule::SAVED) {
        row->fromFrame = true;
        row->returnAt = (int32_t)(st.cfaOffset + st.ret.offset);
        row->callerAt = (int32_t)(st.cfaOffset + st.frame.offset);
        return true;
    }
    if (st.cfaComputed && st.frame.kind == CfiRule::AT_FRAME) {
        row->fromFrame = true;   /* push ebp after the return address: the frame chain */
        row->returnAt = (int32_t)slot;
        row->callerAt = 0;
        return true;
    }
    return false;
}

/* Runs the call frame instructions [r.at, end) from `st`, adding a row over each stretch of
 * code of the function `scope` (from its start `low`) up to `high`; *loc is where the
 * instructions stand (advanced by them). `initial` is the state after the CIE's (the rules
 * DW_CFA_restore goes back to). */
static void runCfi(Dwarf &w, IDEVariables *v, int scope, const Cie &cie, ByteReader &r,
                   size_t end, CfiState *st, const CfiState &initial, uint32_t low,
                   uint32_t *loc)
{
    CfiState saved[8];
    unsigned depth = 0;
    unsigned slot = v != NULL ? v->scope(scope).slot : 0;
    r.size = end < r.size ? end : r.size;
    while (r.at < r.size && !r.bad) {
        unsigned op = r.u8(), reg = 0;
        uint64_t advance = 0;
        bool     hasRule = false;
        CfiRule  rule = { CfiRule::OTHER, 0 };
        switch (op >> 6) {
        case 1: advance = (op & 0x3F) * cie.codeAlign; break;
        case 2:
            reg = op & 0x3F, hasRule = true;
            rule.kind = CfiRule::SAVED, rule.offset = (int64_t)r.uleb() * cie.dataAlign;
            break;
        case 3:
            reg = op & 0x3F, hasRule = true;
            rule = reg == cie.returnColumn ? initial.ret : initial.frame;
            break;
        default:
            switch (op) {
            case 0x00: break;                                        /* nop */
            case 0x01: advance = r.value(w.addressSize) - *loc; break;   /* set_loc */
            case 0x02: advance = r.u8() * cie.codeAlign; break;
            case 0x03: advance = r.u16() * cie.codeAlign; break;
            case 0x04: advance = r.u32() * cie.codeAlign; break;
            case 0x05:                                               /* offset_extended */
            case 0x11:                                               /* offset_extended_sf */
            case 0x2F:                                               /* GNU negative offset */
                reg = (unsigned)r.uleb(), hasRule = true;
                rule.kind = CfiRule::SAVED;
                rule.offset = op == 0x05   ? (int64_t)r.uleb() * cie.dataAlign
                              : op == 0x11 ? r.sleb() * cie.dataAlign
                                           : -(int64_t)r.uleb() * cie.dataAlign;
                break;
            case 0x06:                                               /* restore_extended */
                reg = (unsigned)r.uleb(), hasRule = true;
                rule = reg == cie.returnColumn ? initial.ret : initial.frame;
                break;
            case 0x07:                                               /* undefined */
            case 0x09:                                               /* register */
                reg = (unsigned)r.uleb(), hasRule = true;
                if (op == 0x09) {
                    r.uleb();
                }
                break;
            case 0x08:                                               /* same_value */
                reg = (unsigned)r.uleb(), hasRule = true;
                rule.kind = CfiRule::SAME;
                break;
            case 0x0A:                                               /* remember_state */
                if (depth < CORE_ARRAY_COUNT(saved)) {
                    saved[depth++] = *st;
                }
                break;
            case 0x0B:                                               /* restore_state */
                if (depth > 0) {
                    *st = saved[--depth];
                }
                break;
            case 0x0C:                                               /* def_cfa */
            case 0x12:                                               /* def_cfa_sf */
                st->cfaRegister = (unsigned)r.uleb();
                st->cfaOffset = op == 0x0C ? (int64_t)r.uleb() : r.sleb() * cie.dataAlign;
                st->cfaComputed = false;
                break;
            case 0x0D: st->cfaRegister = (unsigned)r.uleb(); st->cfaComputed = false; break;
            case 0x0E: st->cfaOffset = (int64_t)r.uleb(); break;
            case 0x13: st->cfaOffset = r.sleb() * cie.dataAlign; break;
            case 0x0F: {                                             /* def_cfa_expression */
                uint64_t n = r.uleb();
                r.at += (size_t)n;
                st->cfaComputed = true;
                break;
            }
            case 0x10:                                               /* expression */
            case 0x14: case 0x15: case 0x16: {                       /* val_* */
                reg = (unsigned)r.uleb(), hasRule = true;
                if (op == 0x14) {
                    r.uleb();
                } else if (op == 0x15) {
                    r.sleb();
                } else {
                    uint64_t n = r.uleb();
                    /* DW_OP_breg5 0: saved where the frame register points */
                    if (op == 0x10 && reg == w.cpu->frameColumn && n == 2 &&
                        r.at + 2 <= r.size && r.data[r.at] == 0x70 + w.cpu->frameColumn &&
                        r.data[r.at + 1] == 0) {
                        rule.kind = CfiRule::AT_FRAME;
                    }
                    r.at += (size_t)n;
                }
                break;
            }
            case 0x2E: r.uleb(); break;                              /* GNU_args_size */
            default: r.at = r.size; break;                           /* unknown: stop */
            }
            break;
        }
        if (hasRule && reg == cie.returnColumn) {
            st->ret = rule;
        } else if (hasRule && reg == w.cpu->frameColumn) {
            st->frame = rule;
        }
        if (advance > 0) {
            IDEUnwind row;
            if (v != NULL && unwindRow(*w.cpu, *st, slot, &row)) {
                row.low = *loc - low;
                row.high = (uint32_t)(*loc + advance) - low;
                v->addUnwind(scope, row);
            }
            *loc += (uint32_t)advance;
        }
    }
}

/* The FDE of the function at `low` and its CIE; NULL without one. */
static const Fde *fdeAt(Dwarf &w, uint64_t low, Cie *cie)
{
    for (size_t i = 0; i < w.fdes.count; i++) {
        const Fde *fde = CORE_ARRAY_AT(&w.fdes, Fde, i);
        if (fde->low == low && readCie(w, fde->cie, cie)) {
            return fde;
        }
    }
    return NULL;
}

/* Runs `fde`'s instructions after its CIE's: rows of IDEUnwind for the function `scope` when
 * `v` is given; *st the state at their end (the function's body: GCC writes nothing for an
 * epilogue that keeps the frame register's CFA), *loc where they stand. */
static void runFde(Dwarf &w, const Fde &fde, const Cie &cie, IDEVariables *v, int scope,
                   CfiState *st, uint32_t *loc)
{
    CfiState   initial;
    ByteReader r = { w.frame, w.frameSize, cie.program, false, w.big };
    *loc = fde.low;
    memset(st, 0, sizeof(*st));
    st->ret.kind = CfiRule::OTHER;
    st->frame.kind = CfiRule::SAME;
    runCfi(w, NULL, scope, cie, r, cie.end, st, *st, fde.low, loc);
    initial = *st;
    r.size = w.frameSize;
    r.at = fde.program;
    runCfi(w, v, scope, cie, r, fde.end, st, initial, fde.low, loc);
}

/* The CFA over the body of the function at `low`: a register plus an offset. */
static bool bodyCfa(Dwarf &w, uint64_t low, unsigned *reg, int64_t *offset)
{
    Cie        cie;
    CfiState   st;
    uint32_t   loc;
    const Fde *fde = fdeAt(w, low, &cie);
    if (fde == NULL) {
        return false;
    }
    runFde(w, *fde, cie, NULL, -1, &st, &loc);
    *reg = st.cfaRegister;
    *offset = st.cfaOffset;
    return !st.cfaComputed;
}

/* The unwinding of the function `scope` from its FDE in .debug_frame: a row over each stretch
 * of its code where the CFA and the rules are known. False without an FDE. */
static bool unwindCfi(Dwarf &w, IDEVariables &v, int scope)
{
    Cie        cie;
    CfiState   st;
    uint32_t   loc;
    const Fde *fde = fdeAt(w, v.scope(scope).low.offset, &cie);
    if (fde == NULL) {
        return false;
    }
    runFde(w, *fde, cie, &v, scope, &st, &loc);
    if (loc < fde->high) {
        IDEUnwind row;
        if (unwindRow(*w.cpu, st, v.scope(scope).slot, &row)) {
            row.low = loc - fde->low;
            row.high = fde->high - fde->low;
            v.addUnwind(scope, row);
        }
    }
    return true;
}

/* ---- Scopes -------------------------------------------------------------------------------- */

/* A scope (a function or a block) and its variables, then the blocks inside it; `frame` is
 * its function's frame base (found here for a function). */
static void makeScope(Dwarf &w, IDEVariables &v, int d, int parent, FrameBase frame,
                      const CodeImage *code, int *voidType)
{
    RdpAddress low;
    memset(&low, 0, sizeof(low));
    const Attr *lowPc = w.attr(d, AT_LOW_PC), *highPc = w.attr(d, AT_HIGH_PC);
    if (lowPc == NULL || highPc == NULL) {
        return;   /* a declaration, or a block without code */
    }
    int function = parent < 0 ? -1 : v.functionOf(parent);
    low.segment = parent < 0 ? segmentOf(w, d) : v.scope(function).low.segment;
    low.offset = lowPc->value;
    const char *name = v.keep(w.name(d), strlen(w.name(d)));
    int         scope = v.addScope(name, low, highPc->value, parent);
    if (parent < 0) {
        IDEScope &s = v.editScope(scope);
        frame = frameBaseOf(w, d);
        s.slot = w.addressSize;
        s.farReturn = w.number(d, AT_ADDRESS_CLASS, 0) == ADDR_FAR16 ||
                      w.number(d, AT_ADDRESS_CLASS, 0) == ADDR_FAR32;
        s.ready = (uint32_t)w.number(d, AT_START_SCOPE, 0);
        if (frame.known) {
            s.frameRegister = registerName(w, frame.reg);
            s.frameSegment = w.cpu->frameSegment;
        }
    }
    for (int c = w.die(d).firstChild; c >= 0; c = w.die(c).next) {
        IDEVariable var;
        unsigned    tag = w.die(c).tag;
        if ((tag == TAG_VARIABLE || tag == TAG_FORMAL_PARAMETER) &&
            makeVariable(w, v, c, voidType, &frame, &var)) {
            if (var.where == IDE_IN_MEMORY) {   /* a static: in the function's segment of data */
                var.at.space = 0;
            }
            v.addLocal(var);
        }
    }
    if (parent < 0 && !w.watcom) {
        unwindCfi(w, v, scope);
    } else if (parent < 0 && v.scope(scope).frameRegister != NULL &&
               !unwindFrame(v, scope, *code)) {
        /* code of another shape: the frame from where DWARF says it is ready */
        Location ret = evaluate(w.attr(d, AT_RETURN_ADDR), w.addressSize, 0, w.big);
        const IDEScope &f = v.scope(scope);
        if (ret.kind == Location::FRAME) {
            addRow(v, scope, f.ready, (uint32_t)(f.high - f.low.offset), true,
                   (int32_t)ret.offset, 0);
        }
    }
    for (int c = w.die(d).firstChild; c >= 0; c = w.die(c).next) {
        if (w.die(c).tag == TAG_LEXICAL_BLOCK) {
            makeScope(w, v, c, scope, frame, code, voidType);
        }
    }
}

/* The unit's source (DW_AT_name, under DW_AT_comp_dir when relative), kept in `v`; NULL when
 * the unit names none. */
static const char *unitSource(Dwarf &w, IDEVariables &v)
{
    for (int d = 0; d < (int)w.dies.count; d++) {
        if (w.die(d).tag != TAG_COMPILE_UNIT || w.name(d)[0] == '\0') {
            continue;
        }
        const Attr *dir = w.attr(d, AT_COMP_DIR);
        CoreStrBuf  path;
        core_strbuf_init(&path);
        if (!absolute(w.name(d)) && dir != NULL && dir->text != NULL) {
            core_strbuf_append_cstr(&path, dir->text);
        }
        core_path_append(&path, core_str_from_cstr(w.name(d)));
        core_path_normalize(&path);
        const char *kept = v.keep(path.data, path.len);
        core_strbuf_fini(&path);
        return kept;
    }
    return NULL;
}

/* The unit's types, globals and functions. */
static void readUnit(Dwarf &w, IDEVariables &v, const CodeImage *code)
{
    int         voidType = -1;
    FrameBase   none = { false, 0, 0, false };
    const char *source = unitSource(w, v);
    makeTypes(w, v);
    linkTypes(w, v, &voidType);
    for (int d = 0; d < (int)w.dies.count; d++) {
        finishType(w, v, d, 0);
    }
    for (int d = 0; d < (int)w.dies.count; d++) {
        Die &e = w.die(d);
        bool top = e.parent < 0 || w.die(e.parent).tag == TAG_COMPILE_UNIT;
        IDEVariable var;
        if (!top) {
            continue;
        }
        if (e.tag == TAG_VARIABLE && makeVariable(w, v, d, &voidType, NULL, &var)) {
            if (var.where == IDE_IN_MEMORY) {
                var.source = source;
                v.addGlobal(var);
            }
        } else if (e.tag == TAG_SUBPROGRAM) {
            makeScope(w, v, d, -1, none, code, &voidType);
        }
    }
}

static bool readInfo(IDESymbols &s, const DwarfInput &in, UIString *why)
{
    Dwarf w;
    bool  ok = true;
    memset(&w, 0, sizeof(w));
    if (in.info == NULL) {
        return true;   /* lines only (-d1) */
    }
    if (in.abbrev == NULL) {
        why->set("the program's debugging information has no abbreviations");
        return false;
    }
    w.info = in.info, w.infoSize = in.infoSize;
    w.abbrev = in.abbrev, w.abbrevSize = in.abbrevSize;
    w.str = in.str, w.strSize = in.strSize;
    w.loc = in.loc, w.locSize = in.locSize;
    w.frame = in.frame, w.frameSize = in.frameSize;
    w.watcom = in.watcom;
    w.big = in.big;
    w.cpu = in.cpu;
    core_array_init(&w.abbrevs, sizeof(Abbrev));
    core_array_init(&w.specs, sizeof(AttrSpec));
    core_array_init(&w.dies, sizeof(Die));
    core_array_init(&w.attrs, sizeof(Attr));
    core_array_init(&w.fdes, sizeof(Fde));
    s.variables().setLanguage(IDE_LANGUAGE_C);
    s.variables().setBigEndian(w.big);
    ByteReader r = { w.info, w.infoSize, 0, false, w.big };
    while (r.at + 11 <= r.size) {
        size_t   unit = r.at;
        uint32_t unitLength = r.u32();
        size_t   end = r.at + unitLength;
        unsigned version = r.u16();
        uint32_t abbrevAt = r.u32();
        w.addressSize = r.u8();
        if (end > r.size) {
            ok = false;
            break;
        }
        if (w.fdes.count == 0 && w.frame != NULL) {
            readFdes(w);   /* (its addresses are as wide as the units') */
        }
        /* a unit this reader cannot read (the libraries' own) is left out; the others stay */
        if (version >= 2 && version <= 3 && (w.addressSize == 2 || w.addressSize == 4) &&
            readAbbrevs(w, abbrevAt) && readDies(w, r, unit, end)) {
            readUnit(w, s.variables(), in.code);
        }
        r.at = end;
    }
    if (!ok) {
        why->set("broken debugging information");
    }
    core_array_fini(&w.abbrevs);
    core_array_fini(&w.specs);
    core_array_fini(&w.dies);
    core_array_fini(&w.attrs);
    core_array_fini(&w.fdes);
    return ok;
}

/* ---- The reader -------------------------------------------------------------------------- */

/* Where each function's body starts: where its rows first name a line other than its first
 * (the first holds the prologue, which also stores the parameters; an empty one, GCC's brace
 * of a function without a prologue, ends at once), as debuggers place it; DW_AT_start_scope
 * without one. `rows` are the line programs' rows as they came. */
static void findBodies(IDESymbols &s, const CoreArray &rows)
{
    IDEVariables &v = s.variables();
    for (int f = 0; f < v.scopeCount(); f++) {
        IDEScope &fn = v.editScope(f);
        bool      first = true;
        int       opening = 0;
        if (fn.parent >= 0) {
            continue;
        }
        for (size_t i = 0; i < rows.count; i++) {
            const LineRow *r = CORE_ARRAY_AT(&rows, const LineRow, i);
            if (r->segment != fn.low.segment || r->address < fn.low.offset ||
                r->address >= fn.high) {
                continue;
            }
            if (first) {
                first = false;
                opening = r->line;
            } else if (r->line != opening) {
                fn.ready = (uint32_t)(r->address - fn.low.offset);
                break;
            }
        }
    }
}

/* Each unit's directory (DW_AT_comp_dir) by the offset of its line program (DW_AT_stmt_list),
 * read from the units' first entries. */
struct UnitDir {
    uint64_t    lines;
    const char *dir;
};

enum { AT_STMT_LIST = 0x10 };

static void unitDirs(const DwarfInput &in, CoreArray *out)
{
    Dwarf w;
    memset(&w, 0, sizeof(w));
    if (in.info == NULL || in.abbrev == NULL) {
        return;
    }
    w.info = in.info, w.infoSize = in.infoSize;
    w.abbrev = in.abbrev, w.abbrevSize = in.abbrevSize;
    w.str = in.str, w.strSize = in.strSize;
    w.big = in.big;
    core_array_init(&w.abbrevs, sizeof(Abbrev));
    core_array_init(&w.specs, sizeof(AttrSpec));
    ByteReader r = { w.info, w.infoSize, 0, false, w.big };
    while (r.at + 11 <= r.size && !r.bad) {
        size_t   unit = r.at;
        size_t   end = r.at + 4 + r.u32();
        unsigned version = r.u16();
        uint32_t abbrevAt = r.u32();
        w.addressSize = r.u8();
        const Abbrev *a = NULL;
        if (end > r.size) {
            break;
        }
        if (version >= 2 && version <= 3 && readAbbrevs(w, abbrevAt)) {
            a = findAbbrev(w, r.uleb());
        }
        UnitDir u = { (uint64_t)-1, NULL };
        for (unsigned i = 0; a != NULL && i < a->specs && !r.bad; i++) {
            const AttrSpec *spec = CORE_ARRAY_AT(&w.specs, AttrSpec, a->firstSpec + i);
            Attr value;
            if (!readValue(w, r, spec->form, unit, &value)) {
                break;
            }
            if (spec->name == AT_STMT_LIST) {
                u.lines = value.value;
            } else if (spec->name == AT_COMP_DIR && value.text != NULL) {
                u.dir = value.text;
            }
        }
        if (u.dir != NULL && u.lines != (uint64_t)-1) {
            core_array_append(out, &u);
        }
        r.bad = false;
        r.at = end;
    }
    core_array_fini(&w.abbrevs);
    core_array_fini(&w.specs);
}

/* The lines, then the types and variables, of what `in` holds. */
static bool readDwarf(IDESymbols &s, const DwarfInput &in, UIString *why)
{
    if (in.line == NULL) {
        why->set("the program's debugging information has no lines");
        return false;
    }
    ByteReader r = { in.line, in.lineSize, 0, false, in.big };
    CoreArray  rows, dirs;
    bool       ok = true;
    core_array_init(&rows, sizeof(LineRow));
    core_array_init(&dirs, sizeof(UnitDir));
    unitDirs(in, &dirs);
    while (r.at < r.size && ok) {
        const char *compDir = NULL;
        for (size_t i = 0; i < dirs.count; i++) {
            if (CORE_ARRAY_AT(&dirs, UnitDir, i)->lines == r.at) {
                compDir = CORE_ARRAY_AT(&dirs, UnitDir, i)->dir;
            }
        }
        if (!lineProgram(s, r, in.watcom, &rows, compDir)) {
            why->set("broken line information");
            ok = false;
        }
    }
    ok = ok && readInfo(s, in, why);
    if (ok) {
        findBodies(s, rows);
    }
    core_array_fini(&rows);
    core_array_fini(&dirs);
    return ok;
}

/* Section `name` of the ELF image `e` into *data and *size (NULL, 0 without it). */
static void elfInput(const IDEElfImage &e, const char *name, const uint8_t **data,
                     size_t *length)
{
    IDEElfSection section;
    *data = NULL;
    *length = 0;
    if (ideElfFind(e, name, &section)) {
        *data = e.data + section.offset;
        *length = section.size;
    }
}

/* The DWARF sections of the ELF image `e`. */
static void elfInputs(const IDEElfImage &e, DwarfInput *in)
{
    elfInput(e, ".debug_line", &in->line, &in->lineSize);
    elfInput(e, ".debug_info", &in->info, &in->infoSize);
    elfInput(e, ".debug_abbrev", &in->abbrev, &in->abbrevSize);
    elfInput(e, ".debug_str", &in->str, &in->strSize);
    elfInput(e, ".debug_loc", &in->loc, &in->locSize);
    elfInput(e, ".debug_frame", &in->frame, &in->frameSize);
    in->big = e.big;
}

bool ideReadWatcomDwarf(IDESymbols &s, const uint8_t *data, size_t size, UIString *why)
{
    ByteReader r;
    uint32_t   debugSize;
    DwarfInput in;
    if (size < 16 || memcmp(data + size - 16, "TIS", 4) != 0) {
        why->set("the program has no DWARF information (build with -d2 -hd)");
        return false;
    }
    r.data = data;
    r.size = size;
    r.at = size - 4;
    r.bad = false;
    r.big = false;
    debugSize = r.u32();
    if (debugSize > size) {
        why->set("broken debugging information");
        return false;
    }
    IDEElfImage elf;
    CodeImage   code = codeImage(data, size - debugSize);
    memset(&in, 0, sizeof(in));
    if (ideElfOpen(data + size - debugSize, debugSize, &elf, why)) {
        elfInputs(elf, &in);
        in.loc = in.frame = NULL;          /* Open Watcom writes neither */
        in.locSize = in.frameSize = 0;
    }
    in.watcom = true;
    in.cpu = &X86;
    in.code = &code;
    return readDwarf(s, in, why);
}

/* Section `name` of the COFF image `c` into *data and *size (NULL, 0 without it). */
static void coffInput(const IDECoffImage &c, const char *name, const uint8_t **data,
                      size_t *length)
{
    IDECoffSection section;
    *data = NULL;
    *length = 0;
    if (ideCoffFind(c, name, &section) && section.offset != 0) {
        *data = c.data + section.offset;
        *length = section.size;
    }
}

bool ideReadDjgppDwarf(IDESymbols &s, const uint8_t *data, size_t size, UIString *why)
{
    IDECoffImage c;
    DwarfInput   in;
    if (!ideCoffOpen(data, size, &c, why)) {
        return false;
    }
    memset(&in, 0, sizeof(in));
    coffInput(c, ".debug_line", &in.line, &in.lineSize);
    coffInput(c, ".debug_info", &in.info, &in.infoSize);
    coffInput(c, ".debug_abbrev", &in.abbrev, &in.abbrevSize);
    coffInput(c, ".debug_str", &in.str, &in.strSize);
    coffInput(c, ".debug_loc", &in.loc, &in.locSize);
    coffInput(c, ".debug_frame", &in.frame, &in.frameSize);
    in.cpu = &X86;
    if (in.line == NULL) {
        why->set("the program has no DWARF information (build with -g)");
        return false;
    }
    return readDwarf(s, in, why);
}

bool ideReadElfDwarf(IDESymbols &s, const uint8_t *data, size_t size, UIString *why)
{
    IDEElfImage elf;
    DwarfInput  in;
    if (!ideElfOpen(data, size, &elf, why)) {
        return false;
    }
    memset(&in, 0, sizeof(in));
    elfInputs(elf, &in);
    for (size_t i = 0; i < CORE_ARRAY_COUNT(CPUS); i++) {
        if (CPUS[i].elfMachine == elf.machine) {
            in.cpu = &CPUS[i];
        }
    }
    if (in.cpu == NULL) {
        why->set("the program is for a processor the debugger does not know");
        return false;
    }
    if (in.line == NULL) {
        why->set("the program has no DWARF information (build with -g)");
        return false;
    }
    return readDwarf(s, in, why);
}
