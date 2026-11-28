/*
 * ui/text/UITextColumns.cpp - Display columns of a line (see the header).
 */
#include "ui/text/UITextColumns.h"

/* The column after a character at `column`. */
static int advance(int column, uint32_t cp, int tabWidth)
{
    if (cp == '\t' && tabWidth > 0) {
        return (column / tabWidth + 1) * tabWidth;
    }
    return column + 1;
}

int uiTextColumnOf(CoreStr line, int byteColumn, int tabWidth)
{
    size_t i = 0, end = (size_t)byteColumn < line.len ? (size_t)byteColumn : line.len;
    int    column = 0;

    while (i < end) {
        uint32_t cp;
        i += core_utf8_decode(line.ptr + i, line.len - i, &cp);
        column = advance(column, cp, tabWidth);
    }
    return column;
}

int uiTextByteOf(CoreStr line, int column, int tabWidth)
{
    size_t i = 0;
    int    at = 0;

    while (i < line.len) {
        uint32_t cp;
        size_t   n = core_utf8_decode(line.ptr + i, line.len - i, &cp);
        int      next = advance(at, cp, tabWidth);
        if (next > column) {
            break;
        }
        at = next;
        i += n;
    }
    return (int)i;
}

int uiTextColumns(CoreStr line, int tabWidth)
{
    return uiTextColumnOf(line, (int)line.len, tabWidth);
}
