/*
 * emu/dos/dos_host.c - Drives on host directories, behind a sandbox.
 *
 * DOS names are found in listings of the host directories, never built
 * from what a program asks for: each host entry gets the 8.3 name DOS
 * sees (its own name in capitals when it is a valid 8.3 name, else a made
 * up one, NAME~N.EXT, numbered in the order of the host names so it is the
 * same every time), and a DOS path is followed name by name through those
 * listings. New entries are created with their 8.3 names. A path whose
 * real location (symbolic links resolved) is not inside the mounted
 * directory is not found, so nothing outside a mount can be read or
 * written.
 *
 * Listings are kept (the last HOST_DIRS directories used) and checked
 * against the directory's modification time on each use; a name not in a
 * kept listing makes it read again once, which catches entries made by
 * other programs within the clock's granularity. Entries the DOS makes or
 * removes update the kept listing.
 *
 * Attributes: directory; read-only from the host's write permission (the
 * only one INT 21h/43h can change); hidden for names starting with '.';
 * archive for files. No volume label.
 */
#include "emu/dos/dos_internal.h"

#include "core/alloc.h"
#include "core/date.h"
#include "core/path.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HOST_DIRS     16
#define HOST_SEARCHES 32

typedef struct HostEntry {
    char     dos[13];   /* "NAME.EXT" */
    char    *host;      /* the host's name */
    bool     is_dir;
} HostEntry;

typedef struct HostDir {
    char      *path;    /* NULL: a free slot */
    int64_t    mtime;
    HostEntry *entries; /* in the order of their DOS names */
    size_t     count, capacity;
    uint64_t   used;
} HostDir;

/* A search of INT 21h/4Eh: the directory it looks in. The DTA keeps the
 * rest (template, attributes, where it is), so programs that copy DTAs
 * around go on with their searches. */
typedef struct HostSearch {
    uint32_t id;        /* 0: free */
    char    *dir;       /* host path; "" where only mounts make the directory */
    uint8_t  drive;
    char     dos_dir[DOS_PATH_MAX + 1];   /* the directory as DOS names it */
    uint64_t used;
} HostSearch;

struct DosHost {
    HostDir    dirs[HOST_DIRS];
    HostSearch searches[HOST_SEARCHES];
    uint64_t   clock;
    uint32_t   next_id;
};

/* ---- Listings ------------------------------------------------------------- */

static void dir_clear(HostDir *dir)
{
    size_t i;
    for (i = 0; i < dir->count; i++) {
        core_free(dir->entries[i].host);
    }
    core_free(dir->entries);
    core_free(dir->path);
    memset(dir, 0, sizeof(*dir));
}

static int by_dos_name(const void *a, const void *b)
{
    return strcmp(((const HostEntry *)a)->dos, ((const HostEntry *)b)->dos);
}

static int by_host_name(const void *a, const void *b)
{
    return strcmp(((const HostEntry *)a)->host, ((const HostEntry *)b)->host);
}

static void dir_push(HostDir *dir, const char *host, bool is_dir)
{
    HostEntry *e;
    if (dir->count == dir->capacity) {
        dir->capacity = dir->capacity ? dir->capacity * 2 : 32;
        dir->entries = (HostEntry *)core_realloc(dir->entries,
                                                 dir->capacity * sizeof(HostEntry));
    }
    e = &dir->entries[dir->count++];
    e->dos[0] = '\0';
    e->host = core_str_dup(host);
    e->is_dir = is_dir;
}

static bool collect(const char *name, bool is_dir, void *user)
{
    dir_push((HostDir *)user, name, is_dir);
    return true;
}

static char upper(char c)
{
    return c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
}

/* The host name in capitals when it is a valid 8.3 name. */
static bool valid_83(const char *host, char out[13])
{
    size_t i, base = 0, ext = 0;
    bool dot = false;
    for (i = 0; host[i] != '\0'; i++) {
        char c = host[i];
        if (c == '.') {
            if (dot || i == 0) {
                return false;
            }
            dot = true;
        } else if (!dos_name_char(c) || (unsigned char)c >= 0x80 || (dot ? ++ext : ++base) > 8 ||
                   ext > 3) {
            return false;
        }
        if (i >= 12) {
            return false;
        }
        out[i] = upper(c);
    }
    out[i] = '\0';
    return base > 0 && !(dot && ext == 0);
}

static const HostEntry *dir_lookup(const HostDir *dir, const char *dos)
{
    HostEntry key;
    strcpy(key.dos, dos);
    return (const HostEntry *)bsearch(&key, dir->entries, dir->count, sizeof(HostEntry),
                                      by_dos_name);
}

/* Up to `max` characters of `from` that DOS allows, in capitals. */
static size_t alias_part(const char *from, size_t n, char *out, size_t max)
{
    size_t i, len = 0;
    for (i = 0; i < n && len < max; i++) {
        char c = upper(from[i]);
        if ((unsigned char)c < 0x80 && dos_name_char(c)) {
            out[len++] = c;
        }
    }
    return len;
}

/* A made-up 8.3 name for a host name that is not one: BASE~N.EXT, with
 * the first N not taken. */
