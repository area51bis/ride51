/*
 * plat/process.h - External processes (compilers, assemblers, tools).
 *
 * Arguments are passed as an array and never through a shell, so there is
 * no quoting or injection problem (05 §6). stdin is connected to the null
 * device, or to a file (stdin_path). stdout and stderr are captured through pipes and delivered in
 * chunks by plat_process_pump. Cancellation kills the whole process tree
 * (process group on POSIX, job object on Windows).
 *
 * Typical use, on a worker thread (D-006):
 *   p = plat_process_spawn(&desc, &err);
 *   while (!plat_process_pump(p, 100 ms, on_output, ctx)) { check cancel; }
 *   code = plat_process_exit_code(p);
 *   plat_process_destroy(p);
 *
 * Thread-safety: a PlatProcess is used by one thread at a time.
 */
#ifndef PLAT_PROCESS_H
#define PLAT_PROCESS_H

#include "core/status.h"
#include "core/str.h"
#include "plat/shared.h"

CORE_EXTERN_C_BEGIN

typedef struct PlatProcess PlatProcess;

typedef struct PlatProcessDesc {
    /* argv[0] is the program: a path, or a bare name searched in PATH
     * (the child's: `env`'s when it sets PATH). NULL-terminated. */
    const char *const *argv;
    /* NULL = inherit the current directory. */
    const char *working_dir;
    /* A file the child reads as its stdin; NULL = the null device. */
    const char *stdin_path;
    /* "NAME=value" entries added to (or replacing in) the inherited
     * environment. NULL-terminated; NULL = inherit unchanged. */
    const char *const *env;
    /* Send stderr to the stdout pipe, keeping the relative order of
     * messages from tools that write to both. */
    bool merge_stderr;
    /* Shared memory the child is given (its handles valid there: plat_shared_open), or
     * NULL. NULL-terminated. */
    PlatShared *const *shared;
} PlatProcessDesc;

typedef enum PlatProcessStream {
    PLAT_PROCESS_STDOUT,
    PLAT_PROCESS_STDERR
} PlatProcessStream;

typedef void (*PlatProcessOutputFn)(PlatProcessStream stream, const char *data, size_t len,
                                    void *user);

/* Starts the process. A missing program gives CORE_STATUS_NOT_FOUND. */
PlatProcess *plat_process_spawn(const PlatProcessDesc *desc, CoreError *err);

/* Delivers available output to `fn`, waiting up to `timeout_ns` for some.
 * Returns true once the process has exited and all its output was delivered. */
bool plat_process_pump(PlatProcess *process, uint64_t timeout_ns, PlatProcessOutputFn fn,
                       void *user);

/* Forcibly terminates the process and every child it started. */
void plat_process_kill(PlatProcess *process);

/* Valid after plat_process_pump returned true: the exit code (0-255), or
 * 128 + signal number if it was terminated by a signal (shell convention). */
int plat_process_exit_code(const PlatProcess *process);

/* Kills the process tree if it is still running, reaps it and frees it. */
void plat_process_destroy(PlatProcess *process);

/* The value of environment variable `name` of this process, appended to
 * `out`; false (and `out` unchanged) if it is not set. Tools started by
 * the IDE inherit this environment (PATH, a toolchain's own variables). */
bool plat_env_get(const char *name, CoreStrBuf *out);

/* Makes this process's stdout and stderr carry the bytes written, as UTF-8,
 * and its stdin the bytes as they come (a tool's binary input):
 * on Windows the C runtime adds or takes no CR before each LF (it does in text mode),
 * a console shows UTF-8 (its code page restored when the program ends), and
 * a windowed program (build.def's "windowed") started from a console writes
 * to it where its output goes nowhere else; the console does not wait for
 * it. Nothing to do on POSIX. Programs call it first. */
void plat_stdio_utf8(void);

/* Opens `path` with what the desktop opens it with (a folder: its file manager), without
 * waiting for it (xdg-open on X11 desktops). */
CoreStatus plat_shell_open(const char *path, CoreError *err);

CORE_EXTERN_C_END

#endif /* PLAT_PROCESS_H */
