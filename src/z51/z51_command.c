/*
 * z51/z51_command.c - Files through external commands (D-102, D-133): `#include output "cmd"`,
 * `embed output "cmd"`. The commands' words made here; the runner the caller gives runs them.
 */
#include "z51/z51_internal.h"

#include "core/alloc.h"
#include "core/path.h"
#include "core/str.h"

#include <stdio.h>
#include <string.h>

void z51_set_runner(Z51 *r, Z51Runner runner, void *user)
{
    r->runner = runner;
    r->runner_user = user;
}

bool z51_file_is_output(const Z51 *r, int i)
{
    return i >= 0 && i < r->nfiles && r->files[i].output;
}

const char *z51_file_input(const Z51 *r, int i)
{
    return z51_file_is_output(r, i) ? r->files[i].input : NULL;
}

int z51_file_on_disk(const Z51 *r, int i, int *line, int *col)
{
    const Z51Insert *in;
    while (z51_file_is_output(r, i) && (in = z51_inserted_by(r, i)) != NULL) {
        i = in->file, *line = in->line, *col = in->col;
    }
    return i;
}


int z51_command_list(const char *s, char cmd[][400], int cap)
{
    int n = 0;
    for (;;) {
        while (*s == ' ' || *s == '\t' || *s == '\r') {
            s++;
        }
        const char *q = *s == '"' ? strchr(s + 1, '"') : NULL;
        if (!q || n == cap) {
            return -1;
        }
        snprintf(cmd[n++], 400, "%.*s", (int)(q - s - 1), s + 1);
        for (s = q + 1; *s == ' ' || *s == '\t' || *s == '\r'; s++) {
        }
        if (!*s || *s == '\n' || (s[0] == '/' && s[1] == '/')) {
            return n;
        }
        if (*s++ != '|') {
            return -1;
        }
    }
}

/* {name} in a command: the machine's name, a define's value ("1" for one without); false (and
 * an error) for a name that is neither */
static bool put_name(Z51 *r, CoreStrBuf *w, const char *name, size_t n, int u, int line, int col)
{
    if (n == 7 && !strncmp(name, "machine", 7)) {
        core_strbuf_append_cstr(w, r->profile->name);
        return true;
    }
    Z51Define *d = z51_find_define(r, name, n, u, line);
    if (!d) {
        z51_err_at(r, line, col, "{%.*s} in a command: not {machine} or a define", (int)n, name);
        return false;
    }
    core_strbuf_append_fmt(w, "%ld", d->has_value ? (long)d->value : 1L);
    return true;
}

/* a command's words into `words` (each core_alloc'd), NULL after the last; their count, or -1
 * after an error */
static int split_words(Z51 *r, const char *cmd, char **words, int cap, int u, int line, int col)
{
    int n = 0;
    const char *p = cmd;
    CoreStrBuf w;
    core_strbuf_init(&w);
    words[0] = NULL;
    for (;;) {
        while (*p == ' ' || *p == '\t') {
            p++;
        }
        if (!*p) {
            break;
        }
        core_strbuf_clear(&w);
        while (*p && *p != ' ' && *p != '\t') {
            if (*p == '\'') {   /* 'a b': one word, its spaces kept */
                const char *e = strchr(p + 1, '\'');
                if (!e) {
                    z51_err_at(r, line, col, "a command's ' is not closed");
                    n = -1;
                    goto done;
                }
                core_strbuf_append(&w, p + 1, (size_t)(e - p - 1));
                p = e + 1;
            } else if (*p == '{' && strchr(p, '}')) {
                const char *e = strchr(p, '}');
                if (!put_name(r, &w, p + 1, (size_t)(e - p - 1), u, line, col)) {
                    n = -1;
                    goto done;
                }
                p = e + 1;
            } else {
                core_strbuf_append_char(&w, *p++);
            }
        }
        if (n + 1 >= cap) {
            z51_err_at(r, line, col, "a command of more than %d words", cap - 1);
            n = -1;
            goto done;
        }
        words[n++] = core_str_dup(core_strbuf_cstr(&w));
        words[n] = NULL;
    }
    if (n == 0) {
        z51_err_at(r, line, col, "an empty command");
        n = -1;
    }
done:
    if (n < 0) {   /* (an error: the words made so far gone) */
        for (int i = 0; words[i]; i++) {
            core_free(words[i]);
        }
        words[0] = NULL;
    } else {
        words[n] = NULL;
    }
    core_strbuf_fini(&w);
    return n;
}

#define MAX_WORDS 32

int z51_command_output(Z51 *r, int from, const char *const *cmds, int ncmds, int u, int line,
                       int col)
{
    char *words[Z51_MAX_COMMANDS][MAX_WORDS];
    const char *const *argv[Z51_MAX_COMMANDS];
    int made = 0, f = -1;
    CoreStrBuf key, dir;
    core_strbuf_init(&key);
    core_strbuf_init(&dir);
    if (ncmds > Z51_MAX_COMMANDS) {   /* (the callers keep that many) */
        z51_err_at(r, line, col, "more than %d commands in a row", Z51_MAX_COMMANDS);
        goto done;
    }
    if (!r->runner) {
        z51_err_at(r, line, col, "%s: external commands run only in a build", cmds[0]);
        goto done;
    }
    core_strbuf_append_cstr(&key, "output");   /* its name: "output w w | w" */
    for (; made < ncmds; made++) {
        if (split_words(r, cmds[made], words[made], MAX_WORDS, u, line, col) < 0) {
            goto done;
        }
        argv[made] = (const char *const *)words[made];
        core_strbuf_append_cstr(&key, made ? " |" : "");
        for (int k = 0; words[made][k]; k++) {
            core_strbuf_append_fmt(&key, " %s", words[made][k]);
        }
    }
    for (int i = 0; i < r->nfiles; i++) {   /* the same commands: run once */
        if (r->files[i].output && !strcmp(r->files[i].path, core_strbuf_cstr(&key))) {
            f = i;
            goto done;
        }
    }
    {
        const char *dirs[64];
        int ndirs = 0;
        core_strbuf_append_str(
            &dir, core_path_parent(core_str_from_cstr(from >= 0 ? r->files[from].path : "")));
        dirs[ndirs++] = core_strbuf_cstr(&dir);
        for (int i = 0; i < r->npaths - r->nlibrary && ndirs < 64; i++) {   /* the project's */
            dirs[ndirs++] = r->paths[i];
        }
        char *found = NULL;
        Z51Command c = { dirs, ndirs, argv, ncmds, &found };
        size_t len = 0;
        char *error = NULL;
        char *out = r->runner(r->runner_user, &c, &len, &error);
        if (!out) {
            z51_err_at(r, line, col, "%s", error ? error : "the command failed");
            core_free(error);
            core_free(found);
            goto done;
        }
        char *copy = core_alloc(len + 1);   /* (the source's text ends in a 0) */
        memcpy(copy, out, len);
        copy[len] = 0;
        core_free(out);
        f = z51_add_file(r, core_strbuf_cstr(&key), copy, len);
        r->files[f].output = true;
        r->files[f].input = found;
    }
done:
    for (int i = 0; i < made; i++) {
        for (int k = 0; words[i][k]; k++) {
            core_free(words[i][k]);
        }
    }
    core_strbuf_fini(&key);
    core_strbuf_fini(&dir);
    return f;
}
