/*
 * ide/debug/IDEElf.h - ELF images, for the debugger (08 §5): 32-bit, of either byte order:
 * the image Open Watcom appends with its DWARF (little-endian), and GCC's programs for the
 * 68000 (m68k-elf, the Mega Drive's: big-endian).
 *
 * From it the debugger reads its sections by name (their bytes: DWARF's, IDEDwarf.h) and
 * the symbol table, which is the "elf-symbols" reader of IDESymbols: the program's
 * functions, data and assembly labels (global and local) at the addresses it is linked at,
 * in space 0 (what the CPU sees); section and file names, undefined and absolute ones, the
 * assembler's own (.L) and labels without a type where a function or a variable is (the
 * linker script's __bss_start) are left out.
 *
 * Limits: ELF32 only.
 * Ownership: IDEElfImage points into the caller's bytes.
 * Thread-safety: none needed (no state).
 */
#ifndef IDE_DEBUG_ELF_H
#define IDE_DEBUG_ELF_H

#include "ide/debug/IDESymbols.h"

struct IDEElfImage {
    const uint8_t *data;
    size_t         size;
    bool           big;          /* big-endian */
    unsigned       machine;      /* e_machine: 3 the i386, 4 the 68000 */
    uint32_t       entry;
    size_t         sectionTable;
    unsigned       sectionSize;  /* of an entry */
    unsigned       sections;
    size_t         names;        /* the section names' strings, in the file */
};

struct IDEElfSection {
    const char *name;
    uint32_t    type;
    uint32_t    address;   /* where the linker placed it */
    size_t      offset;    /* of its bytes in the file */
    size_t      size;
    uint32_t    link;      /* a symbol table's strings' section */
    size_t      entrySize;
};

/* The ELF image `data`; false (with why) when it is none. */
bool ideElfOpen(const uint8_t *data, size_t size, IDEElfImage *out, UIString *why);
/* Section `i` (from 0); false past them or when broken. */
bool ideElfSection(const IDEElfImage &e, unsigned i, IDEElfSection *out);
/* The section named `name`; false without one. */
bool ideElfFind(const IDEElfImage &e, const char *name, IDEElfSection *out);
/* A number of the image's byte order at `p` (4 or 2 bytes). */
uint32_t ideElfU32(const IDEElfImage &e, const uint8_t *p);
unsigned ideElfU16(const IDEElfImage &e, const uint8_t *p);

/* The "elf-symbols" reader: the program's names. */
bool ideReadElfSymbols(IDESymbols &s, const uint8_t *data, size_t size, UIString *why);

#endif /* IDE_DEBUG_ELF_H */
