/*
 * ide/help/IDEHelp6502.h - The forms of the 6502's instructions for the help (D-090), made from
 * the processor's own tables (m6502isa: every opcode decoded, as the debugger and the
 * emulator's tests read them), so the help and the processor never disagree.
 *
 * Each topic of a book with `forms 6502` named as an instruction gets its forms, one row an
 * addressing mode, as the datasheets write them (the operation and registers in capitals,
 * what stands for something in small letters), its opcode, its bytes, its cycles (without /
 * with a page crossed; a branch: not taken / taken across a page) and the flags it changes
 * (N V D I Z C; '-' those it leaves):
 *
 *   LDA #n       A9      2      2       N---Z-
 *   LDA (zp),Y   B1      2      5/6     N---Z-
 *   BNE rel      D0      2      2/4     ------
 *
 * n stands for a byte, zp for an address in page zero, abs for any address, rel for a
 * branch's target. An instruction with documented opcodes shows those only (NOP's EAh, not
 * the undocumented NOPs, SBC's E9h, not EBh); an undocumented one its first opcode of each
 * mode.
 *
 * Thread-safety: none (it changes the book).
 */
#ifndef IDE_HELP_HELP_6502_H
#define IDE_HELP_HELP_6502_H

#include "ide/help/IDEHelpBook.h"

class IDEHelp6502 {
public:
    /* Gives every topic of `book` named as an instruction its forms (IDEHelpTopic::forms). */
    static void addForms(IDEHelpBook *book);
};

#endif /* IDE_HELP_HELP_6502_H */
