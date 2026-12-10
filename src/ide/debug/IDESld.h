/*
 * ide/debug/IDESld.h - What SjASMPlus tells the debugger of a program: its
 * SLD file (--sld, Source Level Debugging data, version 1), the
 * "sjasmplus-sld" reader of IDESymbols (08 §5, D-064).
 *
 * Each line of the file is fields between '|': the source file and line,
 * where it was defined (a macro's), the page, the value, the kind and its
 * data. The reader takes
 *   T  an instruction at the value: a line of the source file and line
 *      (a macro's code is the line that called it, as a C debugger shows a
 *      macro), its code up to the next instruction's (four bytes at most);
 *   L  a label at the value: "module,name,local,flags" named as the
 *      assembler does ("module.name.local"); EQU's constants (+equ) are
 *      not addresses and are left out;
 *   Z  the device: its pages' size and count. A device with more memory
 *      than the CPU sees (ZXSPECTRUM128, AMSTRADCPC6128) has its pages as
 *      the target's banks ("bank", D-110): a value is its page's bank and
 *      its offset there; else the CPU's address (space 0, as z51's).
 * Other kinds (keywords, the version) are skipped.
 * Thread-safety: none (on the UI thread).
 */
#ifndef IDE_DEBUG_SLD_H
#define IDE_DEBUG_SLD_H

#include "ide/debug/IDESymbols.h"

bool ideReadSld(IDESymbols &s, const uint8_t *data, size_t size, UIString *why);

#endif /* IDE_DEBUG_SLD_H */
