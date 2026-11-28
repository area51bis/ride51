/*
 * emu/dos/dos_shell_batch.c - COMMAND.COM's batch files (spec §9.7, 07 §7,
 * D-059): their lines, parameters and variables, and the commands made
 * for them: CALL, FOR, GOTO, IF, PAUSE, REM, SHIFT (ECHO ON and OFF are
 * dos_shell_commands.c's).
 *
 * A batch file is read a line at a time, as MS-DOS's COMMAND.COM reads it:
 * opened, read at the next line's offset and closed for each line, so a
 * file that changes while it runs is read as it is now. Before a line
 * runs, %0-%9 become its parameters (moved by SHIFT), %% a '%', and
 * %NAME% the environment's variable (empty when unset); a line starting
 * with ':' is a label, one starting with '@' is not echoed. With ECHO on,
 * each line is shown after the prompt before it runs; ECHO is on again
 * when the batch file that was started from the prompt ends.
 *
 * A batch file started from another one takes its place; CALLed, it runs
 * inside it (up to DOS_SH_BATCHES deep) and the caller goes on after it.
 * IF, CALL and FOR run their command by leaving it in sh->line for the
 * shell's loop (sh->rerun), so they take no level of their own.
 *
 * Limits: Ctrl-C does not ask "Terminate batch job (Y/N)?" (the program
 * running ends, the batch file goes on); a line is at most 127 characters
 * (and no longer than 256 bytes in the file: the rest is the next line);
 * FOR cannot be nested (as in MS-DOS); IF EXIST finds files, not
 * directories (as in MS-DOS: use DIR\NUL); no %CD% or other variables of
 * later shells.
 */
#include "emu/dos/dos_shell_internal.h"

#include "core/alloc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { READ_SIZE = 256 };

static DosShBatch *top(DosShell *sh)
{
    return &sh->batches[sh->batch_depth - 1];
}

void dos_shell_batch_free(DosShell *sh)
{
    core_free(sh->batches);
    core_free(sh->for_names);
    sh->batches = NULL;
    sh->for_names = NULL;
    sh->batch_depth = 0;
}

/* The batch file running has ended. */
static void end_batch(DosShell *sh)
{
    sh->batch_depth--;
    if (sh->for_active && sh->for_depth > sh->batch_depth) {
        sh->for_active = false;
    }
    if (sh->batch_depth == 0) {
        sh->echo_off = false;   /* back at the prompt */
    }
}

DosShStatus dos_shell_batch_start(Dos *d, DosShell *sh, unsigned lv)
{
    DOS_SH_BEGIN(sh, lv);
    dos_shell_put_string(d, sh, DOS_SB_PATH, sh->path);
    dos_shell_call(sh, 0x6000, 0, 0, 0);
    sh->call.si = DOS_SB_PATH;
    sh->call.di = DOS_SB_PATH2;
    DOS_SH_INT(sh, lv, 0x21);
    if (sh->cf) {
        dos_shell_sayf(sh, "%s\r\n", dos_shell_error_text(sh->got.ax));
        DOS_SH_RETURN(sh, lv);
    }
    if (sh->batches == NULL) {
        sh->batches = (DosShBatch *)core_alloc(sizeof(DosShBatch) * DOS_SH_BATCHES);
    }
    if (!sh->calling && sh->batch_depth > 0) {
        sh->batch_depth--;   /* started from a batch file: in its place, ECHO as it is */
        if (sh->for_active && sh->for_depth > sh->batch_depth) {
            sh->for_active = false;
        }
    }
    if (sh->batch_depth == DOS_SH_BATCHES) {
        dos_shell_say(sh, "Too many batch files called inside each other\r\n");
        DOS_SH_RETURN(sh, lv);
    }
    {
        DosShBatch *b = &sh->batches[sh->batch_depth++];
        dos_read_string(d, dos_shell_at(sh, DOS_SB_PATH2), b->path, sizeof(b->path));
        dos_shell_join(b->args, sizeof(b->args), sh->name, sh->args[0] != '\0' ? " " : "",
                       sh->args);
        b->pos = 0;
        b->shift = 0;
    }
    sh->calling = false;
    DOS_SH_END(sh, lv);
}