static void make_alias(HostDir *dir, HostEntry *e)
{
    const char *dot = strrchr(e->host, '.');
    size_t base_n = dot != NULL && dot != e->host ? (size_t)(dot - e->host) : strlen(e->host);
    char base[7], ext[4], candidate[32];
    size_t base_len = alias_part(e->host, base_n, base, 6);
    size_t ext_len = dot != NULL && dot != e->host ? alias_part(dot + 1, strlen(dot + 1), ext, 3)
                                                   : 0;
    unsigned n;
    if (base_len == 0) {
        base[base_len++] = '_';
    }
    base[base_len] = '\0';
    ext[ext_len] = '\0';
    for (n = 1;; n++) {
        char number[12];
        size_t number_len = (size_t)sprintf(number, "~%u", n);
        size_t keep = base_len + number_len > 8 ? 8 - number_len : base_len;
        sprintf(candidate, "%.*s%s%s%s", (int)keep, base, number, ext_len ? "." : "", ext);
        if (dir_lookup(dir, candidate) == NULL) {
            break;
        }
    }
    memcpy(e->dos, candidate, 13);   /* at most 12 characters and the NUL */
    e->dos[12] = '\0';
}

/* Gives every entry its DOS name, then orders them by it. */
static void name_entries(HostDir *dir)
{
    size_t i, named = 0;
    qsort(dir->entries, dir->count, sizeof(HostEntry), by_host_name);
    /* Valid 8.3 names first; of two that only differ in case, the first
     * host name keeps it. They go to the front, ordered by DOS name, so
     * lookups can search them while the others are named. */
    for (i = 0; i < dir->count; i++) {
        HostEntry e = dir->entries[i];
        char name[13];
        if (valid_83(e.host, name)) {
            HostDir view = *dir;
            view.count = named;
            if (dir_lookup(&view, name) == NULL) {
                size_t at = named;
                strcpy(e.dos, name);
                /* insert into the sorted front part */
                while (at > 0 && strcmp(dir->entries[at - 1].dos, name) > 0) {
                    at--;
                }
                memmove(&dir->entries[at + 1], &dir->entries[at], (i - at) * sizeof(HostEntry));
                dir->entries[at] = e;
                named++;
            }
        }
    }
    for (i = named; i < dir->count; i++) {
        HostEntry e = dir->entries[i];
        HostDir view = *dir;
        size_t at;
        view.count = named;
        make_alias(&view, &e);
        at = named;
        while (at > 0 && strcmp(dir->entries[at - 1].dos, e.dos) > 0) {
            at--;
        }
        memmove(&dir->entries[at + 1], &dir->entries[at], (i - at) * sizeof(HostEntry));
        dir->entries[at] = e;
        named++;
    }
}

static bool dir_read(HostDir *dir, const char *path, int64_t mtime)
{
    size_t i;
    for (i = 0; i < dir->count; i++) {
        core_free(dir->entries[i].host);
    }
    dir->count = 0;
    if (plat_dir_list(path, collect, dir, NULL) != CORE_STATUS_OK) {
        return false;
    }
    name_entries(dir);
    dir->mtime = mtime;
    return true;
}

/* The kept listing of a host directory, read again when it changed (or
 * when `fresh`). NULL if it cannot be read. */
static HostDir *dir_get(Dos *d, const char *path, bool fresh)
{
    DosHost *h = d->host;
    HostDir *dir = NULL, *oldest = &h->dirs[0];
    PlatFileInfo info;
    size_t i;
    if (plat_file_info(path, &info, NULL) != CORE_STATUS_OK || !info.is_dir) {
        return NULL;
    }
    for (i = 0; i < HOST_DIRS; i++) {
        HostDir *at = &h->dirs[i];
        if (at->path != NULL && strcmp(at->path, path) == 0) {
            dir = at;
            break;
        }
        if (at->used < oldest->used) {
            oldest = at;
        }
    }
    h->clock++;
    if (dir == NULL) {
        dir = oldest;
        dir_clear(dir);
        dir->path = core_str_dup(path);
        fresh = true;
    }
    dir->used = h->clock;
    if ((fresh || dir->mtime != info.mtime_ns) && !dir_read(dir, path, info.mtime_ns)) {
        dir_clear(dir);
        return NULL;
    }
    return dir;
}

/* The entry `name` of a host directory (its listing read again once when
 * it is not there). */
static const HostEntry *find_in(Dos *d, const char *path, const char *name)
{
    HostDir *dir = dir_get(d, path, false);
    const HostEntry *e = dir != NULL ? dir_lookup(dir, name) : NULL;
    if (e == NULL && dir != NULL) {
        dir = dir_get(d, path, true);
        e = dir != NULL ? dir_lookup(dir, name) : NULL;
    }
    return e;
}

/* ---- Mounts --------------------------------------------------------------- */

/* The mount exactly at the first `n` characters of `dir` on `drive`. */
static const DosMountPoint *mount_at(const Dos *d, unsigned drive, const char *dir, size_t n)
{
    size_t i;
    for (i = 0; i < d->mount_count; i++) {
        const DosMountPoint *m = &d->mounts[i];
        if (m->drive == drive && strlen(m->dir) == n && strncmp(m->dir, dir, n) == 0) {
            return m;
        }
    }
    return NULL;
}

