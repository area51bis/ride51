/*
 * emu/dos/dos_config.c - CONFIG.SYS (07 §7, D-019, D-059): what the boot
 * reads from it, and the edits of its memory managers' lines.
 *
 * The file is a host file (ride-dos's config/ride-dos/CONFIG.SYS) shown as
 * C:\CONFIG.SYS. Its lines, by keyword (the table below; any case, blanks
 * around '='; REM and ';' are remarks):
 *   DEVICE= / DEVICEHIGH=  HIMEM.SYS (XMS), EMM386.EXE [RAM | NOEMS] (the
 *                          EMM386 equivalent; D-019: no other drivers)
 *   DOS=                   HIGH | LOW, UMB | NOUMB (the HMA taken by the
 *                          DOS; upper memory for LH)
 *   DPMI=                  ON | OFF: the built-in DPMI host (our own line)
 *   FILES=                 the open files (8 up to the SFT's 50)
 *   BREAK=                 ON | OFF
 *   SHELL=                 the command interpreter and its parameters
 *   INSTALL=               KEYB.COM code (the keyboard layout; no others)
 *   SET                    an environment variable (as DOS 6)
 *   NUMLOCK=               ON | OFF (as DOS 6)
 *   COUNTRY=               001 only (the country tables are the US's)
 *   BUFFERS=, STACKS=, FCBS=, LASTDRIVE=  accepted, without effect
 * A line it does not know is reported as MS-DOS does ("Unrecognized
 * command in CONFIG.SYS", "Error in CONFIG.SYS line N"), and so is a
 * driver it cannot load ("Bad or missing ..."); the boot goes on.
 *
 * Without the file the DOS boots as its configuration says (ride-dos: HIMEM,
 * EMM386 RAM, the DPMI host, upper memory for LH); with it, only what the
 * file loads (no HIMEM line: no XMS; no EMM386 line: real mode; FILES=8),
 * unless the configuration fixes the memory managers (memory_fixed).
 *
 * Limits: no boot menus ([MENU] blocks), no '?' to confirm lines, no F5
 * or F8; EMM386's and HIMEM's other parameters (frame, sizes, I=, X=) are
 * ignored; DOS=HIGH frees no conventional memory (the DOS's structures
 * stay where they are), it only takes the HMA.
 */
#include "emu/dos/dos_internal.h"

#include "core/alloc.h"
#include "core/path.h"
#include "core/str.h"
#include "plat/fs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- Words ---------------------------------------------------------------- */

static char upper(char c)
{
    return c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
}

