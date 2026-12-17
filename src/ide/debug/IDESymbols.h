/*
 * ide/debug/IDESymbols.h - The symbols of a program, for the debugger
 * (08 §4): names and addresses, read from what the toolchain wrote.
 *
 * Symbol files are read by readers chosen by the toolchain profile's
 * format (IDEToolchain::symbolFormat):
 *   "watcom-map"    Open Watcom's linker map (-fm): names;
 *   "z51-debug"     z51c --debug's JSON: functions and globals as names,
 *                   the line table (the CPU's addresses as they are; a
 *                   bank { }'s in the target's banks, D-110),
 *                   the types and variables (IDEVariables);
 *   "nasm-map"      NASM's map of a whole program (-f bin, [map all]): names,
 *                   its sections' starts and its source (IDENasm.h);
 *   "nasm-listing"  NASM's listing (-l): source lines, through the map's
 *                   sections, its %include files and its macros (read after
 *                   the map);
 *   "watcom-dwarf"  the DWARF 2 that Open Watcom appends to the program
 *                   (-d2 -hd, IDEDwarf.h): source lines, with its own
 *                   opcode for segments; the types, globals, functions,
 *                   blocks and their variables, and how each function's
 *                   frame is unwound (IDEVariables). (Not CodeView: Open
 *                   Watcom for Linux has no cvpack, which wcl runs for it.)
 *   "coff-symbols"  a COFF program's symbol table (DJGPP's, IDECoff.h):
 *                   names;
 *   "sjasmplus-sld" SjASMPlus's SLD file (--sld, IDESld.h): source lines
 *                   and labels;
 *   "djgpp-dwarf"   the DWARF 2 of DJGPP's GCC in the same program (-g,
 *                   IDEDwarf.h): source lines, types, variables, and how
 *                   each frame is unwound (.debug_frame).
 *   "z88dk-map"     z88dk's map (zcc -m -debug, IDEZ88dk.h): names, the C
 *                   lines, the places of z80asm's labelled lines;
 *   "z80asm-listing" a listing of z80asm (-l, IDEZ88dk.h), read after the
 *                   map: every assembler line;
 *   "cc65-debug"    ld65's debug file (--dbgfile, IDECc65.h): names, the C
 *                   lines and the assembler lines;
 *   "asm6f-listing" asm6f's listing (-l, IDEAsm6f.h), with its step's
 *                   source: lines and labels;
 *   "mads-labels"   MADS's label table (-t, IDEMads.h): names;
 *   "mads-listing"  MADS's listing (-l, IDEMads.h), with its step's source:
 *                   lines;
 *   "wla-symbols"   wlalink's WLA symbol file (-S, IDEWla.h): names;
 *   "wla-listing"   wlalink's listing of an object (-g, IDEWla.h): its
 *                   assembler lines (PVSnesLib's C: those of 816-tcc's).
 * A program's symbols may come from several of them: load() adds.
 * Addresses count from the start of the program's image; once the
 * emulator says where the program was loaded (a MODULE event),
 * relocate() makes them the addresses the program runs at.
 *
 * Source lines: each entry is a line of a file and the code from its
 * address to the next entry's (a line may have several: loops). Files are
 * named as the compiler wrote them (Open Watcom: the source's full path);
 * a relative name is taken from the directory setRelativeTo() gives (where
 * the tool ran), when one is given.
 *
 * Trampolines: code a call goes through to reach a function (z51's far
 * entries, which page the function's bank in and back): a step into goes on
 * through them to the function, a step out on out of them (GDB's stepping
 * through trampolines).
 *
 * Addresses are the debug protocol's (space, segment, offset); a symbol is
 * found by an address in the same space and segment. Banked code (D-110):
 * a reader that knows the bank or page its code was made for puts it in the
 * target's space of banked code (bankSpace: "bank", a cartridge's "rom");
 * the CPU's addresses are then looked up there too, through the bank shown
 * at them (IDEBankMap), when the symbols have something in that page.
 *
 * Limits: one program (module).
 * Ownership: owns its symbols. Thread-safety: UI thread only.
 */
#ifndef IDE_DEBUG_SYMBOLS_H
#define IDE_DEBUG_SYMBOLS_H

