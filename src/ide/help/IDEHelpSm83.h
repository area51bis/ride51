/*
 * ide/help/IDEHelpSm83.h - The forms of the SM83's instructions for the help (D-090, D-147),
 * made from the processor's own tables (sm83isa: every opcode and CB opcode decoded, as the
 * debugger and the emulator's tests read them), so the help and the processor never disagree.
 *
 * Each topic of a book with `forms sm83` named as an instruction gets its forms (IDEHelpForms:
 * one row each, alike ones once), written as RGBDS's manual writes them (the operation and
 * registers in capitals, memory in brackets, what stands for something in small letters), its
 * bytes, its machine cycles (not taken / taken) and the flags it changes (Z N H C):
 *
 *   LD r8,r8'      1      1       ----
 *   JR cc,e8       2      2/3     ----
 *   LDH [n16],A    2      3       ----
 *
 * r8 stands for A, B, C, D, E, H and L where every one of them makes a form alike; cc for the
 * conditions; u3 for a bit (0-7); vec for RST's addresses; n8, n16 and e8 for a byte, a word
 * and a signed byte (a relative jump's, SP's offset). LDH's n16 is an address from FF00h.
 *
 * Thread-safety: none (it changes the book).
 */
#ifndef IDE_HELP_HELP_SM83_H
#define IDE_HELP_HELP_SM83_H

#include "ide/help/IDEHelpBook.h"

class IDEHelpSm83 {
public:
    /* Gives every topic of `book` named as an instruction its forms (IDEHelpTopic::forms). */
    static void addForms(IDEHelpBook *book);
};

#endif /* IDE_HELP_HELP_SM83_H */
