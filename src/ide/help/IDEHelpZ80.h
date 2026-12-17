/*
 * ide/help/IDEHelpZ80.h - The forms of the Z80's instructions for the help (D-090), made from
 * the processor's own tables (z80isa: every opcode decoded, as the debugger and the assemblers
 * read them), so the help and the processor never disagree.
 *
 * Each topic of a book with `forms z80` named as an instruction gets its forms (IDEHelpForms):
 * one row each, written as Zilog's manual writes them (the operation and registers in
 * capitals, what stands for something in small letters), its bytes, its T-states (not taken
 * / taken, or once / repeating) and the flags it changes (S Z H P/V N C; '-' those it leaves;
 * a letter only says "changed"):
 *
 *   LD r,r'        1   4      ------
 *   JR cc,e        2   7/12   ------
 *   LDIR           2   16/21  --HPN-
 *
 * r stands for A, B, C, D, E, H and L where every one of them makes a form alike (the same
 * bytes and T-states); cc for the conditions; b for a bit (0-7); p for RST's addresses; n, nn,
 * d and e for a byte, a word, an index's displacement and a relative jump. A form of IY is
 * that of IX (FD for DD): one row, said once below the rows.
 *
 * Thread-safety: none (it changes the book).
 */
#ifndef IDE_HELP_HELP_Z80_H
#define IDE_HELP_HELP_Z80_H

#include "ide/help/IDEHelpBook.h"

class IDEHelpZ80 {
public:
    /* Gives every topic of `book` named as an instruction its forms (IDEHelpTopic::forms). */
    static void addForms(IDEHelpBook *book);
};

#endif /* IDE_HELP_HELP_Z80_H */
