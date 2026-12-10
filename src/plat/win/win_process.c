/*
 * Windows processes: CreateProcessW, in a job object so the whole tree can
 * be killed (and dies with us), its output read through overlapped named
 * pipes so pump can wait on both streams with a timeout.
 *
 * The child inherits only what it is given (PROC_THREAD_ATTRIBUTE_HANDLE_LIST):
 * the null device as stdin, the pipes' write ends, the shared memory. The
 * command line is quoted for the C runtime's parser (CommandLineToArgvW's
 * rules), which every program built with MSVC, MinGW or Open Watcom uses.
 * A program found without its extension gets ".exe" or ".com"; batch
 * files are not run (they need cmd.exe).
 */
#include "plat/process.h"

#include "core/alloc.h"
#include "core/array.h"
#include "core/assert.h"
#include "core/path.h"
#include "core/str.h"
#include "plat/time.h"
#include "plat/win/win_internal.h"
#include "plat/win/win_shared.h"

#include <fcntl.h>
#include <io.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* What a process killed by plat_process_kill exits with: POSIX's 128 + SIGKILL. */
#define WIN_KILLED_EXIT_CODE 137

#define WIN_PIPE_BUFFER 65536

typedef struct Stream {
    HANDLE     pipe;      /* our end; NULL once closed */
    HANDLE     event;
    OVERLAPPED ov;
    bool       pending;   /* a read is under way into buf */
    char       buf[4096];
} Stream;

struct PlatProcess {
    HANDLE process;
    HANDLE job;
    Stream streams[2];   /* PlatProcessStream order */
    bool   exited;
    int    exit_code;
};

/* ---- Program and command line ------------------------------------------- */

