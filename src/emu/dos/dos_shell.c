/*
 * emu/dos/dos_shell.c - COMMAND.COM: the DOS's own command interpreter
 * (07 §7, spec §9.7), a host-implemented program with a real PSP.
 *
 * COMMAND.COM is one of the DOS's own files (in the system drive's root).
 * Its code is a few bytes: it keeps 8 KB, then calls the ROM's shell stub
 * (trap, RETF) over and over; each call comes back with the registers of
 * an INT 21h or, with CF set, an INT 10h that it makes, and the next call
 * brings the results. Everything else is here, in C: the interpreter asks
 * the DOS for what it does through those interrupts, as a real shell
 * would (so redirection of its output, hooks and the DOS's own checks all
 * apply), and keeps its state between calls as coroutines (DOS_CO_* in
 * spirit: locals live in the DosShell).
 *
 * The line typed at the prompt is edited in place, with a history and
 * completion (dos_shell_edit.c, as DOSKEY); its commands are in
 * dos_shell_commands.c.
 *
 * Commands (this step): drive changes (D:), CD/CHDIR, DIR (/W), MD/MKDIR,
 * RD/RMDIR, DEL/ERASE, REN/RENAME, COPY, TYPE, CLS, ECHO, SET, PATH,
 * PROMPT ($P $G $N $L $Q $_ $$ $V), VER, EXIT, HELP, LH/LOADHIGH, KEYB
 * (MS-DOS's external KEYB, built in: the BIOS's layout);
 * programs (.COM, .EXE) by name from the current directory, then PATH.
 *
 * Batch files: dos_shell_batch.c.
 *
 * COMMAND /C command runs it and ends with its code; /K runs it and stays.
 *
 * Limits: no redirection or pipes (> < |), no wildcards in REN, COPY does not join
 * files (+), DIR /P does not pause; Ctrl-C at the prompt is ignored.
 */
#include "emu/dos/dos_shell_internal.h"

#include "core/alloc.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* ---- The program ------------------------------------------------------------- */

/* mov sp, DOS_SB_STACK; mov bx, DOS_SB_PARAS; mov ah, 4Ah; int 21h (keep 8 KB);
 * call far F000:DR_SHELL_START; jmp c; l: call far F000:DR_SHELL;
 * c: jc v; jz k; int 21h; jmp l; v: int 10h; jmp l; k: int 16h; jmp l.
 * The trap sets CF for INT 10h, ZF for INT 16h, neither for INT 21h. */
static const uint8_t IMAGE[] = {
    0xBC, DOS_SB_STACK & 0xFF, DOS_SB_STACK >> 8,
    0xBB, DOS_SB_PARAS & 0xFF, DOS_SB_PARAS >> 8,
    0xB4, 0x4A, 0xCD, 0x21,
    0x9A, DR_SHELL_START & 0xFF, DR_SHELL_START >> 8, BIOS_SEG & 0xFF, BIOS_SEG >> 8,
    0xEB, 0x05,
    0x9A, DR_SHELL & 0xFF, DR_SHELL >> 8, BIOS_SEG & 0xFF, BIOS_SEG >> 8,
    0x72, 0x06, 0x74, 0x08, 0xCD, 0x21, 0xEB, 0xF3,
    0xCD, 0x10, 0xEB, 0xEF,
    0xCD, 0x16, 0xEB, 0xEB
};

const uint8_t *dos_shell_image(size_t *size)
{
    *size = sizeof(IMAGE);
    return IMAGE;
}

/* ---- State ---------------------------------------------------------------------- */

#define SHELLS 4   /* shells running inside shells */

/* The state of the shell at `seg`; a new one when it starts (`start`), in
 * a free slot or the oldest. */
