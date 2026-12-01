/*
 * emu/dos/dos_shell_edit.c - COMMAND.COM's line editor: what DOSKEY gives
 * MS-DOS's prompt, built in (D-059).
 *
 * The line is edited in place on the screen: keys come from INT 16h, the
 * characters go to standard output and the cursor is placed with INT 10h
 * (the screen's geometry and cursor from the BIOS data area). Only what
 * changed is written again; typing at the end of the line writes just the
 * character.
 *
 * Keys (tables below): Left, Right, Home, End, Ctrl+Left and Ctrl+Right
 * (words); Backspace, Del, Ctrl+End and Ctrl+Home (delete to the end, to
 * the start); Ins (insert, the default, or overwrite, with a block
 * cursor); Esc (clear the line); Up and Down (the history, back to the
 * line typed), PgUp and PgDn (its oldest and newest line); F1 and F3 (one
 * character, the rest of the last line, as DOS's template keys); Tab and
 * Shift+Tab (complete the word at the cursor with the names of files and
 * directories that start with it, sorted, one after the other; a
 * directory gets its '\'); Ctrl+C or Ctrl+Break (abandon the line);
 * Enter.
 *
 * The history keeps the last DOS_SH_HISTORY lines of this shell, not one
 * line twice in a row; it lives as long as the shell.
 *
 * Limits: a line of at most 127 characters; no macros, no F7 list and no
 * search in the history (DOSKEY's); the first word is completed as a file
 * name, not as a command.
 */
#include "emu/dos/dos_shell_internal.h"

#include "core/alloc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { LINE_MAX = 127 };

/* ---- The line --------------------------------------------------------------- */

/* Characters from `index` on must be written again. */
static void changed(DosShell *sh, unsigned index)
{
    if (sh->from == DOS_SH_NONE || index < sh->from) {
        sh->from = index;
    }
}

/* The whole line becomes `text`, the cursor at its end. */
static void set_text(DosShell *sh, const char *text)
{
    unsigned n = (unsigned)strlen(text), same = 0;
    if (n > LINE_MAX) {
        n = LINE_MAX;
    }
    while (same < n && same < sh->len && sh->line[same] == text[same]) {
        same++;
    }
    memmove(sh->line, text, n);
    sh->line[n] = '\0';
    sh->len = sh->cursor = n;
    changed(sh, same);
}

static void insert(DosShell *sh, char c)
{
    if (sh->overwrite && sh->cursor < sh->len) {
        sh->line[sh->cursor] = c;
    } else if (sh->len < LINE_MAX) {
        memmove(sh->line + sh->cursor + 1, sh->line + sh->cursor, sh->len - sh->cursor + 1);
        sh->line[sh->cursor] = c;
        sh->len++;
    } else {
        return;
    }
    changed(sh, sh->cursor);
    sh->cursor++;
}

/* Deletes the characters [from, to). */
static void erase(DosShell *sh, unsigned from, unsigned to)
{
    if (from >= to) {
        return;
    }
    memmove(sh->line + from, sh->line + to, sh->len - to + 1);
    sh->len -= to - from;
    changed(sh, from);
}

static bool space_at(const DosShell *sh, unsigned i)
{
    return sh->line[i] == ' ' || sh->line[i] == '\t';
}

/* ---- Actions ------------------------------------------------------------------- */

static void act_left(DosShell *sh)
{
    if (sh->cursor > 0) {
        sh->cursor--;
    }
}

static void act_right(DosShell *sh)
{
    if (sh->cursor < sh->len) {
        sh->cursor++;
    }
}

static void act_home(DosShell *sh)
{
    sh->cursor = 0;
}

static void act_end(DosShell *sh)
{
    sh->cursor = sh->len;
}

static void act_word_left(DosShell *sh)
{
    while (sh->cursor > 0 && space_at(sh, sh->cursor - 1)) {
        sh->cursor--;
    }
    while (sh->cursor > 0 && !space_at(sh, sh->cursor - 1)) {
        sh->cursor--;
    }
}

static void act_word_right(DosShell *sh)
{
    while (sh->cursor < sh->len && !space_at(sh, sh->cursor)) {
        sh->cursor++;
    }
    while (sh->cursor < sh->len && space_at(sh, sh->cursor)) {
        sh->cursor++;
    }
}

static void act_backspace(DosShell *sh)
{
    if (sh->cursor > 0) {
        sh->cursor--;
        erase(sh, sh->cursor, sh->cursor + 1);
    }
}

