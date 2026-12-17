/*
 * ide/debug/IDERgbds.h - What RGBDS tells the debugger of a program (08 §5): the
 * "rgbds-symbols" reader of IDESymbols.
 *
 * rgblink's symbol file (-n) has a line per label, every one rgbasm saw (exported or not,
 * local ones as "Global.local"): its bank and address in hex, then its name
 * ("02:4000 Count"); ';' starts a comment. The reader takes them as they are named (RGBDS's
 * names are case-sensitive). A label of a ROM bank (4000h-7FFFh, bank 1 and up) is in the
 * target's space of banked code ("rom", D-110, 16 KB pages), so code of two banks at one
 * address is told apart; the rest is the CPU's (space 0). Limits: RGBDS writes no lines; a
 * label of the other banks (VRAM, the cartridge's RAM, the Color's WRAM) is taken at the
 * CPU's address, whichever bank it is in.
 * Thread-safety: none (on the UI thread).
 */
#ifndef IDE_DEBUG_RGBDS_H
#define IDE_DEBUG_RGBDS_H

#include "ide/debug/IDESymbols.h"

bool ideReadRgbdsSymbols(IDESymbols &s, const uint8_t *data, size_t size, UIString *why);

#endif /* IDE_DEBUG_RGBDS_H */