static bool is_file(const wchar_t *path)
{
    DWORD a = GetFileAttributesW(path);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

/* `candidate` (UTF-8), or it with ".exe" or ".com" when it has no extension;
 * the first that is a file, in UTF-16 (free with core_free); NULL if none. */
static wchar_t *find_file(const char *candidate)
{
    static const char *const EXTENSIONS[] = { "", ".exe", ".com" };
    bool has_extension = core_path_extension(core_str_from_cstr(candidate)).len > 0;
    CoreStrBuf name;
    size_t i;
    core_strbuf_init(&name);
    for (i = has_extension ? 0 : 1; i < CORE_ARRAY_COUNT(EXTENSIONS); i++) {
        wchar_t *wide;
        core_strbuf_clear(&name);
        core_strbuf_append_cstr(&name, candidate);
        core_strbuf_append_cstr(&name, EXTENSIONS[i]);
        wide = win_wide(name.data);
        if (is_file(wide)) {
            core_strbuf_fini(&name);
            return wide;
        }
        core_free(wide);
    }
    core_strbuf_fini(&name);
    return NULL;
}

static bool name_is(const char *entry, const char *name, size_t len)
{
    return _strnicmp(entry, name, len) == 0 && entry[len] == '=';
}

/* Resolves argv[0] as POSIX's execvp would, in the child's PATH (Windows'
 * own search, which tries the current directory first, is not used). */
static wchar_t *resolve_program(const char *name, const char *const *overrides, CoreError *err)
{
    CoreStrBuf path, candidate;
    const char *start;
    wchar_t *found = NULL;
    size_t i;

    if (strchr(name, '/') != NULL || strchr(name, '\\') != NULL || strchr(name, ':') != NULL) {
        found = find_file(name);
        if (found == NULL) {
            core_error_set(err, CORE_STATUS_NOT_FOUND, "cannot execute '%s'", name);
        }
        return found;
    }
    core_strbuf_init(&path);
    core_strbuf_init(&candidate);
    for (i = 0; overrides && overrides[i] && path.len == 0; i++) {
        if (name_is(overrides[i], "PATH", 4)) {
            core_strbuf_append_cstr(&path, overrides[i] + 5);
        }
    }
    if (path.len == 0) {
        plat_env_get("PATH", &path);
    }
    for (start = core_strbuf_cstr(&path); *start && found == NULL;) {
        const char *end = strchr(start, ';');
        size_t len = end ? (size_t)(end - start) : strlen(start);
        if (len > 0) {
            core_strbuf_clear(&candidate);
            core_strbuf_append(&candidate, start, len);
            core_path_append(&candidate, core_str_from_cstr(name));
            found = find_file(candidate.data);
        }
        start = end ? end + 1 : start + len;
    }
    core_strbuf_fini(&path);
    core_strbuf_fini(&candidate);
    if (found == NULL) {
        core_error_set(err, CORE_STATUS_NOT_FOUND, "program '%s' not found in PATH", name);
    }
    return found;
}

/* Appends `arg` quoted so the C runtime's parser gives it back intact:
 * backslashes are literal except before a quote, where they are doubled. */
static void append_quoted(CoreStrBuf *line, const char *arg)
{
    const char *p;
    if (line->len > 0) {
        core_strbuf_append_char(line, ' ');
    }
    if (arg[0] != '\0' && strpbrk(arg, " \t\n\v\"") == NULL) {
        core_strbuf_append_cstr(line, arg);
        return;
    }
    core_strbuf_append_char(line, '"');
    for (p = arg;; p++) {
        size_t backslashes = 0, i;
        while (*p == '\\') {
            backslashes++;
            p++;
        }
        if (*p == '\0') {
            for (i = 0; i < backslashes * 2; i++) {
                core_strbuf_append_char(line, '\\');   /* before the closing quote */
            }
            break;
        }
        if (*p == '"') {
            backslashes = backslashes * 2 + 1;
        }
        for (i = 0; i < backslashes; i++) {
            core_strbuf_append_char(line, '\\');
        }
        core_strbuf_append_char(line, *p);
    }
    core_strbuf_append_char(line, '"');
}

static wchar_t *command_line(const char *const *argv)
{
    CoreStrBuf line;
    wchar_t *wide;
    size_t i;
    core_strbuf_init(&line);
    for (i = 0; argv[i] != NULL; i++) {
        append_quoted(&line, argv[i]);
    }
    wide = win_wide(line.data);
    core_strbuf_fini(&line);
    return wide;
}

/* ---- Environment ---------------------------------------------------------- */

/* Length of an entry's name; a leading '=' is part of it ("=C:=C:\x"). */
static size_t env_name_length(const wchar_t *entry)
{
    const wchar_t *eq = wcschr(entry + 1, L'=');
    return eq ? (size_t)(eq - entry) : wcslen(entry);
}

static void append_wide(CoreArray *block, const wchar_t *s, size_t len)
{
    memcpy(core_array_push_n(block, len), s, len * sizeof(wchar_t));
}

/* The child's environment block (UTF-16): inherited entries not overridden
 * (names compared ignoring case, as Windows does), then the overrides. */
static void build_environment(const char *const *overrides, CoreArray *block)
{
    wchar_t *inherited = GetEnvironmentStringsW();
    const wchar_t *e;
    CoreArray wide;   /* the overrides in UTF-16 */
    size_t i;
    static const wchar_t ZERO = L'\0';

    core_array_init(block, sizeof(wchar_t));
    core_array_init(&wide, sizeof(wchar_t *));
    for (i = 0; overrides && overrides[i]; i++) {
        wchar_t *w = win_wide(overrides[i]);
        core_array_append(&wide, &w);
    }
    for (e = inherited; e && *e; e += wcslen(e) + 1) {
        size_t name_len = env_name_length(e);
        bool overridden = false;
        for (i = 0; i < wide.count && !overridden; i++) {
            const wchar_t *o = *CORE_ARRAY_AT(&wide, wchar_t *, i);
            overridden = env_name_length(o) == name_len &&
                         CompareStringOrdinal(o, (int)name_len, e, (int)name_len, TRUE) ==
                             CSTR_EQUAL;
        }
        if (!overridden) {
            append_wide(block, e, wcslen(e) + 1);
        }
    }
    for (i = 0; i < wide.count; i++) {
        wchar_t *o = *CORE_ARRAY_AT(&wide, wchar_t *, i);
        append_wide(block, o, wcslen(o) + 1);
        core_free(o);
    }
    core_array_append(block, &ZERO);
    if (block->count == 1) {
        core_array_append(block, &ZERO);   /* an empty block is two NULs */
    }
    core_array_fini(&wide);
    if (inherited) {
        FreeEnvironmentStringsW(inherited);
    }
}

/* ---- Pipes ---------------------------------------------------------------- */

/* An overlapped pipe for the child's output: our read end in `s`, the
 * child's (inheritable) write end in *child. */
static bool make_pipe(Stream *s, HANDLE *child)
{
    static volatile LONG counter;
    SECURITY_ATTRIBUTES inherit;
    wchar_t name[96];

    swprintf(name, CORE_ARRAY_COUNT(name), L"\\\\.\\pipe\\ride51-%lu-%ld-%llu",
             (unsigned long)GetCurrentProcessId(), (long)InterlockedIncrement(&counter),
             (unsigned long long)plat_time_ns());
    s->pipe = CreateNamedPipeW(name, PIPE_ACCESS_INBOUND | FILE_FLAG_OVERLAPPED |
                                         FILE_FLAG_FIRST_PIPE_INSTANCE,
                               PIPE_TYPE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1,
                               WIN_PIPE_BUFFER, WIN_PIPE_BUFFER, 0, NULL);
    if (s->pipe == INVALID_HANDLE_VALUE) {
        s->pipe = NULL;
        return false;
    }
    inherit.nLength = sizeof inherit;
    inherit.lpSecurityDescriptor = NULL;
    inherit.bInheritHandle = TRUE;
    *child = CreateFileW(name, GENERIC_WRITE, 0, &inherit, OPEN_EXISTING, 0, NULL);
    s->event = CreateEventW(NULL, TRUE, FALSE, NULL);
    return *child != INVALID_HANDLE_VALUE && s->event != NULL;
}

static void close_stream(Stream *s)
{
    if (s->pipe != NULL) {
        if (s->pending) {   /* the read must end before its buffer goes */
            DWORD n;
            CancelIoEx(s->pipe, &s->ov);
            GetOverlappedResult(s->pipe, &s->ov, &n, TRUE);
            s->pending = false;
        }
        CloseHandle(s->pipe);
        s->pipe = NULL;
    }
    if (s->event != NULL) {
        CloseHandle(s->event);
        s->event = NULL;
    }
}

static void start_read(Stream *s)
{
    memset(&s->ov, 0, sizeof s->ov);
    s->ov.hEvent = s->event;
    if (ReadFile(s->pipe, s->buf, sizeof s->buf, NULL, &s->ov) ||
        GetLastError() == ERROR_IO_PENDING) {
        s->pending = true;   /* done or under way: GetOverlappedResult tells */
    } else {
        close_stream(s);   /* the child closed it (broken pipe) */
    }
}

/* Delivers what the stream has read, as long as reads complete at once. */
static void drain(Stream *s, PlatProcessStream stream, PlatProcessOutputFn fn, void *user)
{
    while (s->pipe != NULL && s->pending) {
        DWORD n = 0;
        if (!GetOverlappedResult(s->pipe, &s->ov, &n, FALSE)) {
            if (GetLastError() != ERROR_IO_INCOMPLETE) {
                s->pending = false;
                close_stream(s);   /* broken pipe: the end of its output */
            }
            return;
        }
        s->pending = false;
        if (n > 0) {
            fn(stream, s->buf, n, user);
        }
        start_read(s);
    }
}

/* ---- Public API ------------------------------------------------------------ */

/* the child's stdin: the file `path` (UTF-8), or the null device */
static HANDLE open_input(const char *path)
{
    SECURITY_ATTRIBUTES inherit;
    wchar_t *name = path ? win_wide(path) : NULL;
    HANDLE h;
    inherit.nLength = sizeof inherit;
    inherit.lpSecurityDescriptor = NULL;
    inherit.bInheritHandle = TRUE;
    if (path && !name) {
        return INVALID_HANDLE_VALUE;
    }
    h = CreateFileW(name ? name : L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                    &inherit, OPEN_EXISTING, 0, NULL);
    core_free(name);
    return h;
}

static HANDLE create_job(void)
{
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits;
    HANDLE job = CreateJobObjectW(NULL, NULL);
    if (job == NULL) {
        return NULL;
    }
    memset(&limits, 0, sizeof limits);
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof limits);
    return job;
}

