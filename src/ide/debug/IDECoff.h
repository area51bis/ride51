/*
 * ide/debug/IDECoff.h - DJGPP's programs, for the debugger (08 §5): the
 * COFF-GO32 executable its linker makes (an MZ stub, the go32 loader,
 * then a COFF image; or the COFF image alone).
 *
 * From it the debugger reads: its sections (where the linker placed each,
 * its bytes, whether it is code), the entry point, and the symbol table,
 * which is the "coff-symbols" reader of IDESymbols: the program's
 * functions and data by their C names (the leading underscore COFF adds
 * taken away, as debuggers show them), at the addresses the program is
 * linked at. DJGPP's DWARF is in sections of the same image (IDEDwarf.h).
 *
 * The stub loads the whole image into one block of DPMI memory, its
 * selectors starting where the block does, so a program's addresses are
 * those the linker gave it, offsets from those selectors (IDEExtender).
 *
 * Limits: i386 COFF only (magic 14Ch); auxiliary entries are skipped.
 * Ownership: IDECoffImage points into the caller's bytes.
 * Thread-safety: none needed (no state).
 */
#ifndef IDE_DEBUG_COFF_H
#define IDE_DEBUG_COFF_H

#include "ide/debug/IDESymbols.h"

enum { IDE_COFF_TEXT = 0x20, IDE_COFF_DATA = 0x40, IDE_COFF_BSS = 0x80 };

struct IDECoffSection {
    char     name[64];
    uint32_t address;   /* where the linker placed it */
    uint32_t size;
    size_t   offset;    /* of its bytes in the file; 0: none (.bss) */
    uint32_t flags;     /* IDE_COFF_* */
};

struct IDECoffImage {
    const uint8_t *data;
    size_t         size;
    size_t         start;      /* where the COFF image starts in the file (after the stub) */
    uint32_t       entry;      /* the a.out header's entry point */
    unsigned       sections;
    size_t         sectionTable;
    size_t         symbols;    /* in the file; 0: none */
    unsigned       symbolCount;
    size_t         strings;    /* the string table, after the symbols */
};

/* The COFF image of the file `data`; false (with why) when it has none. */
bool ideCoffOpen(const uint8_t *data, size_t size, IDECoffImage *out, UIString *why);
/* Section `i` (from 0). */
bool ideCoffSection(const IDECoffImage &c, unsigned i, IDECoffSection *out);
/* The section named `name`; false without one. */
bool ideCoffFind(const IDECoffImage &c, const char *name, IDECoffSection *out);

/* The "coff-symbols" reader: the program's names. */
bool ideReadCoffSymbols(IDESymbols &s, const uint8_t *data, size_t size, UIString *why);

#endif /* IDE_DEBUG_COFF_H */
