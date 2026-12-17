/*
 * z51/z51_runner.c - The runner of files through external commands (see z51_runner.h).
 */
#include "z51/z51_runner.h"

#include "core/alloc.h"
#include "core/array.h"
#include "core/checksum.h"
#include "core/path.h"
#include "plat/fs.h"
#include "plat/process.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct Z51CommandRunner {
    char *project, *tools, *cache;
    char *refuse;   /* why nothing runs, or NULL */
    CoreArray inputs;   /* char *: the inputs found */
};

Z51CommandRunner *z51_runner_create(const char *project, const char *tools, const char *cache,
                                    const char *refuse)
{
    Z51CommandRunner *u = core_alloc(sizeof *u);
    u->project = project ? core_str_dup(project) : NULL;
    u->tools = tools ? core_str_dup(tools) : NULL;
    u->cache = core_str_dup(cache);
    u->refuse = refuse ? core_str_dup(refuse) : NULL;
    core_array_init(&u->inputs, sizeof(char *));
    return u;
}

void z51_runner_destroy(Z51CommandRunner *u)
{
    if (!u) {
        return;
    }
    for (size_t i = 0; i < u->inputs.count; i++) {
        core_free(*CORE_ARRAY_AT(&u->inputs, char *, i));
    }
    core_array_fini(&u->inputs);
    core_free(u->project);
    core_free(u->tools);
    core_free(u->cache);
    core_free(u->refuse);
    core_free(u);
}

size_t z51_runner_input_count(const Z51CommandRunner *u)
{
    return u->inputs.count;
}

const char *z51_runner_input(const Z51CommandRunner *u, size_t i)
{
    return *CORE_ARRAY_AT(&u->inputs, char *, i);
}

static char *message(const char *fmt, ...) CORE_PRINTF_FMT(1, 2);
static char *message(const char *fmt, ...)
{
    CoreStrBuf m;
    va_list args;
    core_strbuf_init(&m);
    va_start(args, fmt);
    core_strbuf_append_vfmt(&m, fmt, args);
    va_end(args);
    return core_strbuf_detach(&m);
}

/* whether a command's word names a file or a folder (an input): as it is when absolute, else
 * the first of dirs/word, then of the project's folder (z51c's: the current one); its whole
 * path into `path` */
static bool find_input(const Z51CommandRunner *u, const Z51Command *c, const char *word,
                       CoreStrBuf *path, bool *is_dir)
{
    PlatFileInfo info;
    CoreStr w = core_str_from_cstr(word);
    bool absolute = core_path_is_absolute(w);
    for (int i = 0; i <= (absolute ? 0 : c->ndirs); i++) {
        core_strbuf_clear(path);
        if (!absolute) {
            core_strbuf_append_cstr(path,
                                    i < c->ndirs ? c->dirs[i] : u->project ? u->project : ".");
        }
        core_path_append(path, w);
        core_path_normalize(path);   /* "build/gg/../../res": found before build/ is made */
        if (w.len > 0 && plat_file_info(core_strbuf_cstr(path), &info, NULL) == CORE_STATUS_OK) {
            *is_dir = info.is_dir;
            return true;
        }
    }
    return false;
}