/* The name of the directory a mount below `dir` (`n` chars) passes
 * through right under it; false if the mount is not below it. */
static bool mount_below(const DosMountPoint *m, unsigned drive, const char *dir, size_t n,
                        char name[13])
{
    const char *rest;
    size_t len;
    if (m->drive != drive || strncmp(m->dir, dir, n) != 0) {
        return false;
    }
    rest = n == 1 ? m->dir + 1 : m->dir + n;
    if (n > 1 && *rest++ != '\\') {
        return false;
    }
    len = strcspn(rest, "\\");
    if (len == 0 || len > 12) {
        return false;
    }
    memcpy(name, rest, len);
    name[len] = '\0';
    return true;
}

/* The date of the DOS's own entries: 2026-11-22, when it was made. */
enum { OWN_DATE = (46u << 9) | (11u << 5) | 22u };

static void own_entry(DosEntry *out, const char *name, uint8_t attr)
{
    memset(out, 0, sizeof(*out));
    strcpy(out->name, name);
    out->attr = attr;
    out->date = OWN_DATE;
    out->fixed = true;
}

static void describe(const Dos *d, const char *host, const char *dos_name, bool is_dir,
                     DosEntry *out);

/* The boot files in the system drive's root (D-059): host files of the
 * DOS's configuration, wherever they are; NULL for other names. */
static const char *system_file(const Dos *d, unsigned drive, size_t n, const char *name)
{
    static const char *const NAMES[] = { "CONFIG.SYS", "AUTOEXEC.BAT" };
    const char *hosts[2];
    size_t i;
    hosts[0] = d->config_sys;
    hosts[1] = d->autoexec_bat;
    for (i = 0; i < CORE_ARRAY_COUNT(NAMES) && drive == DOS_SYSTEM_DRIVE && n == 1; i++) {
        if (strcmp(name, NAMES[i]) == 0) {
            return hosts[i];
        }
    }
    return NULL;
}

static bool host_exists(const char *host)
{
    PlatFileInfo info;
    return plat_file_info(host, &info, NULL) == CORE_STATUS_OK;
}

/* What a DOS directory holds besides its host directory: the DOS's own
 * files (the system drive's root) and the directories mounts make. Up to
 * `max` of them in `out`; how many. */
static size_t own_entries(const Dos *d, unsigned drive, const char *dir, size_t n,
                          DosEntry *out, size_t max)
{
    size_t count = 0, i, k;
    if (drive == DOS_SYSTEM_DRIVE && n == 1 && count < max) {
        size_t size;
        own_entry(&out[count], "COMMAND.COM", DA_ARCHIVE);
        out[count].image = dos_shell_image(&size);
        out[count].size = (uint32_t)size;
        count++;
        for (i = 0; i < 2 && count < max; i++) {
            const char *name = i == 0 ? "CONFIG.SYS" : "AUTOEXEC.BAT";
            const char *host = system_file(d, drive, n, name);
            if (host != NULL && host_exists(host)) {
                describe(d, host, name, false, &out[count++]);
            }
        }
    }
    for (i = 0; i < d->mount_count && count < max; i++) {
        char name[13];
        bool seen = false;
        if (!mount_below(&d->mounts[i], drive, dir, n, name)) {
            continue;
        }
        for (k = 0; k < count && !seen; k++) {
            seen = strcmp(out[k].name, name) == 0;
        }
        if (!seen) {
            own_entry(&out[count++], name, DA_DIRECTORY);
        }
    }
    return count;
}

#define OWN_MAX 64

/* The DOS's own entry `name` in a directory, if there is one. */
static bool own_lookup(const Dos *d, unsigned drive, const char *dir, size_t n,
                       const char *name, DosEntry *out)
{
    DosEntry all[OWN_MAX];
    size_t count = own_entries(d, drive, dir, n, all, OWN_MAX), i;
    for (i = 0; i < count; i++) {
        if (strcmp(all[i].name, name) == 0) {
            *out = all[i];
            return true;
        }
    }
    return false;
}

/* ---- Sandbox -------------------------------------------------------------- */

/* The real location of `host` is inside the mounted directory `root`. */
static bool inside(const char *root, const char *host)
{
    size_t n = strlen(root);
    CoreStrBuf real;
    bool ok;
    core_strbuf_init(&real);
    ok = plat_path_real(host, &real, NULL) == CORE_STATUS_OK &&
         strncmp(real.data, root, n) == 0 &&
         (real.data[n] == '\0' || core_path_is_separator(real.data[n]) ||
          (n > 0 && core_path_is_separator(root[n - 1])));
    core_strbuf_fini(&real);
    return ok;
}

/* Follows the directories of `dos_dir` ("\" or "\A\B", `n` chars) from the
 * drive's root: through the host directories, into mounts, and through
 * the directories mounts make. `host` gets the host path ("" where only
 * mounts make the directory) and `mount` the mount it is in. */
