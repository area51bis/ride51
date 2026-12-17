/*
 * ide/build/IDEResources.cpp - A project's resources (see IDEResources.h).
 */
#include "ide/build/IDEResources.h"

#include "core/path.h"
#include "core/str.h"
#include "plat/fs.h"

#include <string.h>

static bool hasPattern(const char *name, size_t length)
{
    for (size_t i = 0; i < length; i++) {
        if (name[i] == '*' || name[i] == '?') {
            return true;
        }
    }
    return false;
}

bool IDEResources::match(const char *pattern, const char *name)
{
    if (name[0] == '.' && pattern[0] != '.') {
        return false;   /* hidden names only by name */
    }
    const char *star = NULL, *after = NULL;
    while (*name) {
        if (*pattern == '*') {
            star = pattern++;
            after = name;
        } else if (*pattern == '?' || *pattern == *name) {
            pattern++;
            name++;
        } else if (star != NULL) {
            pattern = star + 1;
            name = ++after;
        } else {
            return false;
        }
    }
    while (*pattern == '*') {
        pattern++;
    }
    return *pattern == '\0';
}

void IDEResources::root(const char *entry, UIString *out)
{
    const char *p = entry, *end = entry + strlen(entry), *rootEnd = end;
    while (p < end) {
        const char *slash = p;
        while (slash < end && *slash != '/' && *slash != '\\') {
            slash++;
        }
        if (hasPattern(p, (size_t)(slash - p))) {
            rootEnd = p > entry ? p - 1 : p;
            break;
        }
        p = slash < end ? slash + 1 : end;
    }
    out->set(entry, (size_t)(rootEnd - entry));
}

/* The names in `dir` without hidden ones, files and folders apart. */
struct Listing {
    UIStringList names;
    UIStringList dirs;
};

/* `list` in the order of its bytes (a folder's names come in the file system's order). */
static void sorted(UIStringList *list)
{
    for (int i = 1; i < list->count(); i++) {
        UIString name(list->at(i).cStr());
        int      k = i;
        while (k > 0 && strcmp(list->at(k - 1).cStr(), name.cStr()) > 0) {
            list->set(k, list->at(k - 1).cStr());
            k--;
        }
        list->set(k, name.cStr());
    }
}

static bool listed(const char *name, bool isDir, void *user)
{
    Listing &l = *(Listing *)user;
    if (name[0] != '.') {
        (isDir ? l.dirs : l.names).add(name);
    }
    return true;
}

static void list(const char *dir, UIStringList *files, UIStringList *dirs)
{
    Listing l;
    plat_dir_list(dir, listed, &l, NULL);
    sorted(&l.names);
    sorted(&l.dirs);
    files->assign(l.names);
    dirs->assign(l.dirs);
}

static void join(const char *a, const char *b, UIString *out)
{
    CoreStrBuf path;
    core_strbuf_init(&path);
    core_strbuf_append_cstr(&path, a);
    if (a[0] != '\0') {
        core_path_append(&path, core_str_from_cstr(b));
    } else {
        core_strbuf_append_cstr(&path, b);
    }
    out->set(core_strbuf_cstr(&path));
    core_strbuf_fini(&path);
}

void IDEResources::add(const char *from, const char *to)
{
    _from.add(from);
    _to.add(to);
    _root.add(_standsFor.cStr());
    _walkedRoot.add(_walked.cStr());
}

/* The folder `from`, all it has, as dist's `to`. */
void IDEResources::addTree(const char *from, const char *to)
{
    UIStringList files, dirs;
    UIString     a, b;
    list(from, &files, &dirs);
    for (int i = 0; i < files.count(); i++) {
        join(from, files.at(i).cStr(), &a);
        join(to, files.at(i).cStr(), &b);
        add(a.cStr(), b.cStr());
    }
    for (int i = 0; i < dirs.count(); i++) {
        join(from, dirs.at(i).cStr(), &a);
        join(to, dirs.at(i).cStr(), &b);
        addTree(a.cStr(), b.cStr());
    }
}

