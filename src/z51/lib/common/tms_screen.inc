/// tms_screen.inc — the screen of a TMS9918 (the MSX's, its V9938 too, the SG-1000's and the
/// ColecoVision's): the text a machine's screen.z51 includes after its ports (_VDP_DATA,
/// _VDP_CONTROL: vdp.inc's) and its _modes.inc (TMS_SCREEN, TMS_SCREEN_n: the program's modes). Its
/// names are the chip's (tms_, TMS_) on every machine that has it (D-125); the machine's own are
/// the machine's.

/// the colors (the TMS9918's)
const TMS_TRANSPARENT = 0
const TMS_BLACK = 1
const TMS_MEDIUM_GREEN = 2
const TMS_LIGHT_GREEN = 3
const TMS_DARK_BLUE = 4
const TMS_LIGHT_BLUE = 5
const TMS_DARK_RED = 6
const TMS_CYAN = 7
const TMS_MEDIUM_RED = 8
const TMS_LIGHT_RED = 9
const TMS_DARK_YELLOW = 10
const TMS_LIGHT_YELLOW = 11
const TMS_DARK_GREEN = 12
const TMS_MAGENTA = 13
const TMS_GRAY = 14
const TMS_WHITE = 15

/// tms_set_ink, tms_set_paper: the lines points, lines and shapes are drawn in keep theirs (the
/// default); text and clearing keep the last color set
const TMS_KEEP = 16

/// where the start-up puts the VDP's tables: the sprites' (SCREEN 5's elsewhere), the colors'
/// (SCREEN 1 and 2), the patterns' (the font's in SCREEN 0 and 1: 0800h in SCREEN 0, else 0000h)
/// and the names' (0000h in SCREEN 0, 0800h in SCREEN 3, else 1800h)
#if !defined(TMS_SCREEN_5)
const TMS_VRAM_SPRITES: word = 0x1B00
const TMS_VRAM_SPRITE_PATTERNS: word = 0x3800
#elif !defined(_TMS_SPRITES)
const TMS_VRAM_SPRITES: word = 0x7600
const TMS_VRAM_SPRITE_PATTERNS: word = 0x7800
#elif TMS_SCREEN == 5
var TMS_VRAM_SPRITES: word = 0x7600
var TMS_VRAM_SPRITE_PATTERNS: word = 0x7800
#else
var TMS_VRAM_SPRITES: word = 0x1B00
var TMS_VRAM_SPRITE_PATTERNS: word = 0x3800
#endif
#if defined(TMS_SCREEN_5)
/// SCREEN 5: the sprites' colors, 16 bytes each (a line's color a byte)
const TMS_VRAM_SPRITE_COLORS: word = 0x7400
#endif
const TMS_VRAM_COLORS: word = 0x2000
#if !defined(TMS_SCREEN_0)
const TMS_VRAM_PATTERNS: word = 0x0000
#elif !defined(_MULTI)
const TMS_VRAM_PATTERNS: word = 0x0800
#elif TMS_SCREEN == 0
var TMS_VRAM_PATTERNS: word = 0x0800
#else
var TMS_VRAM_PATTERNS: word = 0x0000
#endif
#if !defined(TMS_SCREEN_0) && !defined(TMS_SCREEN_3)
const TMS_VRAM_NAMES: word = 0x1800
#elif !defined(_MULTI) && TMS_SCREEN == 0
const TMS_VRAM_NAMES: word = 0x0000
#elif !defined(_MULTI)
const TMS_VRAM_NAMES: word = 0x0800
#elif TMS_SCREEN == 0
var TMS_VRAM_NAMES: word = 0x0000
#elif TMS_SCREEN == 3
var TMS_VRAM_NAMES: word = 0x0800
#else
var TMS_VRAM_NAMES: word = 0x1800
#endif