/* ---- Lines ------------------------------------------------------------------------ */

/* The line of the running batch file at sh->raw_next into sh->raw, and
 * where the next one starts; sh->raw_end at the end of the file. */
static DosShStatus read_raw(Dos *d, DosShell *sh, unsigned lv)
{
    DOS_SH_BEGIN(sh, lv);
    sh->raw_end = true;
    sh->raw[0] = '\0';
    dos_shell_put_string(d, sh, DOS_SB_PATH, top(sh)->path);
    dos_shell_call(sh, 0x3D00, 0, 0, DOS_SB_PATH);
    DOS_SH_INT(sh, lv, 0x21);
    if (sh->cf) {
        dos_shell_say(sh, "Batch file missing\r\n");
        DOS_SH_RETURN(sh, lv);
    }
    sh->in = sh->got.ax;
    dos_shell_call(sh, 0x4200, sh->in, (uint16_t)(sh->raw_next >> 16),
                   (uint16_t)sh->raw_next);
    DOS_SH_INT(sh, lv, 0x21);
    dos_shell_call(sh, 0x3F00, sh->in, READ_SIZE, DOS_SB_DATA);
    DOS_SH_INT(sh, lv, 0x21);
    sh->count = sh->cf ? 0 : sh->got.ax;
    dos_shell_call(sh, 0x3E00, sh->in, 0, 0);
    DOS_SH_INT(sh, lv, 0x21);
    {
        uint8_t data[READ_SIZE];
        unsigned i = 0, n = 0;
        dos_read_guest(d, dos_shell_at(sh, DOS_SB_DATA), data, sh->count);
        if (sh->count == 0 || data[0] == 0x1A) {
            DOS_SH_RETURN(sh, lv);   /* the end (or Ctrl-Z) */
        }
        for (; i < sh->count && data[i] != '\r' && data[i] != '\n' && data[i] != 0x1A; i++) {
            if (n < DOS_SH_LINE - 3) {
                sh->raw[n++] = (char)data[i];
            }
        }
        sh->raw[n] = '\0';
        if (i < sh->count && data[i] == '\r') {
            i++;
        }
        if (i < sh->count && data[i] == '\n') {
            i++;
        }
        sh->raw_next += i;
        sh->raw_end = false;
    }
    DOS_SH_END(sh, lv);
}

/* Parameter `n` (%n) of batch `b`: its words after its SHIFTs. */
static void parameter(const DosShBatch *b, unsigned n, char *out, size_t max)
{
    const char *p = b->args;
    unsigned k;
    out[0] = '\0';
    for (k = 0; k <= n + b->shift; k++) {
        p = dos_shell_word(p, out, max);
        if (out[0] == '\0') {
            return;
        }
    }
}

static void append(char *out, size_t max, size_t *n, const char *text)
{
    size_t len = strlen(text);
    if (len > max - 1 - *n) {
        len = max - 1 - *n;
    }
    memcpy(out + *n, text, len);
    *n += len;
}

/* `in` with %0-%9, %% and %NAME% replaced. */
static void expand(Dos *d, DosShell *sh, const char *in, char *out, size_t max)
{
    size_t n = 0;
    while (*in != '\0' && n + 1 < max) {
        char value[DOS_SH_LINE];
        const char *end;
        if (*in != '%') {
            out[n++] = *in++;
            continue;
        }
        if (in[1] == '%') {
            out[n++] = '%';
            in += 2;
            continue;
        }
        if (in[1] >= '0' && in[1] <= '9') {
            parameter(top(sh), (unsigned)(in[1] - '0'), value, sizeof(value));
            append(out, max, &n, value);
            in += 2;
            continue;
        }
        end = strchr(in + 1, '%');
        if (end != NULL && end > in + 1 && (size_t)(end - in) < 64) {
            char name[64];
            memcpy(name, in + 1, (size_t)(end - in - 1));
            name[end - in - 1] = '\0';
            dos_shell_upper_copy(name, name, sizeof(name));
            dos_shell_env_get(d, sh, name, value, sizeof(value));
            append(out, max, &n, value);
            in = end + 1;
            continue;
        }
        in++;   /* a '%' alone is dropped */
    }
    out[n] = '\0';
}

