/// tms_tiles.inc — a TMS9918's tiles (the MSX's, the SG-1000's, the ColecoVision's) in modes 1
/// and 2: the text a machine's tiles.z51 includes after its screen and its _modes.inc. A tile is
/// a pattern of 8 x 8 pixels, 8 bytes (its top line first, bit 7 the pixel on the left: a 1 the
/// foreground's color, a 0 the background's), and its colors: in mode 2 a byte for each line
/// (the foreground's color in the high nibble, the background's in the low one), in mode 1 a byte
/// for each group of 8 tiles (0-7, 8-15...: the colors the group's tiles share). There are 256,
/// the patterns' and the names' of the screen: in mode 2 tms_set_tiles puts them in the screen's
/// three thirds, so any tile shows in any cell; text's font is among them (a map's tiles after
/// it: imgconv's First tile), and mode 2's points and shapes draw in the same tables (a program
/// shows tiles or draws, not both). imgconv's tiles (Type Tiles: NAME_TILES, NAME_COLORS) are
/// these.

/// whether the tiles' colors are mode 2's (a byte a line): the mode now's with both modes
#if defined(TMS_SCREEN_1) && defined(TMS_SCREEN_2)
inline fn _tiles_lines(): bool {
    return tms_current_screen_mode == 2
}
#elif defined(TMS_SCREEN_2)
inline fn _tiles_lines(): bool {
    return true
}
#else
inline fn _tiles_lines(): bool {
    return false
}
#endif

/// n tiles from tile `first` (0-255): their patterns, 8 bytes each from `tiles`, and their colors
/// from `colors` (mode 2: 8 bytes a tile, a line each, put in the three thirds; mode 1: a byte a
/// tile, its group's)
fn tms_set_tiles(first: byte, tiles: *byte, colors: *byte, n: word) {
    var at: word = (word)first << 3
    var bytes: word = n << 3
    if _tiles_lines() {
        for third in 0..<3 {
            var base: word = (word)third << 11
            tms_copy_to_vram(TMS_VRAM_PATTERNS + base + at, tiles, bytes)
            tms_copy_to_vram(TMS_VRAM_COLORS + base + at, colors, bytes)
        }
        return
    }
    tms_copy_to_vram(TMS_VRAM_PATTERNS + at, tiles, bytes)
    for i in 0..<n {
        tms_write_vram(TMS_VRAM_COLORS + (((word)first + i) >> 3), colors[i])
    }
}

/// the cell (x 0-31, y 0-23) shows tile t
fn tms_put_tile(x: byte, y: byte, t: byte) {
    tms_write_vram(TMS_VRAM_NAMES + ((word)y << 5) + (word)x, t)
}

/// a rectangle of cells from (x, y), w x h, shows `tiles`, a row after another
fn tms_put_tiles(x: byte, y: byte, w: byte, h: byte, tiles: *byte) {
    var at: word = TMS_VRAM_NAMES + ((word)y << 5) + (word)x
    for r in 0..<h {
        tms_copy_to_vram(at, tiles, (word)w)
        at += 32
        tiles += w
    }
}

/// a rectangle of cells from (x, y), w x h, all tile t
fn tms_fill_tiles(x: byte, y: byte, w: byte, h: byte, t: byte) {
    var at: word = TMS_VRAM_NAMES + ((word)y << 5) + (word)x
    for r in 0..<h {
        tms_fill_vram(at, t, (word)w)
        at += 32
    }
}
