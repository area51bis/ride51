/// tms_text.inc — text on a TMS9918's screen (the MSX's, the SG-1000's): the text a machine's
/// text.z51 includes after its _modes.inc and _font_glyphs() (its font as if it began at
/// character 0). With _FONT_TO_VRAM (a machine whose start-up puts no font in the VRAM: the
/// SG-1000's) modes 0 and 1 get the font the first time a character is printed after a mode is
/// set.

/// the cells: columns (with SCREEN 0 and another, screen.z51's variable) and rows
#if !defined(_MULTI) && TMS_SCREEN == 0
const TMS_COLUMNS = 40
#elif !defined(_MULTI) || !defined(TMS_SCREEN_0)
const TMS_COLUMNS = 32
#endif
#if !defined(TMS_SCREEN_5)
const TMS_ROWS = 24
#elif !defined(_MULTI)
const TMS_ROWS = 26
#endif

var _glyphs: *byte           // the font as if it began at character 0 (0: the machine's, not yet)
var _col: byte
var _row: byte
var _scroll: bool

/// another font: 96 characters of 8 bytes, from the space (32); SCREEN 0 and 1 show it at once
/// (tms_set_screen_mode gives them the machine's again)
fn tms_set_font(f: *byte) {
    _glyphs = f - 256
#if defined(_MULTI) && defined(_TEXT_MODES)
    if tms_current_screen_mode > 1 { return }
#endif
#if defined(_TEXT_MODES)
    tms_copy_to_vram(TMS_VRAM_PATTERNS + 256, f, 768)
#endif
}

/// the 8 bytes of a character in the font (from its top line)
fn tms_get_char_gfx(c: byte): *byte {
    if _glyphs == null { _glyphs = (*byte)_font_glyphs() }
    return _glyphs + (word)c * 8
}

/// where the next character goes: column x (0-39 in SCREEN 0, else 0-31), row y (0-23) from the
/// top left
fn tms_set_cursor_pos(x: byte, y: byte) {
    _col = x
    _row = y
}

#if defined(TMS_SCREEN_2) || defined(TMS_SCREEN_5)
/// SCREEN 2 and 5: 8 lines of a character in a cell, in the colors set
fn _put(g: *byte, col: byte, row: byte) {
#if defined(TMS_SCREEN_5) && defined(TMS_SCREEN_2)
    if tms_current_screen_mode == 5 {
        _put5(g, col, row)
        return
    }
#endif
#if defined(TMS_SCREEN_2)
    var a: word = tms_get_cell_addr(col, row)
    tms_copy_to_vram(a, g, 8)
    tms_fill_vram(a + TMS_VRAM_COLORS, tms_cell_color, 8)
#else
    _put5(g, col, row)
#endif
}
#endif

#if defined(TMS_SCREEN_5)
#include "msx/_text5.inc"
#endif

#if defined(_FONT_TO_VRAM) && defined(_TEXT_MODES)
/// modes 0 and 1: the font in the VRAM's patterns (characters 32-127), once after a mode is set
inline fn _show_font() {
    if !tms_font_shown { _put_font() }
}

fn _put_font() {
    tms_font_shown = true
    tms_copy_to_vram(TMS_VRAM_PATTERNS + 256, tms_get_char_gfx(32), 768)
}
#endif

#if defined(_TEXT_MODES)
/// modes 0 and 1: the character's code in the cursor's cell (the font first where it is not
/// there yet)
inline fn _font_and_name(c: byte) {
#if defined(_FONT_TO_VRAM)
    _show_font()
#endif
    tms_write_vram(tms_get_cell_addr(_col, _row), c)
}
#endif

/// a character at the cursor, which moves on: the next row after the last column, the top
/// after the last row (or a scroll, with tms_set_scroll); \n goes to the next row
fn tms_print_char(c: byte) {
    if c == 13 {
        _new_line()
        return
    }
#if defined(_MULTI) && defined(_TEXT_MODES) && (defined(TMS_SCREEN_2) || defined(TMS_SCREEN_5))
    if tms_current_screen_mode > 1 {                // SCREEN 2 or 5 (3 has no text)
        _put(tms_get_char_gfx(c), _col, _row)
    } else {
        _font_and_name(c)
    }
#elif defined(TMS_SCREEN_2) || defined(TMS_SCREEN_5)
    _put(tms_get_char_gfx(c), _col, _row)
#else
    _font_and_name(c)
#endif
    _col += 1
    if _col == TMS_COLUMNS { _new_line() }
}

/// the start of the next row: under the last, the top (or the screen scrolls, with tms_set_scroll)
fn _new_line() {
    _col = 0
    _row += 1
    if _row < TMS_ROWS { return }
    if _scroll {
        tms_scroll_up()
        _row = TMS_ROWS - 1
    } else {
        _row = 0
    }
}

