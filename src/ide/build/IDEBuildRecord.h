/*
 * ide/build/IDEBuildRecord.h - What the last builds made, so the next one
 * runs only what changed (05 §5, D-055).
 *
 * The state is a file in the objects' directory, `build-state.json`
 * (format 1): for each output (an object, the program), the command that
 * made it and the files it read (its source and what that included, or
 * the objects). An output is up to date when it exists, its command is
 * the same and no file it read is newer than it (or gone). A step that
 * runs loses its record until it succeeds, so one that fails or is
 * cancelled runs again.
 *
 * What a source includes comes from the tool (a make-style file: wcc -ad,
 * nasm -MD; readMakeDependencies) or from the IDE's reading of its
 * directives, for tools that write none (IDE_DEPENDENCIES_SCAN), as the
 * tool's syntax says (IDEIncludeDirectives, from the catalog: wasm's MASM
 * `include`, SjASMPlus's INCLUDE and binaries, z80asm's INCLUDE and BINARY;
 * scanIncludes); found through the source's directory and the include
 * directories, the included sources read in turn; a file not found is not a
 * dependency.
 *
 * Limits: a header found later in an earlier include directory does not
 * rebuild what used another of the same name; times are the files'
 * modification times; the state is written when the build ends (a crash
 * of the IDE mid-build makes the next build run more, never less).
 * Ownership: owns its records. Thread-safety: UI thread only.
 */
#ifndef IDE_BUILD_BUILD_RECORD_H
#define IDE_BUILD_BUILD_RECORD_H

#include "core/array.h"
#include "core/status.h"
#include "ide/tools/IDETools.h"
#include "ui/UIStringList.h"

class IDEBuildRecord {
public:
    struct Record;   /* one output's (internal) */

    IDEBuildRecord();
    ~IDEBuildRecord();

    /* Reads `file` (missing or damaged: no records). */
    void load(const char *file);
    bool save(CoreError *err) const;

    /* Whether `output` is up to date for `command`: not when it read a file of `written`
     * (made by this build: a file system's time may count whole seconds, the same as the
     * old output's). */
    bool upToDate(const char *output, const UIStringList &command,
                  const UIStringList &written) const;
    /* Records that `command` made `output` from `inputs`. */
    void record(const char *output, const UIStringList &command, const UIStringList &inputs);
    void forget(const char *output);

    /* The files a make-style dependency file names (relative ones taken
     * from `workingDir`), appended to `out`; false if it cannot be read. */
    static bool readMakeDependencies(const char *depfile, const char *workingDir,
                                     UIStringList *out);
    /* The files `source` reads (its sources, read in turn, and binaries), as an assembler
     * of `syntax` writes its directives, appended to `out`. */
    static void scanIncludes(const IDEIncludeDirectives &syntax, const char *source,
                             const UIStringList &includeDirs, UIStringList *out);

private:
    UIString  _file;
    CoreArray _records;   /* Record* */

    Record *find(const char *output) const;

    IDEBuildRecord(const IDEBuildRecord &);
    IDEBuildRecord &operator=(const IDEBuildRecord &);
};

#endif /* IDE_BUILD_BUILD_RECORD_H */