/* With ECHO on, a line is shown after the prompt before it runs. */
static void echo(Dos *d, DosShell *sh)
{
    if (!sh->echo_off && sh->line[strspn(sh->line, " \t")] != '\0') {
        dos_shell_prompt(d, sh);
        dos_shell_sayf(sh, "%s\r\n", sh->line);
    }
}

/* ---- FOR ------------------------------------------------------------------------------ */

/* The FOR's next item into sh->line as its command: a word of its set,
 * or each name a word with wildcards matches; the FOR ends after the
 * last. */
static DosShStatus for_next(Dos *d, DosShell *sh, unsigned lv)
{
    DOS_SH_BEGIN(sh, lv);
    for (;;) {
        char item[DOS_SH_PATH];
        if (sh->for_index < sh->for_count) {
            dos_shell_join(item, sizeof(item), sh->for_dir, sh->for_names[sh->for_index++], "");
        } else {
            const char *rest = dos_shell_word(sh->for_items + sh->for_at, item, sizeof(item));
            sh->for_at = (unsigned)(rest - sh->for_items);
            if (item[0] == '\0') {
                sh->for_active = false;
                DOS_SH_RETURN(sh, lv);
            }
            if (dos_shell_has_wildcards(item)) {
                snprintf(sh->path, sizeof(sh->path), "%s", item);
                dos_shell_dir_part(item, sh->for_dir);
                DOS_SH_AWAIT(sh, lv, dos_shell_collect(d, sh, lv + 1, 0));
                if (sh->for_names == NULL) {
                    sh->for_names = (char (*)[DOS_SH_NAME])core_alloc(sizeof(*sh->for_names) *
                                                                       DOS_SH_NAMES);
                }
                memcpy(sh->for_names, sh->names, sizeof(*sh->names) * sh->count);
                sh->for_count = sh->count;
                sh->for_index = 0;
                continue;
            }
        }
        {
            /* the command with %v replaced by the item */
            const char *p = sh->for_command;
            size_t n = 0;
            while (*p != '\0' && n + 1 < sizeof(sh->line)) {
                if (p[0] == '%' && p[1] == sh->for_var) {
                    append(sh->line, sizeof(sh->line), &n, item);
                    p += 2;
                } else {
                    sh->line[n++] = *p++;
                }
            }
            sh->line[n] = '\0';
        }
        echo(d, sh);
        DOS_SH_RETURN(sh, lv);
    }
    DOS_SH_END(sh, lv);
}

/* FOR %v IN (set) DO command */
DosShStatus dos_shell_cmd_for(Dos *d, DosShell *sh)
{
    const char *p = sh->args, *close;
    char w[16];
    CORE_UNUSED(d);
    if (sh->for_active) {
        dos_shell_say(sh, "FOR cannot be nested\r\n");
        return DOS_SH_DONE;
    }
    if (p[0] != '%' || p[1] == '\0' || !dos_shell_blank(p[2])) {
        dos_shell_say(sh, "Syntax error\r\n");
        return DOS_SH_DONE;
    }
    sh->for_var = p[1];
    p = dos_shell_word(p + 2, w, sizeof(w));
    close = strchr(p, ')');
    if (!dos_shell_same(w, "IN") || *p != '(' || close == NULL) {
        dos_shell_say(sh, "Syntax error\r\n");
        return DOS_SH_DONE;
    }
    snprintf(sh->for_items, sizeof(sh->for_items), "%.*s", (int)(close - p - 1), p + 1);
    p = dos_shell_word(close + 1, w, sizeof(w));
    if (!dos_shell_same(w, "DO") || *p == '\0') {
        dos_shell_say(sh, "Syntax error\r\n");
        return DOS_SH_DONE;
    }
    snprintf(sh->for_command, sizeof(sh->for_command), "%s", p);
    sh->for_at = 0;
    sh->for_count = sh->for_index = 0;
    sh->for_depth = sh->batch_depth;
    sh->for_active = true;
    return DOS_SH_DONE;
}

