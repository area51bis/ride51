/*
 * ide/debug/IDEZ88dk.h - What z88dk tells the debugger of a program (08 §5,
 * D-066): the "z88dk-map" and "z80asm-listing" readers of IDESymbols.
 *
 * The map (zcc -m, with -debug): one line per name,
 *   NAME = $VALUE ; kind, scope, , module, section, file:line
 * The reader takes
 *   - the addresses ("addr") as names (C's with their '_': _main);
 *   - __C_LINE_ names: a C line's code from its address, the file and line
 *     from the last field ("src/main.c::main::1::3:14": the function, its
 *     level and block before the line). Lines of no section (a header's,
 *     the preprocessor's file) are no code. A line's code goes up to the
 *     next line's or the next name's (a function of the library); of lines
 *     at one address the last in the file holds the code (a declaration
 *     before a statement makes none);
 *   - __ASM_LINE_ names: z80asm marks the lines with labels so; kept as
 *     places (IDESymbols::addSection) that the listings are put at;
 *   - __CDBINFO__ names (SDCC's CDB records): not read yet.
 * File names are as zcc was given them (relative to the project's
 * directory, IDESymbols::setRelativeTo).
 *
 * A listing (z80asm -l, one per assembler source, read after the map):
 * "file:" starts a file's lines (the source's, an INCLUDE's); a line is its
 * number, the offset in its section, the bytes it made and its text
 * (bytes too many go on in the lines after it, without a number); SECTION
 * changes the section. A macro's code is the line that called it. Each
 * section's offsets are put at their address by a label line of it whose
 * __ASM_LINE_ name the map has (the label at the section's offset there):
 * a section with no label the map knows has no lines.
 *
 * Addresses are the CPU's (space 0, as z51's); a banked section's (its
 * crt's BANK_n: the bank's number << 16 plus the CPU's address, the CPC's
 * its RAM configuration C4h-C7h) are in the target's banks (D-110): the
 * ZX's and CPC's "bank", the MSX's and Master System's cartridge "rom", in
 * 16 KB pages; a bank the target has not is left out.
 * Thread-safety: none (on the UI thread).
 */
#ifndef IDE_DEBUG_Z88DK_H
#define IDE_DEBUG_Z88DK_H

#include "ide/debug/IDESymbols.h"

bool ideReadZ88dkMap(IDESymbols &s, const uint8_t *data, size_t size, UIString *why);
bool ideReadZ80asmListing(IDESymbols &s, const uint8_t *data, size_t size, UIString *why);

/* z80asm's name of the label line `line` of `file`: __ASM_LINE_4_util_2easm. */
void ideZ80asmLineName(const char *file, size_t length, int line, UIString *out);

#endif /* IDE_DEBUG_Z88DK_H */