#include "core/array.h"
#include "ide/debug/IDEVariables.h"
#include "rdp/rdp.h"
#include "ui/UIString.h"
#include "ui/UIStringList.h"

struct IDESymbol {
    UIString   name;
    RdpAddress at;
    uint32_t   order;   /* added as the order'th: of names at one address, the first given */
};

struct IDETrampoline {
    RdpAddress at;
    uint64_t   end;    /* its code is [at.offset, end) */
    RdpAddress to;     /* the function it leads to */
};

struct IDESourceLine {
    int        file;   /* IDESymbols::file */
    int        line;   /* from 1 */
    RdpAddress at;
    uint64_t   end;    /* the code is [at.offset, end) */
};

/* A target's space of banked code as a reader's pages go in it (IDESymbols::bankSpace). */
struct IDEBankSpace {
    int      space;        /* -1: the target has none (the CPU's addresses kept) */
    unsigned pageBits;     /* the reader's pages: 2^pageBits bytes */
    unsigned offsetBits;   /* the space's segments' offsets (0: it has no segments) */

    /* Byte `address` (the CPU's: its low pageBits bits) of page `page`: in the space (the
     * pages one after the other), or `address` as it is without the space. */
    RdpAddress place(uint32_t page, uint64_t address) const;
};

/* Where the CPU's address `cpu` is in space `space` (the bank shown there): false when no
 * byte of that space is there (the session asks the target: TRANSLATE). */
class IDEBankMap {
public:
    virtual ~IDEBankMap();
    virtual bool bankOf(const RdpAddress &cpu, unsigned space, RdpAddress *out) const = 0;
};

class IDESymbols {
public:
    IDESymbols();
    ~IDESymbols();

    void clear();
    /* Whether a reader reads `format` (the catalog's profiles name them: "watcom-map"). */
    static bool knows(const char *format);
    /* Adds what `path` holds, read with the reader of `format`; false
     * (with why) if it cannot. Addresses are relative to the image until
     * relocate(). */
    bool load(const char *path, const char *format, UIString *why);
    /* The same from bytes in memory. */
    bool loadBytes(const void *data, size_t length, const char *format, UIString *why);
    /* Where the files named relatively in what is loaded next are ("": as they are). */
    void setRelativeTo(const char *dir) { _relativeTo.set(dir != NULL ? dir : ""); }
    /* The target the symbols are of, and how its banks are shown (both kept; NULL: none):
     * set before load(). */
    void setTarget(const RdpDescription *description, const IDEBankMap *map);
    const RdpDescription *target() const { return _description; }
    /* The target's space `name` of banked code for pages of 2^pageBits bytes: one the CPU
     * sees through windows (RdpSpace.window_bits) no bigger than they are (for readers). */
    IDEBankSpace bankSpace(const char *name, unsigned pageBits) const;
    /* Its space of banked code by its platform, the banks a cartridge's ROM (`rom`) or RAM:
     * the Spectrum's and the CPC's "bank" (RAM only), the MSX's "rom" or "ram" (the MSX2's
     * mapper), the Master System's "rom" (ROM only); as bankSpace. */
    IDEBankSpace codeBankSpace(unsigned pageBits, bool rom) const;
    /* `cpu` as the symbols' addresses have it: in their space of banked code when the page
     * shown there is one they have something in, else as it is (code outside the banks).
     * Lookups (nearest, describe, lineAt) take the CPU's addresses so. */
    RdpAddress own(const RdpAddress &cpu) const;
    /* Whether `a` (a breakpoint's, a line's) is the code the CPU runs at `cpu`. */
    bool       isAt(const RdpAddress &a, const RdpAddress &cpu) const
    {
        return rdp_address_same(a, cpu) || rdp_address_same(a, own(cpu));
    }
    /* The image starts at `base`: every address moves by it. */
    void relocate(const RdpAddress &base);
    /* The addresses move as `rows` say (an extender's objects); those no row holds stay. */
    void relocate(const IDERelocation *rows, unsigned count);

