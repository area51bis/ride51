/*
 * emu/dos/dos_shell_commands.c - COMMAND.COM's internal commands and the
 * running of programs (dos_shell.c has the loop).
 */
#include "emu/dos/dos_shell_internal.h"

#include <stdio.h>
#include <string.h>

/* ---- Commands ------------------------------------------------------------------------- */

/* VER */
static DosShStatus cmd_ver(Dos *d, DosShell *sh)
{
    dos_shell_sayf(sh, "\r\n%s (the DOS of RIDE51, not MS-DOS), reporting DOS version %u.%02u\r\n",
         DOS_PRODUCT, d->config.version_major, d->config.version_minor);
    return DOS_SH_DONE;
}

static const char *const HELP[] = {
    "CALL     Runs a batch file from a batch file, then goes on",
    "CD       Shows or changes the current directory",
    "CLS      Clears the screen",
    "COPY     Copies files",
    "DEL      Deletes files (ERASE)",
    "DIR      Lists a directory (/W: wide)",
    "ECHO     Shows a message, or turns the echo of commands ON or OFF",
    "EXIT     Ends the shell",
    "FOR      Runs a command for each item: FOR %v IN (set) DO command",
    "GOTO     Goes on at a label of the batch file (:label)",
    "HELP     Shows this list",
    "IF       Runs a command if [NOT] ERRORLEVEL n, EXIST file, or a==b",
    "KEYB     Loads a keyboard layout (KEYB SP); alone, shows the one loaded",
    "LH       Runs a program in upper memory (LOADHIGH)",
    "MD       Makes a directory (MKDIR)",
    "PATH     Shows or sets where programs are looked for",
    "PAUSE    Waits for a key",
    "PROMPT   Changes the prompt ($P path, $G >, $N drive, $_ new line)",
    "RD       Removes a directory (RMDIR)",
    "REM      A remark in a batch file",
    "REN      Renames a file (RENAME)",
    "SET      Shows or sets environment variables",
    "SHIFT    Shifts the batch file's parameters (%2 becomes %1)",
    "TYPE     Shows a text file",
    "VER      Shows the DOS version",
    "X:       Changes the current drive",
};

/* HELP */
static DosShStatus cmd_help(Dos *d, DosShell *sh)
{
    size_t i;
    CORE_UNUSED(d);
    for (i = 0; i < CORE_ARRAY_COUNT(HELP); i++) {
        dos_shell_sayf(sh, "%s\r\n", HELP[i]);
    }
    dos_shell_say(sh, "Programs (.COM, .EXE) and batch files (.BAT) run by their name.\r\n");
    return DOS_SH_DONE;
}

/* ECHO [ON | OFF | text], ECHO. (an empty line) */
static DosShStatus cmd_echo(Dos *d, DosShell *sh)
{
    CORE_UNUSED(d);
    if (sh->args[0] == '\0') {
        dos_shell_say(sh, sh->echo_off ? "ECHO is off\r\n" : "ECHO is on\r\n");
    } else if (dos_shell_same(sh->args, "ON") || dos_shell_same(sh->args, "OFF")) {
        sh->echo_off = dos_shell_same(sh->args, "OFF");
    } else {
        dos_shell_sayf(sh, "%s\r\n", sh->args[0] == '.' ? sh->args + 1 : sh->args);
    }
    return DOS_SH_DONE;
}

/* EXIT */
static DosShStatus cmd_exit(Dos *d, DosShell *sh)
{
    CORE_UNUSED(d);
    sh->exit = true;
    return DOS_SH_DONE;
}

/* CLS: the mode set again clears the screen. */
static DosShStatus cmd_cls(Dos *d, DosShell *sh)
{
    CORE_UNUSED(d);
    DOS_SH_BEGIN(sh, 1);
    dos_shell_call(sh, 0x0F00, 0, 0, 0);   /* the mode */
    DOS_SH_INT(sh, 1, 0x10);
    dos_shell_call(sh, sh->got.ax & 0x7F, 0, 0, 0);
    DOS_SH_INT(sh, 1, 0x10);
    DOS_SH_END(sh, 1);
}

/* KEYB [code[,[page][,file]]]: MS-DOS's KEYB, built in: the layout INT
 * 09h translates keys by (bios_layouts.c), in code page 437. ERRORLEVEL 1
 * for a code it does not know, 3 for another code page. */
