/// _text5.inc — text in SCREEN 5 (the V9938's): tms_text.inc includes it with SCREEN 5 among
/// the program's modes

/// SCREEN 5: the two bytes of 4 pixels by their bits (0: the paper, 1: the ink), for each of 16
/// nibbles, in the colors _quads_of (all 0s: 0 on 0, as the table starts)
var _quads: byte[32]
var _quads_of: byte

/// SCREEN 5: a character's 8 lines at cell (col, row), its 1s the ink and its 0s the paper
/// (once the command engine has ended)
fn _put5(g: *byte, col: byte, row: byte) {
    if _quads_of != tms_cell_color { _quads_for(tms_cell_color) }
    msx_wait_engine()
    _lines5(word(row << 2, col << 2), g)
}

/// _quads in the colors c (ink in the high nibble)
fn _quads_for(c: byte) {
    _quads_of = c
    var pair: byte[4]
    var ink: byte = c >> 4
    var paper: byte = c & 15
    pair[0] = paper * 17
    pair[1] = paper << 4 | ink
    pair[2] = ink << 4 | paper
    pair[3] = ink * 17
    for n in 0..15 {
        _quads[n * 2] = pair[n >> 2]
        _quads[n * 2 + 1] = pair[n & 3]
    }
}

/// 8 lines of 8 pixels from `a` (128 bytes apart, in one 16 KB: register 14 set once), from g's
/// bytes through _quads; the VDP's writes at least 29 T-states apart (the V9938's slots in a
/// bitmap's display, sprites on)
asm fn _lines5(a: word in HL, g: *byte in DE) {
    call tms_hold_interrupts
    call tms_set_vram_write
    ld b,8
    jr first
line:
    ld a,l
    out (0x99),a
    ld a,h
    and 0x3F
    or 0x40
    out (0x99),a
first:
    ld a,(de)
    inc de
    push de
    push hl
    ld c,a
    rrca
    rrca
    rrca
    and 0x1E
    ld hl,_quads
    add a,l
    ld l,a
    adc a,h
    sub l
    ld h,a
    ld a,(hl)
    out (0x98),a
    inc hl
    ld a,c
    add a,a
    and 0x1E
    ld e,a
    ld a,(hl)
    out (0x98),a
    ld hl,_quads
    ld d,0
    add hl,de
    ld a,(hl)
    out (0x98),a
    inc hl
    pop de
    ld a,(hl)
    out (0x98),a
    ld hl,128
    add hl,de
    pop de
    djnz line
    jp tms_release_interrupts
}