static int by_name(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static bool list_name(const char *name, bool is_dir, void *user)
{
    if (!is_dir) {
        *(char **)core_array_push((CoreArray *)user) = core_str_dup(name);
    }
    return true;
}

/* the input's content into the hash: a file's bytes; a folder's files (not its folders), by
 * name, each name and bytes */
static void hash_input(CoreSha1 *sha, const char *path, bool is_dir)
{
    char *data;
    size_t size;
    if (!is_dir) {
        if (plat_file_read_all(path, &data, &size, NULL) == CORE_STATUS_OK) {
            core_sha1_update(sha, data, size);
            core_free(data);
        }
        return;
    }
    CoreArray names;
    CoreStrBuf file;
    core_array_init(&names, sizeof(char *));
    core_strbuf_init(&file);
    plat_dir_list(path, list_name, &names, NULL);
    qsort(names.data, names.count, sizeof(char *), by_name);
    for (size_t i = 0; i < names.count; i++) {
        const char *name = *CORE_ARRAY_AT(&names, char *, i);
        core_sha1_update(sha, name, strlen(name) + 1);
        core_strbuf_clear(&file);
        core_strbuf_append_cstr(&file, path);
        core_path_append(&file, core_str_from_cstr(name));
        hash_input(sha, core_strbuf_cstr(&file), false);
        core_free((char *)name);
    }
    core_array_fini(&names);
    core_strbuf_fini(&file);
}

static void find_program(const Z51CommandRunner *u, const char *name, CoreStrBuf *out);

/* A command's words with its inputs' whole paths, and the inputs (each a path and whether it
 * is a folder). */
typedef struct {
    char **words[Z51_MAX_COMMANDS];   /* each core_alloc'd, NULL-ended */
    CoreArray inputs;                        /* Input */
} Resolved;

typedef struct {
    char *path;
    bool is_dir;
} Input;

/* the cache's file of these commands on these inputs (and on their programs as they are: one
 * of the project's or RIDE51's tools changed, its size or its time, runs again) */
static void cache_path(const Z51CommandRunner *u, const Z51Command *c, const Resolved *res,
                       CoreStrBuf *out)
{
    CoreSha1 sha;
    uint8_t digest[CORE_SHA1_SIZE];
    CoreStrBuf program;
    PlatFileInfo info;
    core_sha1_init(&sha);
    core_strbuf_init(&program);
    for (int i = 0; i < c->ncommands; i++) {
        for (int k = 0; c->argv[i][k]; k++) {
            core_sha1_update(&sha, c->argv[i][k], strlen(c->argv[i][k]) + 1);
        }
        find_program(u, c->argv[i][0], &program);
        if (plat_file_info(core_strbuf_cstr(&program), &info, NULL) == CORE_STATUS_OK) {
            core_sha1_update(&sha, &info.size, sizeof info.size);
            core_sha1_update(&sha, &info.mtime_ns, sizeof info.mtime_ns);
        }
        core_sha1_update(&sha, "|", 1);
    }
    core_strbuf_fini(&program);
    for (size_t i = 0; i < res->inputs.count; i++) {
        const Input *in = CORE_ARRAY_AT(&res->inputs, Input, i);
        hash_input(&sha, in->path, in->is_dir);
    }
    core_sha1_final(&sha, digest);
    core_strbuf_clear(out);
    core_strbuf_append_cstr(out, u->cache);
    core_strbuf_append_char(out, '/');
    for (int i = 0; i < CORE_SHA1_SIZE; i++) {
        core_strbuf_append_fmt(out, "%02x", digest[i]);
    }
}

#if defined(CORE_OS_WINDOWS)
#define EXE ".exe"
#else
#define EXE ""
#endif

/* a command's program: the project's tools/, RIDE51's, else the bare name (the PATH) */
static void find_program(const Z51CommandRunner *u, const char *name, CoreStrBuf *out)
{
    const char *roots[2] = { u->project ? u->project : ".", u->tools };
    PlatFileInfo info;
    for (int i = 0; i < 2; i++) {
        if (!roots[i] || strchr(name, '/') || strchr(name, '\\')) {
            continue;
        }
        core_strbuf_clear(out);
        core_strbuf_append_cstr(out, roots[i]);
        if (i == 0) {
            core_path_append(out, CORE_STR_LIT("tools"));
        }
        core_path_append(out, core_str_from_cstr(name));
        core_strbuf_append_cstr(out, EXE);
        if (plat_file_info(core_strbuf_cstr(out), &info, NULL) == CORE_STATUS_OK && !info.is_dir) {
            return;
        }
    }
    core_strbuf_clear(out);
    core_strbuf_append_cstr(out, name);
}

typedef struct {
    CoreStrBuf out, err;
} Captured;

static void collect(PlatProcessStream stream, const char *data, size_t len, void *user)
{
    Captured *c = user;
    core_strbuf_append(stream == PLAT_PROCESS_STDOUT ? &c->out : &c->err, data, len);
}

/* the last line of a command's errors with text, for a message */
static void last_line(const CoreStrBuf *err, CoreStrBuf *line)
{
    const char *s = core_strbuf_cstr(err);
    size_t e = err->len;
    while (e && (s[e - 1] == '\n' || s[e - 1] == '\r' || s[e - 1] == ' ')) {
        e--;
    }
    size_t b = e;
    while (b && s[b - 1] != '\n') {
        b--;
    }
    core_strbuf_clear(line);
    core_strbuf_append(line, s + b, e - b);
}

/* a command (its words), its standard input `in` (NULL: none); its output into c->out; false
 * and *error why not */
static bool run_one(const Z51CommandRunner *u, char *const *words, const char *in,
                    Captured *cap, char **error)
{
    const char *argv[64];
    CoreStrBuf program, line;
    CoreError err;
    int n = 0;
    bool ok = false;
    core_strbuf_init(&program);
    core_strbuf_init(&line);
    find_program(u, words[0], &program);
    argv[n++] = core_strbuf_cstr(&program);
    for (int k = 1; words[k] && n < 63; k++) {
        argv[n++] = words[k];
    }
    argv[n] = NULL;
    PlatProcessDesc desc;
    memset(&desc, 0, sizeof desc);
    desc.argv = argv;
    desc.working_dir = u->project;
    desc.stdin_path = in;
    PlatProcess *p = plat_process_spawn(&desc, &err);
    if (!p) {
        *error = message("%s: %s", words[0], err.message);
        goto done;
    }
    while (!plat_process_pump(p, 100000000u, collect, cap)) {
    }
    int code = plat_process_exit_code(p);
    plat_process_destroy(p);
    if (code != 0) {
        last_line(&cap->err, &line);
        *error = message("%s: %s", words[0],
                         line.len ? core_strbuf_cstr(&line) : "it ended with an error");
        goto done;
    }
    ok = true;
done:
    core_strbuf_fini(&program);
    core_strbuf_fini(&line);
    return ok;
}

/* c's words with their inputs' whole paths, the inputs noted (the runner's too: a build's
 * dependencies) */
static void resolve(Z51CommandRunner *u, const Z51Command *c, Resolved *res)
{
    CoreStrBuf path;
    core_strbuf_init(&path);
    core_array_init(&res->inputs, sizeof(Input));
    for (int i = 0; i < c->ncommands; i++) {
        int n = 0;
        while (c->argv[i][n]) {
            n++;
        }
        res->words[i] = core_alloc(sizeof(char *) * (size_t)(n + 1));
        for (int k = 0; k < n; k++) {
            bool is_dir = false;
            bool found = k > 0 && find_input(u, c, c->argv[i][k], &path, &is_dir);
            res->words[i][k] = core_str_dup(found ? core_strbuf_cstr(&path) : c->argv[i][k]);
            if (found) {
                Input *in = core_array_push(&res->inputs);
                in->path = core_str_dup(core_strbuf_cstr(&path));
                in->is_dir = is_dir;
                bool known = false;
                for (size_t j = 0; j < u->inputs.count; j++) {
                    known |= !strcmp(*CORE_ARRAY_AT(&u->inputs, char *, j), in->path);
                }
                if (!known) {
                    *(char **)core_array_push(&u->inputs) = core_str_dup(in->path);
                }
            }
        }
        res->words[i][n] = NULL;
    }
    core_strbuf_fini(&path);
}

static void resolved_fini(const Z51Command *c, Resolved *res)
{
    for (int i = 0; i < c->ncommands; i++) {
        for (int k = 0; res->words[i][k]; k++) {
            core_free(res->words[i][k]);
        }
        core_free(res->words[i]);
    }
    for (size_t i = 0; i < res->inputs.count; i++) {
        core_free(CORE_ARRAY_AT(&res->inputs, Input, i)->path);
    }
    core_array_fini(&res->inputs);
}

char *z51_runner_run(void *user, const Z51Command *c, size_t *length, char **error)
{
    Z51CommandRunner *u = user;
    CoreStrBuf cached, chain;
    Resolved res;
    char *result = NULL;
    if (c->ncommands > Z51_MAX_COMMANDS) {
        *error = message("more than %d commands in a row", Z51_MAX_COMMANDS);
        return NULL;
    }
    core_strbuf_init(&cached);
    core_strbuf_init(&chain);
    resolve(u, c, &res);
    if (c->found && res.inputs.count > 0) {
        *c->found = core_str_dup(CORE_ARRAY_AT(&res.inputs, Input, 0)->path);
    }
    cache_path(u, c, &res, &cached);
    size_t size;
    if (plat_file_read_all(core_strbuf_cstr(&cached), &result, &size, NULL) == CORE_STATUS_OK) {
        *length = size;   /* (made before from these inputs) */
        goto done;
    }
    result = NULL;
    if (u->refuse) {
        *error = message("%s: %s", c->argv[0][0], u->refuse);
        goto done;
    }
    plat_dir_create_all(u->cache, NULL);
    core_strbuf_append_cstr(&chain, core_strbuf_cstr(&cached));
    core_strbuf_append_cstr(&chain, ".in");
    Captured cap;
    core_strbuf_init(&cap.out);
    core_strbuf_init(&cap.err);
    for (int i = 0; i < c->ncommands; i++) {
        const char *in = NULL;
        if (i > 0) {   /* the last one's output, the next one's input */
            if (plat_file_write_atomic(core_strbuf_cstr(&chain), cap.out.data ? cap.out.data : "",
                                       cap.out.len, NULL) != CORE_STATUS_OK) {
                *error = message("cannot write %s", core_strbuf_cstr(&chain));
                break;
            }
            in = core_strbuf_cstr(&chain);
        }
        core_strbuf_clear(&cap.out);
        core_strbuf_clear(&cap.err);
        if (!run_one(u, res.words[i], in, &cap, error)) {
            break;
        }
        if (i == c->ncommands - 1) {
            plat_file_write_atomic(core_strbuf_cstr(&cached), cap.out.data ? cap.out.data : "",
                                   cap.out.len, NULL);
            *length = cap.out.len;
            result = core_strbuf_detach(&cap.out);
        }
    }
    plat_file_remove(core_strbuf_cstr(&chain), NULL);
    core_strbuf_fini(&cap.out);
    core_strbuf_fini(&cap.err);
done:
    resolved_fini(c, &res);
    core_strbuf_fini(&cached);
    core_strbuf_fini(&chain);
    return result;
}
