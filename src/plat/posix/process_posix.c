/*
 * POSIX processes: fork + execve.
 *
 * After fork() in a multi-threaded program, the child may only call
 * async-signal-safe functions until exec. So everything that allocates
 * (PATH search, environment merge) is prepared in the parent, and the child
 * only calls setpgid, chdir, open, dup2, execve, write and _exit.
 */
#define _DEFAULT_SOURCE

#include "plat/process.h"

#include "core/alloc.h"
#include "core/array.h"
#include "core/assert.h"
#include "core/path.h"
#include "core/str.h"
#include "plat/posix/posix_error.h"
#include "plat/posix/shared_posix.h"
#include "plat/time.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

struct PlatProcess {
    pid_t pid;          /* also the process group id */
    int   out_fd;       /* -1 once closed */
    int   err_fd;       /* -1 once closed (or merged) */
    bool  exited;
    int   exit_code;
};

/* ---- Parent-side preparation ------------------------------------------- */

static bool is_executable_file(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode) && access(path, X_OK) == 0;
}

/* The PATH the child gets: the overrides' own, or this process's. */
static const char *child_path(const char *const *overrides)
{
    size_t i;
    for (i = 0; overrides && overrides[i]; i++) {
        if (strncmp(overrides[i], "PATH=", 5) == 0) {
            return overrides[i] + 5;
        }
    }
    return getenv("PATH");
}

/* Resolves argv[0] like execvp, but in the parent, in the child's PATH. */
static CoreStatus resolve_program(const char *name, const char *const *overrides,
                                  CoreStrBuf *out, CoreError *err)
{
    const char *path, *start;

    core_strbuf_clear(out);
    if (strchr(name, '/')) {
        core_strbuf_append_cstr(out, name);
        if (is_executable_file(out->data)) {
            return CORE_STATUS_OK;
        }
        return core_error_set(err, access(name, F_OK) == 0 ? CORE_STATUS_ACCESS_DENIED
                                                         : CORE_STATUS_NOT_FOUND,
                              "cannot execute '%s'", name);
    }
    path = child_path(overrides);
    for (start = path ? path : ""; *start; ) {
        const char *end = strchr(start, ':');
        size_t len = end ? (size_t)(end - start) : strlen(start);
        core_strbuf_clear(out);
        core_strbuf_append(out, len ? start : ".", len ? len : 1);   /* empty entry = "." */
        core_path_append(out, core_str_from_cstr(name));
        if (is_executable_file(out->data)) {
            return CORE_STATUS_OK;
        }
        start = end ? end + 1 : start + len;
    }
    return core_error_set(err, CORE_STATUS_NOT_FOUND, "program '%s' not found in PATH", name);
}

static size_t env_name_length(const char *entry)
{
    const char *eq = strchr(entry, '=');
    return eq ? (size_t)(eq - entry) : strlen(entry);
}

/* Builds the child's environment: inherited entries not overridden, then
 * the overrides. The strings are borrowed; only the array is allocated. */
static void build_environment(const char *const *overrides, CoreArray *out)
{
    char **e;
    size_t i;

    core_array_init(out, sizeof(const char *));
    for (e = environ; *e; e++) {
        size_t name_len = env_name_length(*e);
        bool overridden = false;
        for (i = 0; overrides && overrides[i] && !overridden; i++) {
            overridden = env_name_length(overrides[i]) == name_len &&
                         memcmp(overrides[i], *e, name_len) == 0;
        }
        if (!overridden) {
            core_array_append(out, e);
        }
    }
    for (i = 0; overrides && overrides[i]; i++) {
        core_array_append(out, &overrides[i]);
    }
    *(const char **)core_array_push(out) = NULL;
}

static void close_fd(int *fd)
{
    if (*fd >= 0) {
        close(*fd);
        *fd = -1;
    }
}

static bool make_pipe(int fds[2])
{
    if (pipe(fds) != 0) {
        return false;
    }
    fcntl(fds[0], F_SETFD, FD_CLOEXEC);
    fcntl(fds[1], F_SETFD, FD_CLOEXEC);
    return true;
}

/* ---- Child side (async-signal-safe only) ------------------------------- */

typedef struct ChildSetup {
    const char        *program;
    char *const       *argv;
    char *const       *envp;
    const char        *working_dir;
    const char        *stdin_path;   /* NULL: /dev/null */
    int                out_write;
    int                err_write;      /* == out_write when merged */
    int                status_write;   /* reports exec failure (errno) */
    int                keep[8];        /* descriptors kept across exec (shared memory) */
    int                keep_count;
} ChildSetup;

