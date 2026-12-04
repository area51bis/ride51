/*
 * ide/help/IDEHelpZ51.h - The Z51 library's book of the help (D-090), made from the library
 * itself, so it never falls behind it: each module a topic (its name, what its first ///
 * lines say, its names listed), each public name of a module a topic (its declaration, its
 * /// comment), as Z51's own compiler reads them (IDEZ51Analysis, as the editor does).
 *
 * The library is that of each machine the IDE compiles Z51 for (the z51 toolchain profiles:
 * a platform's name, where its modules are, the arguments its build gives): every .z51 file of
 * those directories is a module, read as that machine's build reads it. A file read for
 * several machines (common/, an .inc a machine's module includes) gives one topic, which says
 * every machine. A module's names are those declared in it and in the files it #includes;
 * names that start with '_' are its own, and left out. The book's one section lists the
 * modules; the names are reached from them, the Index and F1.
 *
 * Thread-safety: UI thread (it compiles).
 */
#ifndef IDE_HELP_HELP_Z51_H
#define IDE_HELP_HELP_Z51_H

#include "ide/help/IDEHelpBook.h"
#include "ui/UIStringList.h"

/* A machine's library: its name ("ZX Spectrum"), the directories of its modules, the
 * arguments its build gives the compiler (the program first). */
struct IDEHelpZ51Machine {
    UIString     name;
    UIStringList dirs;
    UIStringList arguments;
};

class IDEHelpZ51 {
public:
    /* Fills `out` (empty) with the library of `count` machines. */
    static void make(const IDEHelpZ51Machine *machines, int count, IDEHelpBook *out);
};

#endif /* IDE_HELP_HELP_Z51_H */