static void act_delete(DosShell *sh)
{
    if (sh->cursor < sh->len) {
        erase(sh, sh->cursor, sh->cursor + 1);
    }
}

static void act_kill_end(DosShell *sh)
{
    erase(sh, sh->cursor, sh->len);
}

static void act_kill_start(DosShell *sh)
{
    erase(sh, 0, sh->cursor);
    sh->cursor = 0;
}

static void act_insert(DosShell *sh)
{
    sh->overwrite = !sh->overwrite;
}

static void act_escape(DosShell *sh)
{
    set_text(sh, "");
}

static void act_enter(DosShell *sh)
{
    sh->accept = true;
}

static void act_cancel(DosShell *sh)
{
    sh->accept = sh->cancel = true;
}

static void act_tab(DosShell *sh)
{
    sh->tab = 1;
}

static void act_back_tab(DosShell *sh)
{
    sh->tab = -1;
}

/* The history: the entry `index` (history_count: the line typed) shown. */
static void browse_to(DosShell *sh, unsigned index)
{
    if (index == sh->browse) {
        return;
    }
    if (sh->browse == sh->history_count) {
        memcpy(sh->draft, sh->line, sh->len + 1);
    }
    sh->browse = index;
    set_text(sh, index == sh->history_count ? sh->draft : sh->history[index]);
}

static void act_up(DosShell *sh)
{
    if (sh->browse > 0) {
        browse_to(sh, sh->browse - 1);
    }
}

static void act_down(DosShell *sh)
{
    if (sh->browse < sh->history_count) {
        browse_to(sh, sh->browse + 1);
    }
}

static void act_oldest(DosShell *sh)
{
    if (sh->history_count > 0) {
        browse_to(sh, 0);
    }
}

static void act_newest(DosShell *sh)
{
    browse_to(sh, sh->history_count);
}

/* F1 and F3: characters of the last line from the cursor's column. */
static void template_copy(DosShell *sh, unsigned count)
{
    const char *last = sh->history_count > 0 ? sh->history[sh->history_count - 1] : "";
    bool overwrite = sh->overwrite;
    sh->overwrite = true;
    while (count-- > 0 && sh->cursor < strlen(last)) {
        insert(sh, last[sh->cursor]);
    }
    sh->overwrite = overwrite;
}

static void act_f1(DosShell *sh)
{
    template_copy(sh, 1);
}

static void act_f3(DosShell *sh)
{
    template_copy(sh, LINE_MAX);
}

typedef void (*EditAction)(DosShell *sh);

typedef struct EditKey {
    uint8_t    key;
    EditAction act;
} EditKey;

/* Keys by their character. */
static const EditKey CHARS[] = {
    { 0x0D, act_enter },  { 0x08, act_backspace }, { 0x1B, act_escape },
    { 0x09, act_tab },    { 0x03, act_cancel },
};

/* Keys without a character, by their scan code (also the grey ones). */
static const EditKey SCANS[] = {
    { 0x00, act_cancel },     /* Ctrl-Break leaves 0000h */
    { 0x4B, act_left },       { 0x4D, act_right },      { 0x47, act_home },
    { 0x4F, act_end },        { 0x73, act_word_left },  { 0x74, act_word_right },
    { 0x53, act_delete },     { 0x75, act_kill_end },   { 0x77, act_kill_start },
    { 0x52, act_insert },     { 0x48, act_up },         { 0x50, act_down },
    { 0x49, act_oldest },     { 0x51, act_newest },     { 0x0F, act_back_tab },
    { 0x3B, act_f1 },         { 0x3D, act_f3 },
};

static EditAction find(const EditKey *keys, size_t count, unsigned key)
{
    size_t i;
    for (i = 0; i < count; i++) {
        if (keys[i].key == key) {
            return keys[i].act;
        }
    }
    return NULL;
}

/* What key `ax` (INT 16h/10h) does to the line. */
static void act(DosShell *sh, uint16_t ax)
{
    unsigned ch = ax & 0xFF, scan = ax >> 8;
    EditAction a;
    if (ch == 0 || (ch == 0xE0 && scan != 0)) {
        a = find(SCANS, CORE_ARRAY_COUNT(SCANS), scan);
    } else {
        a = find(CHARS, CORE_ARRAY_COUNT(CHARS), ch);
        if (a == NULL && ch >= 0x20) {
            insert(sh, (char)ch);
        }
    }
    if (a != NULL) {
        a(sh);
    }
}