static DosShell *shell_of(Dos *d, uint16_t seg, bool start)
{
    DosShell *all, *slot = NULL;
    size_t i;
    if (d->shell == NULL) {
        d->shell = (DosShell *)core_alloc_zero(sizeof(DosShell) * SHELLS);
    }
    all = d->shell;
    for (i = 0; i < SHELLS && slot == NULL; i++) {
        if (all[i].seg == seg) {
            slot = &all[i];
        }
    }
    if (slot != NULL && !start) {
        return slot;
    }
    for (i = 0; i < SHELLS && slot == NULL; i++) {
        if (all[i].seg == 0) {
            slot = &all[i];
        }
    }
    if (slot == NULL) {
        slot = &all[0];
    }
    core_free(slot->names);
    dos_shell_edit_free(slot);
    dos_shell_batch_free(slot);
    memset(slot, 0, sizeof(*slot));
    slot->seg = seg;
    return slot;
}

void dos_shell_queue(Dos *d, const char *lines)
{
    snprintf(d->shell_queue, sizeof d->shell_queue, "%s", lines);
}

bool dos_shell_take_queued(Dos *d, DosShell *sh)
{
    size_t n = strcspn(d->shell_queue, "\r");
    if (d->shell_queue[0] == '\0') {
        return false;
    }
    snprintf(sh->line, sizeof sh->line, "%.*s", (int)n, d->shell_queue);
    memmove(d->shell_queue, d->shell_queue + n + (d->shell_queue[n] == '\r'),
            strlen(d->shell_queue + n + (d->shell_queue[n] == '\r')) + 1u);
    sh->queued = true;
    return true;
}

bool dos_shell_running(const Dos *d)
{
    size_t i;
    for (i = 0; d->shell != NULL && i < SHELLS; i++) {
        if (d->shell[i].seg != 0 && d->shell[i].seg == d->psp) {
            return true;
        }
    }
    return false;
}

void dos_shell_destroy(Dos *d)
{
    DosShell *all = d->shell;
    size_t i;
    if (all == NULL) {
        return;
    }
    for (i = 0; i < SHELLS; i++) {
        core_free(all[i].names);
        dos_shell_edit_free(&all[i]);
        dos_shell_batch_free(&all[i]);
    }
    core_free(all);
    d->shell = NULL;
}

/* ---- Calls -------------------------------------------------------------------- */

void dos_shell_call(DosShell *sh, uint16_t ax, uint16_t bx, uint16_t cx, uint16_t dx)
{
    sh->call.ax = ax;
    sh->call.bx = bx;
    sh->call.cx = cx;
    sh->call.dx = dx;
    sh->call.si = sh->call.di = 0;
    sh->call.ds = sh->call.es = sh->seg;
}

uint32_t dos_shell_at(const DosShell *sh, unsigned offset)
{
    return dos_linear(sh->seg, offset);
}

/* An ASCIZ string into the shell's buffer at `offset`. */
void dos_shell_put_string(Dos *d, const DosShell *sh, unsigned offset, const char *text)
{
    dos_write_guest(d, dos_shell_at(sh, offset), text, (uint32_t)strlen(text) + 1);
}

/* ---- Output -------------------------------------------------------------------- */

void dos_shell_say(DosShell *sh, const char *text)
{
    size_t n = strlen(text);
    if (n > DOS_SH_OUTPUT_MAX - sh->out_len) {
        n = DOS_SH_OUTPUT_MAX - sh->out_len;
    }
    memcpy(sh->out + sh->out_len, text, n);
    sh->out_len += n;
}

void dos_shell_sayf(DosShell *sh, const char *fmt, ...)
{
    char text[256];
    va_list args;
    va_start(args, fmt);
    vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    dos_shell_say(sh, text);
}

/* Room left before a flush is due. */
bool dos_shell_output_full(const DosShell *sh)
{
    return sh->out_len > DOS_SH_OUTPUT_MAX - 200;
}