static void child_fail(int status_fd, int code)
{
    ssize_t n = write(status_fd, &code, sizeof code);
    CORE_UNUSED(n);
    _exit(127);
}

CORE_NORETURN static void run_child(const ChildSetup *c)
{
    int null_fd, i;

    setpgid(0, 0);   /* own process group: kill() can reach the whole tree */
    if (c->working_dir && chdir(c->working_dir) != 0) {
        child_fail(c->status_write, errno);
    }
    null_fd = open(c->stdin_path ? c->stdin_path : "/dev/null", O_RDONLY);
    if (null_fd < 0 || dup2(null_fd, STDIN_FILENO) < 0 ||
        dup2(c->out_write, STDOUT_FILENO) < 0 || dup2(c->err_write, STDERR_FILENO) < 0) {
        child_fail(c->status_write, errno);
    }
    for (i = 0; i < c->keep_count; i++) {
        if (fcntl(c->keep[i], F_SETFD, 0) != 0) {
            child_fail(c->status_write, errno);
        }
    }
    execve(c->program, c->argv, c->envp);
    child_fail(c->status_write, errno);
    _exit(127);
}

/* ---- Public API -------------------------------------------------------- */

PlatProcess *plat_process_spawn(const PlatProcessDesc *desc, CoreError *err)
{
    int out_pipe[2] = { -1, -1 }, err_pipe[2] = { -1, -1 }, status_pipe[2] = { -1, -1 };
    PlatProcess *p = NULL;
    ChildSetup child;
    CoreStrBuf program;
    CoreArray envp;
    int child_errno = 0;
    ssize_t n;
    pid_t pid;
    size_t i;

    CORE_ASSERT(desc->argv && desc->argv[0]);
    core_strbuf_init(&program);
    if (resolve_program(desc->argv[0], desc->env, &program, err) != CORE_STATUS_OK) {
        core_strbuf_fini(&program);
        return NULL;
    }
    build_environment(desc->env, &envp);

    if (!make_pipe(out_pipe) || (!desc->merge_stderr && !make_pipe(err_pipe)) ||
        !make_pipe(status_pipe)) {
        posix_error(err, errno, "cannot create pipes for", desc->argv[0]);
        goto cleanup;
    }

    child.program = program.data;
    child.argv = (char *const *)desc->argv;
    child.envp = (char *const *)envp.data;
    child.working_dir = desc->working_dir;
    child.stdin_path = desc->stdin_path;
    child.out_write = out_pipe[1];
    child.err_write = desc->merge_stderr ? out_pipe[1] : err_pipe[1];
    child.status_write = status_pipe[1];
    child.keep_count = 0;
    for (i = 0; desc->shared != NULL && desc->shared[i] != NULL; i++) {
        if (child.keep_count == (int)CORE_ARRAY_COUNT(child.keep)) {
            core_error_set(err, CORE_STATUS_INVALID_ARGUMENT, "too much shared memory for %s",
                           desc->argv[0]);
            goto cleanup;
        }
        child.keep[child.keep_count++] = plat_shared_fd(desc->shared[i]);
    }

    pid = fork();
    if (pid < 0) {
        posix_error(err, errno, "cannot start", desc->argv[0]);
        goto cleanup;
    }
    if (pid == 0) {
        run_child(&child);
    }
    setpgid(pid, pid);   /* also in the parent, to avoid racing the child */

    /* The status pipe closes on a successful exec (CLOEXEC), or carries the
     * child's errno if something failed before or during exec. */
    close_fd(&status_pipe[1]);
    do {
        n = read(status_pipe[0], &child_errno, sizeof child_errno);
    } while (n < 0 && errno == EINTR);
    if (n == (ssize_t)sizeof child_errno) {
        posix_error(err, child_errno, "cannot execute", desc->argv[0]);
        waitpid(pid, NULL, 0);
        goto cleanup;
    }

    p = CORE_NEW(PlatProcess);
    p->pid = pid;
    p->out_fd = out_pipe[0];
    p->err_fd = err_pipe[0];
    out_pipe[0] = err_pipe[0] = -1;   /* now owned by p */
    fcntl(p->out_fd, F_SETFL, O_NONBLOCK);
    if (p->err_fd >= 0) {
        fcntl(p->err_fd, F_SETFL, O_NONBLOCK);
    }

cleanup:
    close_fd(&out_pipe[0]);
    close_fd(&out_pipe[1]);
    close_fd(&err_pipe[0]);
    close_fd(&err_pipe[1]);
    close_fd(&status_pipe[0]);
    close_fd(&status_pipe[1]);
    core_array_fini(&envp);
    core_strbuf_fini(&program);
    return p;
}