static DosShStatus cmd_keyb(Dos *d, DosShell *sh)
{
    char code[16], page[16];
    size_t n = strcspn(sh->args, ", "), i;
    bool known = false;
    if (sh->args[0] == '\0') {
        dos_shell_sayf(sh, "Current keyboard code: %s  code page: 437\r\n"
                           "Current CON code page: 437\r\n",
             bios_layout(d->bios));
        return DOS_SH_DONE;
    }
    snprintf(code, sizeof(code), "%.*s", (int)n, sh->args);
    page[0] = '\0';
    if (sh->args[n] == ',') {
        size_t k = strcspn(sh->args + n + 1, ", ");
        snprintf(page, sizeof(page), "%.*s", (int)k, sh->args + n + 1);
    }
    for (i = 0; i < bios_layout_count(); i++) {
        known = known || strcmp(bios_layout_id(i), code) == 0;   /* the arguments are in capitals */
    }
    if (!known) {
        if (strcmp(code, "/?") != 0) {
            dos_shell_say(sh, "Invalid keyboard code specified\r\n");
            sh->errorlevel = 1;
        }
        dos_shell_say(sh, "Keyboard codes:");
        for (i = 0; i < bios_layout_count(); i++) {
            dos_shell_sayf(sh, " %s (%s)", bios_layout_id(i), bios_layout_name(i));
        }
        dos_shell_say(sh, "\r\n");
        return DOS_SH_DONE;
    }
    if (page[0] != '\0' && strcmp(page, "437") != 0) {
        dos_shell_sayf(sh, "Code page requested (%s) is not valid for given keyboard code\r\n",
                       page);
        sh->errorlevel = 3;
        return DOS_SH_DONE;
    }
    bios_set_layout(d->bios, code);
    sh->errorlevel = 0;
    return DOS_SH_DONE;
}

static void set_variable(Dos *d, DosShell *sh, const char *name, const char *value)
{
    if (!dos_shell_env_set(d, sh, name, value)) {
        dos_shell_say(sh, "Out of environment space\r\n");
    }
}

/* SET */
static DosShStatus cmd_set(Dos *d, DosShell *sh)
{
    char *eq = strchr(sh->args, '=');
    if (sh->args[0] == '\0') {
        char all[DOS_SH_ENV_PARAS * 16];
        const char *p = all;
        dos_shell_env_read(d, sh, all, sizeof(all));
        for (; *p != '\0'; p += strlen(p) + 1) {
            dos_shell_sayf(sh, "%s\r\n", p);
        }
    } else if (eq == NULL) {
        dos_shell_say(sh, "Syntax error\r\n");
    } else {
        char name[64];
        size_t n = (size_t)(eq - sh->args);
        if (n >= sizeof(name)) {
            n = sizeof(name) - 1;
        }
        memcpy(name, sh->args, n);
        name[n] = '\0';
        dos_shell_upper_copy(name, name, sizeof(name));
        set_variable(d, sh, name, eq + 1);
    }
    return DOS_SH_DONE;
}

/* PATH */
static DosShStatus cmd_path(Dos *d, DosShell *sh)
{
    if (sh->args[0] == '\0') {
        char value[200];
        dos_shell_env_get(d, sh, "PATH", value, sizeof(value));
        dos_shell_sayf(sh, value[0] != '\0' ? "PATH=%s\r\n" : "No Path\r\n", value);
    } else {
        char value[130];
        dos_shell_upper_copy(value, strcmp(sh->args, ";") == 0 ? "" : sh->args, sizeof(value));
        set_variable(d, sh, "PATH", value);
    }
    return DOS_SH_DONE;
}

/* PROMPT */
static DosShStatus cmd_prompt(Dos *d, DosShell *sh)
{
    set_variable(d, sh, "PROMPT", sh->args);
    return DOS_SH_DONE;
}

/* X: */
static DosShStatus cmd_drive(Dos *d, DosShell *sh)
{
    CORE_UNUSED(d);
    DOS_SH_BEGIN(sh, 1);
    dos_shell_call(sh, 0x0E00, 0, 0, (uint16_t)(dos_shell_upper(sh->name[0]) - 'A'));
    DOS_SH_INT(sh, 1, 0x21);
    dos_shell_call(sh, 0x1900, 0, 0, 0);
    DOS_SH_INT(sh, 1, 0x21);
    if ((sh->got.ax & 0xFF) != (unsigned)(dos_shell_upper(sh->name[0]) - 'A')) {
        dos_shell_say(sh, "Invalid drive specification\r\n");
    }
    DOS_SH_END(sh, 1);
}

/* CD */
static DosShStatus cmd_cd(Dos *d, DosShell *sh)
{
    DOS_SH_BEGIN(sh, 1);
    if (sh->args[0] == '\0' || (sh->args[1] == ':' && sh->args[2] == '\0')) {
        unsigned drive = sh->args[0] != '\0' ? (unsigned)(dos_shell_upper(sh->args[0]) - 'A')
                                              : d->drive;
        if (drive >= DOS_DRIVES || !dos_drive_valid(d, drive)) {
            dos_shell_say(sh, "Invalid drive specification\r\n");
        } else {
            dos_shell_sayf(sh, "%c:%s\r\n", 'A' + drive, d->drives[drive].cwd);
        }
    } else {
        dos_shell_put_string(d, sh, DOS_SB_PATH, sh->args);
        dos_shell_call(sh, 0x3B00, 0, 0, DOS_SB_PATH);
        DOS_SH_INT(sh, 1, 0x21);
        if (sh->cf) {
            dos_shell_say(sh, "Invalid directory\r\n");
        }
    }
    DOS_SH_END(sh, 1);
}