static unsigned walk(Dos *d, unsigned drive, const char *dos_dir, size_t n, CoreStrBuf *host,
                     const DosMountPoint **mount)
{
    const DosMountPoint *m = mount_at(d, drive, "\\", 1);
    size_t at = 1;
    core_strbuf_clear(host);
    if (m != NULL) {
        core_strbuf_append_cstr(host, m->root);
    }
    while (at < n) {
        char name[13];
        size_t len = strcspn(dos_dir + at, "\\");
        const DosMountPoint *sub;
        const HostEntry *e;
        DosEntry own;
        if (len > n - at) {
            len = n - at;
        }
        if (len > 12) {
            return DE_PATH_NOT_FOUND;
        }
        memcpy(name, dos_dir + at, len);
        name[len] = '\0';
        sub = mount_at(d, drive, dos_dir, at + len);
        e = sub == NULL && host->len > 0 ? find_in(d, host->data, name) : NULL;
        if (sub != NULL) {
            m = sub;
            core_strbuf_clear(host);
            core_strbuf_append_cstr(host, m->root);
        } else if (e != NULL && e->is_dir) {
            core_path_append(host, core_str_from_cstr(e->host));
        } else if (own_lookup(d, drive, dos_dir, at > 1 ? at - 1 : 1, name, &own) &&
                   (own.attr & DA_DIRECTORY)) {
            core_strbuf_clear(host);   /* only mounts make it */
            m = NULL;
        } else {
            return DE_PATH_NOT_FOUND;
        }
        at += len + 1;
    }
    *mount = host->len > 0 ? m : NULL;
    return host->len == 0 || inside(m->root, host->data) ? 0 : DE_PATH_NOT_FOUND;
}

/* Splits a canonical path into its directory (length) and last name. */
static size_t parent_length(const DosPath *path, const char **last)
{
    const char *slash = strrchr(path->path, '\\');
    *last = slash + 1;
    return slash == path->path ? 1 : (size_t)(slash - path->path);
}

bool dos_short_name(const char *host_dir, const char *name, char out[13])
{
    HostDir dir;
    size_t i;
    bool found = false;
    memset(&dir, 0, sizeof(dir));
    if (dir_read(&dir, host_dir, 0)) {
        for (i = 0; i < dir.count && !found; i++) {
            found = strcmp(dir.entries[i].host, name) == 0;
            if (found) {
                memcpy(out, dir.entries[i].dos, 13);
            }
        }
    }
    dir_clear(&dir);
    return found;
}

void dos_host_time(const Dos *d, int64_t mtime_ns, uint16_t *date, uint16_t *time)
{
    int64_t seconds = mtime_ns / 1000000000 - (mtime_ns % 1000000000 < 0) + d->config.utc_offset;
    CoreDate t;
    core_date_from_seconds(seconds, &t);
    if (t.year < 1980) {
        t.year = 1980;
        t.month = t.day = 1;
        t.hour = t.minute = t.second = 0;
    } else if (t.year > 2107) {
        t.year = 2107;
        t.month = 12;
        t.day = 31;
        t.hour = 23;
        t.minute = 59;
        t.second = 58;
    }
    *date = (uint16_t)((unsigned)(t.year - 1980) << 9 | t.month << 5 | t.day);
    *time = (uint16_t)(t.hour << 11 | t.minute << 5 | t.second / 2);
}

int64_t dos_host_mtime(const Dos *d, uint16_t date, uint16_t time)
{
    CoreDate t;
    memset(&t, 0, sizeof(t));
    t.year = 1980 + (date >> 9);
    t.month = (date >> 5) & 15;
    t.day = date & 31;
    t.hour = time >> 11;
    t.minute = (time >> 5) & 63;
    t.second = (time & 31) * 2u;
    return (core_date_to_seconds(&t) - d->config.utc_offset) * 1000000000;
}

/* What DOS sees of the host entry at `host`; `dos_name` may be `out`'s own name. */
static void describe(const Dos *d, const char *host, const char *dos_name, bool is_dir,
                     DosEntry *out)
{
    PlatFileInfo info;
    CoreStr base = core_path_filename(core_str_from_cstr(host));
    char    name[sizeof out->name];
    strcpy(name, dos_name);   /* before out is cleared */
    memset(out, 0, sizeof(*out));
    strcpy(out->name, name);
    out->attr = is_dir ? DA_DIRECTORY : DA_ARCHIVE;
    if (base.len > 0 && base.ptr[0] == '.' && name[0] != '.') {
        out->attr |= DA_HIDDEN;
    }
    if (plat_file_info(host, &info, NULL) == CORE_STATUS_OK) {
        out->size = info.size > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)info.size;
        if (info.read_only && !is_dir) {
            out->attr |= DA_READ_ONLY;
        }
        dos_host_time(d, info.mtime_ns, &out->date, &out->time);
    }
}

/* What DOS sees of the directory at `host` ("": one only mounts make). */
static void describe_dir(const Dos *d, const char *host, const char *dos_name, DosEntry *out)
{
    if (host[0] == '\0') {
        own_entry(out, dos_name, DA_DIRECTORY);
    } else {
        describe(d, host, dos_name, true, out);
    }
}

