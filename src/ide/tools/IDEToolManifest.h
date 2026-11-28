/*
 * ide/tools/IDEToolManifest.h - What the IDE installed in tools/<id>
 * (D-054): the file IDE_TOOL_MANIFEST beside the tool, written last by
 * IDEToolInstall, so a tool without it was not installed by the IDE (or
 * not finished).
 *
 *   {"format": 1, "id": "openwatcom", "version": "2.0 (2026-11-01 build)",
 *    "sha256": "<the archive's>", "files": ["binl64/wcl", ...],
 *    "dirs": ["binl64", ...]}
 *
 * Paths are relative to the tool's root, '/' between parts. Uninstall
 * removes the files, then the directories left empty, so files the user
 * put there stay.
 *
 * Ownership: a value. Thread-safety: any thread, one manifest per thread.
 */
#ifndef IDE_TOOLS_TOOL_MANIFEST_H
#define IDE_TOOLS_TOOL_MANIFEST_H

#include "core/status.h"
#include "ui/UIString.h"
#include "ui/UIStringList.h"

struct IDEToolManifest {
    UIString     id;
    UIString     version;
    UIString     sha256;
    UIStringList files;
    UIStringList dirs;

    /* Reads <toolDir>/IDE_TOOL_MANIFEST. CORE_STATUS_NOT_FOUND if there is
     * none; a path in it that leaves the directory makes it unreadable. */
    CoreStatus read(const char *toolDir, CoreError *err);
    /* Writes it (atomically). */
    CoreStatus write(const char *toolDir, CoreError *err) const;

    /* True if `path` stays below a root: relative, no "." or ".." parts,
     * no empty parts, no backslash, colon or control character. */
    static bool safePath(const char *path);
};

#endif /* IDE_TOOLS_TOOL_MANIFEST_H */
