/*
 * ui/UIDirectoryListing.h - The entries of a directory as the file and
 * directory selectors show them, and the path rules they share.
 *
 * read() lists a directory: subdirectories first, then files, each group
 * sorted by name ignoring ASCII case. Names starting with '.' are hidden
 * unless asked for. Files are filtered by wildcard patterns separated by
 * ';' ("*.c;*.h"), matched ignoring ASCII case (core_path_match), so
 * "*.asm" also finds the upper-case names of DOS files.
 *
 * Ownership: the listing owns its lists. Thread-safety: none (UI thread).
 */
#ifndef UI_DIRECTORY_LISTING_H
#define UI_DIRECTORY_LISTING_H

#include "core/status.h"
#include "ui/UIStringList.h"

class UIDirectoryListing {
public:
    UIDirectoryListing();

    /* Reads `dir`. `patterns` NULL or "" accepts every file; with
     * `dirsOnly` files are skipped. Returns false (lists empty, *err set)
     * when the directory cannot be read. */
    bool read(const char *dir, const char *patterns, bool dirsOnly, bool showHidden,
              CoreError *err);

    const UIStringList &dirs() const { return _dirs; }
    const UIStringList &files() const { return _files; }

    /* `path` made absolute against `base` (an absolute directory) and
     * normalized (core_path_normalize). */
    static void resolve(const char *base, const char *path, UIString *out);
    /* Whether `text` has wildcard characters ('*' or '?'). */
    static bool hasWildcards(const char *text);
    /* Whether `name` matches one of the ';'-separated `patterns`. */
    static bool matches(const char *patterns, const char *name);

private:
    UIStringList _dirs;
    UIStringList _files;

    UIDirectoryListing(const UIDirectoryListing &);
    UIDirectoryListing &operator=(const UIDirectoryListing &);
};

#endif /* UI_DIRECTORY_LISTING_H */