#if defined(_MULTI)
/// with more than one mode: the mode now (read only; tms_set_screen_mode sets it)
var tms_current_screen_mode: byte = TMS_SCREEN
#endif
/// the pixels' lines: 192 (SCREEN 5: 212; with it and another, the variable below, the mode now's)
#if !defined(TMS_SCREEN_5)
const TMS_SCREEN_H: byte = 192
#elif !defined(_MULTI)
const TMS_SCREEN_H: byte = 212
#endif
#if defined(_MULTI) && defined(TMS_SCREEN_5)
/// with SCREEN 5 and another: the text's rows (text.z51's) and the pixels' lines
/// (graphics.z51's), 26 and 212 in SCREEN 5, else 24 and 192
#if TMS_SCREEN == 5
var TMS_ROWS: byte = 26
var TMS_SCREEN_H: byte = 212
#else
var TMS_ROWS: byte = 24
var TMS_SCREEN_H: byte = 192
#endif
/// the first sprite that still ends the list (sprites.z51's): 0 after tms_set_screen_mode
var tms_sprites_ended: byte
#endif
#if defined(_MULTI) && defined(TMS_SCREEN_0)
/// the text's columns (text.z51's): 40 in SCREEN 0, else 32
#if TMS_SCREEN == 0
var TMS_COLUMNS: byte = 40
#else
var TMS_COLUMNS: byte = 32
#endif
#endif

/// the color text and clearing give a line of 8 pixels: ink in bits 7-4, paper in bits 3-0
var tms_cell_color: byte = 0xF4

/// the colors graphics.z51 gives the lines it draws in, in their places in a color byte, and the
/// bits it keeps (all of them: the colors untouched)
var tms_ink_paper: byte
var tms_keep_bits: byte = 0xFF

#if defined(TMS_SCREEN_3)
/// SCREEN 3's ink and paper in both halves of a byte (graphics.z51's)
var tms_ink_blocks: byte = 0xFF
var tms_paper_blocks: byte = 0x44
#endif
#if defined(_MULTI)
/// the border (tms_set_screen_mode sets it again), the sprites' size bits in VDP register 1
/// (sprites.z51's: tms_set_screen_mode keeps them)
var _border: byte = 4
var tms_sprite_bits: byte
#endif

#if defined(_FONT_TO_VRAM) && defined(_TEXT_MODES)
/// whether modes 0 and 1 have text.z51's font in the VRAM (tms_set_screen_mode: not yet)
var tms_font_shown: bool
#endif

/// the ink (TMS_KEEP: the lines drawn in SCREEN 2 keep theirs)
fn tms_set_ink(c: byte) {
    if c == TMS_KEEP {
#if defined(TMS_SCREEN_2)
        tms_keep_bits |= 0xF0
        tms_ink_paper &= 0x0F
#endif
        return
    }
    tms_cell_color = (tms_cell_color & 0x0F) | c << 4
#if defined(TMS_SCREEN_2)
    tms_keep_bits &= 0x0F
    tms_ink_paper = (tms_ink_paper & 0x0F) | c << 4
#endif
#if defined(TMS_SCREEN_3)
    tms_ink_blocks = c << 4 | c
#endif
    _text_colors()
}

/// the paper (TMS_KEEP: the lines drawn in SCREEN 2 keep theirs)
fn tms_set_paper(c: byte) {
    if c == TMS_KEEP {
#if defined(TMS_SCREEN_2)
        tms_keep_bits |= 0x0F
        tms_ink_paper &= 0xF0
#endif
        return
    }
    tms_cell_color = (tms_cell_color & 0xF0) | (c & 15)
#if defined(TMS_SCREEN_2)
    tms_keep_bits &= 0xF0
    tms_ink_paper = (tms_ink_paper & 0xF0) | (c & 15)
#endif
#if defined(TMS_SCREEN_3)
    tms_paper_blocks = c << 4 | c
#endif
    _text_colors()
}

/// SCREEN 0 and 1: the colors set at once (SCREEN 0: VDP register 7; SCREEN 1: every group's)
inline fn _text_colors() {
#if defined(_MULTI) && defined(_TEXT_MODES)
    when tms_current_screen_mode {
        0: tms_set_vdp_register(7, tms_cell_color)
        1: tms_fill_vram(TMS_VRAM_COLORS, tms_cell_color, 32)
    }
#elif TMS_SCREEN == 0 && !defined(_MULTI)
    tms_set_vdp_register(7, tms_cell_color)
#elif TMS_SCREEN == 1 && !defined(_MULTI)
    tms_fill_vram(TMS_VRAM_COLORS, tms_cell_color, 32)
#endif
}

