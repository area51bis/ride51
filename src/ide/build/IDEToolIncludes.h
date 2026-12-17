/*
 * ide/build/IDEToolIncludes.h - The header directories a compiler searches
 * by itself, read from the tool (D-116), never copied into the catalog: what
 * the editor looks in after the project's own (IDEBuilder::includeDirs).
 *
 * A tool of the catalog names its way ("includesFrom"); each reads the
 * step that compiles the file (its program, arguments and environment, as
 * the build runs it):
 *   z88dk-config  zcc's configuration of the target its arguments name
 *                 (+zx): <ZCCCFG>/<target>.cfg and the files it INCLUDEs;
 *                 the -I, -isystem and -iquote of its OPTIONS, of the CLIB
 *                 and the SUBTYPE chosen (-clib=, -subtype=: the
 *                 arguments', else OPTIONS'), and the arguments' own;
 *                 DESTDIR is the tool's root; without -nostdlib (the
 *                 classic library) <root>/include last, as zcc adds it
 *   gcc           gcc's own search list: the program run once with
 *                 "-E -v -x <c|c++> -" (the language the file's
 *                 extension says), the lines between "search starts
 *                 here:" and "End of search list."; kept for the session
 *   env:NAME      the environment variable NAME the step runs with (Open
 *                 Watcom's INCLUDE), its directories split by the host's
 *                 separator
 * The quote directory "." (zcc's -iquote.) is left out: a source's own
 * folder is searched first anyway.
 *
 * Limits: gcc's list is asked for on the UI thread, once per program and
 * language (some tens of milliseconds); its later changes need the IDE
 * started again. Ownership: owns its cache. Thread-safety: UI thread only.
 */
#ifndef IDE_BUILD_TOOL_INCLUDES_H
#define IDE_BUILD_TOOL_INCLUDES_H

#include "ide/build/IDEBuildPlan.h"

class IDEToolIncludes {
public:
    IDEToolIncludes() {}

    /* Whether `way` is one of the ways above (the catalog checks its tools'). */
    static bool known(const char *way);
    /* The directories `step`'s tool searches for `file` (absolute, normalized), appended to
     * `out` when not there yet; none when its tool names no way. */
    void read(const IDEPlannedStep &step, const char *file, UIStringList *out);
    /* The gcc way's (see above). */
    void gccFor(const IDEPlannedStep &step, const char *file, UIStringList *out);

private:
    UIStringList _asked;     /* gcc's: "program\nlanguage" */
    UIStringList _answers;   /* its directories, '\n' between */

    IDEToolIncludes(const IDEToolIncludes &);
    IDEToolIncludes &operator=(const IDEToolIncludes &);
};

#endif /* IDE_BUILD_TOOL_INCLUDES_H */
