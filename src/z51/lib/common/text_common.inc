/// text_common.inc — text at the cursor, the same on every machine: the text a machine's text.z51
/// includes, after its _print_char (a character at the cursor, which moves on). On a bitmap
/// (_PX_TEXT defined) text at any pixel, through its _px_char(x, y, c, xor) (a character at pixel
/// (x, y), the x of the next; x a _TextX); there and where the machine makes them otherwise
/// (_BIG_TEXT defined: the Master System's tiles) text tall and big, through its _big_start(x,
/// y) (where the next tall or big character goes, the cell (x, y)), _tall_char(c) and
/// _big_char(c) (one there, which moves on).

/// a text at the cursor: n characters, or (LEN_Z, the default) up to its 0
fn _print(s: *byte, n: byte = LEN_Z) {
    if n == LEN_Z {
        for c in s while c != 0 { _print_char(c) }
    } else {
        for c in s[0..<n] { _print_char(c) }
    }
}

/// a number in decimal
fn _print_num(n: word) {
    var digits: byte[5]
    _print(&digits[0], _decimal(n, &digits[0]))
}

/// the last `count` digits of a number (1-5), with 0s in front: _print_digits(120, 5) is 00120
fn _print_digits(n: word, count: byte) {
    for k in 0..4 {
        var d: byte = _digit(&n, _POW10[k])
        if k >= 5 - count { _print_char(d) }
    }
}

#include "decimal.inc"

/// a byte in hexadecimal, two digits
fn _print_hex(b: byte) {
    _print_char(_hex_digit(b >> 4))
    _print_char(_hex_digit(b & 15))
}

/// a word in hexadecimal, four digits
fn _print_hex_word(w: word) {
    _print_hex(hi(w))
    _print_hex(lo(w))
}

fn _hex_digit(d: byte): byte {
    if d < 10 { return d + '0' }
    return d + 'A' - 10
}

/// each of 4 bits twice: 0101b is 00110011b
const _DOUBLE: byte[16] = [0x00, 0x03, 0x0C, 0x0F, 0x30, 0x33, 0x3C, 0x3F,
                           0xC0, 0xC3, 0xCC, 0xCF, 0xF0, 0xF3, 0xFC, 0xFF]

#if defined(_PX_TEXT)
/// a text at any pixel, its 1s over the screen (OR): n characters, or (LEN_Z) up to its 0
fn _print_px_or(x: _TextX, y: byte, s: *byte, n: byte = LEN_Z) {
    _print_px(x, y, s, n, false)
}

/// the same with XOR: printed again at the same place, it is gone
fn _print_px_xor(x: _TextX, y: byte, s: *byte, n: byte = LEN_Z) {
    _print_px(x, y, s, n, true)
}

fn _print_px(x: _TextX, y: byte, s: *byte, n: byte, xor: bool) {
    if n == LEN_Z {
        for c in s while c != 0 { x = _px_char(x, y, c, xor) }
    } else {
        for c in s[0..<n] { x = _px_char(x, y, c, xor) }
    }
}
#endif

#if defined(_PX_TEXT) || defined(_BIG_TEXT)
/// a text twice as tall, at the cell (x, y): it takes rows y and y + 1
fn _print_tall(x: byte, y: byte, s: *byte, n: byte = LEN_Z) {
    _big_start(x, y)
    if n == LEN_Z {
        for c in s while c != 0 { _tall_char(c) }
    } else {
        for c in s[0..<n] { _tall_char(c) }
    }
}

/// a text twice as wide and twice as tall, at the cell (x, y): each character takes 2 x 2 cells
fn _print_big(x: byte, y: byte, s: *byte, n: byte = LEN_Z) {
    _big_start(x, y)
    if n == LEN_Z {
        for c in s while c != 0 { _big_char(c) }
    } else {
        for c in s[0..<n] { _big_char(c) }
    }
}
#endif