/// the border's color (the VDP's register 7; its text color, which SCREEN 1-3 do not use,
/// white). SCREEN 0 has none: its background, the paper, is the border
fn tms_set_border(c: byte) {
#if defined(_MULTI)
    _border = c & 15
#endif
#if defined(_MULTI) && defined(TMS_SCREEN_0)
    if tms_current_screen_mode == 0 { return }
#endif
#if defined(_MULTI) || TMS_SCREEN != 0
    tms_set_vdp_register(7, 0xF0 | (c & 15))
#endif
}

#include "vdp.inc"

/// the interrupts held (A and F changed); tms_release_interrupts gives them back as they were (one
/// at a time: not nested; the ColecoVision's NMI by a count, which nests). P/V read twice: an
/// NMOS Z80 (the MSX's, the Master System's) gives P/V 0 when it takes an interrupt during LD A,I
inline fn tms_hold_interrupts() {
    _hold_interrupts()
}

inline fn tms_release_interrupts() {
    _release_interrupts()
}

/// a VDP register
inline fn tms_set_vdp_register(r: byte, v: byte) {
    _set_vdp_register(r, v)
}

/// the VDP's address for writing, then a byte at a time on its data port (with the interrupts
/// held)
inline fn tms_set_vram_write(a: word) {
    _set_vram_write(a)
}

/// the VDP's address for reading (the interrupts held): the VDP reads the byte ahead, so it waits
inline fn tms_set_vram_read(a: word) {
    _set_vram_read(a)
}

/// a VRAM byte
inline fn tms_write_vram(a: word, v: byte) {
    _write_vram(a, v)
}

/// a VRAM byte's value
inline fn tms_read_vram(a: word): byte {
    return _read_vram(a)
}

/// n VRAM bytes from `a` all v (each write 41 T-states after the last: the VDP's slots in the
/// display, the TMS9918's and the Master System's)
inline fn tms_fill_vram(a: word, v: byte, n: word) {
    _fill_vram(a, v, n)
}

/// n bytes from `src` to the VRAM at `a`
inline fn tms_copy_to_vram(a: word, src: *byte, n: word) {
    _copy_to_vram(a, src, n)
}

/// n bytes of the VRAM at `a` to `dst`
inline fn tms_copy_from_vram(a: word, dst: *byte, n: word) {
    _copy_from_vram(a, dst, n)
}

#if defined(TMS_SCREEN_5)
#include "msx/_engine.inc"
#endif

#if defined(_MULTI) || TMS_SCREEN < 3
/// a cell's VRAM address (x 0-39 in SCREEN 0, else 0-31; y 0-23). SCREEN 0 and 1: its name
/// (the character's code). SCREEN 2: its first line of pixels, its 8 lines following it, its
/// colors TMS_VRAM_COLORS further. Not in SCREEN 3 and 5
fn tms_get_cell_addr(x: byte, y: byte): word {
#if defined(_MULTI) && defined(_TEXT_MODES)
    when tms_current_screen_mode {
        0: return (word)y * 40 + (word)x
        1: return word(0x18 + (y >> 3), y << 5 | x)
    }
#elif TMS_SCREEN == 0 && !defined(_MULTI)
    return (word)y * 40 + (word)x
#elif TMS_SCREEN == 1 && !defined(_MULTI)
    return word(0x18 + (y >> 3), y << 5 | x)
#endif
#if defined(TMS_SCREEN_2)
    return word(y, x << 3)
#elif defined(_MULTI)
    return 0
#endif
}
#endif

