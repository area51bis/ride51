/*
 * emu/dos/dos_path.c - DOS paths, drives and current directories.
 *
 * A path given by a program becomes its canonical form as DOS makes it:
 * the drive, the current directory for relative paths, '/' taken as '\',
 * "." and ".." folded (".." at the root is an error, so no path leaves a
 * drive), names in capitals cut to 8.3. A last name that is a device's
 * (CON, NUL, AUX, PRN, CLOCK$, COMn, LPTn, with any extension, in any
 * directory) names the device.
 *
 * Each drive's current directory is also kept in the Current Directory
 * Structure in guest memory, which programs read through the List of
 * Lists.
 */
#include "emu/dos/dos_internal.h"

#include <string.h>

/* ---- Names ----------------------------------------------------------------- */

static char upper(char c)
{
    return c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
}

bool dos_name_char(char c)
{
    static const char OTHERS[] = "!#$%&'()-@^_`{}~";
    unsigned char u = (unsigned char)c;
    if (u >= 0x80 || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
        return true;
    }
    return u != 0 && strchr(OTHERS, c) != NULL;
}

/* Makes the canonical 8.3 form of one name of a path (`n` chars at
 * `name`); false if it is not a valid name. Wildcards only when `wild`
 * is not NULL (it tells whether there were any). */
static bool canonical_name(const char *name, size_t n, char out[13], bool *wild)
{
    char fcb[11];
    size_t i, at = 0;
    unsigned part = 0, limit = 8;
    bool any = false;
    memset(fcb, ' ', sizeof(fcb));
    for (i = 0; i < n; i++) {
        char c = upper(name[i]);
        if (c == '.') {
            if (part == 1) {
                return false;
            }
            part = 1;
            at = 8;
            limit = 11;
            continue;
        }
        if (c == '*' && wild != NULL) {
            while (at < limit) {
                fcb[at++] = '?';
            }
            any = true;
            continue;
        }
        if (c == '?' && wild != NULL) {
            any = true;
        } else if (!dos_name_char(c)) {
            return false;
        }
        if (at < limit) {
            fcb[at++] = c;   /* longer names are cut, as DOS does */
        }
    }
    if (fcb[0] == ' ') {
        return false;
    }
    if (wild != NULL) {
        *wild = any;
    }
    dos_name_from_fcb(fcb, out);
    return true;
}

bool dos_name_canonical(const char *name, size_t n, char out[13])
{
    return canonical_name(name, n, out, NULL);
}

void dos_name_to_fcb(const char *name, char fcb[11])
{
    size_t at = 0;
    memset(fcb, ' ', 11);
    for (; *name != '\0'; name++) {
        if (*name == '.') {
            at = 8;
            continue;
        }
        if (at < 11) {
            fcb[at++] = *name;
        }
    }
}

void dos_name_from_fcb(const char fcb[11], char *out)
{
    size_t i, n = 0;
    for (i = 0; i < 8 && fcb[i] != ' '; i++) {
        out[n++] = fcb[i];
    }
    if (fcb[8] != ' ') {
        out[n++] = '.';
        for (i = 8; i < 11 && fcb[i] != ' '; i++) {
            out[n++] = fcb[i];
        }
    }
    out[n] = '\0';
}

DosDevice dos_device_of(const Dos *d, const char *name83)
{
    static const struct { const char *name; DosDevice device; } DEVICES[] = {
        { "CON", DOS_DEV_CON },   { "NUL", DOS_DEV_NUL },    { "AUX", DOS_DEV_AUX },
        { "PRN", DOS_DEV_PRN },   { "CLOCK$", DOS_DEV_CLOCK }, { "COM1", DOS_DEV_AUX },
        { "COM2", DOS_DEV_AUX },  { "COM3", DOS_DEV_AUX },   { "COM4", DOS_DEV_AUX },
        { "LPT1", DOS_DEV_PRN },  { "LPT2", DOS_DEV_PRN },   { "LPT3", DOS_DEV_PRN },
    };
    size_t i, n = strcspn(name83, ".");
    for (i = 0; i < CORE_ARRAY_COUNT(DEVICES); i++) {
        if (strlen(DEVICES[i].name) == n && memcmp(DEVICES[i].name, name83, n) == 0) {
            return DEVICES[i].device;
        }
    }
    if (d != NULL && d->emm.active && n == 8 &&
        memcmp(name83, d->emm.ems ? "EMMXXXX0" : "EMMQXXX0", 8) == 0) {
        return DOS_DEV_EMM;   /* the EMM's driver, while it is installed */
    }
    return DOS_DEV_NONE;
}

/* ---- Paths ----------------------------------------------------------------- */

bool dos_drive_valid(const Dos *d, unsigned drive)
{
    size_t i;
    if (drive == DOS_SYSTEM_DRIVE) {
        return true;
    }
    for (i = 0; i < d->mount_count; i++) {
        if (d->mounts[i].drive == drive) {
            return true;
        }
    }
    return false;
}