/* MD and RD: one INT 21h on the path. */
static DosShStatus dir_call(Dos *d, DosShell *sh, uint16_t ax, const char *failure)
{
    DOS_SH_BEGIN(sh, 1);
    if (sh->args[0] == '\0') {
        dos_shell_say(sh, "Required parameter missing\r\n");
    } else {
        dos_shell_word(sh->args, sh->path, sizeof(sh->path));
        dos_shell_put_string(d, sh, DOS_SB_PATH, sh->path);
        dos_shell_call(sh, ax, 0, 0, DOS_SB_PATH);
        DOS_SH_INT(sh, 1, 0x21);
        if (sh->cf) {
            dos_shell_sayf(sh, "%s\r\n", failure);
        }
    }
    DOS_SH_END(sh, 1);
}

static DosShStatus cmd_md(Dos *d, DosShell *sh)
{
    return dir_call(d, sh, 0x3900, "Unable to create directory");
}

static DosShStatus cmd_rd(Dos *d, DosShell *sh)
{
    return dir_call(d, sh, 0x3A00, "Invalid path, not directory,\r\nor directory not empty");
}

/* ---- DIR ------------------------------------------------------------------------------- */

/* "1,234,567" */
static void thousands(uint32_t n, char *out)
{
    char digits[16];
    int len = sprintf(digits, "%lu", (unsigned long)n), i, o = 0;
    for (i = 0; i < len; i++) {
        if (i > 0 && (len - i) % 3 == 0) {
            out[o++] = ',';
        }
        out[o++] = digits[i];
    }
    out[o] = '\0';
}

static void dir_line(DosShell *sh, const DosShFound *f)
{
    char base[9], ext[4], size[16];
    const char *dot = strchr(f->name, '.');
    size_t n = dot != NULL && f->name[0] != '.' ? (size_t)(dot - f->name) : strlen(f->name);
    unsigned hour = f->time >> 11, minute = (f->time >> 5) & 63;
    memcpy(base, f->name, n);
    base[n] = '\0';
    snprintf(ext, sizeof(ext), "%s", dot != NULL && f->name[0] != '.' ? dot + 1 : "");
    if (sh->wide) {
        char cell[16];
        snprintf(cell, sizeof(cell), (f->attr & DA_DIRECTORY) ? "[%s]" : "%s", f->name);
        dos_shell_sayf(sh, "%-16s", cell);
        if (++sh->index % 5 == 0) {
            dos_shell_say(sh, "\r\n");
        }
        return;
    }
    if (f->attr & DA_DIRECTORY) {
        dos_shell_sayf(sh, "%-8s %-3s %-13s ", base, ext, "<DIR>");
    } else {
        thousands(f->size, size);
        dos_shell_sayf(sh, "%-8s %-3s %13s ", base, ext, size);
    }
    dos_shell_sayf(sh, "%02u-%02u-%02u  %2u:%02u%c\r\n", (f->date >> 5) & 15, f->date & 31,
         ((f->date >> 9) + 80) % 100, hour % 12 == 0 ? 12 : hour % 12, minute,
         hour < 12 ? 'a' : 'p');
}

