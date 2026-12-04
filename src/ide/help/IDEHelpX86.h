/*
 * ide/help/IDEHelpX86.h - The forms of the 386's and 486's instructions for the help (D-090),
 * made from the CPU's own opcode map (x86isa: the table pccore decodes, runs and charges
 * from), so the help and the emulator never disagree.
 *
 * Each topic of a book with `forms x86` whose names (its own and `also`) hold an
 * instruction's mnemonic gets its forms, one row each, as Intel's manuals write them: the
 * operation in capitals, its operands (r/m8, r16/32, imm8, rel8, m16:16/32, Sreg, moffs, the
 * registers named; "16/32" by the operand size: a 16-bit program's or a 32-bit one's), its
 * opcode (0F, /r: a ModR/M byte; /n: the group's reg field; ib, iw, id, cb, cw, cd: what
 * follows), and each model's cycles, real mode, the register form / the memory form (a jump's:
 * not taken / taken); "-" where the model has no such instruction:
 *
 *   ADD r/m8,r8       00 /r     2/7     1/3
 *   JZ rel8           74 cb     3/7     1/3
 *   BSWAP EAX         0F C8     -       1
 *
 * A mnemonic of 16 and 32-bit forms (CBW, CWDE) gives each its own size. The prefixes, the
 * 387's escapes and RIDE51's HLE trap are not instructions of a topic.
 *
 * Thread-safety: none (it changes the book).
 */
#ifndef IDE_HELP_HELP_X86_H
#define IDE_HELP_HELP_X86_H

#include "ide/help/IDEHelpBook.h"

class IDEHelpX86 {
public:
    /* Gives every topic of `book` named as an instruction its forms (IDEHelpTopic::forms). */
    static void addForms(IDEHelpBook *book);
};

#endif /* IDE_HELP_HELP_X86_H */