/* A mount point or a directory mounts make: its host path ("" for the
 * latter), from the full DOS path of the entry. */
static void own_host(const Dos *d, const DosPath *path, CoreStrBuf *host)
{
    const DosMountPoint *m = mount_at(d, path->drive, path->path, strlen(path->path));
    core_strbuf_clear(host);
    if (m != NULL) {
        core_strbuf_append_cstr(host, m->root);
    }
}

unsigned dos_host_find(Dos *d, const DosPath *path, CoreStrBuf *host, DosEntry *entry)
{
    const char *last;
    size_t n = parent_length(path, &last);
    const DosMountPoint *m;
    const HostEntry *e;
    unsigned error;
    if (*last == '\0') {   /* the root */
        error = walk(d, path->drive, path->path, 1, host, &m);
        describe_dir(d, core_strbuf_cstr(host), "", entry);
        entry->fixed = true;
        return error;
    }
    error = walk(d, path->drive, path->path, n, host, &m);
    if (error != 0) {
        return error;
    }
    if (system_file(d, path->drive, n, last) != NULL) {
        const char *sys = system_file(d, path->drive, n, last);
        if (!host_exists(sys)) {
            return DE_FILE_NOT_FOUND;
        }
        core_strbuf_clear(host);
        core_strbuf_append_cstr(host, sys);
        describe(d, sys, last, false, entry);
        return 0;
    }
    if (own_lookup(d, path->drive, path->path, n, last, entry)) {
        own_host(d, path, host);
        if (host->len > 0) {   /* a mount point: as its directory is */
            describe(d, host->data, entry->name, true, entry);
            entry->fixed = true;
        }
        return 0;
    }
    e = host->len > 0 ? find_in(d, host->data, last) : NULL;
    if (e == NULL) {
        return DE_FILE_NOT_FOUND;
    }
    core_path_append(host, core_str_from_cstr(e->host));
    if (!inside(m->root, host->data)) {
        return DE_FILE_NOT_FOUND;
    }
    describe(d, host->data, e->dos, e->is_dir, entry);
    entry->fixed = m->read_only;
    return 0;
}

unsigned dos_host_target(Dos *d, const DosPath *path, CoreStrBuf *host, bool *exists,
                         DosEntry *entry)
{
    const char *last;
    size_t n = parent_length(path, &last);
    const DosMountPoint *m;
    const HostEntry *e;
    unsigned error = walk(d, path->drive, path->path, n, host, &m);
    *exists = false;
    if (error != 0) {
        return error;
    }
    if (*last == '\0' || path->wild) {
        return DE_PATH_NOT_FOUND;
    }
    if (system_file(d, path->drive, n, last) != NULL) {   /* made where the DOS keeps it */
        const char *sys = system_file(d, path->drive, n, last);
        core_strbuf_clear(host);
        core_strbuf_append_cstr(host, sys);
        *exists = host_exists(sys);
        if (*exists) {
            describe(d, sys, last, false, entry);
        } else {
            CoreStrBuf dir;
            core_strbuf_init(&dir);
            core_strbuf_append_str(&dir, core_path_parent(core_str_from_cstr(sys)));
            plat_dir_create_all(dir.data, NULL);
            core_strbuf_fini(&dir);
        }
        return 0;
    }
    if (host->len == 0 || m->read_only || own_lookup(d, path->drive, path->path, n, last, entry)) {
        return DE_ACCESS;   /* nothing is made where only mounts are, or over them */
    }
    e = find_in(d, host->data, last);
    if (e != NULL) {
        core_path_append(host, core_str_from_cstr(e->host));
        if (!inside(m->root, host->data)) {
            return DE_ACCESS;
        }
        *exists = true;
        describe(d, host->data, e->dos, e->is_dir, entry);
    } else {
        core_path_append(host, core_str_from_cstr(last));
    }
    return 0;
}

unsigned dos_host_device_dir(Dos *d, const DosPath *path)
{
    const char *last;
    size_t n = parent_length(path, &last);
    const DosMountPoint *m;
    CoreStrBuf host;
    unsigned error;
    core_strbuf_init(&host);
    error = walk(d, path->drive, path->path, n, &host, &m);
    core_strbuf_fini(&host);
    return error;
}

/* The kept listing of the directory holding `host`, if any. */
static HostDir *kept_parent(Dos *d, const char *host, const char **name)
{
    CoreStr path = core_str_from_cstr(host);
    CoreStr parent = core_path_parent(path);
    size_t i;
    *name = core_path_filename(path).ptr;
    for (i = 0; i < HOST_DIRS; i++) {
        HostDir *dir = &d->host->dirs[i];
        if (dir->path != NULL && core_str_eq_cstr(parent, dir->path)) {
            return dir;
        }
    }
    return NULL;
}

/* After a change the DOS made, the directory's new time. */
static void refresh_time(HostDir *dir)
{
    PlatFileInfo info;
    if (plat_file_info(dir->path, &info, NULL) == CORE_STATUS_OK) {
        dir->mtime = info.mtime_ns;
    } else {
        dir_clear(dir);
    }
}

