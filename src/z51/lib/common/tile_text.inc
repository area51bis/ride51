/// tile_text.inc — text at the cursor in the cells of a screen of tiles (the Master System's, the
/// Game Gear's, the NES's, the SNES's), the same on all: the text a machine's text.z51 includes
/// after its constants (_COLUMNS, _ROWS, _START_INK) and its calls (_set_mono_tiles, _put_tile,
/// _scroll_up; _columns() instead of _COLUMNS with _COLUMNS_FN defined: the C64's and the
/// Atari's, which a mode changes); with _CELL_COLORS defined (the C64's, the Atari's) the tiles have no colors, a
/// cell has its own or the screen has one (_put_tile gives it the ink), and the ink and paper are
/// _cell_ink's and _cell_paper's, no tile made again. The characters are tiles 32-127, made the
/// first time one is printed from a font (RIDE51's 8 x 8 one, _FONT, or _set_font's) in the
/// colors set (each change makes them again, at the next character); tall and big characters are
/// tiles from _BIG_TEXT_TILES (128-255; the Atari's 1-31), each character's made the first time
/// it is printed so and kept. The cursor's cells are the screen's, _columns() x _ROWS. With
/// _MACHINE_CHARS defined (the Atari's tiles) the machine puts each character (_put_char, its
/// cells _char_cells(row)) in tiles it takes as the tall and big ones (_take), and forgets them
/// (_forget_chars) when they are taken again or the font changes; with _BIG_TILES_VAR the tall
/// and big tiles' place is the program's (_set_big_tiles).

#include "font8.inc"

#ifndef _COLUMNS_FN
/// the cursor's columns
inline fn _columns(): byte {
    return _COLUMNS
}
#endif

var _font: *byte = &_FONT[0]
var _ink: byte = _START_INK
var _paper: byte = 0
/// the tiles to be made again before the next character
var _stale: bool = true
var _col: byte
var _row: byte
var _scroll: bool

/// another font: 96 characters of 8 bytes, from the space (32)
fn _set_font(f: *byte) {
    _font = f
    _stale = true
    _big_stale = true
#ifdef _MACHINE_CHARS
    _forget_chars()
#endif
}

/// the characters' color (the background palette's, 0-15)
fn _set_ink(c: byte) {
    _ink = c
#ifdef _CELL_COLORS
    _cell_ink(c)
#else
    _stale = true
    _big_stale = true
#endif
}

/// the color behind them, and tile 0's (the cleared cells')
fn _set_paper(c: byte) {
    _paper = c
#ifdef _CELL_COLORS
    _cell_paper(c)
#else
    _stale = true
    _big_stale = true
    _set_mono_tiles(0, &_FONT[0], 1, c, c)   // the space: all paper
#endif
}

/// the 8 bytes of a character in the font (from its top line)
fn _get_char_gfx(c: byte): *byte {
    return _font + (word)(c - 32) * 8
}

/// where the next character goes: column x, row y from the top left
fn _set_cursor_pos(x: byte, y: byte) {
    _col = x
    _row = y
}

/// a character at the cursor, which moves on: the next row after the last column, the top
/// after the last row (or a scroll, with _set_scroll); \n goes to the next row
fn _print_char(c: byte) {
    if c == 13 {
        _new_line()
        return
    }
#ifdef _MACHINE_CHARS
    if _col + _char_cells(_row) > _columns() { _new_line() }
    _col += _put_char(_col, _row, c)
    if _col >= _columns() { _new_line() }
#else
    if _stale {
        _set_mono_tiles(32, _font, 96, _ink, _paper)
        _stale = false
    }
    _put_tile(_col, _row, (word)c)
    _col += 1
    if _col == _columns() { _new_line() }
#endif
}

/// the start of the next row: under the last, the top (or the screen scrolls, with _set_scroll)
fn _new_line() {
    _col = 0
    _row += 1
    if _row < _ROWS { return }
    if _scroll {
        _scroll_up()
        _row = _ROWS - 1
    } else {
        _row = 0
    }
}

/// past the last row, the screen goes up a row (true) or the text goes on at the top (false, the
/// default)
fn _set_scroll(on: bool) {
    _scroll = on
}

/// (text_common.inc's) tall and big text, of tiles made for them
#define _BIG_TEXT
#include "text_common.inc"

/// the tall and big characters' tiles: 128-255, or the machine's (_BIG_TILES_FIRST and
/// _BIG_TILES_COUNT defined: the Atari's 1-31, its characters 128; with _BIG_TILES_VAR from
/// there at the start, then the program's)
#if defined(_BIG_TILES_VAR)
var _BIG_TEXT_TILES: byte = _BIG_TILES_FIRST
var _BIG_TEXT_COUNT: byte = _BIG_TILES_COUNT