/// past the last row, the screen goes up a row (true) or the text goes on at the top (false, the
/// default)
fn tms_set_scroll(on: bool) {
    _scroll = on
}

#if defined(TMS_SCREEN_2) || defined(TMS_SCREEN_5)
type _TextX = TmsScreenX
#define _PX_TEXT
#endif
#include "text_common.inc"

/// (text_common.inc's: a character at the cursor)
inline fn _print_char(c: byte) {
    tms_print_char(c)
}

/// a text at the cursor: n characters, or (LEN_Z, the default) up to its 0
inline fn tms_print(s: *byte, n: byte = LEN_Z) {
    _print(s, n)
}

/// a number in decimal
inline fn tms_print_num(n: word) {
    _print_num(n)
}

/// the last `count` digits of a number (1-5), with 0s in front: tms_print_digits(120, 5) is 00120
inline fn tms_print_digits(n: word, count: byte) {
    _print_digits(n, count)
}

/// a byte in hexadecimal, two digits
inline fn tms_print_hex(b: byte) {
    _print_hex(b)
}

/// a word in hexadecimal, four digits
inline fn tms_print_hex_word(w: word) {
    _print_hex_word(w)
}

#if defined(TMS_SCREEN_2) || defined(TMS_SCREEN_5)
/// SCREEN 2 and 5 only, the functions below

/// a text at any pixel (x 0-255, y 0-191; SCREEN 5: 0-211), its 1s over the screen (OR; SCREEN
/// 5: in the ink); SCREEN 2's colors are not touched. n characters, or (LEN_Z) up to its 0, as
/// print
inline fn tms_print_px(x: byte, y: byte, s: *byte, n: byte = LEN_Z) {
    _print_px_or(x, y, s, n)
}

/// the same with XOR: printed again at the same place, it is gone
inline fn tms_print_px_xor(x: byte, y: byte, s: *byte, n: byte = LEN_Z) {
    _print_px_xor(x, y, s, n)
}

/// (text_common.inc's) a character at pixel (x, y); the x of the next
fn _px_char(x: byte, y: byte, c: byte, xor: bool): byte {
    if xor {
        tms_draw_xor(x, y, 1, 8, tms_get_char_gfx(c))
    } else {
        tms_draw_or(x, y, 1, 8, tms_get_char_gfx(c))
    }
    return x + 8
}

/// a text twice as tall, at the cell (x, y): it takes rows y and y + 1, in the colors set
inline fn tms_print_tall(x: byte, y: byte, s: *byte, n: byte = LEN_Z) {
    _print_tall(x, y, s, n)
}

/// a text twice as wide and twice as tall, at the cell (x, y): each character takes 2 x 2 cells
inline fn tms_print_big(x: byte, y: byte, s: *byte, n: byte = LEN_Z) {
    _print_big(x, y, s, n)
}

var _big_col: byte           // the next tall or big character's cell
var _big_row: byte

/// (text_common.inc's) where tms_print_tall and tms_print_big begin
fn _big_start(x: byte, y: byte) {
    _big_col = x
    _big_row = y
}

var _tall: byte[16]          // tms_print_tall, tms_print_big: a character's lines, each twice
var _tall_right: byte[16]    // tms_print_big: its right half

/// each line of 8 of g twice into t
fn _twice(g: *byte, t: *byte) {
    for line in 0..7 {
        t[line * 2] = g[line]
        t[line * 2 + 1] = g[line]
    }
}

/// (text_common.inc's) a character twice as tall in the cells (col, row) and (col, row + 1),
/// which moves on one
fn _tall_char(c: byte) {
    var col: byte = _big_col
    _big_col = col + 1
    _twice(tms_get_char_gfx(c), &_tall[0])
    _put(&_tall[0], col, _big_row)
    _put(&_tall[8], col, _big_row + 1)
}

var _half: byte[8]           // tms_print_big: a half of a character, each pixel twice

/// (text_common.inc's) a character twice as wide and tall in the cells (col, row) to (col + 1,
/// row + 1), which moves on two
fn _big_char(c: byte) {
    var g: *byte = tms_get_char_gfx(c)
    var row: byte = _big_row
    var col: byte = _big_col
    _big_col = col + 2
    for line in 0..7 { _half[line] = _DOUBLE[g[line] >> 4] }
    _twice(&_half[0], &_tall[0])
    for line in 0..7 { _half[line] = _DOUBLE[g[line] & 15] }
    _twice(&_half[0], &_tall_right[0])
    _put(&_tall[0], col, row)
    _put(&_tall[8], col, row + 1)
    _put(&_tall_right[0], col + 1, row)
    _put(&_tall_right[8], col + 1, row + 1)
}
#endif