    int              count() const { return (int)_symbols.count; }
    const IDESymbol &at(int index) const;
    /* By name (with its case, but where a reader said its names have none), or NULL. */
    const IDESymbol *find(const char *name) const;
    /* "main_" or "main_+12h" (as describe() writes it) as an address; false if no symbol is
     * named so. */
    bool             resolve(const char *text, RdpAddress *out) const;
    /* The last symbol at or before `a` in its space and segment (of several at one address,
     * the first given), or NULL; *distance gets how far `a` is past it. */
    const IDESymbol *nearest(const RdpAddress &a, uint64_t *distance) const;
    /* "main_" or "main_+12h" for `a`; empty when no symbol is `within`
     * bytes before it. */
    void             describe(const RdpAddress &a, UIString *out,
                              uint64_t within = 0xFFFF) const;

    /* ---- Source lines ---- */
    int             fileCount() const { return _files.count(); }
    /* The file of the lines that is the source `path` (by its name when the compiler wrote
     * another path for it), or -1. */
    int             fileOf(const char *path) const;
    const UIString &file(int index) const { return _files.at(index); }
    int             lineCount() const { return (int)_lines.count; }
    const IDESourceLine &lineEntry(int index) const;
    /* The line whose code holds `a`, or NULL. */
    const IDESourceLine *lineAt(const RdpAddress &a) const;
    /* The ranges of code of line `line` of `file` (up to `max`); how many. */
    unsigned rangesOf(int file, int line, RdpRange *out, unsigned max) const;
    /* Where line `line` of `file` starts, or the first line after it with
     * code (*actual gets it); false when none follows. */
    bool     addressOf(int file, int line, RdpAddress *out, int *actual) const;

    /* ---- Sections (a map's): where each starts, and the program's source; other named
     * places a later reader puts its lines at (z80asm's labelled lines) ---- */
    void        addSection(const char *name, const RdpAddress &start);
    /* Where section `name` starts; false if the map has none of that name. */
    bool        sectionStart(const char *name, RdpAddress *out) const;
    void        setMainSource(const char *path) { _mainSource.set(path); }
    const char *mainSource() const { return _mainSource.cStr(); }
    /* Files of the lines named as objects ("w.obj": the linker names an assembler's lines by
     * its object), or by a source's name alone ("main.c": SDCC's), become the sources they
     * were built from. */
    void        nameSources(const UIStringList &objects, const UIStringList &sources);
    /* Files under `prefixes[k]` ("/ride51-tools/allegro": where a tool RIDE51 builds was
     * built, as its debugging information names it) are under `roots[k]` (where it is
     * installed). */
    void        mapSources(const UIStringList &prefixes, const UIStringList &roots);

    /* The trampoline whose code holds the CPU's `cpu`, or NULL. */
    const IDETrampoline *trampolineAt(const RdpAddress &cpu) const;

    /* ---- Types and variables ---- */
    const IDEVariables &variables() const { return _variables; }

    /* For readers. */
    IDEVariables &variables() { return _variables; }
    void add(const char *name, size_t length, const RdpAddress &at);
    int  addFile(const char *name, size_t length);
    void addLine(int file, int line, const RdpAddress &at, uint64_t end);
    void addTrampoline(const IDETrampoline &t);
    /* The names are the same in any case (MADS's: "MAIN" is main). */
    void setCaseless() { _caseless = true; }

private:
    CoreArray    _symbols;   /* IDESymbol *, in the order of their addresses */
    CoreArray    _lines;     /* IDESourceLine, in the order of their addresses */
    UIStringList _files;
    UIStringList _sectionNames;
    CoreArray    _sectionStarts;   /* RdpAddress */
    CoreArray    _trampolines;     /* IDETrampoline */
    UIString     _mainSource;
    UIString     _relativeTo;
    IDEVariables _variables;
    const RdpDescription *_description;
    const IDEBankMap     *_banks;
    int                   _bankedSpace;   /* the space of banked code used, or -1 */
    bool                  _caseless;      /* setCaseless */
    CoreArray             _bankedPages;   /* uint8_t by pageOf: 1 when it has symbols */

    /* A page of the space of banked code: its segment, or its window without segments. */
    uint32_t pageOf(const RdpAddress &at) const;
    void     noteSpace(const RdpAddress &at);

    void sort();

    IDESymbols(const IDESymbols &);
    IDESymbols &operator=(const IDESymbols &);
};

#endif /* IDE_DEBUG_SYMBOLS_H */