/* Reads everything available from *fd; closes it on EOF. */
static void drain_fd(int *fd, PlatProcessStream stream, PlatProcessOutputFn fn, void *user)
{
    char buf[4096];
    for (;;) {
        ssize_t n = read(*fd, buf, sizeof buf);
        if (n > 0) {
            fn(stream, buf, (size_t)n, user);
            continue;
        }
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) {
            close_fd(fd);   /* EOF or error: no more output from this stream */
        }
        return;
    }
}

static void try_reap(PlatProcess *p, bool block)
{
    int status;
    pid_t r;

    if (p->exited) {
        return;
    }
    do {
        r = waitpid(p->pid, &status, block ? 0 : WNOHANG);
    } while (r < 0 && errno == EINTR);
    if (r == p->pid) {
        p->exited = true;
        p->exit_code = WIFEXITED(status) ? WEXITSTATUS(status)
                                         : 128 + (WIFSIGNALED(status) ? WTERMSIG(status) : 0);
    }
}

bool plat_process_pump(PlatProcess *p, uint64_t timeout_ns, PlatProcessOutputFn fn, void *user)
{
    uint64_t deadline = plat_time_ns() + timeout_ns;

    for (;;) {
        struct pollfd fds[2];
        nfds_t count = 0;
        uint64_t now;
        int timeout_ms;

        if (p->out_fd >= 0) {
            fds[count].fd = p->out_fd;
            fds[count++].events = POLLIN;
        }
        if (p->err_fd >= 0) {
            fds[count].fd = p->err_fd;
            fds[count++].events = POLLIN;
        }
        if (count == 0) {
            /* All output delivered: wait for the exit within the timeout. A
             * process may close its output and keep running for a while. */
            try_reap(p, false);
            if (p->exited) {
                return true;
            }
            now = plat_time_ns();
            if (now >= deadline) {
                return false;
            }
            plat_sleep_ns(CORE_MIN(deadline - now, 1000000u));
            continue;
        }

        now = plat_time_ns();
        timeout_ms = now >= deadline ? 0 : (int)CORE_MIN((deadline - now + 999999u) / 1000000u,
                                                       (uint64_t)0x7FFFFFFF);
        if (poll(fds, count, timeout_ms) < 0 && errno != EINTR) {
            return false;
        }
        if (p->out_fd >= 0) {
            drain_fd(&p->out_fd, PLAT_PROCESS_STDOUT, fn, user);
        }
        if (p->err_fd >= 0) {
            drain_fd(&p->err_fd, PLAT_PROCESS_STDERR, fn, user);
        }
        if (p->out_fd >= 0 || p->err_fd >= 0) {
            if (plat_time_ns() >= deadline) {
                return false;
            }
        }
    }
}

void plat_process_kill(PlatProcess *p)
{
    if (!p->exited) {
        kill(-p->pid, SIGKILL);   /* negative pid: the whole process group */
    }
}

int plat_process_exit_code(const PlatProcess *p)
{
    CORE_ASSERT(p->exited);
    return p->exit_code;
}

void plat_process_destroy(PlatProcess *p)
{
    if (!p) {
        return;
    }
    plat_process_kill(p);
    try_reap(p, true);
    close_fd(&p->out_fd);
    close_fd(&p->err_fd);
    core_free(p);
}

bool plat_env_get(const char *name, CoreStrBuf *out)
{
    const char *value = getenv(name);
    if (!value) {
        return false;
    }
    core_strbuf_append_cstr(out, value);
    return true;
}

CoreStatus plat_shell_open(const char *path, CoreError *err)
{
    int   status = 0;
    pid_t child = fork();
    if (child < 0) {
        return posix_error(err, errno, "cannot open", path);
    }
    if (child == 0) {   /* a grandchild the desktop's handler runs in, nobody's to wait for */
        if (fork() == 0) {
            setsid();
            execlp("xdg-open", "xdg-open", path, (char *)NULL);
            _exit(127);
        }
        _exit(0);
    }
    while (waitpid(child, &status, 0) < 0 && errno == EINTR) {
    }
    return CORE_STATUS_OK;
}

void plat_stdio_utf8(void)
{
    /* POSIX writes the bytes as given, and terminals take UTF-8 */
}