/* Writes what was said to standard output (handle 1). Level 2. */
DosShStatus dos_shell_flush(Dos *d, DosShell *sh, unsigned lv)
{
    DOS_SH_BEGIN(sh, lv);
    sh->out_done = 0;
    while (sh->out_done < sh->out_len) {
        {
            size_t n = sh->out_len - sh->out_done;
            dos_write_guest(d, dos_shell_at(sh, DOS_SB_OUTPUT), sh->out + sh->out_done,
                            (uint32_t)n);
            dos_shell_call(sh, 0x4000, 1, (uint16_t)n, DOS_SB_OUTPUT);
        }
        DOS_SH_INT(sh, lv, 0x21);
        if (sh->cf || sh->got.ax == 0) {
            break;   /* the output is gone (a full disk): drop the rest */
        }
        sh->out_done += sh->got.ax;
    }
    sh->out_len = 0;
    DOS_SH_END(sh, lv);
}

/* ---- Words ---------------------------------------------------------------------- */

char dos_shell_upper(char c)
{
    return c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
}

bool dos_shell_blank(char c)
{
    return c == ' ' || c == '\t' || c == ',' || c == ';' || c == '=';
}

void dos_shell_upper_copy(char *out, const char *in, size_t max)
{
    size_t i;
    for (i = 0; in[i] != '\0' && i + 1 < max; i++) {
        out[i] = dos_shell_upper(in[i]);
    }
    out[i] = '\0';
}

/* The first word of `text` into `out` (at most `max` - 1 chars); what
 * follows it, blanks skipped. */
const char *dos_shell_word(const char *text, char *out, size_t max)
{
    size_t n = 0;
    while (dos_shell_blank(*text)) {
        text++;
    }
    while (*text != '\0' && !dos_shell_blank(*text)) {
        if (n + 1 < max) {
            out[n++] = *text;
        }
        text++;
    }
    out[n] = '\0';
    while (dos_shell_blank(*text)) {
        text++;
    }
    return text;
}

/* `a`, `b` and `c` one after the other into `out` (cut at `max` - 1). */
void dos_shell_join(char *out, size_t max, const char *a, const char *b, const char *c)
{
    const char *parts[3];
    size_t n = 0, i;
    parts[0] = a;
    parts[1] = b;
    parts[2] = c;
    for (i = 0; i < 3; i++) {
        size_t len = strlen(parts[i]);
        if (len > max - 1 - n) {
            len = max - 1 - n;
        }
        memcpy(out + n, parts[i], len);
        n += len;
    }
    out[n] = '\0';
}

bool dos_shell_has_wildcards(const char *path)
{
    return strpbrk(path, "*?") != NULL;
}