/// the tall and big characters (and the machine's) in n tiles from `first`, all made again
fn _set_big_tiles(first: byte, n: byte) {
    _BIG_TEXT_TILES = first
    _BIG_TEXT_COUNT = n
    _forget_big()
}
#elif defined(_BIG_TILES_FIRST)
const _BIG_TEXT_TILES = _BIG_TILES_FIRST
const _BIG_TEXT_COUNT = _BIG_TILES_COUNT
#else
const _BIG_TEXT_TILES = 128
const _BIG_TEXT_COUNT = 128
#endif

/// each character's first tall and big tile past _BIG_TEXT_TILES, + 1 (0: none)
var _tall_at: byte[96]
var _big_at: byte[96]
var _big_used: byte          // the tiles taken
var _big_stale: bool         // the colors or the font changed: made again before the next
var _big_col: byte           // the next tall or big character's cell
var _big_row: byte
var _lines: byte[8]          // a tile's lines, _set_mono_tiles'

/// (text_common.inc's) where the tall and big prints begin
fn _big_start(x: byte, y: byte) {
    _big_col = x
    _big_row = y
    if _big_stale {
        _big_stale = false
        for i in 0..95 {
            if _tall_at[i] != 0 { _make_tall(i, _tall_at[i] - 1) }
            if _big_at[i] != 0 { _make_big(i, _big_at[i] - 1) }
        }
    }
}

/// n tiles taken: the first's place from _BIG_TEXT_TILES (all taken: from the first again,
/// every character to be made again)
fn _take(n: byte): byte {
    if _big_used > _BIG_TEXT_COUNT - n { _forget_big() }
    var at: byte = _big_used
    _big_used = at + n
    return at
}

/// every tall and big character's tiles (and the machine's) forgotten: made again as printed
#if defined(_BIG_TILES_VAR)
fn _forget_big() {
#else
inline fn _forget_big() {
#endif
    for i in 0..95 {
        _tall_at[i] = 0
        _big_at[i] = 0
    }
#ifdef _MACHINE_CHARS
    _forget_chars()
#endif
    _big_used = 0
}

/// tile `at` (from _BIG_TEXT_TILES): lines from..from + 3 of g, each twice, as they are (wide
/// 0), their left half (1) or right half (2) twice as wide
fn _big_tile(at: byte, g: *byte, from: byte, wide: byte) {
    for i in 0..3 {
        var b: byte = g[from + i]
        if wide == 1 {
            b = _DOUBLE[b >> 4]
        } else if wide == 2 {
            b = _DOUBLE[b & 15]
        }
        _lines[i * 2] = b
        _lines[i * 2 + 1] = b
    }
    _set_mono_tiles((word)_BIG_TEXT_TILES + (word)at, &_lines[0], 1, _ink, _paper)
}

/// character 32 + i tall in tiles at and at + 1
fn _make_tall(i: byte, at: byte) {
    var g: *byte = _get_char_gfx(i + 32)
    _big_tile(at, g, 0, 0)
    _big_tile(at + 1, g, 4, 0)
}

/// character 32 + i big in tiles at to at + 3: top left, top right, bottom left, bottom right
fn _make_big(i: byte, at: byte) {
    var g: *byte = _get_char_gfx(i + 32)
    _big_tile(at, g, 0, 1)
    _big_tile(at + 1, g, 0, 2)
    _big_tile(at + 2, g, 4, 1)
    _big_tile(at + 3, g, 4, 2)
}

/// (text_common.inc's) a character twice as tall in the cells (col, row) and (col, row + 1),
/// which moves on one
fn _tall_char(c: byte) {
    var i: byte = c - 32
    if _tall_at[i] == 0 {
        var at: byte = _take(2)
        _make_tall(i, at)
        _tall_at[i] = at + 1
    }
    var t: word = (word)_BIG_TEXT_TILES - 1 + (word)_tall_at[i]
    _put_tile(_big_col, _big_row, t)
    _put_tile(_big_col, _big_row + 1, t + 1)
    _big_col += 1
}

/// (text_common.inc's) a character twice as wide and tall in the cells (col, row) to (col + 1,
/// row + 1), which moves on two
fn _big_char(c: byte) {
    var i: byte = c - 32
    if _big_at[i] == 0 {
        var at: byte = _take(4)
        _make_big(i, at)
        _big_at[i] = at + 1
    }
    var t: word = (word)_BIG_TEXT_TILES - 1 + (word)_big_at[i]
    _put_tile(_big_col, _big_row, t)
    _put_tile(_big_col + 1, _big_row, t + 1)
    _put_tile(_big_col, _big_row + 1, t + 2)
    _put_tile(_big_col + 1, _big_row + 1, t + 3)
    _big_col += 2
}
