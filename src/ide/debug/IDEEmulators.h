/*
 * ide/debug/IDEEmulators.h - The emulators the IDE runs programs in (D-050), and their
 * settings as each describes them (D-135).
 *
 * The emulators are separate programs beside the IDE's: for each platform, the program
 * and its arguments to run a program and to debug one (IDEEmulator). Their settings are
 * the emulators' own: `<program> --describe` prints them (emu_front.h); the IDE asks
 * each program once, the first time the settings are wanted, and offers on the Run page
 * those the description gives to the IDE, as `<prefix>.<id>` (ride-zx's "late-timings":
 * zx.lateTimings), their labels, help, values and defaults. A run passes each one's value
 * (a choice's --id VALUE, a toggle on --id). The model is the IDE's (its builds take it:
 * zx.machine), given as --machine; the description's "ide": false says so.
 *
 * Limits: an emulator that is not there (or does not describe itself) has no settings,
 * and a project's values of them are refused as unknown; the descriptions are read once
 * a session (a new emulator's settings show at the next start).
 * Ownership: owns what it read (its arena). Thread-safety: UI thread only.
 */
#ifndef IDE_DEBUG_EMULATORS_H
#define IDE_DEBUG_EMULATORS_H

#include "core/arena.h"
#include "core/array.h"
#include "core/str.h"
#include "ide/build/IDEToolchains.h"
#include "ide/config/IDESettingsSchema.h"
#include "ui/UIStringList.h"

class IDEResolvedConfig;

/* A platform's emulator. Variables of run and debug: ${dir} and ${file} of the program,
 * ${token} of the session. */
struct IDEEmulator {
    const char        *platform;
    const char        *program;
    const char        *prefix;     /* its settings' keys: "zx" (zx.lateTimings) */
    const char        *system;     /* the system of a program of several (ride-sms's "gg"), or
                                      NULL */
    const char        *machine;    /* the IDE's setting of the model (--machine), or NULL */
    const char *const *run;
    const char *const *debug;
    const char        *loaded;     /* the program's extensions that are loaded (tapes, disks):
                                      ';' between */
    const char *const *load;       /* their arguments before the others: what loads them */
    const IDEToolchainOption *settings;   /* the IDE's other settings it takes (dos.cpu) */
};

class IDEEmulators {
public:
    IDEEmulators();
    ~IDEEmulators();

    /* The emulator of `platform`, or NULL. */
    static const IDEEmulator *of(const char *platform);
    /* Whether `program` is one of what `emulator` loads (a tape, a disk). */
    static bool loads(const IDEEmulator &emulator, const char *program);

    /* Asks every emulator in `dir` (NULL: the IDE's) for its description. */
    void load(const char *dir);
    /* The output of `program` --describe in `dir` (NULL: the IDE's) appended to `out`; false
     * if it is not there or failed. */
    static bool describe(const char *dir, const char *program, CoreStrBuf *out);
    /* Takes `program`'s description (the JSON of --describe); false and why if wrong. */
    bool take(const char *program, const char *json, size_t len, UIString *why);
    /* What could not be read, one line each: "<program>: <why>". */
    const UIStringList &problems() const { return _problems; }

    int                   settingCount() const { return (int)_settings.count; }
    const IDESettingInfo &setting(int index) const;
    /* The arguments of the settings of `config`'s platform (its model's, the others'). */
    void arguments(const IDEResolvedConfig &config, UIStringList *out) const;

    /* The descriptions the IDE uses: read the first time (documented global state). */
    static const IDEEmulators &instance();
    /* Puts `emulators` in its place (tests; NULL: read them again when asked); the caller
     * keeps it alive while it is used. */
    static void setInstance(IDEEmulators *emulators);

private:
    CoreArena    _arena;
    CoreArray    _settings;   /* IDESettingInfo* */
    CoreArray    _options;    /* const char*: each one's id (its --id) */
    UIStringList _problems;

    IDEEmulators(const IDEEmulators &);
    IDEEmulators &operator=(const IDEEmulators &);
};

#endif /* IDE_DEBUG_EMULATORS_H */
