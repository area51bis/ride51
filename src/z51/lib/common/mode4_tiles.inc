/// mode4_tiles.inc — the tiles of a VDP in mode 4 and the cells showing them (the Master
/// System's, the Game Gear's), the same on both: the text a machine's tiles.z51 includes after
/// its mode4.inc and vdp_calls.inc. A cell (x, y) is the screen's: on the Game Gear its LCD's,
/// the names' column x + _COL0 (wrapping round the 32) and row y + _ROW0 (round the 28).

const _TILE_FLIP_X = 0x0200
const _TILE_FLIP_Y = 0x0400
const _TILE_SPRITE_PALETTE = 0x0800
const _TILE_IN_FRONT = 0x1000

/// VDP register 0 as the start-up leaves it (mode 4)
var _r0: byte = 0x06

/// n tiles from tile `first`, 32 bytes each from `data`
fn _set_tiles(first: word, data: *byte, n: word) {
    _copy_to_vram(_VRAM_TILES + (first << 5), data, n << 5)
}

/// n tiles from tile `first` with two colors, from 8 bytes each (a bit a pixel, 1 ink)
fn _set_mono_tiles(first: word, data: *byte, n: word, ink: byte, paper: byte) {
    for plane in 0..3 {                 // each plane's byte: (bits & x) ^ p
        var i: byte = 0
        var p: byte = 0
        if ink & (1 << plane) != 0 { i = 0xFF }
        if paper & (1 << plane) != 0 { p = 0xFF }
        _masks[plane * 2] = i ^ p
        _masks[plane * 2 + 1] = p
    }
    _mono_out(_VRAM_TILES + (first << 5), data, n << 3)
}

/// _set_mono_tiles' masks: each plane's x and p
var _masks: byte[8]

/// `lines` lines of bits from `data` to the VRAM at `a`, 4 planes each by _masks (each write at
/// least 26 T-states after the last)
asm fn _mono_out(a: word in HL, data: *byte in DE, lines: word in BC) {
    ld a,b
    or c
    ret z
    call _hold_interrupts
    call _set_vram_write
    push ix
    ld ix,_masks
line:
    ld a,(de)
    ld h,a
    and (ix+0)
    xor (ix+1)
    out (_VDP_DATA),a
    ld a,h
    and (ix+2)
    xor (ix+3)
    out (_VDP_DATA),a
    ld a,h
    and (ix+4)
    xor (ix+5)
    out (_VDP_DATA),a
    ld a,h
    and (ix+6)
    xor (ix+7)
    out (_VDP_DATA),a
    inc de
    dec bc
    ld a,b
    or c
    jr nz,line
    pop ix
    jp _release_interrupts
}

/// a cell's name's VRAM address
fn _get_name_addr(x: byte, y: byte): word {
#if GAME_GEAR
    x = (x + _COL0) & 31
    y += _ROW0
    if y >= 28 { y -= 28 }
#endif
    return _VRAM_NAMES + ((word)y << 6) + ((word)x << 1)
}

/// the cell (x, y) shows a tile, with its flags
fn _put_tile(x: byte, y: byte, tile: word) {
    _fill_names(_get_name_addr(x, y), tile, 1)
}

/// a rectangle of cells from (x, y), w x h, shows `tiles` (with their flags), a row after another
fn _put_tiles(x: byte, y: byte, w: byte, h: byte, tiles: *word) {
    var a: word = _get_name_addr(x, y)
    for row in 0..<h {
        _copy_to_vram(a, (*byte)tiles, (word)w << 1)
        tiles += w
        a += 64
    }
}

/// a rectangle of cells from (x, y), w x h, all one tile
fn _fill_tiles(x: byte, y: byte, w: byte, h: byte, tile: word) {
    var a: word = _get_name_addr(x, y)
    for row in 0..<h {
        _fill_names(a, tile, w)
        a += 64
    }
}

/// n names from `a` all v (each write at least 27 T-states after the last: the VDP's slots in
/// the display)
asm fn _fill_names(a: word in HL, v: word in DE, n: byte in B) {
    ld a,b
    or a
    ret z
    call _hold_interrupts
    call _set_vram_write
put:
    ld a,e
    out (_VDP_DATA),a
    ld a,d
    jr next
next:
    out (_VDP_DATA),a
    djnz put
    jp _release_interrupts
}

/// the cells moved: x pixels to the right, y up
fn _set_background_scroll(x: byte, y: byte) {
    _set_vdp_register(8, x)
    _set_vdp_register(9, y)
}

/// the VDP's interrupt every n lines too (1-255; 0 none), from the screen's top (register 10's
/// counter, reloaded each line it reaches 0 and in the border)
fn _set_line_interrupt(n: byte) {
    if n != 0 { _set_vdp_register(10, n - 1) }
    _set_r0(0x10, n != 0)
}

/// whether the interrupt the interrupt fn takes is a line's (the frame's sets the status's bit 7)
asm fn _is_line_interrupt(): bool in A {
    ld a,(@vdp.status)
    cpl
    rlca
    and 1
    ret
}

/// VDP register 0's bit on or off
fn _set_r0(bit: byte, on: bool) {
    _r0 &= ~bit
    if on { _r0 |= bit }
    _set_vdp_register(0, _r0)
}
