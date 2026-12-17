/*
 * ide/build/IDELibraries.h - The libraries of the catalog (D-063, D-065,
 * D-067, D-097) and which a build links.
 *
 * A library (IDELibrary, from a file of the catalog: Allegro, JGMOD,
 * MikMod) is a tool that is installed (IDEToolInfo, `library`) and, for each
 * toolchain it is built for, the arguments its compile and link steps take
 * (the release build's and the debugging build's), what that build needs
 * of the settings (Open Watcom's protected mode) and its traits, words the
 * profile's rows test (IDEToolchains::holds: "trait:stack-calls" gives Open
 * Watcom's -3s). A library may need others (JGMOD plays through Allegro). A build may
 * bring sources the project compiles with its own (SGDK's boot), a project's file of the
 * same name in place of one.
 *
 * A project chooses them in build.libraries, the list of the libraries it
 * links (D-097): an item that names a library of the catalog ("allegro",
 * "allegro:debug" for its debugging build, "allegro:release") is that
 * library; any other is a library as the linker names it (-l<item>). The
 * libraries a chosen one needs come with it (their release build, unless
 * the project chose them too). Their arguments go where the profile's rows
 * say (IDE_LIBRARIES_COMPILE, IDE_LIBRARIES_LINK): in the catalog's order
 * to compile, each before those it needs to link (GNU ld takes from an
 * archive only what the objects before it need).
 *
 * Limits: at most IDE_LIBRARIES_MAX libraries in a build.
 * Ownership: the libraries are the catalog's. Thread-safety: the catalog
 * is constant once read.
 */
#ifndef IDE_BUILD_LIBRARIES_H
#define IDE_BUILD_LIBRARIES_H

#include "ide/config/IDESettings.h"
#include "ide/tools/IDETools.h"
#include "ui/UIStringList.h"

enum IDELibraryVariant {
    IDE_LIBRARY_RELEASE,   /* its optimized build */
    IDE_LIBRARY_DEBUG,     /* its debugging build ("allegro:debug") */
    IDE_LIBRARY_VARIANT_COUNT
};

/* What a build of a library needs of the settings: `when` (IDEToolchains::holds); else
 * `why`. */
struct IDELibraryRequirement {
    const char *when;
    const char *why;
};

/* A library's build for one toolchain. Arguments are words of templates, ${root} the
 * library's. */
struct IDELibraryBuild {
    const char                  *toolchain;   /* the profile's id: "djgpp" */
    const char                  *compile[IDE_LIBRARY_VARIANT_COUNT];   /* "" none */
    const char                  *link[IDE_LIBRARY_VARIANT_COUNT];
    const IDELibraryRequirement *requirements;
    int                          requirementCount;
    const char *const           *traits;      /* NULL-terminated */
    /* Files compiled with the project's sources (templates, ${root} the library's; SGDK's
     * boot), unless the project has one of the same name: its own then (NULL-terminated;
     * NULL none). */
    const char *const           *sources;
};

struct IDELibrary {
    const char            *id;          /* "allegro": build.libraries' item */
    const char            *name;        /* "Allegro" */
    const IDEToolInfo     *tool;        /* what is installed */
    const char *const     *needs;       /* the libraries it needs, ids, NULL-terminated */
    const char *const     *includes;    /* its headers (templates, the editor's too),
                                         * NULL-terminated */
    const char            *sources;     /* how its debugging information names its sources'
                                         * directory ("/ride51-tools/allegro"), or NULL */
    const IDELibraryBuild *builds;
    int                    buildCount;
    int                    order;       /* the catalog's */
};

/* A library a build links, with its build for the toolchain. */
struct IDEChosenLibrary {
    const IDELibrary      *library;
    const IDELibraryBuild *build;
    IDELibraryVariant      variant;
};

#define IDE_LIBRARIES_MAX 16

class IDELibraries {
public:
    /* The catalog's libraries (IDECatalog::instance()), in its order. */
    static int               count();
    static const IDELibrary &at(int index);
    static const IDELibrary *find(const char *id);
    /* The library item `item` of build.libraries names ("allegro:debug"), its variant in
     * `*variant`; NULL when it names none of the catalog's (or an unknown variant: `*bad`). */
    static const IDELibrary *ofItem(const char *item, IDELibraryVariant *variant, bool *bad);
    /* `library`'s build for toolchain `toolchain`, or NULL. */
    static const IDELibraryBuild *buildFor(const IDELibrary &library, const char *toolchain);

    /* The libraries of the catalog `config` links (its build.libraries' and those they need)
     * for its toolchain, in the catalog's order, at most `max` in `out`; how many. Why one
     * cannot be linked (no build for the toolchain or the platform, a requirement, an
     * unknown variant or library needed) is added to `problems` (if not NULL); such a library
     * is left out. */
    static int choose(const IDEResolvedConfig &config, IDEChosenLibrary *out, int max,
                      UIStringList *problems);
    /* `count` chosen libraries `in` in the order they link: each before those it needs. */
    static void linkOrder(const IDEChosenLibrary *in, int count, IDEChosenLibrary *out);
    /* Whether a library `config` links has `trait` for its toolchain. */
    static bool hasTrait(const IDEResolvedConfig &config, const char *trait);
};

#endif /* IDE_BUILD_LIBRARIES_H */
