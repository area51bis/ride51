/*
 * ide/debug/IDEMads.h - What MADS tells the debugger of a program (08 §5): the
 * "mads-labels" and "mads-listing" readers of IDESymbols.
 *
 * MADS's label table (-t) has a line per name after "Label table:": its virtual bank, its
 * value and its name ("00\t2005\tSUB.LOOP"), as MADS knows it: in capitals, a .proc's or a
 * .local's names after the scope's and a '.'. The reader takes every name but the nameless
 * ones MADS makes ('@', '?' in them, or a digit first); constants too (a register's name
 * names its address). Their addresses are the CPU's (space 0); the names are found in any
 * case (IDESymbols::setCaseless), as MADS finds them.
 *
 * MADS's listing (-l, with -p: the files' whole paths) has a line per source line it read:
 * its number ("%6d "), then a constant's value ("= D018"), or the address ("%04X"; a
 * block's first line "FFFF> " and "2000-200B> " before it) and up to six bytes (" %02X"
 * each, " +" when it made more), then the line. "Source: PATH" starts a file's lines (the
 * main source's, an included one's, or one's again after a macro), "Source: REPT" a .rept's
 * (numbered as its body's lines), "Macro: NAME [Source: PATH]" a macro's (the line that
 * called it takes their bytes). The listing does not say when an included file ends: its
 * lines end with its last one (as many as the file has), or at a line's number it cannot
 * have (back before its last, or past its end). The reader takes the lines that made bytes,
 * with them (with " +" up to the next line's address). Limits: when an included file's last
 * lines are not listed (opt l-), its includer's next lines are taken as its own while their
 * numbers could be.
 * Thread-safety: none (on the UI thread).
 */
#ifndef IDE_DEBUG_MADS_H
#define IDE_DEBUG_MADS_H

#include "ide/debug/IDESymbols.h"

bool ideReadMadsLabels(IDESymbols &s, const uint8_t *data, size_t size, UIString *why);
bool ideReadMadsListing(IDESymbols &s, const uint8_t *data, size_t size, UIString *why);

#endif /* IDE_DEBUG_MADS_H */
