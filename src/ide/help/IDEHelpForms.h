/*
 * ide/help/IDEHelpForms.h - The table of an instruction's forms for the help (D-090), for the
 * processors whose forms are an operation and operands, alike ones shown once by the letter
 * that stands for what differs (the Z80's, the SM83's): the processor's module decodes every
 * opcode into an IDEHelpForm, this one writes the rows.
 *
 * Forms alike (the same operation, bytes, timing and flags; the same operands but those with
 * a letter) are one row, the operand that differs among them written as its letter ("LD r,r'":
 * a letter a second time gets a "'"). A row: the form, its bytes, its timing (not taken /
 * taken, or once / repeating) and the flags it changes ('-' those it leaves):
 *
 *   form     bytes  T-states  flags
 *   JR cc,e  2      7/12      ------
 *
 * Thread-safety: none (it changes the book).
 */
#ifndef IDE_HELP_HELP_FORMS_H
#define IDE_HELP_HELP_FORMS_H

#include "core/array.h"
#include "ide/help/IDEHelpBook.h"

#include <stdint.h>

enum { IDE_HELP_FORM_PARTS = 3 };

/* One instruction decoded: part 0 a register the result is also copied to (the Z80's
 * "LD B,RLC (IX+d)"; "" none), parts 1 and 2 its operands; each as written and as the letter
 * for what it stands for ("" when it stands for nothing else). */
struct IDEHelpForm {
    int     op;
    char    exact[IDE_HELP_FORM_PARTS][16];
    char    letter[IDE_HELP_FORM_PARTS][8];
    int     length, time, taken;
    uint8_t flags;
    bool    alternate;   /* also stands for another register's form (the Z80's IY as IX) */
    char    text[48];    /* as the table shows it */
};

struct IDEHelpFlag {
    uint8_t mask;
    char    letter;
};

/* What a processor's tables are named and shown by. */
struct IDEHelpFormStyle {
    const char        *(*opName)(int op);                   /* lowercase */
    int                (*opByName)(const char *name, size_t length);   /* -1: none */
    int                 notShown;       /* an op with no topic of its own (DB), or -1 */
    const char         *copyOp;         /* the operation part 0 is written with ("LD") */
    const char         *timeHeading;    /* "T-states", "cycles" */
    const IDEHelpFlag  *flags;
    size_t              flagCount;
    const char         *alternateNote;  /* said below rows that stand for another's too */
};

class IDEHelpForms {
public:
    /* `name` in capitals into `out` (as manuals write registers and operations). */
    static const char *upper(const char *name, char *out, size_t size);
    /* Gives every topic of `book` named as an instruction the table of its forms among `forms`
     * (IDEHelpForm, in the order of the opcodes); their texts are set. */
    static void addForms(IDEHelpBook *book, CoreArray &forms, const IDEHelpFormStyle &style);
};

#endif /* IDE_HELP_HELP_FORMS_H */