/// every pixel off (SCREEN 0 and 1: every character a space; SCREEN 3: every block the paper),
/// every cell in the colors set (the text's cursor stays: text.z51)
fn tms_clear_screen() {
#if defined(_MULTI)
    when tms_current_screen_mode {
#if defined(TMS_SCREEN_0)
        0: _clear_screen0()
#endif
#if defined(TMS_SCREEN_1)
        1: _clear_screen1()
#endif
#if defined(TMS_SCREEN_2)
        2: _clear_screen2()
#endif
#if defined(TMS_SCREEN_3)
        3: _clear_screen3()
#endif
#if defined(TMS_SCREEN_5)
        5: _clear_rect5(0, 0, 32, 27)
#endif
    }
#elif TMS_SCREEN == 0
    _clear_screen0()
#elif TMS_SCREEN == 1
    _clear_screen1()
#elif TMS_SCREEN == 2
    _clear_screen2()
#elif TMS_SCREEN == 3
    _clear_screen3()
#else
    _clear_rect5(0, 0, 32, 27)
#endif
}

/// SCREEN m's tms_clear_screen (only the program's modes have a body)
inline fn _clear_screen0() {
#if defined(TMS_SCREEN_0)
    tms_fill_vram(0x0000, ' ', 960)
#endif
}

inline fn _clear_screen1() {
#if defined(TMS_SCREEN_1)
    tms_fill_vram(0x1800, ' ', 768)
    tms_fill_vram(TMS_VRAM_COLORS, tms_cell_color, 32)
#endif
}

inline fn _clear_screen2() {
#if defined(TMS_SCREEN_2)
    tms_fill_vram(0x0000, 0, 6144)
    tms_fill_vram(TMS_VRAM_COLORS, tms_cell_color, 6144)
#endif
}

inline fn _clear_screen3() {
#if defined(TMS_SCREEN_3)
    tms_fill_vram(0x0000, tms_paper_blocks, 1536)
#endif
}

#if defined(_MULTI) || TMS_SCREEN != 3
/// a rectangle of cells cleared: every pixel off (SCREEN 0 and 1: spaces), the cells in the
/// colors set (SCREEN 5: the paper; its 27th row the lines 208-211). Not in SCREEN 3
fn tms_clear_rect(x: byte, y: byte, w: byte, h: byte) {
    if w == 0 || h == 0 { return }
#if defined(TMS_SCREEN_5) && defined(_MULTI)
    if tms_current_screen_mode == 5 {
        _clear_rect5(x, y, w, h)
        return
    }
#endif
#if defined(TMS_SCREEN_5) && !defined(_MULTI)
    _clear_rect5(x, y, w, h)
#else
    for row in y..y + h - 1 {
        var a: word = tms_get_cell_addr(x, row)
#if defined(_MULTI) && defined(_TEXT_MODES) && defined(TMS_SCREEN_2)
        if tms_current_screen_mode != 2 {
            tms_fill_vram(a, ' ', (word)w)
            continue
        }
#endif
#if defined(TMS_SCREEN_2)
        tms_fill_vram(a, 0, (word)w * 8)
        tms_fill_vram(a + TMS_VRAM_COLORS, tms_cell_color, (word)w * 8)
#else
        tms_fill_vram(a, ' ', (word)w)
#endif
    }
#endif
}

/// a row of cells' patterns and colors (SCREEN 2), or names, tms_scroll_up's
var _row: byte[256]

/// the whole screen up a row of cells (pixels and colors; SCREEN 0 and 1: the characters; SCREEN
/// 5: its 26 rows, by the command engine); the last row cleared. Not in SCREEN 3
fn tms_scroll_up() {
#if defined(_MULTI)
    when tms_current_screen_mode {
#if defined(TMS_SCREEN_0)
        0: _scroll_names(0x0000, 40)
#endif
#if defined(TMS_SCREEN_1)
        1: _scroll_names(0x1800, 32)
#endif
#if defined(TMS_SCREEN_2)
        2: _scroll_cells()
#endif
#if defined(TMS_SCREEN_5)
        5: _scroll5()
#endif
    }
#elif TMS_SCREEN == 0
    _scroll_names(0x0000, 40)
#elif TMS_SCREEN == 1
    _scroll_names(0x1800, 32)
#elif TMS_SCREEN == 2
    _scroll_cells()
#else
    _scroll5()
#endif
}

/// SCREEN 0 and 1: the names from `names`, rows of `cols`, up a row; the last row spaces
fn _scroll_names(names: word, cols: byte) {
    var a: word = names + (word)cols
    for row in 1..23 {
        tms_copy_from_vram(a, &_row[0], (word)cols)
        tms_copy_to_vram(a - (word)cols, &_row[0], (word)cols)
        a += (word)cols
    }
    tms_fill_vram(a - (word)cols, ' ', (word)cols)
}

