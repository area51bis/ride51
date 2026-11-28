/*
 * ide/debug/IDEWatcomAsm.h - Open Watcom's line numbers after inline
 * assembly, made right (08 §5).
 *
 * Open Watcom's C compilers (2.0, the 2026-11-01 build too) count twice
 * every end of line inside inline assembly (`_asm`, `__asm`) that ends a
 * line with something of the assembler on it: an instruction, a label or
 * a `;` comment. Blank lines, C comments, the line of `_asm` or of its
 * `{`, and an instruction ended by the block's `}` are counted once. So
 * every line after such code is written in the DWARF further down than it
 * is: three more after a block of three instructions.
 *
 * From the source as it was compiled, read with a lexer of C that knows
 * as much as this needs (comments, strings and characters, the keywords
 * `_asm` and `__asm`, a block in braces or one line), real() gives the
 * line a line number Open Watcom wrote stands for.
 *
 * Limits: assembly from macros (#define with _asm) is not seen; a source
 * changed since its build gives the shifts of what it is now (the editor's
 * edits are followed apart, IDESourceEdits).
 * Ownership: owns the lines it found. Thread-safety: UI thread only.
 */
#ifndef IDE_DEBUG_WATCOM_ASM_H
#define IDE_DEBUG_WATCOM_ASM_H

#include "core/array.h"

#include <stddef.h>

class IDEWatcomAsm {
public:
    IDEWatcomAsm();
    ~IDEWatcomAsm();

    /* The source's text (`size` bytes). */
    void read(const char *text, size_t size);
    /* The line (from 1) Open Watcom's line `recorded` is. */
    int  real(int recorded) const;
    /* How many ends of line were counted twice. */
    int  extras() const { return (int)_extras.count; }

private:
    CoreArray _extras;   /* int: the lines whose end Open Watcom counted twice, in order */

    IDEWatcomAsm(const IDEWatcomAsm &);
    IDEWatcomAsm &operator=(const IDEWatcomAsm &);
};

#endif /* IDE_DEBUG_WATCOM_ASM_H */