void dos_host_added(Dos *d, const char *host, const char *name83, bool is_dir)
{
    const char *name;
    HostDir *dir = kept_parent(d, host, &name);
    size_t at;
    HostEntry e;
    if (dir == NULL || dir_lookup(dir, name83) != NULL) {
        return;
    }
    dir_push(dir, name, is_dir);
    e = dir->entries[dir->count - 1];
    strcpy(e.dos, name83);
    at = dir->count - 1;
    while (at > 0 && strcmp(dir->entries[at - 1].dos, name83) > 0) {
        dir->entries[at] = dir->entries[at - 1];
        at--;
    }
    dir->entries[at] = e;
    refresh_time(dir);
}

void dos_host_removed(Dos *d, const char *host)
{
    const char *name;
    HostDir *dir = kept_parent(d, host, &name);
    size_t i;
    if (dir == NULL) {
        return;
    }
    for (i = 0; i < dir->count; i++) {
        if (strcmp(dir->entries[i].host, name) == 0) {
            core_free(dir->entries[i].host);
            memmove(&dir->entries[i], &dir->entries[i + 1],
                    (dir->count - i - 1) * sizeof(HostEntry));
            dir->count--;
            break;
        }
    }
    refresh_time(dir);
}

/* ---- Searches (INT 21h/4Eh, 4Fh) ----------------------------------------- */

enum {
    DTA_DRIVE = 0x00, DTA_TEMPLATE = 0x01, DTA_SEARCH_ATTR = 0x0C, DTA_INDEX = 0x0D,
    DTA_ID = 0x0F, DTA_ATTR = 0x15, DTA_TIME = 0x16, DTA_DATE = 0x18, DTA_SIZE = 0x1A,
    DTA_NAME = 0x1E
};

static bool matches(const char fcb[11], const char template_[11])
{
    size_t i;
    for (i = 0; i < 11; i++) {
        if (template_[i] != '?' && template_[i] != fcb[i]) {
            return false;
        }
    }
    return true;
}

static void put_found(Dos *d, uint32_t dta, const DosEntry *e)
{
    dos_poke8(d, dta + DTA_ATTR, e->attr);
    dos_poke16(d, dta + DTA_TIME, e->time);
    dos_poke16(d, dta + DTA_DATE, e->date);
    dos_poke32(d, dta + DTA_SIZE, e->size);
    dos_fill_guest(d, dta + DTA_NAME, 0, 13);
    dos_write_guest(d, dta + DTA_NAME, e->name, (uint32_t)strlen(e->name));
}

/* Hidden, system and directory entries only when asked for. */
static bool attr_wanted(uint8_t attr, uint8_t wanted)
{
    return (attr & (DA_HIDDEN | DA_SYSTEM | DA_DIRECTORY) & ~wanted) == 0;
}

/* An entry found matches the template and the attributes asked for. */
static bool wanted_entry(const DosEntry *e, const char template_[11], uint8_t wanted)
{
    char fcb[11];
    if (e->name[0] == '.') {   /* "." and "..": not names with an extension */
        memset(fcb, ' ', 11);
        fcb[0] = '.';
        fcb[1] = e->name[1] == '.' ? '.' : ' ';
    } else {
        dos_name_to_fcb(e->name, fcb);
    }
    return matches(fcb, template_) && attr_wanted(e->attr, wanted);
}

/* Goes on with the search in the DTA from its index: "." and ".." below
 * the root, the DOS's own entries, then the host's (those the DOS's own
 * do not hide). */
static unsigned search(Dos *d, uint32_t dta, HostSearch *s)
{
    char template_[11];
    uint8_t wanted = dos_peek8(d, dta + DTA_SEARCH_ATTR);
    unsigned index = dos_peek16(d, dta + DTA_INDEX);
    bool root = strcmp(s->dos_dir, "\\") == 0;
    DosEntry own[OWN_MAX];
    size_t own_count = own_entries(d, s->drive, s->dos_dir, strlen(s->dos_dir), own, OWN_MAX);
    HostDir *dir = s->dir[0] != '\0' ? dir_get(d, s->dir, false) : NULL;
    unsigned dots = root ? 0 : 2;
    unsigned host_first = dots + (unsigned)own_count;
    unsigned end = host_first + (dir != NULL ? (unsigned)dir->count : 0);
    dos_read_guest(d, dta + DTA_TEMPLATE, template_, 11);
    if (wanted == DA_LABEL) {
        return DE_NO_MORE_FILES;
    }
    for (; index < end; index++) {
        DosEntry e;
        if (index < dots) {
            describe_dir(d, s->dir, index == 1 ? ".." : ".", &e);
            e.attr = DA_DIRECTORY;
        } else if (index < host_first) {
            e = own[index - dots];
        } else {
            const HostEntry *he = &dir->entries[index - host_first];
            CoreStrBuf host;
            size_t k;
            bool hidden = false;
            for (k = 0; k < own_count && !hidden; k++) {
                hidden = strcmp(own[k].name, he->dos) == 0;
            }
            if (hidden) {
                continue;
            }
            core_strbuf_init(&host);
            core_strbuf_append_cstr(&host, s->dir);
            core_path_append(&host, core_str_from_cstr(he->host));
            describe(d, host.data, he->dos, he->is_dir, &e);
            core_strbuf_fini(&host);
        }
        if (!wanted_entry(&e, template_, wanted)) {
            continue;
        }
        put_found(d, dta, &e);
        dos_poke16(d, dta + DTA_INDEX, index + 1);
        return 0;
    }
    dos_poke16(d, dta + DTA_INDEX, index);
    return DE_NO_MORE_FILES;
}