/* DIR [path] [/W] [/P] */
static DosShStatus cmd_dir(Dos *d, DosShell *sh)
{
    DOS_SH_BEGIN(sh, 1);
    {
        const char *rest = sh->args;
        char w[DOS_PATH_MAX + 16];
        sh->path[0] = '\0';
        sh->wide = false;
        while (*rest != '\0') {
            rest = dos_shell_word(rest, w, sizeof(w));
            if (w[0] == '/') {
                sh->wide = sh->wide || dos_shell_upper(w[1]) == 'W';
            } else {
                snprintf(sh->path, sizeof(sh->path), "%s", w);
            }
        }
    }
    /* A directory named: its files. */
    sh->flag = false;
    if (sh->path[0] != '\0' && !dos_shell_has_wildcards(sh->path)) {
        dos_shell_call(sh, 0x1A00, 0, 0, DOS_SB_DTA);
        DOS_SH_INT(sh, 1, 0x21);
        dos_shell_put_string(d, sh, DOS_SB_PATH, sh->path);
        dos_shell_call(sh, 0x4E00, 0, DA_DIRECTORY, DOS_SB_PATH);
        DOS_SH_INT(sh, 1, 0x21);
        if (!sh->cf) {
            DosShFound f;
            dos_shell_found(d, sh, &f);
            sh->flag = (f.attr & DA_DIRECTORY) != 0;
        }
    }
    {
        size_t n = strlen(sh->path);
        if (n == 0 || sh->path[n - 1] == ':' || sh->path[n - 1] == '\\') {
            strcat(sh->path, "*.*");
        } else if (sh->flag || strcmp(sh->path, "..") == 0 || strcmp(sh->path, ".") == 0) {
            strcat(sh->path, "\\*.*");
        } else if (strchr(sh->path, '.') == NULL && !dos_shell_has_wildcards(sh->path)) {
            strcat(sh->path, ".*");   /* DIR GAME: GAME.* */
        }
    }
    /* The directory's canonical name. */
    dos_shell_put_string(d, sh, DOS_SB_PATH, sh->path);
    dos_shell_call(sh, 0x6000, 0, 0, 0);
    sh->call.si = DOS_SB_PATH;
    sh->call.di = DOS_SB_PATH2;
    DOS_SH_INT(sh, 1, 0x21);
    if (sh->cf) {
        dos_shell_say(sh, "Path not found\r\n");
        DOS_SH_RETURN(sh, 1);
    }
    {
        char full[DOS_PATH_MAX + 16];
        char *slash;
        dos_read_string(d, dos_shell_at(sh, DOS_SB_PATH2), full, sizeof(full));
        slash = strrchr(full, '\\');
        if (slash != NULL && slash > full + 2) {
            *slash = '\0';
        } else if (slash != NULL) {
            slash[1] = '\0';
        }
        dos_shell_sayf(sh, "\r\n Volume in drive %c has no label\r\n Directory of %s\r\n\r\n",
                       full[0],
             full);
    }
    sh->count = sh->index = 0;
    sh->done = 0;
    sh->total = 0;
    dos_shell_call(sh, 0x1A00, 0, 0, DOS_SB_DTA);
    DOS_SH_INT(sh, 1, 0x21);
    dos_shell_put_string(d, sh, DOS_SB_PATH, sh->path);
    dos_shell_call(sh, 0x4E00, 0, DA_DIRECTORY, DOS_SB_PATH);
    DOS_SH_INT(sh, 1, 0x21);
    if (sh->cf) {
        dos_shell_say(sh, "File not found\r\n");
    }
    while (!sh->cf) {
        {
            DosShFound f;
            dos_shell_found(d, sh, &f);
            dir_line(sh, &f);
            if (f.attr & DA_DIRECTORY) {
                sh->done++;
            } else {
                sh->count++;
                sh->total += f.size;
            }
        }
        if (dos_shell_output_full(sh)) {
            DOS_SH_AWAIT(sh, 1, dos_shell_flush(d, sh, 2));
        }
        dos_shell_call(sh, 0x4F00, 0, 0, 0);
        DOS_SH_INT(sh, 1, 0x21);
    }
    if (sh->wide && sh->index % 5 != 0) {
        dos_shell_say(sh, "\r\n");
    }
    if (sh->count + sh->done > 0) {
        char total[16];
        thousands(sh->total, total);
        dos_shell_sayf(sh, "%9u file(s) %14s bytes\r\n", sh->count, total);
        dos_shell_sayf(sh, "%9u dir(s)  %14s bytes free\r\n", sh->done, "1,073,741,824");
    }
    DOS_SH_END(sh, 1);
}

/* ---- Files ------------------------------------------------------------------------------- */

/* DEL */
static DosShStatus cmd_del(Dos *d, DosShell *sh)
{
    DOS_SH_BEGIN(sh, 1);
    if (sh->args[0] == '\0') {
        dos_shell_say(sh, "Required parameter missing\r\n");
        DOS_SH_RETURN(sh, 1);
    }
    dos_shell_word(sh->args, sh->path, sizeof(sh->path));
    dos_shell_dir_part(sh->path, sh->dir);
    if (strstr(sh->path, "*.*") != NULL) {
        dos_shell_say(sh, "All files in directory will be deleted!\r\nAre you sure (Y/N)?");
        DOS_SH_AWAIT(sh, 1, dos_shell_flush(d, sh, 2));
        dos_shell_call(sh, 0x0100, 0, 0, 0);
        DOS_SH_INT(sh, 1, 0x21);
        dos_shell_say(sh, "\r\n");
        if (dos_shell_upper((char)(sh->got.ax & 0xFF)) != 'Y') {
            DOS_SH_RETURN(sh, 1);
        }
    }
    DOS_SH_AWAIT(sh, 1, dos_shell_collect(d, sh, 2, 0));
    if (sh->count == 0) {
        dos_shell_say(sh, "File not found\r\n");
    }
    for (sh->index = 0; sh->index < sh->count; sh->index++) {
        dos_shell_join(sh->path2, sizeof(sh->path2), sh->dir, sh->names[sh->index], "");
        dos_shell_put_string(d, sh, DOS_SB_PATH2, sh->path2);
        dos_shell_call(sh, 0x4100, 0, 0, DOS_SB_PATH2);
        DOS_SH_INT(sh, 1, 0x21);
        if (sh->cf) {
            dos_shell_sayf(sh, "%s: %s\r\n", sh->names[sh->index],
                           dos_shell_error_text(sh->got.ax));
        }
    }
    DOS_SH_END(sh, 1);
}

