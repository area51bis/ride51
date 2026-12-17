/*
 * ide/help/IDEHelp65816.h - The forms of the 65816's instructions for the help (D-090,
 * D-138), made from the processor's own tables (w65816isa: every opcode decoded, its cycles
 * and flags checked against the emulator), so the help and the processor never disagree.
 *
 * Each topic of a book with `forms 65816` named as an instruction gets its forms, one row an
 * addressing mode, as WDC's datasheet writes them (the operation and registers in capitals,
 * what stands for something in small letters), its opcode, its bytes, its cycles and the
 * flags it changes (N V M X D I Z C; '-' those it leaves):
 *
 *   LDA #n        A9      2+m    2+m      N-----Z-
 *   LDA (dp),Y    B1      2      5+m+d+p  N-----Z-
 *   BNE rel  D0      2      2+t+e   --------
 *
 * The bytes and cycles are those with 8-bit registers in emulation mode, plus what adds to
 * them: m with the accumulator 16-bit (2m: twice), x with the index registers 16-bit, d when
 * D's low byte is not 0, p when the index crosses a page or X is 16-bit, n in native mode,
 * t when the branch is taken, e when a taken branch crosses a page in emulation mode; MVN
 * and MVP's are a byte's.
 *
 * Thread-safety: none (it changes the book).
 */
#ifndef IDE_HELP_HELP_65816_H
#define IDE_HELP_HELP_65816_H

#include "ide/help/IDEHelpBook.h"

class IDEHelp65816 {
public:
    /* Gives every topic of `book` named as an instruction its forms (IDEHelpTopic::forms). */
    static void addForms(IDEHelpBook *book);
};

#endif /* IDE_HELP_HELP_65816_H */
