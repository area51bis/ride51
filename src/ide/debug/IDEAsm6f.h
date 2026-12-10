/*
 * ide/debug/IDEAsm6f.h - What asm6f tells the debugger of a program (08 §5): the
 * "asm6f-listing" reader of IDESymbols.
 *
 * asm6f's listing (-l) has a line per source line it read (a macro's or a REPT's lines are
 * its call's): the address ("%05X"; a tab before the first .base), up to 8 bytes it made
 * (" %02X" each; ".." when it made more) and the line as it read it. It names no file: the
 * lines are the main source's (IDESymbols::mainSource, its step's source) and, after an
 * INCLUDE (INCSRC) line, as many as the included file has (asm6f opens it from where it
 * runs: IDESymbols::setRelativeTo). An INCLUDE in a branch not assembled or in a macro's
 * definition is not followed by its file's lines: the reader takes it only when the lines
 * after it start as the file's do.
 *
 * The reader takes
 *   - the lines that made bytes, with them (with ".." up to the next line's address);
 *   - labels: a line's first word when it is not an instruction, a directive, a macro's name
 *     or a constant's (NAME = value, NAME EQU value), its ':' left out; @local labels as
 *     "label@local"; nameless (+, -) are not. Of an IF's branches, the labels of the one
 *     that made bytes (all when none did: asm6f's listing does not tell).
 *
 * Addresses: what the CPU runs from 8000h is in the target's PRG ROM space ("prg", D-110),
 * by its offset in the file: the bytes the lines made before it (a line that made more than
 * it shows: up to the next line's address), past a header the source makes itself ("NES"
 * and 1Ah, 16 bytes; INESPRG's is not listed) and a trainer (code at 7000h where the PRG
 * would start; IDENesFile.h), so code of two banks at one address is told
 * apart; the rest is the CPU's (space 0); a line past FFFFh is left out. Limits: a file whose
 * last line has no end is joined by asm6f to the next line of its listing, which is lost.
 * Thread-safety: none (on the UI thread).
 */
#ifndef IDE_DEBUG_ASM6F_H
#define IDE_DEBUG_ASM6F_H

#include "ide/debug/IDESymbols.h"

bool ideReadAsm6fListing(IDESymbols &s, const uint8_t *data, size_t size, UIString *why);

#endif /* IDE_DEBUG_ASM6F_H */