bool dos_shell_batch_has_line(const DosShell *sh)
{
    return sh->batch_depth > 0 || sh->for_active;
}

DosShStatus dos_shell_batch_line(Dos *d, DosShell *sh, unsigned lv)
{
    DOS_SH_BEGIN(sh, lv);
    sh->line[0] = '\0';
    if (sh->for_active && sh->batch_depth <= sh->for_depth) {
        DOS_SH_AWAIT(sh, lv, for_next(d, sh, lv + 1));
        DOS_SH_RETURN(sh, lv);
    }
    sh->raw_next = top(sh)->pos;
    DOS_SH_AWAIT(sh, lv, read_raw(d, sh, lv + 1));
    if (sh->raw_end) {
        end_batch(sh);
        DOS_SH_RETURN(sh, lv);
    }
    top(sh)->pos = sh->raw_next;
    {
        const char *p = sh->raw + strspn(sh->raw, " \t");
        bool quiet = *p == '@';
        if (*p == ':') {
            DOS_SH_RETURN(sh, lv);   /* a label */
        }
        expand(d, sh, quiet ? p + 1 : p, sh->line, sizeof(sh->line));
        if (!quiet) {
            echo(d, sh);
        }
    }
    DOS_SH_END(sh, lv);
}

/* ---- Commands ------------------------------------------------------------------------- */

/* REM: a remark. */
DosShStatus dos_shell_cmd_rem(Dos *d, DosShell *sh)
{
    CORE_UNUSED(d);
    CORE_UNUSED(sh);
    return DOS_SH_DONE;
}

/* SHIFT: %1 becomes %0, %2 %1, ... */
DosShStatus dos_shell_cmd_shift(Dos *d, DosShell *sh)
{
    CORE_UNUSED(d);
    if (sh->batch_depth > 0) {
        top(sh)->shift++;
    }
    return DOS_SH_DONE;
}

/* CALL batch [parameters]: the batch file runs inside this one. */
DosShStatus dos_shell_cmd_call(Dos *d, DosShell *sh)
{
    CORE_UNUSED(d);
    snprintf(sh->line, sizeof(sh->line), "%s", sh->args);
    sh->calling = true;
    sh->rerun = true;
    return DOS_SH_DONE;
}

/* PAUSE */
DosShStatus dos_shell_cmd_pause(Dos *d, DosShell *sh)
{
    DOS_SH_BEGIN(sh, 1);
    dos_shell_say(sh, "Press any key to continue . . .");
    DOS_SH_AWAIT(sh, 1, dos_shell_flush(d, sh, 2));
    dos_shell_call(sh, 0x0800, 0, 0, 0);
    DOS_SH_INT(sh, 1, 0x21);
    dos_shell_say(sh, "\r\n");
    DOS_SH_END(sh, 1);
}

/* The label of line `line` (":NAME"), the 8 characters that count, is `label`. */
static bool is_label(const char *line, const char *label)
{
    char name[16];
    line += strspn(line, " \t");
    if (*line != ':') {
        return false;
    }
    dos_shell_word(line + 1, name, 9);
    dos_shell_upper_copy(name, name, sizeof(name));
    return strcmp(name, label) == 0;
}