bool dos_shell_same(const char *a, const char *b)
{
    while (*a != '\0' && dos_shell_upper(*a) == dos_shell_upper(*b)) {
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

/* The directory part of `path` with its separator ("C:\X\", "C:", ""). */
void dos_shell_dir_part(const char *path, char *out)
{
    const char *slash = strrchr(path, '\\');
    const char *colon = strchr(path, ':');
    const char *end = slash != NULL ? slash + 1 : colon != NULL ? colon + 1 : path;
    memcpy(out, path, (size_t)(end - path));
    out[end - path] = '\0';
}

/* ---- Messages ---------------------------------------------------------------------- */

const char *dos_shell_error_text(unsigned code)
{
    static const struct { uint8_t code; const char *text; } TEXTS[] = {
        { DE_FILE_NOT_FOUND, "File not found" },
        { DE_PATH_NOT_FOUND, "Path not found" },
        { DE_TOO_MANY_FILES, "Too many open files" },
        { DE_ACCESS, "Access denied" },
        { DE_MEMORY, "Insufficient memory" },
        { DE_FORMAT, "Invalid program format" },
        { DE_DRIVE, "Invalid drive specification" },
        { DE_CURRENT_DIR, "Attempt to remove current directory" },
        { DE_DEVICE, "Not same device" },
        { DE_NO_MORE_FILES, "File not found" },
        { DE_EXISTS, "File exists" },
    };
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(TEXTS); i++) {
        if (TEXTS[i].code == code) {
            return TEXTS[i].text;
        }
    }
    return "General failure";
}

/* ---- The environment (SET, PATH, PROMPT) ----------------------------------------- */

uint16_t dos_shell_env_seg(Dos *d, const DosShell *sh)
{
    return dos_peek16(d, dos_linear(sh->seg, 0x2C));
}

/* The environment's strings ("A=1\0B=2\0\0") read into `out`. */
size_t dos_shell_env_read(Dos *d, const DosShell *sh, char *out, size_t max)
{
    uint16_t seg = dos_shell_env_seg(d, sh);
    size_t n = 0;
    if (seg == 0) {
        out[0] = out[1] = '\0';
        return 2;
    }
    while (n + 2 < max) {
        out[n] = (char)dos_peek8(d, dos_linear(seg, (unsigned)n));
        if (out[n] == '\0' && (n == 0 || out[n - 1] == '\0')) {
            out[n + 1] = '\0';
            return n + 1;
        }
        n++;
    }
    out[n] = out[n + 1] = '\0';
    return n + 1;
}

/* The value of `name` ("" if not set). */
void dos_shell_env_get(Dos *d, const DosShell *sh, const char *name, char *out, size_t max)
{
    char all[DOS_SH_ENV_PARAS * 16];
    size_t len = strlen(name);
    const char *p = all;
    dos_shell_env_read(d, sh, all, sizeof(all));
    out[0] = '\0';
    for (; *p != '\0'; p += strlen(p) + 1) {
        if (strncmp(p, name, len) == 0 && p[len] == '=') {
            snprintf(out, max, "%s", p + len + 1);
            return;
        }
    }
}

/* Sets `name` to `value` ("" removes it); false when there is no room. */
bool dos_shell_env_set(Dos *d, const DosShell *sh, const char *name, const char *value)
{
    char all[DOS_SH_ENV_PARAS * 16], out[DOS_SH_ENV_PARAS * 16];
    size_t len = strlen(name), n = 0, room;
    uint16_t seg = dos_shell_env_seg(d, sh);
    const char *p = all;
    dos_shell_env_read(d, sh, all, sizeof(all));
    for (; *p != '\0'; p += strlen(p) + 1) {
        size_t k = strlen(p) + 1;
        if (!(strncmp(p, name, len) == 0 && p[len] == '=')) {
            memcpy(out + n, p, k);
            n += k;
        }
    }
    if (value[0] != '\0') {
        size_t k = (size_t)snprintf(out + n, sizeof(out) - n, "%s=%s", name, value) + 1;
        n += k;
    }
    out[n++] = '\0';
    room = seg != 0 ? (size_t)dos_mem_size(d, seg) * 16u : 0;
    if (n + 2 > room || n > sizeof(out)) {
        return false;
    }
    dos_write_guest(d, dos_linear(seg, 0), out, (uint32_t)n);
    dos_poke16(d, dos_linear(seg, (unsigned)n), 0);   /* no program path after it */
    return true;
}

/* ---- Directories ---------------------------------------------------------------------- */

/* The current directory of the current drive into sh->dir ("C:\X"). */
void dos_shell_current_dir(Dos *d, DosShell *sh)
{
    snprintf(sh->dir, sizeof(sh->dir), "%c:%s", 'A' + d->drive, d->drives[d->drive].cwd);
}

/* ---- Searches --------------------------------------------------------------------------- */

void dos_shell_found(Dos *d, const DosShell *sh, DosShFound *out)
{
    uint32_t dta = dos_shell_at(sh, DOS_SB_DTA);
    memset(out->name, 0, sizeof(out->name));
    dos_read_guest(d, dta + 0x1E, out->name, 12);
    out->attr = dos_peek8(d, dta + 0x15);
    out->time = dos_peek16(d, dta + 0x16);
    out->date = dos_peek16(d, dta + 0x18);
    out->size = dos_peek32(d, dta + 0x1A);
}

/* Collects the names of the files `sh->path` matches into sh->names;
 * sh->count of them. With DA_DIRECTORY in `attr` its directories too
 * (but "." and ".."), each with a '\\' after its name. */
DosShStatus dos_shell_collect(Dos *d, DosShell *sh, unsigned lv, uint16_t attr)
{
    DOS_SH_BEGIN(sh, lv);
    if (sh->names == NULL) {
        sh->names = (char (*)[DOS_SH_NAME])core_alloc(sizeof(*sh->names) * DOS_SH_NAMES);
    }
    sh->count = 0;
    dos_shell_call(sh, 0x1A00, 0, 0, DOS_SB_DTA);
    DOS_SH_INT(sh, lv, 0x21);
    dos_shell_put_string(d, sh, DOS_SB_PATH, sh->path);
    dos_shell_call(sh, 0x4E00, 0, attr, DOS_SB_PATH);
    DOS_SH_INT(sh, lv, 0x21);
    while (!sh->cf && sh->count < DOS_SH_NAMES) {
        {
            DosShFound f;
            dos_shell_found(d, sh, &f);
            if (!(f.attr & DA_DIRECTORY)) {
                strcpy(sh->names[sh->count++], f.name);
            } else if ((attr & DA_DIRECTORY) && f.name[0] != '.') {
                snprintf(sh->names[sh->count++], DOS_SH_NAME, "%s\\", f.name);
            }
        }
        dos_shell_call(sh, 0x4F00, 0, 0, 0);
        DOS_SH_INT(sh, lv, 0x21);
    }
    DOS_SH_END(sh, lv);
}

/* The prompt from PROMPT (default $P$G). */
void dos_shell_prompt(Dos *d, DosShell *sh)
{
    char text[130];
    const char *p;
    dos_shell_env_get(d, sh, "PROMPT", text, sizeof(text));
    if (text[0] == '\0') {
        strcpy(text, "$P$G");
    }
    for (p = text; *p != '\0'; p++) {
        char c[2] = { *p, '\0' };
        if (*p != '$' || p[1] == '\0') {
            dos_shell_say(sh, c);
            continue;
        }
        switch (dos_shell_upper(*++p)) {
        case 'P': dos_shell_current_dir(d, sh); dos_shell_say(sh, sh->dir); break;
        case 'N': c[0] = (char)('A' + d->drive); dos_shell_say(sh, c); break;
        case 'G': dos_shell_say(sh, ">"); break;
        case 'L': dos_shell_say(sh, "<"); break;
        case 'Q': dos_shell_say(sh, "="); break;
        case 'B': dos_shell_say(sh, "|"); break;
        case '_': dos_shell_say(sh, "\r\n"); break;
        case '$': dos_shell_say(sh, "$"); break;
        case 'V': dos_shell_say(sh, DOS_PRODUCT); break;
        default: break;
        }
    }
}

/* The next command line into sh->line: edited at the console, or by
 * INT 21h/0Ah when standard input is not the console (a file). */
static DosShStatus read_line(Dos *d, DosShell *sh, unsigned lv)
{
    DOS_SH_BEGIN(sh, lv);
    dos_shell_call(sh, 0x4400, 0, 0, 0);
    DOS_SH_INT(sh, lv, 0x21);
    if (!sh->cf && (sh->got.dx & 0x81) == 0x81) {
        DOS_SH_AWAIT(sh, lv, dos_shell_edit_line(d, sh, lv + 1));
        DOS_SH_RETURN(sh, lv);
    }
    dos_poke8(d, dos_shell_at(sh, DOS_SB_INPUT), 127);
    dos_shell_call(sh, 0x0A00, 0, 0, DOS_SB_INPUT);
    DOS_SH_INT(sh, lv, 0x21);
    {
        unsigned n = dos_peek8(d, dos_shell_at(sh, DOS_SB_INPUT) + 1);
        dos_read_guest(d, dos_shell_at(sh, DOS_SB_INPUT) + 2, sh->line, n);
        sh->line[n] = '\0';
    }
    dos_shell_say(sh, "\n");
    DOS_SH_AWAIT(sh, lv, dos_shell_flush(d, sh, lv + 1));
    DOS_SH_END(sh, lv);
}

/* The command line's /C or /K and the command after it (the rest of the
 * line, as COMMAND.COM takes it) into sh->line; other switches are
 * ignored. /C's code is the shell's exit code, as MS-DOS 7's. */
static void read_given(Dos *d, DosShell *sh)
{
    char tail[128];
    unsigned n = dos_peek8(d, dos_linear(sh->seg, 0x80));
    const char *p = tail;
    if (n > 126) {
        n = 126;
    }
    dos_read_guest(d, dos_linear(sh->seg, 0x81), tail, n);
    tail[n] = '\0';
    tail[strcspn(tail, "\r")] = '\0';
    sh->given = 0;
    sh->given_pending = false;
    while (*p != '\0') {
        p += strspn(p, " \t");
        if (*p == '/' && (dos_shell_upper(p[1]) == 'C' || dos_shell_upper(p[1]) == 'K')) {
            sh->given = dos_shell_upper(p[1]);
            p += 2;
            p += strspn(p, " \t");
            strncpy(sh->line, p, sizeof(sh->line) - 1);
            sh->line[sizeof(sh->line) - 1] = '\0';
            sh->given_pending = true;
            return;
        }
        p += strcspn(p, " \t");
    }
}

/* The shell: its environment, then prompt, line, command, forever (or
 * until EXIT). Level 0. */
static DosShStatus shell(Dos *d, DosShell *sh)
{
    DOS_SH_BEGIN(sh, 0);
    /* Its own environment, with room for SET. */
    dos_shell_call(sh, 0x4800, DOS_SH_ENV_PARAS, 0, 0);
    DOS_SH_INT(sh, 0, 0x21);
    if (!sh->cf) {
        char all[DOS_SH_ENV_PARAS * 16];
        size_t n = dos_shell_env_read(d, sh, all, sizeof(all) - 2);
        sh->in = dos_shell_env_seg(d, sh);
        dos_write_guest(d, dos_linear(sh->got.ax, 0), all, (uint32_t)n);
        dos_poke16(d, dos_linear(sh->got.ax, (unsigned)n), 0);
        dos_poke16(d, dos_linear(sh->seg, 0x2C), sh->got.ax);
        if (sh->in != 0) {   /* the copy EXEC made: gone */
            dos_shell_call(sh, 0x4900, 0, 0, 0);
            sh->call.es = sh->in;
            DOS_SH_INT(sh, 0, 0x21);
        }
    }
    /* The boot's shell with an AUTOEXEC.BAT (D-059): it runs it, then the
     * program of the configuration, if any. */
    sh->boot_stage = 0;
    if (d->autoexec_bat != NULL && dos_peek16(d, dos_linear(sh->seg, 0x16)) == d->root_psp) {
        sh->boot_stage = d->boot_command ? 1 : 0;
        strcpy(sh->path, "C:\\AUTOEXEC.BAT");
        dos_shell_put_string(d, sh, DOS_SB_PATH, sh->path);
        dos_shell_call(sh, 0x4300, 0, 0, DOS_SB_PATH);
        DOS_SH_INT(sh, 0, 0x21);
        if (!sh->cf) {
            strcpy(sh->path, "C:\\AUTOEXEC.BAT");
            strcpy(sh->name, "C:\\AUTOEXEC");
            sh->args[0] = '\0';
            DOS_SH_AWAIT(sh, 0, dos_shell_batch_start(d, sh, 1));
        }
    }
    read_given(d, sh);
    if (sh->boot_stage == 0 && !sh->given) {
        dos_shell_say(sh, "\r\n" DOS_PRODUCT " - type HELP for the commands.\r\n\r\n");
    }
    while (!sh->exit) {
        /* Ctrl-C at the prompt is not the shell's end. */
        dos_shell_call(sh, 0x2523, 0, 0, DR_IRET);
        sh->call.ds = BIOS_SEG;
        DOS_SH_INT(sh, 0, 0x21);
        if (dos_shell_batch_has_line(sh)) {   /* a FOR's or a batch file's */
            DOS_SH_AWAIT(sh, 0, dos_shell_batch_line(d, sh, 1));
        } else if (sh->boot_stage == 1) {     /* after AUTOEXEC.BAT, the program */
            DOS_SH_AWAIT(sh, 0, dos_shell_run_boot(d, sh, 1));
            DOS_SH_AWAIT(sh, 0, dos_shell_flush(d, sh, 1));
            continue;
        } else if (sh->boot_stage == 2) {     /* and then the end, with its code */
            sh->exit = true;
            continue;
        } else if (sh->given_pending) {      /* /C or /K's command */
            sh->given_pending = false;
        } else if (sh->given == 'C') {       /* it ran: the end, with its code */
            sh->exit = true;
            continue;
        } else if (dos_shell_take_queued(d, sh)) {   /* a program opened from the host */
        } else {
            if (!sh->echo_off) {
                dos_shell_prompt(d, sh);
            }
            DOS_SH_AWAIT(sh, 0, dos_shell_flush(d, sh, 1));
            DOS_SH_AWAIT(sh, 0, read_line(d, sh, 1));
        }
        do {   /* IF, CALL and FOR leave the command they run in sh->line */
            sh->rerun = false;
            if (sh->line[strspn(sh->line, " \t")] != '\0') {
                sh->command = dos_shell_parse(sh);
                DOS_SH_AWAIT(sh, 0, sh->command(d, sh));
                DOS_SH_AWAIT(sh, 0, dos_shell_flush(d, sh, 1));
            }
        } while (sh->rerun);
        sh->calling = false;
        if (!sh->echo_off && !sh->queued && sh->given != 'C' && strcmp(sh->name, "CLS") != 0 &&
            sh->line[0] != '\0') {
            dos_shell_say(sh, "\r\n");
        }
        sh->queued = false;
    }
    dos_shell_call(sh, (uint16_t)(0x4C00 | (sh->boot_stage != 0 || sh->given == 'C'
                                                ? sh->errorlevel : 0)), 0, 0, 0);
    DOS_SH_INT(sh, 0, 0x21);
    DOS_SH_END(sh, 0);
}

/* ---- The trap --------------------------------------------------------------------------- */

X86TrapResult dos_shell_trap(Dos *d, bool start)
{
    X86State *s = x86_cpu_state(d->cpu);
    uint32_t sp = dos_linear(s->seg[X86_SS].selector, x86_reg16(s->regs, X86_ESP));
    DosShell *sh = shell_of(d, dos_peek16(d, sp + 2), start);   /* the far call's CS */
    DosShRegs *g = &sh->got;
    g->ax = (uint16_t)x86_reg16(s->regs, X86_EAX);
    g->bx = (uint16_t)x86_reg16(s->regs, X86_EBX);
    g->cx = (uint16_t)x86_reg16(s->regs, X86_ECX);
    g->dx = (uint16_t)x86_reg16(s->regs, X86_EDX);
    sh->cf = (s->eflags & X86_FLAG_CF) != 0;
    do {
        sh->status = shell(d, sh);
    } while (sh->status == DOS_SH_AGAIN);
    if (sh->status != DOS_SH_CALL) {
        return X86_TRAP_STOP;   /* it ended without a call: cannot happen */
    }
    x86_set_reg16(s->regs, X86_EAX, sh->call.ax);
    x86_set_reg16(s->regs, X86_EBX, sh->call.bx);
    x86_set_reg16(s->regs, X86_ECX, sh->call.cx);
    x86_set_reg16(s->regs, X86_EDX, sh->call.dx);
    x86_set_reg16(s->regs, X86_ESI, sh->call.si);
    x86_set_reg16(s->regs, X86_EDI, sh->call.di);
    x86_cpu_load_segment(d->cpu, X86_DS, sh->call.ds);
    x86_cpu_load_segment(d->cpu, X86_ES, sh->call.es);
    s->eflags &= ~(uint32_t)(X86_FLAG_CF | X86_FLAG_ZF);
    if (sh->vector == 0x10) {
        s->eflags |= X86_FLAG_CF;
    } else if (sh->vector == 0x16) {
        s->eflags |= X86_FLAG_ZF;
    }
    return X86_TRAP_CONTINUE;
}
