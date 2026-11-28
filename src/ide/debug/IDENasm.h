/*
 * ide/debug/IDENasm.h - What NASM tells the debugger of a whole program
 * (-f bin, 08 §5): the "nasm-map" and "nasm-listing" readers of
 * IDESymbols.
 *
 * The map (the [map all] directive, put before the source with --before):
 * its source file, each section's start (its Start, the origin included:
 * 100h for a .COM), and the labels of each section by their real address.
 *
 * The listing (-l): each line of source with the offset in its section and
 * the bytes it made. A line is of the file being read: the source, then a
 * file %include brings in (its lines one level deeper, "<1>", found beside
 * the file that includes it); lines one level deeper that no %include
 * brought are a macro's, and their code is the line that called it (as a
 * C debugger shows a macro). `section` and `segment` change the section;
 * times n repeats its bytes ("90<rep 3h>"); bytes too many for a line go
 * on in the lines after it with the same number.
 *
 * Addresses are the program's own (space 0, segment 0): the emulator's
 * MODULE base moves them (a .COM's segment).
 * Limits: an %include found only through -I paths is named as written.
 * Thread-safety: none (on the UI thread).
 */
#ifndef IDE_DEBUG_NASM_H
#define IDE_DEBUG_NASM_H

#include "ide/debug/IDESymbols.h"

bool ideReadNasmMap(IDESymbols &s, const uint8_t *data, size_t size, UIString *why);
bool ideReadNasmListing(IDESymbols &s, const uint8_t *data, size_t size, UIString *why);

#endif /* IDE_DEBUG_NASM_H */