static bool separator(char c)
{
    return c == '\\' || c == '/';
}

unsigned dos_path_parse_text(Dos *d, const char *text, DosPath *out)
{
    char work[DOS_PATH_MAX + 1];
    size_t len;
    const char *p = text;
    memset(out, 0, sizeof(*out));
    out->drive = d->drive;
    if (p[0] != '\0' && p[1] == ':') {
        char letter = upper(p[0]);
        if (letter < 'A' || letter > 'Z') {
            return DE_PATH_NOT_FOUND;
        }
        out->drive = (unsigned)(letter - 'A');
        p += 2;
    }
    if (!dos_drive_valid(d, out->drive)) {
        return DE_PATH_NOT_FOUND;
    }
    if (*p == '\0') {
        return DE_PATH_NOT_FOUND;
    }
    /* Start from the root or the current directory ("\" or "\A\B"). */
    strcpy(work, separator(*p) ? "\\" : d->drives[out->drive].cwd);
    while (*p != '\0') {
        size_t n;
        char name[13];
        bool wild = false;
        while (separator(*p)) {
            p++;
        }
        n = strcspn(p, "\\/");
        if (n == 0) {
            break;
        }
        len = strlen(work);
        if (n == 1 && p[0] == '.') {
            /* stays */
        } else if (n == 2 && p[0] == '.' && p[1] == '.') {
            char *last = strrchr(work, '\\');
            if (len == 1) {
                return DE_PATH_NOT_FOUND;   /* above the root */
            }
            last[last == work ? 1 : 0] = '\0';
        } else {
            bool last_name = p[n] == '\0';
            if (!canonical_name(p, n, name, last_name ? &wild : NULL)) {
                return DE_PATH_NOT_FOUND;
            }
            if (len + (len > 1) + strlen(name) > DOS_PATH_MAX - 3) {
                return DE_PATH_NOT_FOUND;
            }
            if (len > 1) {
                strcat(work, "\\");
            }
            strcat(work, name);
            out->wild = wild;
        }
        p += n;
    }
    strcpy(out->path, work);
    {
        const char *last = strrchr(out->path, '\\') + 1;
        out->device = *last != '\0' && !out->wild ? dos_device_of(d, last) : DOS_DEV_NONE;
    }
    return 0;
}

unsigned dos_path_parse(Dos *d, uint32_t linear, DosPath *out)
{
    char text[128];
    if (!dos_read_string(d, linear, text, sizeof(text))) {
        return DE_PATH_NOT_FOUND;
    }
    return dos_path_parse_text(d, text, out);
}

/* ---- Current directories --------------------------------------------------- */

void dos_cds_update(Dos *d, unsigned drive)
{
    uint32_t at = dos_linear(DOS_SEG, DG_CDS + drive * DOS_CDS_SIZE);
    char path[DOS_PATH_MAX + 3];
    bool valid = dos_drive_valid(d, drive);
    dos_fill_guest(d, at, 0, DOS_CDS_SIZE);
    path[0] = (char)('A' + drive);
    path[1] = ':';
    strcpy(path + 2, valid ? d->drives[drive].cwd : "\\");
    dos_write_guest(d, at, path, (uint32_t)strlen(path));
    dos_poke16(d, at + 0x43, valid ? 0x4000 : 0);   /* physical drive */
    dos_poke16(d, at + 0x45, DG_DPB + drive * DOS_DPB_SIZE);
    dos_poke16(d, at + 0x47, DOS_SEG);
    dos_poke16(d, at + 0x49, 0xFFFF);
    dos_poke32(d, at + 0x4B, 0xFFFFFFFFu);
    dos_poke16(d, at + 0x4F, 2);   /* the root's backslash */
}

DosStatus dos_int21_select_drive(Dos *d, DosFrame *f)
{
    unsigned drive = dos_r8(f, X86_DL);
    if (dos_drive_valid(d, drive)) {
        d->drive = (uint8_t)drive;
    }
    dos_set_r8(f, X86_AL, DOS_DRIVES);   /* LASTDRIVE */
    return DOS_DONE;
}

DosStatus dos_int21_current_drive(Dos *d, DosFrame *f)
{
    dos_set_r8(f, X86_AL, d->drive);
    return DOS_DONE;
}

DosStatus dos_int21_chdir(Dos *d, DosFrame *f)
{
    DosPath path;
    DosEntry entry;
    CoreStrBuf host;
    unsigned e = dos_path_parse(d, dos_linear(f->r.ds, dos_r16(f, X86_EDX)), &path);
    if (e == 0 && (path.wild || path.device != DOS_DEV_NONE)) {
        e = DE_PATH_NOT_FOUND;
    }
    core_strbuf_init(&host);
    if (e == 0) {
        e = dos_host_find(d, &path, &host, &entry);
        if (e != 0 || !(entry.attr & DA_DIRECTORY)) {
            e = DE_PATH_NOT_FOUND;
        }
    }
    core_strbuf_fini(&host);
    if (e != 0) {
        return dos_error(d, f, e);
    }
    strcpy(d->drives[path.drive].cwd, path.path);
    dos_cds_update(d, path.drive);
    return dos_ok(f);
}

