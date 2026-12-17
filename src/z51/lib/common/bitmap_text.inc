/// bitmap_text.inc — text at any pixel of a bitmap drawn by graphics_6502.inc (the C64's, the
/// Atari's): the font's characters drawn with OR or XOR; on the multicolor bitmap each of a
/// character's pixels made two, in the pen. The machine's text.z51 includes it after
/// tile_text.inc, with _GFX_MULTI where the program has the multicolor bitmap and _multi(),
/// _pen_bits() and _draw(x, y, w, g, xor) (its graphics' calls).

fn _px_text(x: word, y: byte, s: *byte, n: byte, xor: bool) {
    if n == LEN_Z {
        for c in s while c != 0 {
            _px_char(x, y, c, xor)
            x += 8
        }
    } else {
        for c in s[0..<n] {
            _px_char(x, y, c, xor)
            x += 8
        }
    }
}

#if defined(_GFX_MULTI)
/// each nibble's bits twice (a font's line as 4 multicolor pixels, ANDed with the pen's bits)
const _WIDE_BITS: byte[16] = [0x00, 0x03, 0x0C, 0x0F, 0x30, 0x33, 0x3C, 0x3F, 0xC0, 0xC3, 0xCC,
                              0xCF, 0xF0, 0xF3, 0xFC, 0xFF]

/// (a multicolor character's lines: two bytes each)
var _wide: byte[16]
#endif

/// a character of the font at (x, y) (on the multicolor bitmap its pixels made the pen's, two
/// bytes a line)
fn _px_char(x: word, y: byte, c: byte, xor: bool) {
    var g = _get_char_gfx(c)
    var w: byte = 1
#if defined(_GFX_MULTI)
    if _multi() {
        var pen = _pen_bits()
        for i in 0..<8 {
            var b = g[i]
            _wide[i << 1] = _WIDE_BITS[b >> 4] & pen
            _wide[(i << 1) + 1] = _WIDE_BITS[b & 15] & pen
        }
        g = &_wide[0]
        w = 2
    }
#endif
    _draw(x, y, w, g, xor)
}