static HostSearch *search_new(Dos *d, const char *dir, unsigned drive, const char *dos_dir,
                              size_t n)
{
    DosHost *h = d->host;
    HostSearch *s = &h->searches[0];
    size_t i;
    for (i = 1; i < HOST_SEARCHES; i++) {
        if (h->searches[i].used < s->used) {
            s = &h->searches[i];
        }
    }
    core_free(s->dir);
    s->dir = core_str_dup(dir);
    s->drive = (uint8_t)drive;
    memcpy(s->dos_dir, dos_dir, n);
    s->dos_dir[n] = '\0';
    s->id = ++h->next_id != 0 ? h->next_id : ++h->next_id;
    s->used = ++h->clock;
    return s;
}

static HostSearch *search_of(Dos *d, uint32_t id)
{
    size_t i;
    for (i = 0; i < HOST_SEARCHES && id != 0; i++) {
        if (d->host->searches[i].id == id) {
            d->host->searches[i].used = ++d->host->clock;
            return &d->host->searches[i];
        }
    }
    return NULL;
}

static uint32_t dta_of(const Dos *d)
{
    return dos_linear(d->dta_seg, d->dta_off);
}

DosStatus dos_int21_find_first(Dos *d, DosFrame *f)
{
    DosPath path;
    CoreStrBuf host;
    const char *last;
    size_t n;
    uint32_t dta = dta_of(d);
    unsigned e = dos_path_parse(d, dos_linear(f->r.ds, dos_r16(f, X86_EDX)), &path);
    char template_[11];
    const DosMountPoint *mount;
    HostSearch *s;
    if (e != 0) {
        return dos_error(d, f, e);
    }
    n = parent_length(&path, &last);
    if (*last == '\0') {
        return dos_error(d, f, DE_NO_MORE_FILES);
    }
    dos_name_to_fcb(last, template_);
    dos_poke8(d, dta + DTA_DRIVE, path.drive + 1);
    dos_write_guest(d, dta + DTA_TEMPLATE, template_, 11);
    dos_poke8(d, dta + DTA_SEARCH_ATTR, dos_r8(f, X86_CL));
    dos_poke16(d, dta + DTA_INDEX, 0);
    core_strbuf_init(&host);
    e = walk(d, path.drive, path.path, n, &host, &mount);
    if (e == 0 && path.device != DOS_DEV_NONE) {
        DosEntry entry;
        memset(&entry, 0, sizeof(entry));
        memcpy(entry.name, last, strcspn(last, "."));
        dos_poke32(d, dta + DTA_ID, 0);
        put_found(d, dta, &entry);
        core_strbuf_fini(&host);
        return dos_ok(f);
    }
    if (e == 0) {
        s = search_new(d, core_strbuf_cstr(&host), path.drive, path.path, n);
        dos_poke32(d, dta + DTA_ID, s->id);
        e = search(d, dta, s);
    }
    core_strbuf_fini(&host);
    return e != 0 ? dos_error(d, f, e) : dos_ok(f);
}

DosStatus dos_int21_find_next(Dos *d, DosFrame *f)
{
    uint32_t dta = dta_of(d);
    HostSearch *s = search_of(d, dos_peek32(d, dta + DTA_ID));
    unsigned e = s != NULL ? search(d, dta, s) : DE_NO_MORE_FILES;
    return e != 0 ? dos_error(d, f, e) : dos_ok(f);
}

/* ---- Object --------------------------------------------------------------- */

CoreStatus dos_host_create(Dos *d, CoreError *err)
{
    CORE_UNUSED(err);
    d->host = CORE_NEW(DosHost);
    return CORE_STATUS_OK;
}

void dos_host_destroy(Dos *d)
{
    size_t i;
    if (d->host == NULL) {
        return;
    }
    for (i = 0; i < HOST_DIRS; i++) {
        dir_clear(&d->host->dirs[i]);
    }
    for (i = 0; i < HOST_SEARCHES; i++) {
        core_free(d->host->searches[i].dir);
    }
    core_free(d->host);
    d->host = NULL;
}

/* ---- Mounting ------------------------------------------------------------ */

/* "C:\GAMES\X" (or with '/', any case) as a drive and a canonical DOS
 * directory; false if it is not one. */