/* What `parts` from `part` name in `dir`: each to dist with its name. */
void IDEResources::walk(const char *dir, const char *to, const UIStringList &parts, int part)
{
    UIStringList files, dirs;
    UIString     path;
    const char  *pattern = parts.at(part).cStr();
    bool         last = part + 1 == parts.count();
    list(dir, &files, &dirs);
    if (strcmp(pattern, "**") == 0) {   /* no folder, or one more */
        if (last) {
            for (int i = 0; i < files.count(); i++) {
                join(dir, files.at(i).cStr(), &path);
                add(path.cStr(), files.at(i).cStr());
            }
        } else {
            walk(dir, to, parts, part + 1);
        }
        for (int i = 0; i < dirs.count(); i++) {
            join(dir, dirs.at(i).cStr(), &path);
            walk(path.cStr(), to, parts, part);
        }
        return;
    }
    for (int i = 0; last && i < files.count(); i++) {
        if (match(pattern, files.at(i).cStr())) {
            join(dir, files.at(i).cStr(), &path);
            add(path.cStr(), files.at(i).cStr());
        }
    }
    for (int i = 0; i < dirs.count(); i++) {
        if (match(pattern, dirs.at(i).cStr())) {
            join(dir, dirs.at(i).cStr(), &path);
            if (last) {
                addTree(path.cStr(), dirs.at(i).cStr());
            } else {
                walk(path.cStr(), to, parts, part + 1);
            }
        }
    }
}

/* The entry `full`, its root `start` (the variant's, where `_walked` says; its files' bases
 * under `_standsFor`). */
void IDEResources::expandEntry(const char *full, const char *start)
{
    PlatFileInfo info;
    size_t       rootLength = strlen(start);
    if (rootLength == strlen(full)) {   /* no pattern: the file or the folder itself */
        CoreStr  name = core_path_filename(core_str_from_cstr(_standsFor.cStr()));
        UIString to(name.ptr, name.len);
        if (plat_file_info(full, &info, NULL) == CORE_STATUS_OK) {
            if (info.is_dir) {
                addTree(full, to.cStr());
            } else {
                add(full, to.cStr());
            }
        }
    } else if (plat_file_info(start, &info, NULL) == CORE_STATUS_OK && info.is_dir) {
        UIStringList parts;
        const char  *p = full + rootLength + 1;
        while (*p) {
            const char *slash = strchr(p, '/');
            size_t      n = slash ? (size_t)(slash - p) : strlen(p);
            parts.add(UIString(p, n).cStr());
            p += slash ? n + 1 : n;
        }
        walk(start, "", parts, 0);
    }
}

bool IDEResources::expand(const char *dir, const UIStringList &entries, UIString *why,
                          const UIStringList *variants)
{
    int passes = 1 + (variants ? variants->count() : 0);
    _from.clear();
    _to.clear();
    _root.clear();
    _walkedRoot.clear();
    for (int pass = 0; pass < passes; pass++) {
        int found = _from.count();   /* those of the passes before */
        for (int e = 0; e < entries.count(); e++) {
            CoreStrBuf full, other;
            UIString   start;
            core_strbuf_init(&full);
            core_strbuf_init(&other);
            if (!core_path_is_absolute(core_str_from_cstr(entries.at(e).cStr()))) {
                core_strbuf_append_cstr(&full, dir);
            }
            core_path_append(&full, core_str_from_cstr(entries.at(e).cStr()));
            core_path_normalize(&full);
            root(core_strbuf_cstr(&full), &start);
            _standsFor = start;
            core_strbuf_append_cstr(&other, start.cStr());
            if (pass > 0) {   /* "res-snes" for "res", and what follows it */
                core_strbuf_append_fmt(&other, "-%s", variants->at(pass - 1).cStr());
            }
            _walked.set(core_strbuf_cstr(&other));
            core_strbuf_append_cstr(&other, full.data + start.length());
            expandEntry(core_strbuf_cstr(&other), _walked.cStr());
            core_strbuf_fini(&full);
            core_strbuf_fini(&other);
        }
        for (int v = found; v < _to.count(); v++) {   /* in the place of one before */
            for (int i = 0; i < found; i++) {
                if (strcmp(_to.at(i).cStr(), _to.at(v).cStr()) == 0) {
                    _from.set(i, _from.at(v).cStr());
                    _walkedRoot.set(i, _walkedRoot.at(v).cStr());
                    _from.removeAt(v);
                    _to.removeAt(v);
                    _root.removeAt(v);
                    _walkedRoot.removeAt(v);
                    v--;
                    break;
                }
            }
        }
    }
    for (int i = 0; i < _to.count(); i++) {   /* two files to one name */
        for (int k = i + 1; k < _to.count(); k++) {
            if (strcmp(_to.at(i).cStr(), _to.at(k).cStr()) == 0) {
                CoreStrBuf text;
                core_strbuf_init(&text);
                core_strbuf_append_fmt(&text, "resources: %s and %s would both be %s in dist",
                                       _from.at(i).cStr(), _from.at(k).cStr(),
                                       _to.at(i).cStr());
                why->set(core_strbuf_cstr(&text));
                core_strbuf_fini(&text);
                return false;
            }
        }
    }
    return true;
}
