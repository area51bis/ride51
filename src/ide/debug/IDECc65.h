/*
 * ide/debug/IDECc65.h - What cc65 tells the debugger of a program (08 §5): the "cc65-debug"
 * reader of IDESymbols.
 *
 * ld65's debug file (--dbgfile, of objects built with -g): one record per line, its kind and
 * then name=value pairs separated by commas (a value is a number, "0x" hexadecimal, a quoted
 * string, or ids joined by '+'):
 *   file  id, name                 a source (as the compiler was given it), mod: its modules
 *   mod   id, lib (a library's)
 *   seg   id, start, size, ooffs   where a segment was put (the CPU's address), its size,
 *                                  and where in the output file
 *   span  id, seg, start, size     bytes of a segment
 *   line  file, line, type, span   a line's code: type 0 assembler, 1 C, 2 a macro's
 *   sym   name, val, type, parent  a name: type lab (an address), equ, imp
 * The reader takes
 *   - the labels (sym type=lab) as names; a cheap local (@name, with a parent) as
 *     "parent@name". C's names have their '_' (_main);
 *   - C lines, and the assembler lines of modules with none (the assembler file cc65 wrote
 *     for a C source, deleted, is not shown). Lines of the library's modules (whose sources
 *     are not installed) and a macro's own lines (its call is the line) are left out.
 * File names are as ld65 wrote them: relative to where the tools ran (IDESymbols::
 * setRelativeTo).
 *
 * Addresses: a segment the CPU runs from the PRG ROM (from 8000h, in the .nes file) is in the
 * target's PRG ROM space ("prg", D-110: its offset in the file past the 16-byte header and a
 * trainer, a segment there seen at 7000h; IDENesFile.h), so code of two banks at one address
 * is told apart; the others are the CPU's (space 0: 24 bits for the 65816's).
 * Thread-safety: none (on the UI thread).
 */
#ifndef IDE_DEBUG_CC65_H
#define IDE_DEBUG_CC65_H

#include "ide/debug/IDESymbols.h"

bool ideReadCc65Debug(IDESymbols &s, const uint8_t *data, size_t size, UIString *why);

#endif /* IDE_DEBUG_CC65_H */
