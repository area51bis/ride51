#include "ide/help/IDEHelpForms.h"

#include <stdio.h>
#include <string.h>

const char *IDEHelpForms::upper(const char *name, char *out, size_t size)
{
    size_t i;
    for (i = 0; name[i] && i + 1 < size; i++) {
        out[i] = (char)(name[i] >= 'a' && name[i] <= 'z' ? name[i] - 'a' + 'A' : name[i]);
    }
    out[i] = 0;
    return out;
}

/* Whether two forms are alike but for the operands that stand for something (the same
 * operation, bytes, timing and flags; the same operands elsewhere). */
static bool alike(const IDEHelpForm &a, const IDEHelpForm &b)
{
    if (a.op != b.op || a.length != b.length || a.time != b.time || a.taken != b.taken ||
        a.flags != b.flags) {
        return false;
    }
    for (int k = 0; k < IDE_HELP_FORM_PARTS; k++) {
        if (strcmp(a.letter[k], b.letter[k]) != 0 ||
            (!a.letter[k][0] && strcmp(a.exact[k], b.exact[k]) != 0)) {
            return false;
        }
    }
    return true;
}

/* The text of `f` among `forms`: an operand that differs among the forms alike is its letter
 * (a letter a second time with a "'"). */
static void writeForm(const CoreArray &forms, const IDEHelpFormStyle &style, IDEHelpForm *f)
{
    char op[8], copy[8], part[IDE_HELP_FORM_PARTS][16];
    bool varied[IDE_HELP_FORM_PARTS];
    IDEHelpForms::upper(style.opName(f->op), op, sizeof(op));
    for (int k = 0; k < IDE_HELP_FORM_PARTS; k++) {
        bool again = false;
        varied[k] = false;
        for (size_t i = 0; i < forms.count && f->letter[k][0] && !varied[k]; i++) {
            const IDEHelpForm *g = CORE_ARRAY_AT(&forms, IDEHelpForm, i);
            varied[k] = alike(*g, *f) && strcmp(g->exact[k], f->exact[k]) != 0;
        }
        for (int j = 0; j < k && varied[k]; j++) {
            again = again || (varied[j] && strcmp(f->letter[j], f->letter[k]) == 0);
        }
        snprintf(part[k], sizeof(part[k]), "%s%s", varied[k] ? f->letter[k] : f->exact[k],
                 again ? "'" : "");
    }
    IDEHelpForms::upper(style.copyOp != NULL ? style.copyOp : "", copy, sizeof(copy));
    snprintf(f->text, sizeof(f->text), "%s%s%s%s%s%s%s%s%s", part[0][0] ? copy : "",
             part[0][0] ? " " : "", part[0], part[0][0] ? "," : "", op, part[1][0] ? " " : "",
             part[1], part[2][0] ? "," : "", part[2]);
}

/* The rows of instruction `op`: each form once, by its letters where they stand for several. */
static void rowsOf(CoreArray &forms, const IDEHelpFormStyle &style, int op, CoreArray *rows,
                   bool *alternate)
{
    for (size_t i = 0; i < forms.count; i++) {
        IDEHelpForm *f = CORE_ARRAY_AT(&forms, IDEHelpForm, i);
        bool         dup = false;
        if (f->op != op) {
            continue;
        }
        *alternate = *alternate || f->alternate;
        writeForm(forms, style, f);
        for (size_t k = 0; k < rows->count && !dup; k++) {
            const IDEHelpForm *r = CORE_ARRAY_AT(rows, IDEHelpForm, k);
            dup = strcmp(r->text, f->text) == 0 && r->length == f->length &&
                  r->time == f->time && r->taken == f->taken;
        }
        if (!dup) {
            core_array_append(rows, f);
        }
    }
}

/* The table: a header, then a row a form, in columns. */
static void table(const CoreArray &rows, const IDEHelpFormStyle &style, bool alternate,
                  CoreStrBuf *out)
{
    int width = 4, timeWidth = (int)strlen(style.timeHeading);
    for (size_t k = 0; k < rows.count; k++) {
        width = CORE_MAX(width, (int)strlen(CORE_ARRAY_AT(&rows, IDEHelpForm, k)->text));
    }
    core_strbuf_clear(out);
    core_strbuf_append_fmt(out, "%-*s  bytes  %s  flags", width, "form", style.timeHeading);
    for (size_t k = 0; k < rows.count; k++) {
        const IDEHelpForm *r = CORE_ARRAY_AT(&rows, IDEHelpForm, k);
        char               t[16], flags[16];
        if (r->taken != r->time) {
            snprintf(t, sizeof(t), "%d/%d", r->time, r->taken);
        } else {
            snprintf(t, sizeof(t), "%d", r->time);
        }
        for (size_t f = 0; f < style.flagCount && f + 1 < sizeof(flags); f++) {
            flags[f] = (r->flags & style.flags[f].mask) ? style.flags[f].letter : '-';
            flags[f + 1] = 0;
        }
        core_strbuf_append_fmt(out, "\n%-*s  %-5d  %-*s  %s", width, r->text, r->length,
                               timeWidth, t, flags);
    }
    if (alternate && style.alternateNote != NULL) {
        core_strbuf_append_fmt(out, "\n\n%s", style.alternateNote);
    }
}

void IDEHelpForms::addForms(IDEHelpBook *book, CoreArray &forms, const IDEHelpFormStyle &style)
{
    CoreArray  rows;
    CoreStrBuf text;
    core_array_init(&rows, sizeof(IDEHelpForm));
    core_strbuf_init(&text);
    for (int i = 0; i < book->topicCount(); i++) {
        IDEHelpTopic &t = book->topicAt(i);
        int           op = style.opByName(t.name, strlen(t.name));
        bool          alternate = false;
        if (op < 0 || op == style.notShown) {
            continue;
        }
        core_array_clear(&rows);
        rowsOf(forms, style, op, &rows, &alternate);
        table(rows, style, alternate, &text);
        t.forms = book->keep(core_strbuf_view(&text));
    }
    core_strbuf_fini(&text);
    core_array_fini(&rows);
}