/* REN old new (no wildcards) */
static DosShStatus cmd_ren(Dos *d, DosShell *sh)
{
    DOS_SH_BEGIN(sh, 1);
    {
        const char *rest = dos_shell_word(sh->args, sh->path, sizeof(sh->path));
        dos_shell_word(rest, sh->path2, sizeof(sh->path2));
    }
    if (sh->path[0] == '\0' || sh->path2[0] == '\0') {
        dos_shell_say(sh, "Required parameter missing\r\n");
    } else if (dos_shell_has_wildcards(sh->path) || dos_shell_has_wildcards(sh->path2) ||
               strpbrk(sh->path2, "\\:") != NULL) {
        dos_shell_say(sh, "Invalid parameter\r\n");
    } else {
        dos_shell_dir_part(sh->path, sh->dir);
        dos_shell_put_string(d, sh, DOS_SB_PATH, sh->path);
        dos_shell_join(sh->path, sizeof(sh->path), sh->dir, sh->path2, "");
        dos_shell_put_string(d, sh, DOS_SB_PATH2, sh->path);
        dos_shell_call(sh, 0x5600, 0, 0, DOS_SB_PATH);
        sh->call.di = DOS_SB_PATH2;
        DOS_SH_INT(sh, 1, 0x21);
        if (sh->cf) {
            dos_shell_sayf(sh, "%s\r\n", sh->got.ax == DE_ACCESS
                                               ? "Duplicate file name or file not found"
                                               : dos_shell_error_text(sh->got.ax));
        }
    }
    DOS_SH_END(sh, 1);
}

/* Copies the open handle sh->in to sh->outh. Level 2. */
static DosShStatus copy_data(Dos *d, DosShell *sh, unsigned lv)
{
    CORE_UNUSED(d);
    DOS_SH_BEGIN(sh, lv);
    for (;;) {
        dos_shell_call(sh, 0x3F00, sh->in, DOS_SH_DATA_MAX, DOS_SB_DATA);
        DOS_SH_INT(sh, lv, 0x21);
        if (sh->cf || sh->got.ax == 0) {
            break;
        }
        dos_shell_call(sh, 0x4000, sh->outh, sh->got.ax, DOS_SB_DATA);
        DOS_SH_INT(sh, lv, 0x21);
        if (sh->cf) {
            sh->flag = false;
            break;
        }
    }
    DOS_SH_END(sh, lv);
}

