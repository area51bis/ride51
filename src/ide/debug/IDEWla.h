/*
 * ide/debug/IDEWla.h - What WLA-DX tells the debugger of a program (08 §5): the
 * "wla-symbols" and "wla-listing" readers of IDESymbols.
 *
 * wlalink's WLA symbol file (-S) is in sections ("[labels]"; ';' starts a comment); its
 * [labels] have a line per label: the CPU's bank (the program's .BASE in it: FastROM's 80h,
 * HiROM's C0h) and address, then its name ("c0:1f8d main"). The reader takes them as they
 * are named (WLA-DX's names are case-sensitive), but not the sections' bounds WLA-DX makes
 * (SECTIONSTART_, SECTIONEND_). Its address-to-line mapping (-A) is not read: wlalink 5.22
 * numbers its lines wrongly.
 *
 * wlalink's listing of an object (-g, beside the object, for those assembled with -i) has
 * "; --- file: NAME ---" before each file's lines (NAME as the assembler was given it), then
 * a line per source line: those that made bytes with their number ("%5d"), the .BASE, the
 * ROM bank, the slot, the CPU's address and the offset in the bank (4 hex digits each),
 * then up to ten bytes ("%02X ", the rest on lines of their own) and the source line. The
 * reader takes each numbered line with its bytes, at the CPU's address ((.BASE + bank) << 16
 * | address). Addresses are the CPU's 24 bits (space 0).
 * Limits: a C source of PVSnesLib (816-tcc) has no lines of its own: its lines are those of
 * the assembler 816-tcc wrote for it; the library has none (assembled without -i).
 * Thread-safety: none (on the UI thread).
 */
#ifndef IDE_DEBUG_WLA_H
#define IDE_DEBUG_WLA_H

#include "ide/debug/IDESymbols.h"

bool ideReadWlaSymbols(IDESymbols &s, const uint8_t *data, size_t size, UIString *why);
bool ideReadWlaListing(IDESymbols &s, const uint8_t *data, size_t size, UIString *why);

#endif /* IDE_DEBUG_WLA_H */
