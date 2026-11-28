#include "ui/UIDirectoryListing.h"

#include "core/array.h"
#include "core/path.h"
#include "core/str.h"
#include "plat/fs.h"

#include <stdlib.h>
#include <string.h>

/* What plat_dir_list collects. */
struct Collect {
    CoreArray   dirs;    /* UIString* */
    CoreArray   files;
    const char *patterns;
    bool        dirsOnly;
    bool        showHidden;
};

static bool collectEntry(const char *name, bool isDir, void *user)
{
    Collect *c = static_cast<Collect *>(user);
    UIString *copy;
    if (!c->showHidden && name[0] == '.') {
        return true;
    }
    if (!isDir && (c->dirsOnly || !UIDirectoryListing::matches(c->patterns, name))) {
        return true;
    }
    copy = new UIString(name);
    core_array_append(isDir ? &c->dirs : &c->files, &copy);
    return true;
}

static int foldAscii(int c)
{
    return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c;
}

/* By name ignoring ASCII case; names equal that way keep a stable order. */
static int compareNames(const void *a, const void *b)
{
    const unsigned char *x =
        reinterpret_cast<const unsigned char *>((*static_cast<UIString *const *>(a))->cStr());
    const unsigned char *y =
        reinterpret_cast<const unsigned char *>((*static_cast<UIString *const *>(b))->cStr());
    size_t i;
    for (i = 0; x[i] && foldAscii(x[i]) == foldAscii(y[i]); i++) {
    }
    if (foldAscii(x[i]) != foldAscii(y[i])) {
        return foldAscii(x[i]) - foldAscii(y[i]);
    }
    return strcmp(reinterpret_cast<const char *>(x), reinterpret_cast<const char *>(y));
}

/* Sorts the names into `out` and frees them. */
static void moveSorted(CoreArray *names, UIStringList *out)
{
    size_t i;
    qsort(names->data, names->count, sizeof(UIString *), compareNames);
    for (i = 0; i < names->count; i++) {
        UIString *name = *CORE_ARRAY_AT(names, UIString *, i);
        out->add(name->cStr());
        delete name;
    }
    core_array_fini(names);
}

UIDirectoryListing::UIDirectoryListing()
{
}

bool UIDirectoryListing::read(const char *dir, const char *patterns, bool dirsOnly,
                              bool showHidden, CoreError *err)
{
    Collect c;
    CoreStatus st;

    _dirs.clear();
    _files.clear();
    core_array_init(&c.dirs, sizeof(UIString *));
    core_array_init(&c.files, sizeof(UIString *));
    c.patterns = patterns ? patterns : "";
    c.dirsOnly = dirsOnly;
    c.showHidden = showHidden;
    st = plat_dir_list(dir, collectEntry, &c, err);
    moveSorted(&c.dirs, &_dirs);
    moveSorted(&c.files, &_files);
    if (st != CORE_STATUS_OK) {
        _dirs.clear();
        _files.clear();
        return false;
    }
    return true;
}

void UIDirectoryListing::resolve(const char *base, const char *path, UIString *out)
{
    CoreStrBuf buf;
    core_strbuf_init(&buf);
    core_strbuf_append_cstr(&buf, base);
    core_path_append(&buf, core_str_from_cstr(path));
    core_path_normalize(&buf);
    out->set(core_strbuf_cstr(&buf), buf.len);
    core_strbuf_fini(&buf);
}

bool UIDirectoryListing::hasWildcards(const char *text)
{
    return strpbrk(text, "*?") != NULL;
}

bool UIDirectoryListing::matches(const char *patterns, const char *name)
{
    CoreStr n = core_str_from_cstr(name);
    const char *p = patterns;

    if (!p || !*p) {
        return true;
    }
    for (;;) {
        const char *end = strchr(p, ';');
        size_t len = end ? (size_t)(end - p) : strlen(p);
        if (len > 0 && core_path_match(core_str_make(p, len), n, true)) {
            return true;
        }
        if (!end) {
            return false;
        }
        p = end + 1;
    }
}