/* COPY source [target] */
static DosShStatus cmd_copy(Dos *d, DosShell *sh)
{
    DOS_SH_BEGIN(sh, 1);
    {
        const char *rest = dos_shell_word(sh->args, sh->path, sizeof(sh->path));
        dos_shell_word(rest, sh->path2, sizeof(sh->path2));
    }
    if (sh->path[0] == '\0') {
        dos_shell_say(sh, "Required parameter missing\r\n");
        DOS_SH_RETURN(sh, 1);
    }
    if (sh->path2[0] == '\0') {
        strcpy(sh->path2, ".");
    }
    /* A target that is a directory gets the names of the sources. */
    {
        size_t n = strlen(sh->path2);
        sh->wide = n > 0 && (sh->path2[n - 1] == '\\' || sh->path2[n - 1] == ':' ||
                             strcmp(sh->path2, ".") == 0 || strcmp(sh->path2, "..") == 0);
    }
    if (!sh->wide) {
        dos_shell_put_string(d, sh, DOS_SB_PATH2, sh->path2);
        dos_shell_call(sh, 0x4300, 0, 0, DOS_SB_PATH2);
        DOS_SH_INT(sh, 1, 0x21);
        sh->wide = !sh->cf && (sh->got.cx & DA_DIRECTORY);
    }
    if (sh->wide && sh->path2[strlen(sh->path2) - 1] != '\\' &&
        sh->path2[strlen(sh->path2) - 1] != ':') {
        strcat(sh->path2, "\\");
    }
    dos_shell_dir_part(sh->path, sh->dir);
    DOS_SH_AWAIT(sh, 1, dos_shell_collect(d, sh, 2, 0));
    if (sh->count == 0) {
        dos_shell_say(sh, "File not found\r\n");
    } else if (sh->count > 1 && !sh->wide) {
        dos_shell_say(sh, "Cannot copy several files to one\r\n");
        sh->count = 0;
    }
    sh->done = 0;
    for (sh->index = 0; sh->index < sh->count; sh->index++) {
        dos_shell_join(sh->path, sizeof(sh->path), sh->dir, sh->names[sh->index], "");
        dos_shell_put_string(d, sh, DOS_SB_PATH, sh->path);
        dos_shell_call(sh, 0x3D00, 0, 0, DOS_SB_PATH);
        DOS_SH_INT(sh, 1, 0x21);
        if (sh->cf) {
            dos_shell_sayf(sh, "%s: %s\r\n", sh->names[sh->index],
                           dos_shell_error_text(sh->got.ax));
            continue;
        }
        sh->in = sh->got.ax;
        if (sh->wide) {
            dos_shell_join(sh->path, sizeof(sh->path), sh->path2, sh->names[sh->index], "");
        } else {
            snprintf(sh->path, sizeof(sh->path), "%s", sh->path2);
        }
        dos_shell_put_string(d, sh, DOS_SB_PATH, sh->path);
        dos_shell_call(sh, 0x3C00, 0, 0, DOS_SB_PATH);
        DOS_SH_INT(sh, 1, 0x21);
        if (sh->cf) {
            dos_shell_sayf(sh, "%s: %s\r\n", sh->path, dos_shell_error_text(sh->got.ax));
        } else {
            sh->outh = sh->got.ax;
            sh->flag = true;
            DOS_SH_AWAIT(sh, 1, copy_data(d, sh, 2));
            dos_shell_call(sh, 0x3E00, sh->outh, 0, 0);
            DOS_SH_INT(sh, 1, 0x21);
            if (sh->flag) {
                sh->done++;
            } else {
                dos_shell_sayf(sh, "%s: cannot be written\r\n", sh->path);
            }
        }
        dos_shell_call(sh, 0x3E00, sh->in, 0, 0);
        DOS_SH_INT(sh, 1, 0x21);
    }
    dos_shell_sayf(sh, "%9u file(s) copied\r\n", sh->done);
    DOS_SH_END(sh, 1);
}

/* TYPE file: its bytes to standard output. */
static DosShStatus cmd_type(Dos *d, DosShell *sh)
{
    DOS_SH_BEGIN(sh, 1);
    if (sh->args[0] == '\0') {
        dos_shell_say(sh, "Required parameter missing\r\n");
        DOS_SH_RETURN(sh, 1);
    }
    dos_shell_word(sh->args, sh->path, sizeof(sh->path));
    dos_shell_put_string(d, sh, DOS_SB_PATH, sh->path);
    dos_shell_call(sh, 0x3D00, 0, 0, DOS_SB_PATH);
    DOS_SH_INT(sh, 1, 0x21);
    if (sh->cf) {
        dos_shell_sayf(sh, "%s\r\n", dos_shell_error_text(sh->got.ax));
    } else {
        sh->in = sh->got.ax;
        sh->outh = 1;
        DOS_SH_AWAIT(sh, 1, copy_data(d, sh, 2));
        dos_shell_call(sh, 0x3E00, sh->in, 0, 0);
        DOS_SH_INT(sh, 1, 0x21);
    }
    DOS_SH_END(sh, 1);
}

/* ---- Programs -------------------------------------------------------------------------- */

/* The next directory of PATH after `*from` into `out` (with its '\');
 * false at the end. */
static bool next_path_dir(const char *path, size_t *from, char *out, size_t max)
{
    size_t n;
    while (path[*from] == ';') {
        (*from)++;
    }
    if (path[*from] == '\0') {
        return false;
    }
    n = strcspn(path + *from, ";");
    snprintf(out, max, "%.*s%s", (int)n, path + *from,
             n > 0 && path[*from + n - 1] != '\\' ? "\\" : "");
    *from += n;
    return true;
}

/* Runs the program sh->name with the tail sh->args: as given (with an
 * extension), else .COM, .EXE then .BAT, in the current or the given
 * directory, then in each directory of PATH; a batch file starts. */
