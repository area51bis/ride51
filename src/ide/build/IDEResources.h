/*
 * ide/build/IDEResources.h - A project's resources: which files go to its
 * dist folder, beside the program (05 §4).
 *
 * Each entry of `resources` is taken as `cp` takes it: what it names goes
 * to dist with its name, a folder with all it has inside (05 §4 has the
 * examples):
 *   the folder "assets"            dist/assets/... (a program that opens
 *                                  assets/gfx/a.pcx);
 *   "assets", a slash and a star   what it has: dist/a.pcx, dist/gfx/...;
 *   "assets", a slash, two stars,  each .DAT below it, on its own:
 *   a slash and "*.DAT"            dist/X.DAT (a program that opens its data
 *                                  by name).
 * `*` and `?` match within a name (not a leading dot), `**` any folders
 * (none too); names are matched as written (case counts). Names starting
 * with a dot are never taken. Two files that would land on the same name
 * are an error that says which.
 *
 * Variants (D-143: a target's platform's short name, then the target's
 * name) add the folders beside each entry's root named as it with '-' and
 * the variant ("res-snes", "res-pal" beside "res"), taken as the entry
 * takes its root, each after those before it: a file there takes the
 * place of the one of the same place in dist, or is one more.
 *
 * root() is the folder an entry starts from (the part before its first
 * pattern): the Spectrum's include path, the Project panel's root.
 * Ownership: owns the files found. Thread-safety: none (the build's thread).
 */
#ifndef IDE_BUILD_RESOURCES_H
#define IDE_BUILD_RESOURCES_H

#include "ui/UIString.h"
#include "ui/UIStringList.h"

class IDEResources {
public:
    /* The files `entries` (absolute, or relative to `dir`) name, each with where it goes in
     * dist, with the folders of `variants` (NULL: none; lowest first); false (with why)
     * when two would land on the same name. */
    bool expand(const char *dir, const UIStringList &entries, UIString *why,
                const UIStringList *variants = NULL);

    /* What was found: files and their places in dist (relative, '/' between folders), the
     * root of the entry that found each ("/p/res") and the folder it is under, that root's
     * or a variant's ("/p/res-snes"). */
    int             count() const { return _from.count(); }
    const UIString &from(int i) const { return _from.at(i); }
    const UIString &to(int i) const { return _to.at(i); }
    const UIString &root(int i) const { return _root.at(i); }
    const UIString &walkedRoot(int i) const { return _walkedRoot.at(i); }

    /* The folder `entry` starts from: itself without a pattern, else what comes before the
     * first name with one. */
    static void root(const char *entry, UIString *out);
    /* Whether `name` matches the pattern `pattern` (`*`, `?`). */
    static bool match(const char *pattern, const char *name);

private:
    UIStringList _from, _to, _root, _walkedRoot;
    UIString     _walked;   /* the root walked now, and the one it stands for */
    UIString     _standsFor;

    void expandEntry(const char *full, const char *start);
    void add(const char *from, const char *to);
    void addTree(const char *from, const char *to);
    void walk(const char *dir, const char *to, const UIStringList &parts, int part);
};

#endif /* IDE_BUILD_RESOURCES_H */
