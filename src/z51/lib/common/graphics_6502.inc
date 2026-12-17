/// graphics_6502.inc — a 6502 machine's pixels on its bitmaps of one bit a pixel (the hires one)
/// and of two (the multicolor one's 4 pens): points, lines, rectangles and circles; graphics of
/// any size at any pixel, shifted as they are drawn, with XOR, OR or a mask; rectangles of the
/// bitmap kept and put back. The C64's and the Atari's graphics.z51 include it and name its
/// functions (c64_draw_line: _draw_line).
///
/// What the machine's graphics.z51 gives it first: _GFX_HIRES and _GFX_MULTI (the bitmaps the
/// program has), _GFX_BITMAPS (both: _multi() asked as it runs), _GFX_CELLS where a bitmap is
/// made of cells (the C64's: a cell's 8 lines one byte after another, the bytes across 8 apart;
/// else each line's bytes one after another); _GFX_H (the lines), _GFX_COLUMNS (the bytes a
/// line), _GFX_MULTI_MODE (the multicolor bitmap's mode), _multi(), _gfx_w() (the pixels
/// across), _pixel_addr(x, y), and for the assembly the mode's and the width's places (the
/// C64's or the Atari's, by name).
///
/// x 0 to _gfx_w() - 1 and y 0 to _GFX_H - 1 from the top left; what falls outside the screen is
/// not drawn. On the multicolor bitmap a pixel is one of 4 pens (two bits): set is the pen's
/// (_set_pen: 1 at the start), cleared pen 0, turned over the pen's bits XORed. No pixel of a
/// shape is drawn twice, so a shape drawn with XOR is whole.

const _DRAW_SET = 0
const _DRAW_RESET = 1
const _DRAW_XOR = 2

var _mode: byte = _DRAW_SET

#if defined(_GFX_MULTI)
/// the pen's bits in each pixel of a byte (pen 1: 55h)
var _pen: byte = 0x55

inline fn _set_pen(p: byte) {
    _pen = (p & 3) * 0x55
}
#endif

/// the pen's bits in every pixel of a byte (the hires bitmap's: FFh)
inline fn _get_pen_bits(): byte {
#if defined(_GFX_BITMAPS)
    if _multi() { return _pen }
    return 0xFF
#elif defined(_GFX_MULTI)
    return _pen
#else
    return 0xFF
#endif
}

/// each pixel's bits in its byte, from the left; a byte's pixels from the nth, up to the nth
/// (the hires bitmap's, then the multicolor one's)
const _BIT: byte[8] = [0x80, 0x40, 0x20, 0x10, 0x08, 0x04, 0x02, 0x01]
const _FROM: byte[8] = [0xFF, 0x7F, 0x3F, 0x1F, 0x0F, 0x07, 0x03, 0x01]
const _UP_TO: byte[8] = [0x80, 0xC0, 0xE0, 0xF0, 0xF8, 0xFC, 0xFE, 0xFF]
#if defined(_GFX_MULTI)
const _PAIR: byte[4] = [0xC0, 0x30, 0x0C, 0x03]
const _FROM2: byte[4] = [0xFF, 0x3F, 0x0F, 0x03]
const _UP_TO2: byte[4] = [0xC0, 0xF0, 0xFC, 0xFF]
#endif

/// x's byte in a line
inline fn _byte_of(x: word): byte {
    if _multi() { return lo(x) >> 2 }
    return lo(x >> 3)
}

/// x's bits in its byte
inline fn _bits_of(x: word): byte {
#if defined(_GFX_MULTI)
    if _multi() { return _PAIR[lo(x) & 3] }
#endif
    return _BIT[lo(x) & 7]
}

/// the draw mode for the routines below: what is put in their code. The hires bitmap's alone:
/// the opcode of ORA, AND or EOR (zp),y and what the bits are XORed with first (RESET's: their
/// 0s ANDed). With the multicolor bitmap: the pen's bits (RESET's 0), merged into the byte under
/// the pixels' bits by EOR, AND, EOR (zp),y, XOR's first EOR a CMP # (so the bits XORed)
var _arg: byte

inline fn _op_code(): byte {
#if defined(_GFX_MULTI)
    if _mode == _DRAW_XOR { return 0xC9 }
    return 0x51
#else
    return _mode << 5 | 0x11
#endif
}