/* Adds `h` to the handles the child inherits (once: the list may not repeat one). */
static void inherit_handle(HANDLE *list, size_t *count, HANDLE h)
{
    size_t i;
    for (i = 0; i < *count; i++) {
        if (list[i] == h) {
            return;
        }
    }
    list[(*count)++] = h;
}

PlatProcess *plat_process_spawn(const PlatProcessDesc *desc, CoreError *err)
{
    enum { MAX_SHARED = 8 };
    HANDLE child_out = INVALID_HANDLE_VALUE, child_err = INVALID_HANDLE_VALUE;
    HANDLE null_in = INVALID_HANDLE_VALUE;
    HANDLE inherited[3 + MAX_SHARED];
    size_t inherited_count = 0, i, shared_count = 0;
    LPPROC_THREAD_ATTRIBUTE_LIST attributes = NULL;
    SIZE_T attributes_size = 0;
    STARTUPINFOEXW si;
    PROCESS_INFORMATION pi;
    wchar_t *program = NULL, *line = NULL, *dir = NULL;
    CoreArray environment;
    PlatProcess *p = CORE_NEW(PlatProcess);
    bool ok = false;

    CORE_ASSERT(desc->argv && desc->argv[0]);
    core_array_init(&environment, sizeof(wchar_t));
    program = resolve_program(desc->argv[0], desc->env, err);
    if (program == NULL) {
        goto cleanup;
    }
    for (i = 0; desc->shared != NULL && desc->shared[i] != NULL; i++) {
        shared_count++;
    }
    if (shared_count > MAX_SHARED) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT, "too much shared memory for %s",
                       desc->argv[0]);
        goto cleanup;
    }
    if (desc->working_dir != NULL) {
        DWORD a;
        dir = win_wide(desc->working_dir);
        a = GetFileAttributesW(dir);
        if (a == INVALID_FILE_ATTRIBUTES || (a & FILE_ATTRIBUTE_DIRECTORY) == 0) {
            core_error_set(err, CORE_STATUS_NOT_FOUND, "cannot execute '%s': no directory '%s'",
                           desc->argv[0], desc->working_dir);
            goto cleanup;
        }
    }
    line = command_line(desc->argv);
    build_environment(desc->env, &environment);

    null_in = open_input(desc->stdin_path);
    if (null_in == INVALID_HANDLE_VALUE ||
        !make_pipe(&p->streams[PLAT_PROCESS_STDOUT], &child_out) ||
        (!desc->merge_stderr && !make_pipe(&p->streams[PLAT_PROCESS_STDERR], &child_err))) {
        win_last_error(err, "cannot create pipes for", desc->argv[0]);
        goto cleanup;
    }
    if (desc->merge_stderr) {
        child_err = child_out;
    }
    inherit_handle(inherited, &inherited_count, null_in);
    inherit_handle(inherited, &inherited_count, child_out);
    inherit_handle(inherited, &inherited_count, child_err);
    for (i = 0; i < shared_count; i++) {
        HANDLE h = win_shared_handle(desc->shared[i]);
        SetHandleInformation(h, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
        inherit_handle(inherited, &inherited_count, h);
    }

    InitializeProcThreadAttributeList(NULL, 1, 0, &attributes_size);
    attributes = (LPPROC_THREAD_ATTRIBUTE_LIST)core_alloc(attributes_size);
    if (!InitializeProcThreadAttributeList(attributes, 1, 0, &attributes_size) ||
        !UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited,
                                   inherited_count * sizeof(HANDLE), NULL, NULL)) {
        win_last_error(err, "cannot start", desc->argv[0]);
        core_free(attributes);
        attributes = NULL;
        goto cleanup;
    }
    memset(&si, 0, sizeof si);
    si.StartupInfo.cb = sizeof si;
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = null_in;
    si.StartupInfo.hStdOutput = child_out;
    si.StartupInfo.hStdError = child_err;
    si.lpAttributeList = attributes;

    p->job = create_job();
    if (p->job == NULL) {
        win_last_error(err, "cannot start", desc->argv[0]);
        goto cleanup;
    }
    /* Suspended until it is in the job, so nothing it starts escapes. */
    if (!CreateProcessW(program, line, NULL, NULL, TRUE,
                        CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT |
                            CREATE_SUSPENDED | CREATE_NO_WINDOW,
                        environment.data, dir, &si.StartupInfo, &pi)) {
        win_last_error(err, "cannot execute", desc->argv[0]);
        goto cleanup;
    }
    if (!AssignProcessToJobObject(p->job, pi.hProcess)) {
        win_last_error(err, "cannot start", desc->argv[0]);
        TerminateProcess(pi.hProcess, WIN_KILLED_EXIT_CODE);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        goto cleanup;
    }
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    p->process = pi.hProcess;
    for (i = 0; i < CORE_ARRAY_COUNT(p->streams); i++) {
        if (p->streams[i].pipe != NULL) {
            start_read(&p->streams[i]);
        }
    }
    ok = true;

