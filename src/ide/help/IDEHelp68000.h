/*
 * ide/help/IDEHelp68000.h - The forms of the 68000's instructions for the help (D-090,
 * D-149), made from the processor's own tables (m68kisa: every encoding, its cycles and flags
 * checked against the emulator), so the help and the processor never disagree.
 *
 * Each topic of a book with `forms 68000` named as an operation ("add", "bcc") gets its
 * forms, one row an encoding (those alike but in their sizes in one), as Motorola's manual
 * writes them, the effective addresses' modes it takes, its sizes, its cycles and the flags
 * it changes (X N Z V C: '*' by the result, '-' kept, '0', '1', 'U' undefined):
 *
 *   ADD <ea>,Dn  all               bwl    4+ea (.l 8, 6+ea)  *****
 *   ADD Dn,<ea>  memory alterable  bwl    8+ea (.l 12+ea)    *****
 *
 * The cycles: one number a register's, two a register's and memory's (+ea: the address's
 * own, #n a register's plus its own); dst MOVE's destination's own, j JMP's and JSR's
 * address's, k LEA's and PEA's, n a shift's count, r MOVEM's registers, b MULU's 1 bits or
 * MULS's changes; .l's when they differ.
 *
 * Thread-safety: none (it changes the book).
 */
#ifndef IDE_HELP_HELP_68000_H
#define IDE_HELP_HELP_68000_H

#include "ide/help/IDEHelpBook.h"

class IDEHelp68000 {
public:
    /* Gives every topic of `book` named as an operation its forms (IDEHelpTopic::forms). */
    static void addForms(IDEHelpBook *book);
};

#endif /* IDE_HELP_HELP_68000_H */