static bool parse_where(const char *where, unsigned *drive, char dir[DOS_PATH_MAX + 1])
{
    char letter = upper(where[0]);
    const char *p = where + 2;
    size_t n = 0;
    if (letter < 'A' || letter > 'Z' || where[1] != ':') {
        return false;
    }
    *drive = (unsigned)(letter - 'A');
    dir[n++] = '\\';
    while (*p != '\0') {
        size_t len;
        char name[13];
        while (*p == '\\' || *p == '/') {
            p++;
        }
        len = strcspn(p, "\\/");
        if (len == 0) {
            break;
        }
        if (!dos_name_canonical(p, len, name) || dos_device_of(NULL, name) != DOS_DEV_NONE ||
            n + (n > 1) + strlen(name) > DOS_PATH_MAX - 2) {
            return false;
        }
        if (n > 1) {
            dir[n++] = '\\';
        }
        strcpy(dir + n, name);
        n += strlen(name);
        p += len;
    }
    dir[n] = '\0';
    return true;
}

static void format_where(const DosMountPoint *m, char out[DOS_WHERE_MAX])
{
    snprintf(out, DOS_WHERE_MAX, "%c:%s", 'A' + m->drive, m->dir);
}

CoreStatus dos_mount(Dos *d, const char *where, const char *host_dir, bool read_only,
                     CoreError *err)
{
    DosMountPoint m;
    CoreStrBuf real;
    PlatFileInfo info;
    CoreStatus status;
    unsigned drive = 0;
    memset(&m, 0, sizeof(m));
    if (!parse_where(where, &drive, m.dir)) {
        return core_error_set(err, CORE_STATUS_INVALID_ARGUMENT,
                              "%s: not a drive and directory (C:\\NAME, 8.3 names)", where);
    }
    m.drive = (uint8_t)drive;
    if (mount_at(d, m.drive, m.dir, strlen(m.dir)) != NULL) {
        return core_error_set(err, CORE_STATUS_ALREADY_EXISTS, "%s: something is mounted there",
                              where);
    }
    core_strbuf_init(&real);
    status = plat_path_real(host_dir, &real, err);
    if (status == CORE_STATUS_OK) {
        status = plat_file_info(real.data, &info, err);
    }
    if (status == CORE_STATUS_OK && !info.is_dir) {
        status = core_error_set(err, CORE_STATUS_INVALID_ARGUMENT,
                                "cannot mount '%s': not a directory", host_dir);
    }
    if (status == CORE_STATUS_OK) {
        m.root = core_strbuf_detach(&real);
        m.read_only = read_only;
        d->mounts = (DosMountPoint *)core_realloc(d->mounts,
                                                  (d->mount_count + 1) * sizeof(DosMountPoint));
        d->mounts[d->mount_count++] = m;
        dos_cds_update(d, m.drive);
    }
    core_strbuf_fini(&real);
    return status;
}

/* `cwd` is the directory `dir` or inside it. */
static bool within(const char *cwd, const char *dir)
{
    size_t n = strlen(dir);
    return n == 1 || (strncmp(cwd, dir, n) == 0 && (cwd[n] == '\0' || cwd[n] == '\\'));
}

CoreStatus dos_unmount(Dos *d, const char *where, CoreError *err)
{
    unsigned drive = 0;
    char dir[DOS_PATH_MAX + 1];
    const DosMountPoint *m;
    size_t i;
    if (!parse_where(where, &drive, dir) || (m = mount_at(d, drive, dir, strlen(dir))) == NULL) {
        return core_error_set(err, CORE_STATUS_NOT_FOUND, "%s: nothing is mounted there", where);
    }
    i = (size_t)(m - d->mounts);
    if (within(d->drives[drive].cwd, dir)) {
        strcpy(d->drives[drive].cwd, "\\");
    }
    core_free(d->mounts[i].root);
    memmove(&d->mounts[i], &d->mounts[i + 1], (d->mount_count - i - 1) * sizeof(DosMountPoint));
    d->mount_count--;
    if (!dos_drive_valid(d, drive)) {
        strcpy(d->drives[drive].cwd, "\\");
        if (d->drive == drive) {
            d->drive = DOS_SYSTEM_DRIVE;
        }
    }
    dos_cds_update(d, drive);
    return CORE_STATUS_OK;
}

size_t dos_mount_count(const Dos *d)
{
    return d->mount_count;
}

void dos_mount_get(const Dos *d, size_t index, DosMountInfo *out)
{
    const DosMountPoint *m = &d->mounts[index];
    format_where(m, out->where);
    out->host_dir = m->root;
    out->read_only = m->read_only;
}

void dos_mounts_free(Dos *d)
{
    size_t i;
    for (i = 0; i < d->mount_count; i++) {
        core_free(d->mounts[i].root);
    }
    core_free(d->mounts);
    d->mounts = NULL;
    d->mount_count = 0;
}

void dos_name_from_host(const char *host_name, char out[13])
{
    const char *dot;
    size_t base_n, n, ext;
    if (valid_83(host_name, out)) {
        return;
    }
    dot = strrchr(host_name, '.');
    base_n = dot != NULL && dot != host_name ? (size_t)(dot - host_name) : strlen(host_name);
    n = alias_part(host_name, base_n, out, 8);
    if (n == 0) {
        out[n++] = '_';
    }
    if (dot != NULL && dot != host_name) {
        char e[4];
        ext = alias_part(dot + 1, strlen(dot + 1), e, 3);
        if (ext > 0) {
            out[n++] = '.';
            memcpy(out + n, e, ext);
            n += ext;
        }
    }
    out[n] = '\0';
}