static DosShStatus exec_program(Dos *d, DosShell *sh, unsigned lv)
{
    DOS_SH_BEGIN(sh, lv);
    {
        const char *dot = strrchr(sh->name, '.');
        const char *slash = strrchr(sh->name, '\\');
        bool given = dot != NULL && (slash == NULL || dot > slash);
        strcpy(sh->ext, given ? "" : ".COM");
        sh->flag = strpbrk(sh->name, "\\:") != NULL;   /* a path: not looked for in PATH */
        dos_shell_env_get(d, sh, "PATH", sh->path2, sizeof(sh->path2));
        sh->path_at = 0;
        sh->dir[0] = '\0';                              /* the current directory first */
    }
    for (;;) {
        dos_shell_join(sh->path, sizeof(sh->path), sh->dir, sh->name, sh->ext);
        dos_shell_put_string(d, sh, DOS_SB_PATH, sh->path);
        dos_shell_call(sh, 0x4300, 0, 0, DOS_SB_PATH);   /* does it exist? */
        DOS_SH_INT(sh, lv, 0x21);
        if (!sh->cf && !(sh->got.cx & DA_DIRECTORY)) {
            break;
        }
        if (strcmp(sh->ext, ".COM") == 0 || strcmp(sh->ext, ".EXE") == 0) {
            strcpy(sh->ext, sh->ext[1] == 'C' ? ".EXE" : ".BAT");
            continue;
        }
        if (sh->ext[0] != '\0') {
            strcpy(sh->ext, ".COM");
        }
        if (sh->flag || !next_path_dir(sh->path2, &sh->path_at, sh->dir, sizeof(sh->dir) - 13)) {
            dos_shell_say(sh, "Bad command or file name\r\n");
            DOS_SH_RETURN(sh, lv);
        }
    }
    {
        size_t n = strlen(sh->path);
        if (n > 4 && strcmp(sh->path + n - 4, ".BAT") == 0) {
            sh->flag = true;
        } else {
            sh->flag = false;
        }
    }
    if (sh->flag) {   /* a batch file: its lines come next */
        DOS_SH_AWAIT(sh, lv, dos_shell_batch_start(d, sh, lv + 1));
        DOS_SH_RETURN(sh, lv);
    }
    {
        size_t n = strlen(sh->args);
        uint32_t tail = dos_shell_at(sh, DOS_SB_TAIL), params = dos_shell_at(sh, DOS_SB_PARAMS);
        uint8_t fcb[37];
        if (n > 125) {
            n = 125;
        }
        dos_poke8(d, tail, (unsigned)(n > 0 ? n + 1 : 0));
        dos_poke8(d, tail + 1, ' ');
        dos_write_guest(d, tail + 2, sh->args, (uint32_t)n);
        dos_poke8(d, tail + (uint32_t)(n > 0 ? 2 + n : 1), '\r');
        memset(fcb, 0, sizeof(fcb));
        memset(fcb + 1, ' ', 11);
        dos_write_guest(d, dos_shell_at(sh, DOS_SB_FCB1), fcb, sizeof(fcb));
        dos_write_guest(d, dos_shell_at(sh, DOS_SB_FCB2), fcb, sizeof(fcb));
        dos_poke16(d, params, 0);   /* the shell's environment */
        dos_poke16(d, params + 2, DOS_SB_TAIL);
        dos_poke16(d, params + 4, sh->seg);
        dos_poke16(d, params + 6, DOS_SB_FCB1);
        dos_poke16(d, params + 8, sh->seg);
        dos_poke16(d, params + 10, DOS_SB_FCB2);
        dos_poke16(d, params + 12, sh->seg);
    }
    /* Ctrl-C ends the program, not the shell. */
    dos_shell_call(sh, 0x2523, 0, 0, DR_INT23);
    sh->call.ds = BIOS_SEG;
    DOS_SH_INT(sh, lv, 0x21);
    dos_shell_call(sh, 0x4B00, DOS_SB_PARAMS, 0, DOS_SB_PATH);
    DOS_SH_INT(sh, lv, 0x21);
    if (sh->cf) {
        dos_shell_sayf(sh, "%s\r\n", sh->got.ax == DE_FILE_NOT_FOUND ? "Bad command or file name"
                                                           : dos_shell_error_text(sh->got.ax));
    } else {
        dos_shell_call(sh, 0x4D00, 0, 0, 0);
        DOS_SH_INT(sh, lv, 0x21);
        sh->errorlevel = (uint8_t)sh->got.ax;
    }
    DOS_SH_END(sh, lv);
}

DosShStatus dos_shell_run_boot(Dos *d, DosShell *sh, unsigned lv)
{
    DOS_SH_BEGIN(sh, lv);
    sh->boot_stage = 2;
    dos_shell_upper_copy(sh->name, d->program, sizeof(sh->name));
    snprintf(sh->args, sizeof(sh->args), "%s", d->arguments);
    d->boot_exec = true;   /* the DOS calls `started` at its EXEC */
    DOS_SH_AWAIT(sh, lv, exec_program(d, sh, lv + 1));
    if (d->boot_exec && sh->batch_depth == 0) {   /* not run */
        d->boot_failed = true;
        snprintf(d->failure, sizeof(d->failure), "cannot run '%s'", d->program);
    }
    d->boot_exec = false;   /* a batch file: the programs it runs are not it */
    DOS_SH_END(sh, lv);
}

static DosShStatus run_program(Dos *d, DosShell *sh)
{
    return exec_program(d, sh, 1);
}

