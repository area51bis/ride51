/// _graphics5.inc — graphics.z51's SCREEN 5 (the MSX2's; its functions named with a 5): each
/// pixel its own color, points, lines and rectangles by the V9938's command engine (PSET, LINE,
/// LMMV: the ink, the paper or the ink XORed as the draw mode says), graphics and the screen's
/// rectangles kept and put back by the CPU (once the engine has ended), copies by the engine.

/// the lines of pixels
const _H5 = 212

/// the engine's logical operations: the color, XORed
const _IMP = 0
const _XOR = 3

/// LMMV: w x h pixels from (x, y) color c by the logical operation op
fn _lmmv(x: word, y: word, w: word, h: word, c: byte, op: byte) {
    msx_set_engine_area(x, y, w, h, c)
    msx_run_engine(0, 0x80 | op)
}

/// HMMM (bytes) or LMMM (pixels): w x h pixels from (sx, sy) to (dx, dy), their directions in
/// `arg` (the corner the copy starts from given)
fn _move(sx: word, sy: word, dx: word, dy: word, w: word, h: word, arg: byte, command: byte) {
    msx_set_engine_source(sx, sy)
    msx_set_engine_area(dx, dy, w, h, 0)
    msx_run_engine(arg, command)
}

/// LINE from (x, y): `long` pixels along its long side, `short` along the other (arg: which is
/// which, the directions), color c by op
fn _line(x: word, y: word, long: word, short: word, arg: byte, c: byte, op: byte) {
    msx_set_engine_area(x, y, long, short, c)
    msx_run_engine(arg, 0x70 | op)
}

/// PSET: pixel (x, y) color c by op (only the registers it reads: DX, DY, then from the color)
asm fn _pset(x: byte in C, y: byte in B, c: byte in E, op: byte in D) {
    push bc
    call msx_wait_engine
    call msx_hold_interrupts
    ld a,36
    out (0x99),a
    ld a,0x91
    out (0x99),a
    pop bc
    ld a,c
    out (0x9B),a
    xor a
    out (0x9B),a
    ld a,b
    out (0x9B),a
    xor a
    out (0x9B),a
    ld a,44
    out (0x99),a
    ld a,0x91
    out (0x99),a
    ld a,e
    out (0x9B),a
    xor a
    out (0x9B),a
    ld a,d
    or 0x50
    out (0x9B),a
    jp msx_release_interrupts
}

/// the color (E) and the logical operation (D) of the draw mode: the ink, the paper
/// (MSX_DRAW_RESET) or the ink XORed (MSX_DRAW_XOR)
asm fn _pen() {
    ld a,(msx_cell_color)
    ld e,a
    ld d,0
    ld a,(_mode)
    cp 1
    jr z,paper
    cp 2
    jr nz,ink
    ld d,3
ink:
    ld a,e
    rrca
    rrca
    rrca
    rrca
    and 15
    ld e,a
    ret
paper:
    ld a,e
    and 15
    ld e,a
    ret
}

/// a point (none past the bottom)
asm fn _draw_pixel5(x: byte in C, y: byte in B) {
    ld a,b
    cp 212
    ret nc
    call _pen
    jp _pset
}

/// the VRAM address of pixel (x, y)'s byte (the left pixel in bits 7-4)
inline fn _addr5(x: byte, y: byte): word {
    return word(y >> 1, (y << 7) | (x >> 1))
}

/// whether the point is not the paper (false past the bottom)
fn _get_pixel5(x: byte, y: byte): bool {
    if y >= _H5 { return false }
    msx_wait_engine()
    var v: byte = msx_read_vram(_addr5(x, y))
    if x & 1 == 0 { v >>= 4 }
    return (v ^ msx_cell_color) & 15 != 0
}

