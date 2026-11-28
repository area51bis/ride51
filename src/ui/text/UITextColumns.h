/*
 * ui/text/UITextColumns.h - Display columns of a line of text (04 §2,
 * D-040): where each character of a UTF-8 line shows in a grid of
 * fixed-width cells.
 *
 * A code point takes one column; a tab advances to the next multiple of
 * `tabWidth` (a tab width of 0 or less counts a tab as one column). Wide
 * (East Asian) and combining characters are not told apart: one font, one
 * cell per code point (03 §4).
 *
 * The text model counts columns in bytes (UITextBuffer); views, the
 * cursor's goal column and the mouse work in display columns, and convert
 * with these two functions. Both cost the length of the line up to the
 * column. Thread-safety: pure functions.
 */
#ifndef UI_TEXT_TEXT_COLUMNS_H
#define UI_TEXT_TEXT_COLUMNS_H

#include "core/str.h"

/* The display column where the byte at `byteColumn` starts. */
int uiTextColumnOf(CoreStr line, int byteColumn, int tabWidth);
/* The byte column of the character shown at display `column` (the one
 * that covers it, for a tab); the line's length past its end. */
int uiTextByteOf(CoreStr line, int column, int tabWidth);
/* The width of the whole line in display columns. */
int uiTextColumns(CoreStr line, int tabWidth);

#endif /* UI_TEXT_TEXT_COLUMNS_H */
