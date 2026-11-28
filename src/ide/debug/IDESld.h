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
 *      not addresses and are left out.
 * Other kinds (the device, keywords, the version) are skipped.
 *
 * Addresses are the Spectrum's as the CPU sees them (space 0, as z51's):
 * the page a 128K's banked code was assembled for is not told.
 * Thread-safety: none (on the UI thread).
 */
#ifndef IDE_DEBUG_SLD_H
#define IDE_DEBUG_SLD_H

#include "ide/debug/IDESymbols.h"

bool ideReadSld(IDESymbols &s, const uint8_t *data, size_t size, UIString *why);

#endif /* IDE_DEBUG_SLD_H */