/// a line from (x1, y1) to (x2, y2), both ends drawn, each point once: the engine's LINE; one
/// with an end past the bottom point by point, those on the screen (Bresenham, as SCREEN 2's)
fn _draw_line5(x1: byte, y1: byte, x2: byte, y2: byte) {
    if y1 >= _H5 || y2 >= _H5 {
        _points5(x1, y1, x2, y2)
        return
    }
    var arg: byte = 0
    var dx: byte = x2 - x1
    if x2 < x1 {
        dx = x1 - x2
        arg = 4
    }
    var dy: byte = y2 - y1
    if y2 < y1 {
        dy = y1 - y2
        arg |= 8
    }
    var long: byte = dx
    var short: byte = dy
    if dy > dx {
        long = dy
        short = dx
        arg |= 1
    }
    var pen: word = _pen_word()
    _line((word)x1, (word)y1, (word)long, (word)short, arg, (byte)pen, (byte)(pen >> 8))
}

/// _pen's color (low byte) and operation (high)
asm fn _pen_word(): word in HL {
    call _pen
    ex de,hl
    ret
}

/// a line point by point, from the top end down (the error from half the longer side)
fn _points5(x1: byte, y1: byte, x2: byte, y2: byte) {
    if y2 < y1 {
        var t: byte = x1
        x1 = x2
        x2 = t
        t = y1
        y1 = y2
        y2 = t
    }
    var dx: byte = x2 - x1
    var sx: byte = 1
    if x2 < x1 {
        dx = x1 - x2
        sx = 0xFF
    }
    var dy: byte = y2 - y1
    var x: byte = x1
    var y: byte = y1
    if dx >= dy {
        var err: byte = dx >> 1
        for i in 0..dx {
            _draw_pixel5(x, y)
            x += sx
            if err < dy {
                err += dx
                y += 1
            }
            err -= dy
        }
    } else {
        var err: byte = dy >> 1
        for i in 0..dy {
            _draw_pixel5(x, y)
            y += 1
            if err < dx {
                err += dy
                x += sx
            }
            err -= dx
        }
    }
}

/// w x h pixels from (x, y) in the draw mode (LMMV)
fn _block5(x: byte, y: byte, w: byte, h: byte) {
    var pen: word = _pen_word()
    _lmmv((word)x, (word)y, (word)w, (word)h, (byte)pen, (byte)(pen >> 8))
}

/// a rectangle's outline: w x h pixels from (x, y), each pixel once; what is past the screen is
/// not drawn
fn _draw_rect5(x: byte, y: byte, w: byte, h: byte) {
    if w == 0 || h == 0 || y >= _H5 { return }
    var whole: bool = x == 0 || w <= 0 - x          // its right side on the screen
    if !whole { w = 0 - x }
    _block5(x, y, w, 1)
    if h == 1 { return }
    var bottom: word = (word)y + (word)h - 1
    if bottom < _H5 { _block5(x, (byte)bottom, w, 1) }
    if h == 2 || y >= _H5 - 1 { return }
    var lines: byte = (byte)(min(bottom - 1, _H5 - 1) - (word)y)
    _block5(x, y + 1, 1, lines)
    if whole && w > 1 { _block5(x + w - 1, y + 1, 1, lines) }
}

/// a filled rectangle: w x h pixels from (x, y); what is past the screen is not drawn
fn _fill_rect5(x: byte, y: byte, w: byte, h: byte) {
    if w == 0 || h == 0 || y >= _H5 { return }
    if x != 0 && w > 0 - x { w = 0 - x }
    if h > _H5 - y { h = _H5 - y }
    _block5(x, y, w, h)
}

/// _blit5's: the screen's bytes of a line; the graphic's line shifted to them, each byte with its
/// mask's (unmasked: itself); for a pair of pixels by its mask's 2 bits and the graphic's (m << 2 |
/// g), what the screen's byte is ANDed with (_ways[0-15]), then what XORs it (_ways[16-31]); the
/// next of _bits for _pairs5
var _buf5: byte[128]
var _bits: byte[66]
var _ways: byte[32]
var _next: *byte

/// the pixels a mask's 2 bits take
const _SEL: byte[4] = [0x00, 0x0F, 0xF0, 0xFF]