/* LH (LOADHIGH): the program runs with upper memory linked and taken
 * first (DOS 5's strategy 80h); both are as before when it returns (or
 * stays resident). */
static DosShStatus cmd_loadhigh(Dos *d, DosShell *sh)
{
    DOS_SH_BEGIN(sh, 1);
    {
        char first[130];
        const char *rest = dos_shell_word(sh->args, first, sizeof(first));
        if (first[0] == '\0') {
            dos_shell_say(sh, "Required parameter missing\r\n");
            DOS_SH_RETURN(sh, 1);
        }
        dos_shell_upper_copy(sh->name, first, sizeof(sh->name));
        memmove(sh->args, rest, strlen(rest) + 1);
    }
    dos_shell_call(sh, 0x5800, 0, 0, 0);
    DOS_SH_INT(sh, 1, 0x21);
    sh->strategy = sh->got.ax;
    dos_shell_call(sh, 0x5802, 0, 0, 0);
    DOS_SH_INT(sh, 1, 0x21);
    sh->linked = (uint16_t)(sh->got.ax & 0xFF);
    dos_shell_call(sh, 0x5803, 1, 0, 0);   /* fails without upper memory: then low */
    DOS_SH_INT(sh, 1, 0x21);
    dos_shell_call(sh, 0x5801, 0x80, 0, 0);
    DOS_SH_INT(sh, 1, 0x21);
    DOS_SH_AWAIT(sh, 1, exec_program(d, sh, 2));
    dos_shell_call(sh, 0x5801, sh->strategy, 0, 0);
    DOS_SH_INT(sh, 1, 0x21);
    dos_shell_call(sh, 0x5803, sh->linked, 0, 0);
    DOS_SH_INT(sh, 1, 0x21);
    DOS_SH_END(sh, 1);
}

/* ---- The table ------------------------------------------------------------------------- */

typedef struct ShEntry {
    const char  *name;
    DosShCommand run;
    bool         keep_case;   /* its arguments as typed (not in capitals) */
} ShEntry;

static const ShEntry COMMANDS[] = {
    { "CALL", dos_shell_cmd_call, true },    { "CD", cmd_cd, false },
    { "CHDIR", cmd_cd, false },              { "CLS", cmd_cls, false },
    { "COPY", cmd_copy, false },             { "DEL", cmd_del, false },
    { "DIR", cmd_dir, false },               { "ECHO", cmd_echo, true },
    { "ERASE", cmd_del, false },             { "EXIT", cmd_exit, false },
    { "FOR", dos_shell_cmd_for, true },      { "GOTO", dos_shell_cmd_goto, false },
    { "HELP", cmd_help, false },             { "IF", dos_shell_cmd_if, true },
    { "KEYB", cmd_keyb, false },             { "LH", cmd_loadhigh, true },
    { "LOADHIGH", cmd_loadhigh, true },      { "MD", cmd_md, false },
    { "MKDIR", cmd_md, false },              { "PATH", cmd_path, false },
    { "PAUSE", dos_shell_cmd_pause, false }, { "PROMPT", cmd_prompt, true },
    { "RD", cmd_rd, false },                 { "REM", dos_shell_cmd_rem, true },
    { "REN", cmd_ren, false },               { "RENAME", cmd_ren, false },
    { "RMDIR", cmd_rd, false },              { "SET", cmd_set, true },
    { "SHIFT", dos_shell_cmd_shift, false }, { "TYPE", cmd_type, false },
    { "VER", cmd_ver, false },
};

/* Splits the line: the command's name (in capitals) and the rest. A name
 * runs into what follows it in "CD..", "CD\", "ECHO." as DOS allows. */
DosShCommand dos_shell_parse(DosShell *sh)
{
    char first[130];
    const char *rest = dos_shell_word(sh->line, first, sizeof(first));
    size_t i;
    dos_shell_upper_copy(sh->name, first, sizeof(sh->name));
    snprintf(sh->args, sizeof(sh->args), "%s", rest);
    if (first[0] != '\0' && first[1] == ':' && first[2] == '\0') {
        return cmd_drive;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(COMMANDS); i++) {
        size_t n = strlen(COMMANDS[i].name);
        char head[16];
        dos_shell_upper_copy(head, first, n + 1 < sizeof(head) ? n + 1 : sizeof(head));
        if (strncmp(head, COMMANDS[i].name, n) == 0 &&
            (first[n] == '\0' || first[n] == '.' || first[n] == '\\')) {
            if (first[n] != '\0') {   /* "CD.." */
                snprintf(sh->args, sizeof(sh->args), "%s%s%s", first + n, rest[0] ? " " : "",
                         rest);
            }
            if (!COMMANDS[i].keep_case) {
                dos_shell_upper_copy(sh->args, sh->args, sizeof(sh->args));
            }
            return COMMANDS[i].run;
        }
    }
    return run_program;
}

