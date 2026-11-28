#include "ui/widgets/UIGoToLineDialog.h"

#include <stdio.h>

enum { FIELD_CHARS = 16 };

/* Text made with a format, held until the end of the expression. */
static UIString format(const char *fmt, int a, int b)
{
    char text[64];
    snprintf(text, sizeof text, fmt, a, b);
    return UIString(text);
}

/* Line [1 - lines]: [field]; OK, Cancel. */
UIGoToLineDialog::UIGoToLineDialog(int line, int column, int lines)
    : UIInputDialog("Go to line", format("Line [:column] (1 to %d):", lines, 0).cStr(),
                    format("%d:%d", line, column).cStr(), FIELD_CHARS, FIELD_CHARS),
      _line(line), _column(column)
{
}

static bool number(const char **p, int *out)
{
    int n = 0, digits = 0;
    while (**p >= '0' && **p <= '9' && digits < 9) {
        n = n * 10 + (*(*p)++ - '0');
        digits++;
    }
    *out = n;
    return digits > 0 && n > 0;
}

bool UIGoToLineDialog::parse(const char *text, int *line, int *column)
{
    const char *p = text;

    while (*p == ' ') {
        p++;
    }
    *column = 1;
    if (!number(&p, line)) {
        return false;
    }
    if (*p == ':' || *p == ',') {
        p++;
        if (!number(&p, column)) {
            return false;
        }
    }
    while (*p == ' ') {
        p++;
    }
    return *p == '\0';
}

bool UIGoToLineDialog::accept(const char *text)
{
    return parse(text, &_line, &_column);
}