static bool same(const char *a, const char *b)
{
    while (*a != '\0' && upper(*a) == upper(*b)) {
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static const char *skip_blanks(const char *p)
{
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    return p;
}

/* The next word of `p` (up to a blank or a ',') into `out`; after it. */
static const char *next_word(const char *p, char *out, size_t max)
{
    size_t n = 0;
    p = skip_blanks(p);
    while (*p == ',') {
        p = skip_blanks(p + 1);
    }
    while (*p != '\0' && *p != ' ' && *p != '\t' && *p != ',') {
        if (n + 1 < max) {
            out[n++] = *p;
        }
        p++;
    }
    out[n] = '\0';
    return p;
}

/* A path names the DOS's own `name` ("C:\DOS\HIMEM.SYS", "himem.sys";
 * "KEYB" for KEYB.COM): its file name, with or without the extension. */
static bool names(const char *path, const char *name)
{
    const char *slash = strrchr(path, '\\'), *colon = strchr(path, ':');
    const char *base = slash != NULL ? slash + 1 : colon != NULL ? colon + 1 : path;
    size_t n = strcspn(name, "."), i;
    if (same(base, name)) {
        return true;
    }
    if (strlen(base) != n) {
        return false;
    }
    for (i = 0; i < n; i++) {
        if (upper(base[i]) != name[i]) {
            return false;
        }
    }
    return true;
}

/* ---- Lines ------------------------------------------------------------------ */

typedef enum LineResult {
    LINE_OK,
    LINE_ERROR,      /* "Error in CONFIG.SYS line N" */
    LINE_REPORTED    /* its own message said */
} LineResult;

/* What the lines read set, and where its messages go (NULL: nowhere). */
typedef struct Reader {
    DosSysConfig *sys;
    Dos          *d;
} Reader;

static void say(const Reader *r, const char *fmt, const char *arg)
{
    char text[160];
    if (r->d != NULL) {
        snprintf(text, sizeof(text), fmt, arg);
        dos_console_message(r->d, text);
    }
}

/* ON or OFF into *out. */
static LineResult on_off(const char *value, bool *out)
{
    char w[8];
    next_word(value, w, sizeof(w));
    if (!same(w, "ON") && !same(w, "OFF")) {
        return LINE_ERROR;
    }
    *out = same(w, "ON");
    return LINE_OK;
}

static LineResult kw_device(const Reader *r, const char *value)
{
    char path[DOS_PATH_MAX + 16], w[16];
    const char *rest = next_word(value, path, sizeof(path));
    if (names(path, "HIMEM.SYS")) {
        r->sys->xms = true;
        return LINE_OK;
    }
    if (names(path, "EMM386.EXE")) {
        r->sys->emm = DOS_EMM_EMS;
        for (rest = next_word(rest, w, sizeof(w)); w[0] != '\0';
             rest = next_word(rest, w, sizeof(w))) {
            if (same(w, "NOEMS")) {
                r->sys->emm = DOS_EMM_NOEMS;
            }
        }
        return LINE_OK;
    }
    say(r, "Bad or missing %s\r\n", path);
    return LINE_REPORTED;
}

static LineResult kw_dos(const Reader *r, const char *value)
{
    char w[16];
    const char *rest;
    for (rest = next_word(value, w, sizeof(w)); w[0] != '\0';
         rest = next_word(rest, w, sizeof(w))) {
        if (same(w, "HIGH") || same(w, "LOW")) {
            r->sys->dos_high = same(w, "HIGH");
        } else if (same(w, "UMB") || same(w, "NOUMB")) {
            r->sys->umb = same(w, "UMB");
        } else {
            return LINE_ERROR;
        }
    }
    return LINE_OK;
}

static LineResult kw_dpmi(const Reader *r, const char *value)
{
    bool on;
    LineResult result = on_off(value, &on);
    if (result == LINE_OK) {
        r->sys->without_dpmi = !on;
    }
    return result;
}

static LineResult kw_files(const Reader *r, const char *value)
{
    int n = atoi(skip_blanks(value));
    if (n < 8 || n > 255) {
        return LINE_ERROR;
    }
    r->sys->files = n > DOS_FILES ? DOS_FILES : (unsigned)n;
    return LINE_OK;
}

static LineResult kw_break(const Reader *r, const char *value)
{
    return on_off(value, &r->sys->break_on);
}

static LineResult kw_numlock(const Reader *r, const char *value)
{
    bool on;
    LineResult result = on_off(value, &on);
    if (result == LINE_OK) {
        r->sys->numlock = on ? 1 : 0;
    }
    return result;
}

static LineResult kw_shell(const Reader *r, const char *value)
{
    const char *rest = next_word(value, r->sys->shell, sizeof(r->sys->shell));
    snprintf(r->sys->shell_args, sizeof(r->sys->shell_args), "%s", skip_blanks(rest));
    return r->sys->shell[0] != '\0' ? LINE_OK : LINE_ERROR;
}

static LineResult kw_install(const Reader *r, const char *value)
{
    char path[DOS_PATH_MAX + 16];
    const char *rest = next_word(value, path, sizeof(path));
    if (!names(path, "KEYB.COM")) {
        say(r, "Bad or missing %s\r\n", path);
        return LINE_REPORTED;
    }
    next_word(rest, r->sys->keyboard, sizeof(r->sys->keyboard));
    return LINE_OK;
}

static LineResult kw_set(const Reader *r, const char *value)
{
    const char *eq = strchr(value, '=');
    size_t n = strlen(r->sys->environment), k;
    if (eq == NULL || eq == skip_blanks(value)) {
        return LINE_ERROR;
    }
    value = skip_blanks(value);
    if (n + (size_t)(strlen(value)) + 2 > sizeof(r->sys->environment)) {
        say(r, "%s", "Out of environment space\r\n");
        return LINE_REPORTED;
    }
    for (k = 0; value + k < eq; k++) {
        r->sys->environment[n++] = upper(value[k]);
    }
    snprintf(r->sys->environment + n, sizeof(r->sys->environment) - n, "%s\n", eq);
    return LINE_OK;
}

static LineResult kw_country(const Reader *r, const char *value)
{
    if (atoi(skip_blanks(value)) != 1) {
        say(r, "%s", "Invalid COUNTRY code or code page\r\n");
        return LINE_REPORTED;
    }
    return LINE_OK;
}

static LineResult kw_accepted(const Reader *r, const char *value)
{
    CORE_UNUSED(r);
    CORE_UNUSED(value);
    return LINE_OK;
}

typedef LineResult (*Keyword)(const Reader *r, const char *value);

static const struct {
    const char *name;
    Keyword     read;
} KEYWORDS[] = {
    { "DEVICE", kw_device },   { "DEVICEHIGH", kw_device }, { "DOS", kw_dos },
    { "DPMI", kw_dpmi },       { "FILES", kw_files },       { "BREAK", kw_break },
    { "SHELL", kw_shell },     { "INSTALL", kw_install },   { "SET", kw_set },
    { "NUMLOCK", kw_numlock }, { "COUNTRY", kw_country },   { "BUFFERS", kw_accepted },
    { "STACKS", kw_accepted }, { "FCBS", kw_accepted },     { "LASTDRIVE", kw_accepted },
};

/* A line's keyword (in capitals) and its value: after '=' (or after the
 * blank of SET); false for a remark or an empty line. */
static bool split(const char *line, char *keyword, size_t max, const char **value)
{
    size_t n = 0;
    const char *p = skip_blanks(line);
    if (*p == '\0' || *p == ';') {
        return false;
    }
    while (*p != '\0' && *p != '=' && *p != ' ' && *p != '\t') {
        if (n + 1 < max) {
            keyword[n++] = upper(*p);
        }
        p++;
    }
    keyword[n] = '\0';
    if (strcmp(keyword, "REM") == 0) {
        return false;
    }
    p = skip_blanks(p);
    if (*p == '=') {
        p++;
    } else if (strcmp(keyword, "SET") != 0) {
        p = NULL;   /* no '=': not a line it knows */
    }
    *value = p;
    return true;
}

static void read_line(const Reader *r, const char *line, unsigned number)
{
    char keyword[16];
    const char *value;
    LineResult result = LINE_ERROR;
    size_t i;
    if (!split(line, keyword, sizeof(keyword), &value)) {
        return;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(KEYWORDS) && value != NULL; i++) {
        if (strcmp(KEYWORDS[i].name, keyword) == 0) {
            result = KEYWORDS[i].read(r, value);
            break;
        }
    }
    if (result == LINE_ERROR && r->d != NULL) {
        char text[64];
        snprintf(text, sizeof(text), "Error in CONFIG.SYS line %u\r\n", number);
        if (i == CORE_ARRAY_COUNT(KEYWORDS) || value == NULL) {
            dos_console_message(r->d, "Unrecognized command in CONFIG.SYS\r\n");
        }
        dos_console_message(r->d, text);
    }
}

/* Each line of `text` (CR LF or LF; Ctrl-Z ends it) through `fn`. */
static void each_line(const char *text, size_t size, void (*fn)(void *user, const char *line,
                                                                  unsigned number),
                      void *user)
{
    char line[256];
    size_t at = 0;
    unsigned number = 0;
    while (at < size && text[at] != 0x1A) {
        size_t n = 0;
        while (at < size && text[at] != '\n' && text[at] != 0x1A) {
            if (text[at] != '\r' && n + 1 < sizeof(line)) {
                line[n++] = text[at];
            }
            at++;
        }
        if (at < size && text[at] == '\n') {
            at++;
        }
        line[n] = '\0';
        fn(user, line, ++number);
    }
}

static void read_each(void *user, const char *line, unsigned number)
{
    read_line((const Reader *)user, line, number);
}

/* The file's lines into `sys` (its defaults when the file is read). */
static bool read_file(const char *path, DosSysConfig *sys, Dos *d)
{
    char *text;
    size_t size;
    Reader r;
    if (path == NULL || plat_file_read_all(path, &text, &size, NULL) != CORE_STATUS_OK) {
        return false;
    }
    sys->found = true;
    sys->xms = false;
    sys->emm = DOS_EMM_NONE;
    sys->without_dpmi = false;
    sys->umb = false;
    sys->files = 8;
    r.sys = sys;
    r.d = d;
    each_line(text, size, read_each, &r);
    core_free(text);
    return true;
}

/* ---- The boot ------------------------------------------------------------------ */

void dos_config_read(Dos *d)
{
    DosSysConfig *sys = &d->sys;
    memset(sys, 0, sizeof(*sys));
    sys->xms = true;
    sys->emm = d->config.emm;
    sys->without_dpmi = d->config.without_dpmi;
    sys->umb = true;
    sys->files = DOS_FILES;
    sys->numlock = -1;
    read_file(d->config_sys, sys, d);
    if (d->config.memory_fixed) {
        sys->xms = true;
        sys->emm = d->config.emm;
        sys->without_dpmi = d->config.without_dpmi;
    }
    if (sys->emm != DOS_EMM_NONE && !sys->xms) {
        dos_console_message(d, "EMM386 not installed - XMS manager not present.\r\n");
        sys->emm = DOS_EMM_NONE;
    }
    if (sys->keyboard[0] != '\0' && !bios_set_layout(d->bios, sys->keyboard)) {
        dos_console_message(d, "Invalid keyboard code specified\r\n");
    }
}

/* ---- The memory managers' lines ------------------------------------------------ */

bool dos_config_memory(const char *path, DosEmmMode *emm, bool *without_dpmi)
{
    DosSysConfig sys;
    memset(&sys, 0, sizeof(sys));
    if (!read_file(path, &sys, NULL)) {
        return false;
    }
    *emm = sys.xms ? sys.emm : DOS_EMM_NONE;
    *without_dpmi = sys.without_dpmi;
    return true;
}

/* A line of the memory managers (HIMEM, EMM386, DPMI=): the edit writes them. */
static bool memory_line(const char *line)
{
    char keyword[16], path[DOS_PATH_MAX + 16];
    const char *value;
    if (!split(line, keyword, sizeof(keyword), &value) || value == NULL) {
        return false;
    }
    if (strcmp(keyword, "DPMI") == 0) {
        return true;
    }
    if (strcmp(keyword, "DEVICE") != 0 && strcmp(keyword, "DEVICEHIGH") != 0) {
        return false;
    }
    next_word(value, path, sizeof(path));
    return names(path, "HIMEM.SYS") || names(path, "EMM386.EXE");
}

static void keep_each(void *user, const char *line, unsigned number)
{
    CORE_UNUSED(number);
    if (!memory_line(line)) {
        core_strbuf_append_cstr((CoreStrBuf *)user, line);
        core_strbuf_append_cstr((CoreStrBuf *)user, "\r\n");
    }
}

CoreStatus dos_config_set_memory(const char *path, DosEmmMode emm, bool without_dpmi,
                                 CoreError *err)
{
    static const char *const EMM_LINES[] = {
        [DOS_EMM_NONE] = "", [DOS_EMM_EMS] = "DEVICE=EMM386.EXE RAM\r\n",
        [DOS_EMM_NOEMS] = "DEVICE=EMM386.EXE NOEMS\r\n",
    };
    CoreStrBuf out;
    CoreStatus status;
    char *text = NULL;
    size_t size = 0;
    core_strbuf_init(&out);
    core_strbuf_append_cstr(&out, "DEVICE=HIMEM.SYS\r\n");
    core_strbuf_append_cstr(&out, EMM_LINES[emm]);
    if (without_dpmi) {
        core_strbuf_append_cstr(&out, "DPMI=OFF\r\n");
    }
    if (plat_file_read_all(path, &text, &size, NULL) == CORE_STATUS_OK) {
        each_line(text, size, keep_each, &out);
        core_free(text);
    } else {
        core_strbuf_append_cstr(&out, "DOS=UMB\r\nFILES=40\r\n");   /* a new file */
    }
    {
        CoreStrBuf dir;   /* config/ride-dos/ is made when it is first written */
        core_strbuf_init(&dir);
        core_strbuf_append_str(&dir, core_path_parent(core_str_from_cstr(path)));
        status = plat_dir_create_all(core_strbuf_cstr(&dir), err);
        core_strbuf_fini(&dir);
    }
    if (status == CORE_STATUS_OK) {
        status = plat_file_write_atomic(path, out.data, out.len, err);
    }
    core_strbuf_fini(&out);
    return status;
}