/* ---- The history ------------------------------------------------------------------ */

static void remember(DosShell *sh)
{
    if (sh->len == 0 || (sh->history_count > 0 &&
                         strcmp(sh->history[sh->history_count - 1], sh->line) == 0)) {
        return;
    }
    if (sh->history == NULL) {
        sh->history = (char (*)[DOS_SH_LINE])core_alloc(sizeof(*sh->history) * DOS_SH_HISTORY);
    }
    if (sh->history_count == DOS_SH_HISTORY) {
        memmove(sh->history[0], sh->history[1], sizeof(*sh->history) * (DOS_SH_HISTORY - 1));
        sh->history_count--;
    }
    memcpy(sh->history[sh->history_count++], sh->line, sh->len + 1);
}

void dos_shell_edit_free(DosShell *sh)
{
    core_free(sh->history);
    sh->history = NULL;
    sh->history_count = 0;
}

/* ---- The screen --------------------------------------------------------------------- */

static unsigned columns(Dos *d)
{
    unsigned n = dos_peek16(d, 0x44A);
    return n != 0 ? n : 80;
}

static unsigned rows(Dos *d)
{
    unsigned n = dos_peek8(d, 0x484);
    return n != 0 ? n + 1 : 25;
}

static unsigned page(Dos *d)
{
    return dos_peek8(d, 0x462);
}

/* Places the screen's cursor at the line's character `index`. */
static DosShStatus place(Dos *d, DosShell *sh, unsigned lv, unsigned index)
{
    DOS_SH_BEGIN(sh, lv);
    {
        int cell = sh->start + (int)index;
        unsigned cols = columns(d);
        if (cell < 0) {
            cell = 0;
        }
        dos_shell_call(sh, 0x0200, (uint16_t)(page(d) << 8), 0,
                       (uint16_t)(((unsigned)cell / cols) << 8 | (unsigned)cell % cols));
    }
    sh->on = index;
    DOS_SH_INT(sh, lv, 0x10);
    DOS_SH_END(sh, lv);
}

/* What changed on the screen, the cursor where the line's is, its shape
 * for the mode. */
static DosShStatus show(Dos *d, DosShell *sh, unsigned lv)
{
    DOS_SH_BEGIN(sh, lv);
    if (sh->from != DOS_SH_NONE && (sh->from < sh->len || sh->from < sh->shown)) {
        if (sh->on != sh->from) {
            DOS_SH_AWAIT(sh, lv, place(d, sh, lv + 1, sh->from));
        }
        {
            unsigned end = sh->len > sh->shown ? sh->len : sh->shown, i;
            int cells = (int)(columns(d) * rows(d)), past;
            char text[LINE_MAX + 2];
            for (i = sh->from; i < end; i++) {
                text[i - sh->from] = i < sh->len ? sh->line[i] : ' ';
            }
            text[end - sh->from] = '\0';
            dos_shell_say(sh, text);
            sh->on = end;
            sh->shown = sh->len;
            /* the end written past the screen's last cell: it scrolled */
            past = sh->start + (int)end - cells;
            if (past >= 0) {
                sh->start -= (past / (int)columns(d) + 1) * (int)columns(d);
            }
        }
        DOS_SH_AWAIT(sh, lv, dos_shell_flush(d, sh, lv + 1));
    }
    sh->from = DOS_SH_NONE;
    if (sh->on != sh->cursor) {
        DOS_SH_AWAIT(sh, lv, place(d, sh, lv + 1, sh->cursor));
    }
    if (sh->overwrite != sh->shape_overwrite) {
        sh->shape_overwrite = sh->overwrite;
        dos_shell_call(sh, 0x0100, 0,
                       sh->overwrite ? (uint16_t)(sh->shape & 0x1F) : sh->shape, 0);
        DOS_SH_INT(sh, lv, 0x10);
    }
    DOS_SH_END(sh, lv);
}

/* ---- Completion ------------------------------------------------------------------------ */

static int by_name(const void *a, const void *b)
{
    return strcmp((const char *)a, (const char *)b);
}

/* Tab: the word at the cursor completed with the next name (sh->tab's
 * way) of those that start with it; the first Tab looks them up. */