cleanup:
    for (i = 0; i < shared_count; i++) {
        SetHandleInformation(win_shared_handle(desc->shared[i]), HANDLE_FLAG_INHERIT, 0);
    }
    if (attributes != NULL) {
        DeleteProcThreadAttributeList(attributes);
        core_free(attributes);
    }
    /* the child's ends: only it holds them now, so its exit breaks the pipes */
    if (child_err != INVALID_HANDLE_VALUE && child_err != child_out) {
        CloseHandle(child_err);
    }
    if (child_out != INVALID_HANDLE_VALUE) {
        CloseHandle(child_out);
    }
    if (null_in != INVALID_HANDLE_VALUE) {
        CloseHandle(null_in);
    }
    core_array_fini(&environment);
    core_free(program);
    core_free(line);
    core_free(dir);
    if (!ok) {
        for (i = 0; i < CORE_ARRAY_COUNT(p->streams); i++) {
            close_stream(&p->streams[i]);
        }
        if (p->job != NULL) {
            CloseHandle(p->job);
        }
        core_free(p);
        return NULL;
    }
    return p;
}

static void try_reap(PlatProcess *p, DWORD timeout_ms)
{
    DWORD code = 0;
    if (p->exited || WaitForSingleObject(p->process, timeout_ms) != WAIT_OBJECT_0) {
        return;
    }
    GetExitCodeProcess(p->process, &code);
    p->exited = true;
    p->exit_code = (int)code;
}

