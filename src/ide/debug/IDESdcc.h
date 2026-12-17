/*
 * ide/debug/IDESdcc.h - What SDCC tells the debugger of a program (08 §5): the "sdcc-cdb"
 * reader of IDESymbols, SDCC's CDB file (GBDK-2020's lcc -debug: the program's .cdb).
 *
 * A record a line, its kind first ("M:main", "S:...", "T:...", "F:...", "L:..."):
 *   - M:module starts a module's records (a source's: its name without the extension);
 *   - S:scope$name$level_block$0(type),space,stack,offset: a variable; the scope G (global),
 *     F<module> (a file's static) or L<function> (a function's local);
 *   - T:F<module>$name[(field)(field)...]: a struct, each field ({offset}S:S$name$...(type),
 *     ...);
 *   - F:G$name$...: a function;
 *   - L:G$name$level$block:ADDRESS (a global's or a function's address), L:F<module>$name...
 *     (a static's), L:XG$name...: (the address of a function's last instruction),
 *     L:C$file$line$level_block$n:ADDRESS (a C line's code), L:A$...: (an assembler line of
 *     a file SDCC wrote: not taken).
 * A type is a chain ({size}DA4d,DG,SC:U): declarators first (DA<n>d an array of n, DG, DC,
 * DX, DD, DI, DP a pointer, DF a function), then the base (SC char, SS short, SI int, SL
 * long, SF float, SV void, ST<name> a struct, SB<offset>$<width> a bit field), then :U or :S.
 *
 * The reader takes the names (L:G$ and L:F records, by C's names: "main", "counter"), the C
 * lines (of lines at one address the last in the file holds the code, a declaration before a
 * statement making none), each function as a scope, and the globals and the files' statics
 * with their types. Code runs up to where the next line or name starts, but past a
 * function's last instruction (L:X: where it is) at most the longest instruction: the CDB has
 * no lengths. Files are named as SDCC names them, without their directory ("main.c":
 * IDESymbols::nameSources makes them the project's sources). An address above FFFFh is a
 * bank's (its number << 16 plus the CPU's address, GBDK's banked code), in the target's space
 * of banked code (16 KB pages, D-110).
 * Limits: the locals and parameters, and the call stack (the SM83 keeps no frame register,
 * SDCC writes no unwinding): pending.
 * Thread-safety: none (on the UI thread).
 */
#ifndef IDE_DEBUG_SDCC_H
#define IDE_DEBUG_SDCC_H

#include "ide/debug/IDESymbols.h"

bool ideReadSdccCdb(IDESymbols &s, const uint8_t *data, size_t size, UIString *why);

#endif /* IDE_DEBUG_SDCC_H */
