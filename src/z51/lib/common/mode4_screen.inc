/// mode4_screen.inc — the screen of a VDP in mode 4 (the Master System's, the Game Gear's), the
/// same on both: the text a machine's screen.z51 includes after vdp.inc and its mode4.inc (its
/// tables; the cells it shows, _COLUMNS x _ROWS of the names' 32 x 28 from row _ROW0).

/// VDP register 1 as the start-up leaves it (the screen shown, its interrupt on), and the
/// sprites' size bits in it, which showing or blanking the screen keeps
const _R1_SHOWN = 0xE0
var _sprite_bits: byte

/// the sprites' size bits of register 1 (sprites.z51's), the screen shown
fn _set_sprite_bits(size_bits: byte) {
    _sprite_bits = size_bits
    _set_vdp_register(1, _R1_SHOWN | size_bits)
}

/// the screen shown or blank
fn _set_screen_visible(on: bool) {
    if on {
        _set_vdp_register(1, _R1_SHOWN | _sprite_bits)
    } else {
        _set_vdp_register(1, (_R1_SHOWN & 0xBF) | _sprite_bits)
    }
}

/// the names' bytes a row
const _ROW_BYTES = 64

/// the rows shown, every cell tile 0
fn _clear_screen() {
    _fill_vram(_VRAM_NAMES + _ROW0 * _ROW_BYTES, 0, _ROWS * _ROW_BYTES)
}

/// a row of names, _scroll_up's
var _row_names: byte[_ROW_BYTES]

/// the rows shown up a row (their tiles and flags); the last row tile 0
fn _scroll_up() {
    var a: word = _VRAM_NAMES + _ROW0 * _ROW_BYTES
    for row in 1..<_ROWS {
        _copy_from_vram(a + _ROW_BYTES, &_row_names[0], _ROW_BYTES)
        _copy_to_vram(a, &_row_names[0], _ROW_BYTES)
        a += _ROW_BYTES
    }
    _fill_vram(a, 0, _ROW_BYTES)
}