inline fn _op_arg(): byte {
#if defined(_GFX_MULTI)
    if _mode == _DRAW_RESET { return 0 }
    return _get_pen_bits()
#else
    if _mode == _DRAW_RESET { return 0xFF }
    return 0
#endif
}

/// a point
asm fn _draw_pixel(x: word in AX, y: byte in Y) {
    cpy #_GFX_H
    bcc yon
out:
    rts
yon:
    sta @r0             ; x
    stx @r1
#if defined(_GFX_CELLS)
    tya                 ; @ptr: y's row of cells' first byte (_ROW's y / 8 * 2) and its line
    lsr a
    lsr a
    and #0xFE
    tax
    tya
    and #7
    ora _ROW,x
    sta @ptr
    lda _ROW+1,x
    clc
    adc #0xE0
    sta @ptr+1
#else
    tya                 ; @ptr: y's line (_ROW's y / 8 * 2, _LINE's y & 7 * 2)
    lsr a
    lsr a
    and #0xFE
    tax
    tya
    and #7
    asl a
    tay
    lda _ROW,x
    clc
    adc _LINE,y
    sta @ptr
    lda _ROW+1,x
    adc _LINE+1,y
    sta @ptr+1
#endif
#if defined(_GFX_BITMAPS)
#if C64
    lda c64_current_screen_mode
#else
    lda atari_current_screen_mode
#endif
    cmp #_GFX_MULTI_MODE
    bne hires
#endif
#if defined(_GFX_MULTI)
    lda @r1             ; x under 160
    bne out
    lda @r0
    cmp #160
    bcs out
#if defined(_GFX_CELLS)
    and #0xFC           ; and x's byte: (x & FCh) * 2
    asl a
    bcc mlow
    inc @ptr+1
    clc
mlow:
#else
    lsr a               ; and x's byte: x / 4
    lsr a
    clc
#endif
    adc @ptr
    sta @ptr
    bcc msame
    inc @ptr+1
msame:
    lda @r0
    and #3
    tax
    lda pairs,x
    ldy #0
    ldx _mode
    beq mset
    dex
    beq reset
    and _pen            ; XOR: the pen's bits
    eor (@ptr),y
    sta (@ptr),y
    rts
mset:
    sta @r2             ; the pen's bits under the pixel's
    lda _pen
    eor (@ptr),y
    and @r2
    eor (@ptr),y
    sta (@ptr),y
    rts
#endif
#if defined(_GFX_HIRES)
hires:
    lda @r1             ; x under 320
    beq hon
    cmp #1
    bne hout
    lda @r0
    cmp #64
    bcs hout
#if defined(_GFX_CELLS)
    inc @ptr+1          ; (x 256 on)
hon:
    lda @r0             ; and x's byte: x & F8h
    and #0xF8
#else
hon:
    lda @r1             ; and x's byte: x / 8
    lsr a
    lda @r0
    ror a
    lsr a
    lsr a
#endif
    clc
    adc @ptr
    sta @ptr
    bcc same
    inc @ptr+1
same:
    lda @r0
    and #7
    tax
    lda bits,x
    ldy #0
    ldx _mode
    beq set
    dex
    beq reset
    eor (@ptr),y
    sta (@ptr),y
hout:
    rts
set:
    ora (@ptr),y
    sta (@ptr),y
    rts
#endif
reset:
    eor #0xFF
    and (@ptr),y
    sta (@ptr),y
    rts
#if defined(_GFX_HIRES)
bits:
    db 0x80, 0x40, 0x20, 0x10, 0x08, 0x04, 0x02, 0x01
#endif
#if defined(_GFX_MULTI)
pairs:
    db 0xC0, 0x30, 0x0C, 0x03
#endif
}

/// whether the point is set (not pen 0; false past the screen)
fn _get_pixel(x: word, y: byte): bool {
    if x >= _gfx_w() || y >= _GFX_H { return false }
    return _pixel_addr(x, y)[0] & _bits_of(x) != 0
}

/// the point's pen (the hires bitmap's: 1 set, 0 not; 0 past the screen)
fn _get_pen(x: word, y: byte): byte {
#if defined(_GFX_MULTI)
    if _multi() {
        if x >= _gfx_w() || y >= _GFX_H { return 0 }
        return _pixel_addr(x, y)[0] >> ((3 - (lo(x) & 3)) << 1) & 3
    }
#endif
    if _get_pixel(x, y) { return 1 }
    return 0
}

/// the line's state for _line_run: x, y, the pixel's bits (its byte at @ptr), the sides, the
/// error, the points left after this one, which way x goes and which side is the longer
var _lx: word
var _ly: byte
var _lbit: byte
var _ldx: word
var _ldy: byte
var _lerr: word
var _ln: word
var _lright: bool
var _lxmajor: bool

/// a line from (x1, y1) to (x2, y2), both ends drawn (Bresenham's: from the top end down, the
/// error starting at half the longer side; the byte and the bits followed as it goes). Past the
/// bottom it stops; its points past the right edge are not drawn
fn _draw_line(x1: word, y1: byte, x2: word, y2: byte) {
    if y1 > y2 {
        var tx = x1
        x1 = x2
        x2 = tx
        var ty = y1
        y1 = y2
        y2 = ty
    }
    if y1 >= _GFX_H { return }
    _lright = x2 >= x1
    if _lright {
        _ldx = x2 - x1
    } else {
        _ldx = x1 - x2
    }
    _ldy = y2 - y1
    _lxmajor = _ldx >= (word)_ldy
    if _lxmajor {
        _ln = _ldx
    } else {
        _ln = (word)_ldy
    }
    _lerr = _ln >> 1
    _lx = x1
    _ly = y1
    _lbit = _bits_of(x1)
    _arg = _op_arg()
    _line_run(_pixel_addr(x1, y1), _op_code())
}

/// the line's points from _lx, _ly at p, the bits @r3 put by the opcode op with _arg: a loop for
/// each longer side, its step each point, the other's when the error goes under 0 (a pixel
/// across: the bits shifted, once or (multicolor) twice; past the byte's last, the next byte's
/// first)
asm fn _line_run(p: *byte in AX, op: byte in Y) {
    sta @ptr
    stx @ptr+1
    sty putx
    sty puty
    lda _arg
    sta argx+1
    sta argy+1
    lda _lbit
    sta @r3
#if defined(_GFX_BITMAPS)
    ldx #0              ; the hires bitmap's shifts and ends, or (4) the multicolor one's
#if C64
    lda c64_current_screen_mode
#else
    lda atari_current_screen_mode
#endif
    cmp #_GFX_MULTI_MODE
    bne widths
    ldx #4
widths:
    lda shifts,x
    sta xr2
    sta yr2
    lda shifts+1,x
    sta xl2
    sta yl2
    lda shifts+2,x
    sta firstx+1
    sta firsty+1
    lda shifts+3,x
    sta lastx+1
    sta lasty+1
#endif
    ldy #0
    lda _lxmajor
    bne xloop
    jmp yloop
xloop:
#if defined(_GFX_BITMAPS)
    lda _lx             ; past the right edge: not drawn
#if C64
    cmp C64_BITMAP_W
    lda _lx+1
    sbc C64_BITMAP_W+1
#else
    cmp ATARI_BITMAP_W
    lda _lx+1
    sbc ATARI_BITMAP_W+1
#endif
    bcs xnext
#elif defined(_GFX_MULTI)
    lda _lx+1           ; past the right edge (x 160 on): not drawn
    bne xnext
    lda _lx
    cmp #160
    bcs xnext
#else
    lda _lx+1           ; past the right edge (x 320 on): not drawn
    beq xdraw
    cmp #1
    bne xnext
    lda _lx
    cmp #64
    bcs xnext
xdraw:
#endif
#if defined(_GFX_MULTI)
argx:
    lda #0
putx:
    eor (@ptr),y
    and @r3
    eor (@ptr),y
    sta (@ptr),y
#else
    lda @r3
argx:
    eor #0
putx:
    ora (@ptr),y
    sta (@ptr),y
#endif
xnext:
    lda _ln             ; the points left
    bne xcount
    lda _ln+1
    bne xhigh
    rts
xhigh:
    dec _ln+1
xcount:
    dec _ln
    lda _lright         ; x a pixel on: the bits, and the byte past its last
    beq xleft
    inc _lx
    bne xright
    inc _lx+1
xright:
    lsr @r3
#if defined(_GFX_MULTI)
xr2:
    lsr @r3
#endif
    bcc xxdone
firstx:
#if defined(_GFX_MULTI) && !defined(_GFX_HIRES)
    lda #0xC0           ; the next byte's first
#else
    lda #0x80
#endif
    sta @r3
#if defined(_GFX_CELLS)
    lda @ptr
    clc
    adc #8
    sta @ptr
    bcc xxdone
#else
    inc @ptr
    bne xxdone
#endif
    inc @ptr+1
    jmp xxdone
xleft:
    lda _lx
    bne xleft_low
    dec _lx+1
xleft_low:
    dec _lx
    asl @r3
#if defined(_GFX_MULTI)
xl2:
    asl @r3
#endif
    bcc xxdone
lastx:
#if defined(_GFX_MULTI) && !defined(_GFX_HIRES)
    lda #0x03           ; the byte before's last
#else
    lda #0x01
#endif
    sta @r3
#if defined(_GFX_CELLS)
    lda @ptr
    sec
    sbc #8
    sta @ptr
    bcs xxdone
#else
    lda @ptr
    bne xprev
    dec @ptr+1
xprev:
    dec @ptr
    jmp xxdone
#endif
    dec @ptr+1
xxdone:
    sec                 ; the error less dy; under 0, dx more and a line down
    lda _lerr
    sbc _ldy
    sta _lerr
    bcs xagain
    lda _lerr+1
    sbc #0
    sta _lerr+1
    bpl xagain
    clc
    lda _lerr
    adc _ldx
    sta _lerr
    lda _lerr+1
    adc _ldx+1
    sta _lerr+1
    inc _ly             ; a line down; past the bottom, done
    lda _ly
    cmp #_GFX_H
    bcc xson
    rts
xson:
#if defined(_GFX_CELLS)
    and #7
    beq xscell
    inc @ptr
    bne xsydone
    inc @ptr+1
    jmp xsydone
xscell:                  ; from a cell's line 7 to the next row's line 0: 313 on
    lda @ptr
    clc
    adc #57
    sta @ptr
    lda @ptr+1
    adc #1
    sta @ptr+1
#else
    lda @ptr
    clc
    adc #_GFX_COLUMNS
    sta @ptr
    bcc xsydone
    inc @ptr+1
#endif
xsydone:
xagain:
    jmp xloop
yloop:
#if defined(_GFX_BITMAPS)
    lda _lx             ; past the right edge: not drawn
#if C64
    cmp C64_BITMAP_W
    lda _lx+1
    sbc C64_BITMAP_W+1
#else
    cmp ATARI_BITMAP_W
    lda _lx+1
    sbc ATARI_BITMAP_W+1
#endif
    bcs ynext
#elif defined(_GFX_MULTI)
    lda _lx+1           ; past the right edge (x 160 on): not drawn
    bne ynext
    lda _lx
    cmp #160
    bcs ynext
#else
    lda _lx+1           ; past the right edge (x 320 on): not drawn
    beq ydraw
    cmp #1
    bne ynext
    lda _lx
    cmp #64
    bcs ynext
ydraw:
#endif
#if defined(_GFX_MULTI)
argy:
    lda #0
puty:
    eor (@ptr),y
    and @r3
    eor (@ptr),y
    sta (@ptr),y
#else
    lda @r3
argy:
    eor #0
puty:
    ora (@ptr),y
    sta (@ptr),y
#endif
ynext:
    lda _ln             ; the points left
    bne ycount
    lda _ln+1
    bne yhigh
    rts
yhigh:
    dec _ln+1
ycount:
    dec _ln
    inc _ly             ; a line down; past the bottom, done
    lda _ly
    cmp #_GFX_H
    bcc yon
    rts
yon:
#if defined(_GFX_CELLS)
    and #7
    beq ycell
    inc @ptr
    bne yydone
    inc @ptr+1
    jmp yydone
ycell:                  ; from a cell's line 7 to the next row's line 0: 313 on
    lda @ptr
    clc
    adc #57
    sta @ptr
    lda @ptr+1
    adc #1
    sta @ptr+1
#else
    lda @ptr
    clc
    adc #_GFX_COLUMNS
    sta @ptr
    bcc yydone
    inc @ptr+1
#endif
yydone:
    sec                 ; the error less dx; under 0, dy more and x a pixel on
    lda _lerr
    sbc _ldx
    sta _lerr
    lda _lerr+1
    sbc _ldx+1
    sta _lerr+1
    bpl yagain
    clc
    lda _lerr
    adc _ldy
    sta _lerr
    lda _lerr+1
    adc #0
    sta _lerr+1
    lda _lright         ; x a pixel on: the bits, and the byte past its last
    beq ysleft
    inc _lx
    bne ysright
    inc _lx+1
ysright:
    lsr @r3
#if defined(_GFX_MULTI)
yr2:
    lsr @r3
#endif
    bcc ysxdone
firsty:
#if defined(_GFX_MULTI) && !defined(_GFX_HIRES)
    lda #0xC0
#else
    lda #0x80
#endif
    sta @r3
#if defined(_GFX_CELLS)
    lda @ptr
    clc
    adc #8
    sta @ptr
    bcc ysxdone
#else
    inc @ptr
    bne ysxdone
#endif
    inc @ptr+1
    jmp ysxdone
ysleft:
    lda _lx
    bne ysleft_low
    dec _lx+1
ysleft_low:
    dec _lx
    asl @r3
#if defined(_GFX_MULTI)
yl2:
    asl @r3
#endif
    bcc ysxdone
lasty:
#if defined(_GFX_MULTI) && !defined(_GFX_HIRES)
    lda #0x03
#else
    lda #0x01
#endif
    sta @r3
#if defined(_GFX_CELLS)
    lda @ptr
    sec
    sbc #8
    sta @ptr
    bcs ysxdone
#else
    lda @ptr
    bne yprev
    dec @ptr+1
yprev:
    dec @ptr
    jmp ysxdone
#endif
    dec @ptr+1
ysxdone:
yagain:
    jmp yloop
#if defined(_GFX_BITMAPS)
shifts:                 ; the second shifts (BIT zp: none; LSR, ASL zp), the first and last bits
    db 0x24, 0x24, 0x80, 0x01, 0x46, 0x06, 0xC0, 0x03
#endif
}

/// a rectangle's outline: w x h pixels from (x, y), each pixel once; what is past the screen is
/// not drawn
fn _draw_rect(x: word, y: byte, w: word, h: byte) {
    if w == 0 || h == 0 { return }
    _fill_rect(x, y, w, 1)
    if h == 1 { return }
    var bottom: word = (word)y + (word)h - 1
    if bottom < (word)_GFX_H { _fill_rect(x, (byte)bottom, w, 1) }
    if h == 2 { return }
    _fill_rect(x, y + 1, 1, h - 2)
    if w > 1 { _fill_rect(x + w - 1, y + 1, 1, h - 2) }
}

/// the rectangle's state for _fill_run: the first byte's mask, the bytes after it, the last's
/// mask
var _fm1: byte
var _fn: byte
var _fm2: byte

/// the lines left and (made of cells) the line's y, for _line_down (the rectangles', the
/// graphics')
var _fh: byte
#if defined(_GFX_CELLS)
var _fy: byte
#endif

/// @ptr a line down (from line _fy, which goes on), _fh one less: Z set when none are left
asm fn _line_down() {
#if defined(_GFX_CELLS)
    lda _fy
    inc _fy
    and #7
    cmp #7
    beq cell
    inc @ptr
    bne more
    inc @ptr+1
    dec _fh
    rts
cell:                   ; from a cell's line 7 to the next row's line 0: 313 on
    lda @ptr
    clc
    adc #57
    sta @ptr
    lda @ptr+1
    adc #1
    sta @ptr+1
#else
    lda @ptr
    clc
    adc #_GFX_COLUMNS
    sta @ptr
    bcc more
    inc @ptr+1
#endif
more:
    dec _fh
    rts
}

/// a filled rectangle: w x h pixels from (x, y); what is past the screen is not drawn. Each line
/// its two ends' bytes with their masks, the bytes between whole
fn _fill_rect(x: word, y: byte, w: word, h: byte) {
    if x >= _gfx_w() || y >= _GFX_H || w == 0 || h == 0 { return }
    if w > _gfx_w() - x { w = _gfx_w() - x }
    if (word)h > (word)(_GFX_H - y) { h = _GFX_H - y }
    var last: word = x + w - 1
#if defined(_GFX_MULTI)
    if _multi() {
        _fm1 = _FROM2[lo(x) & 3]
        _fm2 = _UP_TO2[lo(last) & 3]
    } else {
        _fm1 = _FROM[lo(x) & 7]
        _fm2 = _UP_TO[lo(last) & 7]
    }
#else
    _fm1 = _FROM[lo(x) & 7]
    _fm2 = _UP_TO[lo(last) & 7]
#endif
    _fn = _byte_of(last) - _byte_of(x)
    if _fn == 0 {
        _fm1 &= _fm2
    }
    _fh = h
#if defined(_GFX_CELLS)
    _fy = y
#endif
    _arg = _op_arg()
    _fill_run(_pixel_addr(x, y), _op_code())
}

/// the rectangle's lines from p, each byte put by the opcode op with _arg (its whole bytes'
/// opcode, with the multicolor bitmap, the other of EOR and CMP #: the pen's bits stored, or
/// XORed). Made of cells, a line's bytes from @r0 (Y 0, 8, 16..., @r0 a page on as Y wraps);
/// else from @ptr (Y 0, 1, 2...)
asm fn _fill_run(p: *byte in AX, op: byte in Y) {
    sta @ptr
    stx @ptr+1
    sty put
#if defined(_GFX_MULTI)
    tya
    eor #0x98           ; (EOR (zp),y and CMP # swapped)
    sta putw
#else
    sty putw
#endif
    lda _arg
    sta arg+1
    sta argw+1
line:
#if defined(_GFX_CELLS)
    lda @ptr
    sta @r0
    lda @ptr+1
    sta @r0+1
#endif
    ldy #0
    lda _fm1
    jsr apply
    ldx _fn
    beq next
    dex
    beq last
whole:
#if defined(_GFX_CELLS)
    tya
    clc
    adc #8
    tay
    bcc whole_on
    inc @r0+1
whole_on:
#else
    iny
#endif
#if defined(_GFX_MULTI)
argw:
    lda #0
putw:
#if defined(_GFX_CELLS)
    eor (@r0),y
    sta (@r0),y
#else
    eor (@ptr),y
    sta (@ptr),y
#endif
#else
    lda #0xFF
argw:
    eor #0
putw:
#if defined(_GFX_CELLS)
    ora (@r0),y
    sta (@r0),y
#else
    ora (@ptr),y
    sta (@ptr),y
#endif
#endif
    dex
    bne whole
last:
#if defined(_GFX_CELLS)
    tya
    clc
    adc #8
    tay
    bcc last_on
    inc @r0+1
last_on:
#else
    iny
#endif
    lda _fm2
    jsr apply
next:
    jsr _line_down
    bne line
    rts
apply:
#if defined(_GFX_CELLS)
#if defined(_GFX_MULTI)
    sta @r2
arg:
    lda #0
put:
    eor (@r0),y
    and @r2
    eor (@r0),y
    sta (@r0),y
#else
arg:
    eor #0
put:
    ora (@r0),y
    sta (@r0),y
#endif
#else
#if defined(_GFX_MULTI)
    sta @r2
arg:
    lda #0
put:
    eor (@ptr),y
    and @r2
    eor (@ptr),y
    sta (@ptr),y
#else
arg:
    eor #0
put:
    ora (@ptr),y
    sta (@ptr),y
#endif
#endif
    rts
}

/// the circle's centre and the point of its first octant from it (_eight's)
var _ccx: word
var _ccy: byte
var _ca: byte
var _cb: byte

/// a circle's outline: its centre (cx, cy), its radius r (0: a point), each point once (a whole
/// circle with XOR). Midpoint: the eighth from the top of the right side worked out, the other
/// seven by symmetry; what is past the screen is not drawn
fn _draw_circle(cx: word, cy: byte, r: byte) {
    _ccx = cx
    _ccy = cy
    var px: byte = 0
    var py: byte = r
    var d: sword = 1 - (sword)r
    while px <= py {
        _ca = px
        _cb = py
        _eight()
        if d < 0 {
            d += ((sword)px << 1) + 3
        } else {
            d += (((sword)px - (sword)py) << 1) + 5
            py -= 1
        }
        px += 1
    }
}

/// the 8 points (cx ± a, cy ± b) and (cx ± b, cy ± a), each once (a 0: 4; a = b: 4 more, not
/// 8); those past the screen not drawn
asm fn _eight() {
    lda _ca
    bne general
    lda _cb             ; (cx, cy - b), (cx, cy + b), (cx + b, cy), (cx - b, cy)
    jsr y_minus
    bcs top_off
    lda #0
    jsr x_plus
    jsr point
top_off:
    lda _cb
    beq done
    jsr y_plus
    bcs bottom_off
    lda #0
    jsr x_plus
    jsr point
bottom_off:
    lda #0
    jsr y_plus
    lda _cb
    jsr x_plus
    jsr point
    lda _cb
    jsr x_minus
    jmp point
general:
    lda _cb             ; (cx ± a, cy - b), (cx ± a, cy + b)
    jsr y_minus
    bcs g1
    jsr a_both
g1:
    lda _cb
    jsr y_plus
    bcs g2
    jsr a_both
g2:
    lda _ca             ; a = b: the same points
    cmp _cb
    beq done
    jsr y_minus         ; (cx ± b, cy - a), (cx ± b, cy + a)
    bcs g3
    jsr b_both
g3:
    lda _ca
    jsr y_plus
    bcs done
b_both:
    lda _cb
    jsr x_plus
    jsr point
    lda _cb
    jsr x_minus
    jmp point
a_both:
    lda _ca
    jsr x_plus
    jsr point
    lda _ca
    jsr x_minus
    jmp point
done:
    rts
x_plus:                 ; @r4-@r5: cx + A
    clc
    adc _ccx
    sta @r4
    lda _ccx+1
    adc #0
    sta @r5
    rts
x_minus:                ; @r4-@r5: cx - A (under 0: past the screen)
    sta @r6
    lda _ccx
    sec
    sbc @r6
    sta @r4
    lda _ccx+1
    sbc #0
    sta @r5
    rts
y_plus:                 ; @r7: cy + A; the carry set past the bottom
    clc
    adc _ccy
    bcs y_off
    sta @r7
    cmp #_GFX_H
y_off:
    rts
y_minus:                ; @r7: cy - A; the carry set above the top
    sta @r7
    lda _ccy
    sec
    sbc @r7
    sta @r7
    lda #0
    rol a
    eor #1
    lsr a
    rts
point:
    lda @r4
    ldx @r5
    ldy @r7
    jmp _draw_pixel
}

const _OR = 0
const _XOR = 1
const _MASK = 2

/// the graphic's or the rectangle's state for _blit_run and _rect_run: its bytes a line, those
/// on the screen from its first, the shift (right) and 8 less it (left), how it is put, its
/// bytes; the bytes left of the graphic's line and on the screen's
var _bw: byte
var _bcols: byte
var _bshift: byte
var _bback: byte
var _bhow: byte
var _bdata: *byte
var _bk: byte
var _bleft: byte

/// the state of a graphic or rectangle at (x, y), w bytes by h lines, from or to `data`; false
/// when nothing of it is on the screen
fn _start(x: word, y: byte, w: byte, h: byte, data: *byte): bool {
    if x >= _gfx_w() || y >= _GFX_H || w == 0 || h == 0 { return false }
    _bw = w
    _bcols = _GFX_COLUMNS - _byte_of(x)
    _bshift = lo(x) & 7
    if _multi() { _bshift = (lo(x) & 3) << 1 }
    _bback = 8 - _bshift
    _bdata = data
    _fh = h
    if (word)h > (word)(_GFX_H - y) { _fh = _GFX_H - y }
#if defined(_GFX_CELLS)
    _fy = y
#endif
    return true
}

/// a graphic drawn: w bytes by h lines from gfx at (x, y), each shifted right by x's place in
/// its byte (its bits') into its byte and the next, put by `how` (_OR, _XOR, or _MASK: a mask's
/// byte before each)
fn _blit(how: byte, x: word, y: byte, w: byte, h: byte, gfx: *byte) {
    if !_start(x, y, w, h, gfx) { return }
    _bhow = how
    _blit_run(_pixel_addr(x, y))
}

/// the graphic's lines from p: each byte and its mask (_MASK's read, _OR's the graphic, _XOR's
/// none) shifted into @r4-@r5 and @r6-@r7 (right, or past 4 left: never more than 4 places),
/// put in its byte and the next as (byte AND NOT mask) EOR graphic, those past the right edge
/// not
asm fn _blit_run(p: *byte in AX) {
    sta @ptr
    stx @ptr+1
    lda _bdata
    sta @r0
    lda _bdata+1
    sta @r0+1
line:
    lda @ptr
    sta @r2
    lda @ptr+1
    sta @r2+1
    lda _bcols
    sta _bleft
    lda _bw
    sta _bk
byte:
    ldy #0
    lda _bhow
    cmp #2
    bne graphic
    lda (@r0),y         ; _MASK: the mask's byte first
    sta @r6
    inc @r0
    bne graphic
    inc @r0+1
graphic:
    lda (@r0),y
    sta @r4
    inc @r0
    bne got
    inc @r0+1
got:
    lda _bleft          ; past the right edge: not drawn
    bne shown
    jmp on
shown:
    lda _bhow
    cmp #2
    beq shift
    lsr a               ; _OR's mask the graphic, _XOR's none
    lda @r4
    bcc mask
    lda #0
mask:
    sta @r6
shift:
    ldx _bshift
    beq put
    cpx #5
    bcs left
    lda #0
    sta @r5
    sta @r7
    lda @r4
right:
    lsr a
    ror @r5
    dex
    bne right
    sta @r4
    ldx _bshift
    lda @r6
rightm:
    lsr a
    ror @r7
    dex
    bne rightm
    sta @r6
    jmp put
left:                   ; 8 - shift places left: the bits past the byte's into the one before
    ldx #0
    lda @r4
    stx @r4
    ldx _bback
lefts:
    asl a
    rol @r4
    dex
    bne lefts
    sta @r5
    ldx #0
    lda @r6
    stx @r6
    ldx _bback
leftm:
    asl a
    rol @r6
    dex
    bne leftm
    sta @r7
put:
    lda @r6
    eor #0xFF
    and (@r2),y
    eor @r4
    sta (@r2),y
    lda _bshift
    beq next
    lda _bleft          ; the next byte past the right edge: not drawn
    cmp #2
    bcc next
#if defined(_GFX_CELLS)
    ldy #8
#else
    iny
#endif
    lda @r7
    eor #0xFF
    and (@r2),y
    eor @r5
    sta (@r2),y
next:
    dec _bleft
on:
#if defined(_GFX_CELLS)
    lda @r2
    clc
    adc #8
    sta @r2
    bcc same
#else
    inc @r2
    bne same
#endif
    inc @r2+1
same:
    dec _bk
    beq down
    jmp byte
down:
    jsr _line_down
    beq done
    jmp line
done:
    rts
}

/// `w` bytes by `h` lines of the bitmap from pixel (x, y) (the byte that holds it) into `buf`:
/// w * h bytes (fewer where the screen ends)
fn _save_rect(x: word, y: byte, w: byte, h: byte, buf: *byte) {
    if !_start(x, y, w, h, buf) { return }
    _rect_run(_pixel_addr(x, y), false)
}

/// puts back what _save_rect kept, at the same place
fn _restore_rect(x: word, y: byte, w: byte, h: byte, buf: *byte) {
    if !_start(x, y, w, h, buf) { return }
    _rect_run(_pixel_addr(x, y), true)
}

/// the rectangle's lines from p into _bdata's bytes, or (back) from them: on each line its bytes
/// on the screen (made of cells 8 apart, read and written through (@r2,x) with x 0; else through
/// (@ptr),y as the buffer's)
asm fn _rect_run(p: *byte in AX, back: bool in Y) {
    sta @ptr
    stx @ptr+1
    sty _bhow
    lda _bdata
    sta @r0
    lda _bdata+1
    sta @r0+1
    lda _bw             ; the bytes a line: those on the screen
    cmp _bcols
    bcc line
    lda _bcols
    sta _bw
line:
#if defined(_GFX_CELLS)
    lda @ptr
    sta @r2
    lda @ptr+1
    sta @r2+1
    ldy #0
    ldx #0
    lda _bhow
    bne back
save:
    lda (@r2,x)
    sta (@r0),y
    lda @r2
    clc
    adc #8
    sta @r2
    bcc saved
    inc @r2+1
saved:
    iny
    cpy _bw
    bne save
    beq done
back:
    lda (@r0),y
    sta (@r2,x)
    lda @r2
    clc
    adc #8
    sta @r2
    bcc put
    inc @r2+1
put:
    iny
    cpy _bw
    bne back
#else
    ldy #0
    lda _bhow
    bne back
save:
    lda (@ptr),y
    sta (@r0),y
    iny
    cpy _bw
    bne save
    beq done
back:
    lda (@r0),y
    sta (@ptr),y
    iny
    cpy _bw
    bne back
#endif
done:
    tya                 ; the buffer the line's bytes on
    clc
    adc @r0
    sta @r0
    bcc down
    inc @r0+1
down:
    jsr _line_down
    bne line
    rts
}
