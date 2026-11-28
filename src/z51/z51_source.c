/*
 * z51/z51_source.c - Source files and units: reading through the reader, lines.
 */
#include "z51/z51_internal.h"

#include "core/alloc.h"
#include "core/path.h"
#include "core/str.h"

#include <string.h>

int z51_add_file(Z51 *r, const char *path, char *text, size_t len)
{
    r->files = z51_grow(r->files, &r->capfiles, r->nfiles + 1, sizeof *r->files);
    Z51SourceFile *f = &r->files[r->nfiles];
    memset(f, 0, sizeof *f);
    f->path = core_str_dup(path);
    f->text = text, f->len = len;
    int n = 1;
    for (size_t i = 0; i < len; i++) {
        if (text[i] == '\n') {
            n++;
        }
    }
    f->line_at = core_alloc(sizeof(size_t) * (size_t)(n + 1));
    f->line_at[0] = 0;
    int k = 1;
    for (size_t i = 0; i < len; i++) {
        if (text[i] == '\n') {
            f->line_at[k++] = i + 1;
        }
    }
    f->nlines = n;
    return r->nfiles++;
}

/* a file by its path: read once */
int z51_load_file(Z51 *r, const char *path)
{
    for (int i = 0; i < r->nfiles; i++) {
        if (!strcmp(r->files[i].path, path)) {
            return i;
        }
    }
    size_t n;
    char *t = r->reader(r->reader_user, path, &n);
    if (!t) {
        return -1;
    }
    char *copy = core_alloc(n + 1);
    memcpy(copy, t, n);
    copy[n] = 0;
    core_free(t);
    return z51_add_file(r, path, copy, n);
}

/* a file a program names: relative to the file that names it, then to the project's folders */
int z51_find_file(Z51 *r, int from, const char *name)
{
    CoreStr given = core_str_from_cstr(name);
    CoreStrBuf path;
    int f = -1;
    if (core_path_is_absolute(given)) {
        return z51_load_file(r, name);
    }
    core_strbuf_init(&path);
    for (int i = -1; f < 0 && i < r->npaths; i++) {
        core_strbuf_clear(&path);
        if (i < 0) {
            core_strbuf_append_str(
                &path, core_path_parent(core_str_from_cstr(from >= 0 ? r->files[from].path : "")));
        } else {
            core_strbuf_append_cstr(&path, r->paths[i]);
        }
        core_path_append(&path, given);
        f = z51_load_file(r, core_strbuf_cstr(&path));
    }
    core_strbuf_fini(&path);
    return f;
}

/* a source line's text, without its newline */
void z51_line_text(const Z51 *r, int file, int line, char *out, size_t n)
{
    out[0] = 0;
    if (file < 0 || file >= r->nfiles) {
        return;
    }
    const Z51SourceFile *f = &r->files[file];
    if (line < 1 || line > f->nlines) {
        return;
    }
    size_t s = f->line_at[line - 1], e = s;
    while (e < f->len && f->text[e] != '\n' && f->text[e] != '\r') {
        e++;
    }
    while (s < e && (f->text[s] == ' ' || f->text[s] == '\t')) {
        s++;
    }
    size_t len = e - s < n - 1 ? e - s : n - 1;
    memcpy(out, f->text + s, len);
    out[len] = 0;
}

/* one more line in a unit's text: the number it has there */
int z51_unit_line(Z51 *r, int u, const char *s, size_t n, int file, int line)
{
    Z51Unit *un = &r->units[u];
    if (un->len + n + 2 > un->cap) {
        un->cap = (un->len + n + 2) * 2;
        un->pp = core_realloc(un->pp, un->cap);
    }
    memcpy(un->pp + un->len, s, n);
    un->len += n;
    un->pp[un->len++] = '\n';
    un->pp[un->len] = 0;
    un->map = z51_grow(un->map, &un->capmap, un->nmap + 1, sizeof *un->map);
    un->map[un->nmap++] = (Z51SourcePos){ file, line, r->pp_copy };
    return un->nmap;
}