/* GOTO label: the batch file goes on after the line ":label". */
DosShStatus dos_shell_cmd_goto(Dos *d, DosShell *sh)
{
    DOS_SH_BEGIN(sh, 1);
    if (sh->batch_depth == 0) {
        DOS_SH_RETURN(sh, 1);
    }
    dos_shell_word(sh->args[0] == ':' ? sh->args + 1 : sh->args, sh->label, 9);
    sh->raw_next = 0;
    for (;;) {
        DOS_SH_AWAIT(sh, 1, read_raw(d, sh, 2));
        if (sh->raw_end) {
            dos_shell_say(sh, "Label not found\r\n");
            end_batch(sh);
            DOS_SH_RETURN(sh, 1);
        }
        if (is_label(sh->raw, sh->label)) {
            top(sh)->pos = sh->raw_next;
            DOS_SH_RETURN(sh, 1);
        }
    }
    DOS_SH_END(sh, 1);
}

/* IF [NOT] ERRORLEVEL n | EXIST file | text1==text2 command */
DosShStatus dos_shell_cmd_if(Dos *d, DosShell *sh)
{
    DOS_SH_BEGIN(sh, 1);
    {
        char w[DOS_SH_PATH];
        const char *p = dos_shell_word(sh->args, w, sizeof(w));
        const char *start = sh->args;
        bool met = false;
        sh->wide = dos_shell_same(w, "NOT");   /* negated */
        if (sh->wide) {
            start = p;
            p = dos_shell_word(p, w, sizeof(w));
        }
        if (dos_shell_same(w, "ERRORLEVEL") || dos_shell_same(w, "EXIST")) {
            sh->flag = dos_shell_same(w, "EXIST");
            p = dos_shell_word(p, w, sizeof(w));
            if (w[0] == '\0' || *p == '\0') {
                dos_shell_say(sh, "Syntax error\r\n");
                DOS_SH_RETURN(sh, 1);
            }
            met = !sh->flag && sh->errorlevel >= (unsigned)atoi(w);
            snprintf(sh->path, sizeof(sh->path), "%s", w);
        } else {
            /* text1==text2: the texts as they are, case and all */
            const char *eq = strstr(start, "==");
            char second[DOS_SH_PATH];
            size_t n;
            if (eq == NULL) {
                dos_shell_say(sh, "Syntax error\r\n");
                DOS_SH_RETURN(sh, 1);
            }
            while (*start == ' ' || *start == '\t') {
                start++;
            }
            n = (size_t)(eq - start);
            while (n > 0 && (start[n - 1] == ' ' || start[n - 1] == '\t')) {
                n--;
            }
            p = eq + 2 + strspn(eq + 2, " \t");
            snprintf(second, sizeof(second), "%.*s", (int)strcspn(p, " \t"), p);
            p += strlen(second);
            p += strspn(p, " \t");
            met = strlen(second) == n && strncmp(start, second, n) == 0;
            sh->flag = false;
            if (*p == '\0') {
                dos_shell_say(sh, "Syntax error\r\n");
                DOS_SH_RETURN(sh, 1);
            }
        }
        snprintf(sh->dir, sizeof(sh->dir), "%s", p);   /* the command */
        sh->done = met;
    }
    if (sh->flag) {   /* EXIST: a file it names */
        dos_shell_call(sh, 0x1A00, 0, 0, DOS_SB_DTA);
        DOS_SH_INT(sh, 1, 0x21);
        dos_shell_put_string(d, sh, DOS_SB_PATH, sh->path);
        dos_shell_call(sh, 0x4E00, 0, 0, DOS_SB_PATH);
        DOS_SH_INT(sh, 1, 0x21);
        sh->done = !sh->cf;
    }
    if ((sh->done != 0) != sh->wide) {
        dos_shell_join(sh->line, sizeof(sh->line), sh->dir, "", "");
        sh->rerun = true;
    }
    DOS_SH_END(sh, 1);
}