static DWORD remaining_ms(uint64_t deadline)
{
    uint64_t now = plat_time_ns();
    return now >= deadline ? 0
                           : (DWORD)CORE_MIN((deadline - now + 999999u) / 1000000u,
                                             (uint64_t)(INFINITE - 1));
}

bool plat_process_pump(PlatProcess *p, uint64_t timeout_ns, PlatProcessOutputFn fn, void *user)
{
    uint64_t deadline = plat_time_ns() + timeout_ns;

    for (;;) {
        HANDLE events[2];
        DWORD count = 0;
        size_t i;

        for (i = 0; i < CORE_ARRAY_COUNT(p->streams); i++) {
            drain(&p->streams[i], (PlatProcessStream)i, fn, user);
            if (p->streams[i].pipe != NULL) {
                events[count++] = p->streams[i].event;
            }
        }
        if (count == 0) {
            /* All output delivered: wait for the exit within the timeout. A
             * process may close its output and keep running for a while. */
            try_reap(p, remaining_ms(deadline));
            return p->exited;
        }
        if (plat_time_ns() >= deadline) {
            return false;
        }
        WaitForMultipleObjects(count, events, FALSE, remaining_ms(deadline));
    }
}

void plat_process_kill(PlatProcess *p)
{
    if (!p->exited) {
        TerminateJobObject(p->job, WIN_KILLED_EXIT_CODE);
    }
}