static DosShStatus complete(Dos *d, DosShell *sh, unsigned lv)
{
    DOS_SH_BEGIN(sh, lv);
    if (sh->comp_count == 0) {
        char prefix[DOS_SH_LINE];
        unsigned start = sh->cursor, end = sh->cursor;
        const char *name;
        while (start > 0 && !space_at(sh, start - 1)) {
            start--;
        }
        while (end < sh->len && !space_at(sh, end)) {
            end++;
        }
        memcpy(prefix, sh->line + start, sh->cursor - start);
        prefix[sh->cursor - start] = '\0';
        if (dos_shell_has_wildcards(prefix)) {
            DOS_SH_RETURN(sh, lv);
        }
        dos_shell_dir_part(prefix, sh->comp_dir);
        name = prefix + strlen(sh->comp_dir);
        dos_shell_join(sh->path, sizeof(sh->path), prefix, strchr(name, '.') ? "*" : "*.*", "");
        sh->comp_start = start;
        sh->comp_end = end;
    }
    if (sh->comp_count == 0) {
        DOS_SH_AWAIT(sh, lv, dos_shell_collect(d, sh, lv + 1, DA_DIRECTORY));
        if (sh->count == 0) {
            DOS_SH_RETURN(sh, lv);
        }
        qsort(sh->names, sh->count, sizeof(*sh->names), by_name);
        sh->comp_count = sh->count;
        sh->comp_index = sh->tab > 0 ? sh->comp_count - 1 : 0;   /* the step goes to the first */
    }
    sh->comp_index = (sh->comp_index + (sh->tab > 0 ? 1 : sh->comp_count - 1)) % sh->comp_count;
    {
        char word[DOS_SH_PATH], rest[DOS_SH_LINE];
        size_t n;
        dos_shell_join(word, sizeof(word), sh->comp_dir, sh->names[sh->comp_index], "");
        snprintf(rest, sizeof(rest), "%s", sh->line + sh->comp_end);
        n = strlen(word);
        if (sh->comp_start + n + strlen(rest) > LINE_MAX) {
            DOS_SH_RETURN(sh, lv);
        }
        {
            unsigned same = sh->comp_start;   /* what stays needs no writing */
            while (same < sh->comp_start + n && sh->line[same] == word[same - sh->comp_start]) {
                same++;
            }
            memcpy(sh->line + sh->comp_start, word, n);
            strcpy(sh->line + sh->comp_start + n, rest);
            changed(sh, same);
        }
        sh->comp_end = sh->comp_start + (unsigned)n;
        sh->len = (unsigned)strlen(sh->line);
        sh->cursor = sh->comp_end;
    }
    DOS_SH_END(sh, lv);
}

/* ---- The editor ---------------------------------------------------------------------- */

DosShStatus dos_shell_edit_line(Dos *d, DosShell *sh, unsigned lv)
{
    DOS_SH_BEGIN(sh, lv);
    {
        uint16_t at = dos_peek16(d, 0x450 + page(d) * 2u);   /* the cursor after the prompt */
        sh->start = (int)((at >> 8) * columns(d) + (at & 0xFF));
    }
    sh->line[0] = '\0';
    sh->len = sh->cursor = sh->shown = sh->on = 0;
    sh->from = DOS_SH_NONE;
    sh->browse = sh->history_count;
    sh->overwrite = sh->shape_overwrite = false;
    sh->shape = dos_peek16(d, 0x460);
    sh->accept = sh->cancel = false;
    sh->comp_count = 0;
    while (!sh->accept) {
        dos_shell_call(sh, 0x1000, 0, 0, 0);
        DOS_SH_INT(sh, lv, 0x16);
        if (dos_shell_take_queued(d, sh)) {   /* a key woke it: the queued line instead */
            DOS_SH_RETURN(sh, lv);
        }
        sh->key = sh->got.ax;
        sh->tab = 0;
        act(sh, sh->key);
        if (sh->tab != 0) {
            DOS_SH_AWAIT(sh, lv, complete(d, sh, lv + 1));
        } else {
            sh->comp_count = 0;   /* another key: the next Tab looks again */
        }
        if (sh->accept) {
            sh->cursor = sh->len;
            sh->overwrite = false;
        }
        DOS_SH_AWAIT(sh, lv, show(d, sh, lv + 1));
    }
    if (sh->cancel) {
        dos_shell_say(sh, "^C");
        sh->line[0] = '\0';
        sh->len = 0;
    }
    dos_shell_say(sh, "\r\n");
    DOS_SH_AWAIT(sh, lv, dos_shell_flush(d, sh, lv + 1));
    remember(sh);
    DOS_SH_END(sh, lv);
}
