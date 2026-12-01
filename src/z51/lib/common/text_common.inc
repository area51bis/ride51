/// text_common.inc — text at the cursor, the same on every machine: the text a machine's text.z51
/// includes, after its print_char (a character at the cursor, which moves on).

/// a text at the cursor: n characters, or (LEN_Z, the default) up to its 0
fn print(s: *byte, n: byte = LEN_Z) {
    if n == LEN_Z {
        for c in s while c != 0 { print_char(c) }
    } else {
        for c in s[0..<n] { print_char(c) }
    }
}

/// a number in decimal
fn print_num(n: word) {
    var digits: byte[5]
    print(&digits[0], _decimal(n, &digits[0]))
}

/// the last `count` digits of a number (1-5), with 0s in front: print_digits(120, 5) is 00120
fn print_digits(n: word, count: byte) {
    for k in 0..4 {
        var d: byte = _digit(&n, _POW10[k])
        if k >= 5 - count { print_char(d) }
    }
}

#include "decimal.inc"

/// a byte in hexadecimal, two digits
fn print_hex(b: byte) {
    print_char(_hex_digit(b >> 4))
    print_char(_hex_digit(b & 15))
}

/// a word in hexadecimal, four digits
fn print_hex_word(w: word) {
    print_hex(hi(w))
    print_hex(lo(w))
}

fn _hex_digit(d: byte): byte {
    if d < 10 { return d + '0' }
    return d + 'A' - 10
}

/// each of 4 bits twice: 0101b is 00110011b
const _DOUBLE: byte[16] = [0x00, 0x03, 0x0C, 0x0F, 0x30, 0x33, 0x3C, 0x3F,
                           0xC0, 0xC3, 0xCC, 0xCF, 0xF0, 0xF3, 0xFC, 0xFF]