int plat_process_exit_code(const PlatProcess *p)
{
    CORE_ASSERT(p->exited);
    return p->exit_code;
}

void plat_process_destroy(PlatProcess *p)
{
    size_t i;
    if (!p) {
        return;
    }
    plat_process_kill(p);
    try_reap(p, INFINITE);
    for (i = 0; i < CORE_ARRAY_COUNT(p->streams); i++) {
        close_stream(&p->streams[i]);
    }
    CloseHandle(p->process);
    CloseHandle(p->job);   /* kills what is left of the tree */
    core_free(p);
}

static UINT g_console_code_page;

static void restore_console(void)
{
    SetConsoleOutputCP(g_console_code_page);
}

/* Whether the standard handle leads somewhere (a console, a file, a pipe). */
static bool has_std_handle(DWORD which)
{
    HANDLE h = GetStdHandle(which);
    return h != NULL && h != INVALID_HANDLE_VALUE && GetFileType(h) != FILE_TYPE_UNKNOWN;
}

/* A windowed program (no console of its own) started from a console writes
 * to that console, where nothing else was given for stdout or stderr. */
static void attach_parent_console(void)
{
    bool out = has_std_handle(STD_OUTPUT_HANDLE), err = has_std_handle(STD_ERROR_HANDLE);
    if ((out && err) || GetConsoleWindow() != NULL || !AttachConsole(ATTACH_PARENT_PROCESS)) {
        return;
    }
    if (!out) {
        freopen("CONOUT$", "w", stdout);
    }
    if (!err) {
        freopen("CONOUT$", "w", stderr);
    }
}

void plat_stdio_utf8(void)
{
    UINT page;
    attach_parent_console();
    page = GetConsoleOutputCP();   /* 0 without a console */
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stderr), _O_BINARY);
    if (page != 0 && page != CP_UTF8 && g_console_code_page == 0 && SetConsoleOutputCP(CP_UTF8)) {
        g_console_code_page = page;
        atexit(restore_console);
    }
}

bool plat_env_get(const char *name, CoreStrBuf *out)
{
    wchar_t *wide = win_wide(name);
    DWORD n = GetEnvironmentVariableW(wide, NULL, 0);
    wchar_t *value;
    if (n == 0) {
        core_free(wide);
        return false;
    }
    value = (wchar_t *)core_alloc(n * sizeof(wchar_t));
    n = GetEnvironmentVariableW(wide, value, n);
    win_append_utf8(out, value);
    core_free(value);
    core_free(wide);
    return true;
}

CoreStatus plat_shell_open(const char *path, CoreError *err)
{
    wchar_t *wide = win_wide(path);
    wchar_t *c;
    INT_PTR result;
    for (c = wide; *c; c++) {
        if (*c == L'/') {
            *c = L'\\';   /* the shell wants Windows' separators */
        }
    }
    result = (INT_PTR)ShellExecuteW(NULL, L"open", wide, NULL, NULL, SW_SHOWNORMAL);
    core_free(wide);
    /* above 32 is success; below, the codes match the system's errors */
    return result > 32 ? CORE_STATUS_OK : win_error(err, (DWORD)result, "cannot open", path);
}