#if defined(TMS_SCREEN_5)
#include "msx/_screen5.inc"
#endif

#if defined(TMS_SCREEN_2)
/// SCREEN 2
inline fn _scroll_cells() {
    for row in 1..23 {
        var a: word = tms_get_cell_addr(0, row)
        tms_copy_from_vram(a, &_row[0], 256)
        tms_copy_to_vram(a - 256, &_row[0], 256)
        tms_copy_from_vram(a + TMS_VRAM_COLORS, &_row[0], 256)
        tms_copy_to_vram(a + TMS_VRAM_COLORS - 256, &_row[0], 256)
    }
    tms_clear_rect(0, 23, 32, 1)
}
#endif
#endif

#if defined(_MULTI)
/// the screen in SCREEN m (one of the program's: TMS_SCREEN, TMS_SCREEN_n), as MSX-BASIC's
/// SCREEN: its tables set up again (SCREEN 0 and 1: the machine's font), cleared in the colors set,
/// the border kept; the sprites as they were (SCREEN 0 shows none; with SCREEN 5 among the
/// program's, every mode's sprites hidden: its tables are where the others' patterns are)
fn tms_set_screen_mode(m: byte) {
    tms_current_screen_mode = m
#if defined(_FONT_TO_VRAM) && defined(_TEXT_MODES)
    tms_font_shown = false
#endif
#if defined(TMS_SCREEN_0)
    TMS_COLUMNS = 32
    TMS_VRAM_PATTERNS = 0x0000
    if m == 0 {
        TMS_COLUMNS = 40
        TMS_VRAM_PATTERNS = 0x0800
    }
#endif
#if defined(TMS_SCREEN_0) || defined(TMS_SCREEN_3)
    TMS_VRAM_NAMES = 0x1800
    if m == 0 { TMS_VRAM_NAMES = 0x0000 }
    if m == 3 { TMS_VRAM_NAMES = 0x0800 }
#endif
#if defined(TMS_SCREEN_5)
    tms_sprites_ended = 0
    TMS_ROWS = 24
    TMS_SCREEN_H = 192
#if defined(_TMS_SPRITES)
    TMS_VRAM_SPRITES = 0x1B00
    TMS_VRAM_SPRITE_PATTERNS = 0x3800
#endif
    if m == 5 {
        TMS_ROWS = 26
        TMS_SCREEN_H = 212
#if defined(_TMS_SPRITES)
        TMS_VRAM_SPRITES = 0x7600
        TMS_VRAM_SPRITE_PATTERNS = 0x7800
#endif
    }
#endif
    _set_up(m)
    tms_clear_screen()
    if m == 0 {
        tms_set_vdp_register(7, tms_cell_color)
    } else {
        tms_set_vdp_register(7, 0xF0 | _border)
        tms_set_vdp_register(1, _R1[m] | tms_sprite_bits)
    }
}

/// VDP register 1 shown in SCREEN m, without the sprites' bits (SCREEN 4: none)
const _R1: byte[6] = [0xF0, 0xE0, 0xE0, 0xE8, 0xE0, 0x60]

/// SCREEN m's tables set up: the start-up's routine for it (the compiler's, one for each of the
/// program's modes)
asm fn _set_up(m: byte in A) {
    ld b,a
    call tms_hold_interrupts
    ld a,b
    call mode
    jp tms_release_interrupts
mode:
#if defined(TMS_SCREEN_0)
    or a
    jp z,@vdp.screen0
#endif
#if defined(TMS_SCREEN_1)
    cp 1
    jp z,@vdp.screen1
#endif
#if defined(TMS_SCREEN_2)
    cp 2
    jp z,@vdp.screen2
#endif
#if defined(TMS_SCREEN_3)
    cp 3
    jp z,@vdp.screen3
#endif
#if defined(TMS_SCREEN_5)
    cp 5
    jp z,@vdp.screen5
#endif
    ret
}
#endif