DosStatus dos_int21_getcwd(Dos *d, DosFrame *f)
{
    unsigned drive = dos_r8(f, X86_DL);
    const char *cwd;
    drive = drive == 0 ? d->drive : drive - 1;
    if (!dos_drive_valid(d, drive)) {
        return dos_error(d, f, DE_DRIVE);
    }
    cwd = d->drives[drive].cwd + 1;   /* without the leading backslash */
    dos_write_guest(d, dos_linear(f->r.ds, dos_r16(f, X86_ESI)), cwd, (uint32_t)strlen(cwd) + 1);
    dos_set_r16(f, X86_EAX, 0x0100);
    return dos_ok(f);
}

DosStatus dos_int21_truename(Dos *d, DosFrame *f)
{
    DosPath path;
    char out[DOS_PATH_MAX + 8];
    unsigned e = dos_path_parse(d, dos_linear(f->r.ds, dos_r16(f, X86_ESI)), &path);
    if (e != 0) {
        return dos_error(d, f, e);
    }
    out[0] = (char)('A' + path.drive);
    out[1] = ':';
    if (path.device != DOS_DEV_NONE) {
        /* "C:/CON", as DOS gives devices */
        const char *last = strrchr(path.path, '\\') + 1;
        out[2] = '/';
        strcpy(out + 3, last);
        out[3 + strcspn(last, ".")] = '\0';
    } else {
        strcpy(out + 2, path.path);
    }
    dos_write_guest(d, dos_linear(f->r.es, dos_r16(f, X86_EDI)), out, (uint32_t)strlen(out) + 1);
    return dos_ok(f);
}

/* ---- FCB names (INT 21h/29h) ------------------------------------------------ */

static bool fcb_terminator(uint8_t c)
{
    return c <= 0x20 || strchr(".\"/\\[]:|<>+=;,", c) != NULL;
}

static bool fcb_separator(uint8_t c)
{
    return strchr(":.;,=+", c) != NULL && c != 0;
}

/* Reads one part (name or extension) into `field` of `size` bytes. */
static bool fcb_part(Dos *d, uint32_t *p, uint32_t field, unsigned size, bool keep)
{
    unsigned n = 0;
    bool wild = false, any = false;
    uint8_t c;
    while (!fcb_terminator(c = dos_peek8(d, *p))) {
        any = true;
        if (c == '*') {
            while (n < size) {
                dos_poke8(d, field + n++, '?');
            }
            wild = true;
        } else if (n < size) {
            if (c == '?') {
                wild = true;
            }
            dos_poke8(d, field + n++, (uint8_t)upper((char)c));
        }
        (*p)++;
    }
    if (any || !keep) {
        while (n < size) {
            dos_poke8(d, field + n++, ' ');
        }
    }
    return wild;
}

unsigned dos_parse_fcb_name(Dos *d, uint32_t *linear, uint32_t fcb, unsigned flags)
{
    uint32_t p = *linear;
    unsigned result = 0;
    bool wild;
    uint8_t c;
    while ((c = dos_peek8(d, p)) == ' ' || c == '\t') {
        p++;
    }
    if ((flags & 0x01) && fcb_separator(dos_peek8(d, p))) {
        p++;
        while ((c = dos_peek8(d, p)) == ' ' || c == '\t') {
            p++;
        }
    }
    c = (uint8_t)upper((char)dos_peek8(d, p));
    if (c >= 'A' && c <= 'Z' && dos_peek8(d, p + 1) == ':') {
        unsigned drive = (unsigned)(c - 'A');
        if (!dos_drive_valid(d, drive)) {
            result = 0xFF;
        }
        dos_poke8(d, fcb, drive + 1);
        p += 2;
    } else if (!(flags & 0x02)) {
        dos_poke8(d, fcb, 0);
    }
    wild = fcb_part(d, &p, fcb + 1, 8, (flags & 0x04) != 0);
    if (dos_peek8(d, p) == '.') {
        p++;
        wild |= fcb_part(d, &p, fcb + 9, 3, (flags & 0x08) != 0);
    } else if (!(flags & 0x08)) {
        dos_fill_guest(d, fcb + 9, ' ', 3);
    }
    *linear = p;
    return result != 0 ? result : wild ? 1 : 0;
}

DosStatus dos_int21_parse_name(Dos *d, DosFrame *f)
{
    uint32_t base = dos_linear(f->r.ds, 0);
    uint32_t p = base + dos_r16(f, X86_ESI);
    unsigned al = dos_parse_fcb_name(d, &p, dos_linear(f->r.es, dos_r16(f, X86_EDI)),
                                     dos_r8(f, X86_AL));
    dos_set_r16(f, X86_ESI, p - base);
    dos_set_r8(f, X86_AL, al);
    return DOS_DONE;
}