/// a graphic `w` bytes wide (`step` bytes a line) at (x, y), each byte `how` (MSX_DRAW_XOR,
/// MSX_DRAW_SET: OR; 3: masked) into the screen: each line's bytes read, changed and written
/// back
fn _blit5(x: byte, y: byte, w: byte, h: byte, gfx: *byte, step: byte, how: byte) {
    if y >= _H5 || w == 0 || h == 0 { return }
    if h > _H5 - y { h = _H5 - y }
    var odd: byte = x & 1
    var px: word = (word)w * 8 + (word)odd          // from the pixel pair's left one
    var room: word = 256 - (word)(x & 0xFE)
    if px > room { px = room }
    var n: byte = (byte)((px + 1) >> 1)
    _ways5(how)
    msx_wait_engine()
    var a: word = _addr5(x, y)
    for line in 0..<h {
        _shift5(gfx, w, odd, how == 3)
        msx_copy_from_vram(a, &_buf5[0], (word)n)
        _pairs5(n)
        msx_copy_to_vram(a, &_buf5[0], (word)n)
        a += 128
        gfx += step
    }
}

/// _ways for `how`: under the mask's pixels the graphic's, its 1s the ink and its 0s the paper
/// (unmasked, the mask the graphic: the ink), set (OR, masked) or XORed in
fn _ways5(how: byte) {
    var ink: byte = msx_cell_color >> 4
    var paper: byte = msx_cell_color & 15
    for i in 0..15 {
        var sel: byte = _SEL[i >> 2]
        var left: byte = paper
        var right: byte = paper
        if i & 2 != 0 { left = ink }
        if i & 1 != 0 { right = ink }
        _ways[i] = ~sel
        if how == MSX_DRAW_XOR { _ways[i] = 0xFF }
        _ways[i + 16] = (left << 4 | right) & sel
    }
}

/// a line of the graphic (masked: each byte its mask's then its own) into _bits, each byte then
/// its mask's, a pixel right when `odd`
fn _shift5(g: *byte, w: byte, odd: byte, masked: bool) {
    var cg: byte = 0
    var cm: byte = 0
    var b: *byte = &_bits[0]
    for k in 0..<w {
        var gb: byte = g[k]
        var mb: byte = gb
        if masked {
            mb = g[k * 2]
            gb = g[k * 2 + 1]
        }
        if odd != 0 {
            var lg: byte = gb << 7
            var lm: byte = mb << 7
            gb = cg | gb >> 1
            mb = cm | mb >> 1
            cg = lg
            cm = lm
        }
        b[0] = gb
        b[1] = mb
        b += 2
    }
    b[0] = cg
    b[1] = cm
}

/// n bytes of _buf5 changed by _bits, 2 pixels (2 bits of the graphic's and its mask's) a byte:
/// ANDed and XORed by _ways
asm fn _pairs5(n: byte in B) {
    ld hl,_bits
    ld (_next),hl
    ld hl,_buf5
outer:
    push hl
    ld hl,(_next)
    ld c,(hl)
    inc hl
    ld d,(hl)
    inc hl
    ld (_next),hl
    pop hl
    ld e,4
inner:
    xor a
    sla d
    rla
    sla d
    rla
    sla c
    rla
    sla c
    rla
    push de
    ld de,_ways
    add a,e
    ld e,a
    adc a,d
    sub e
    ld d,a
    ld a,(de)
    and (hl)
    ld (hl),a
    ld a,e
    add a,16
    ld e,a
    jr nc,same
    inc d
same:
    ld a,(de)
    xor (hl)
    ld (hl),a
    pop de
    inc hl
    dec b
    ret z
    dec e
    jr nz,inner
    jr outer
}

/// `w` bytes (8 pixels each) by `h` lines from the 8 pixels that hold (x, y) into `buf` or
/// (back) from it: w * h * 4 bytes (fewer where the screen ends)
fn _rect5(x: byte, y: byte, w: byte, h: byte, buf: *byte, back: bool) {
    if y >= _H5 || w == 0 || h == 0 { return }
    if h > _H5 - y { h = _H5 - y }
    if w > 32 - (x >> 3) { w = 32 - (x >> 3) }
    var n: byte = w << 2
    var a: word = _addr5(x & 0xF8, y)
    msx_wait_engine()
    for line in 0..<h {
        if back {
            msx_copy_to_vram(a, buf, (word)n)
        } else {
            msx_copy_from_vram(a, buf, (word)n)
        }
        buf += n
        a += 128
    }
}
