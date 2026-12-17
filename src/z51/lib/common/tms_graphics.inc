/// tms_graphics.inc — a TMS9918's pixels (the MSX's, the SG-1000's): the text a machine's
/// graphics.z51 includes after its _modes.inc and _VDP_DATA (its data port).

#if defined(TMS_SCREEN_2) && defined(TMS_SCREEN_5)
/// graphics and rectangles kept (SCREEN 2 and 5's): each function the mode's
#define _BLIT_MULTI
#endif

const TMS_DRAW_SET = 0
const TMS_DRAW_RESET = 1
const TMS_DRAW_XOR = 2

/// the bytes tms_save_rect keeps for each of a rectangle's: SCREEN 2's pattern and color, SCREEN
/// 5's 4 (its 8 pixels)
#if defined(TMS_SCREEN_5)
const TMS_RECT_BYTES = 4
#else
const TMS_RECT_BYTES = 2
#endif

/// the screen: x a byte, 0-255; y below screen.z51's TMS_SCREEN_H
type TmsScreenX = byte
const TMS_SCREEN_W: word = 256
/// SCREEN 2 and 3's lines of pixels
const _H = 192

var _mode: byte = TMS_DRAW_SET

/// how the next points, lines and shapes are drawn: TMS_DRAW_SET, TMS_DRAW_RESET or TMS_DRAW_XOR
fn tms_set_draw_mode(m: byte) {
    _mode = m
}

/// the draw mode now
fn tms_get_draw_mode(): byte {
    return _mode
}

#if defined(TMS_SCREEN_2)
/// each pixel's bit in its byte, from the left
const _BIT: byte[8] = [0x80, 0x40, 0x20, 0x10, 0x08, 0x04, 0x02, 0x01]
/// a byte's pixels from the nth, up to the nth
const _FROM: byte[8] = [0xFF, 0x7F, 0x3F, 0x1F, 0x0F, 0x07, 0x03, 0x01]
const _UP_TO: byte[8] = [0x80, 0xC0, 0xE0, 0xF0, 0xF8, 0xFC, 0xFE, 0xFF]

/// the VRAM address of the byte of pixel (x, y) (y 0-191): its colors are TMS_VRAM_COLORS further
asm fn tms_get_pixel_addr(x: byte in C, y: byte in B): word in HL {
    ld a,b              ; the third and the row of cells: y / 8
    rrca
    rrca
    rrca
    and 0x1F
    ld h,a
    ld a,b              ; the cell's column * 8 + its line
    and 7
    ld l,a
    ld a,c
    and 0xF8
    or l
    ld l,a
    ret
}

/// the bits `m` of the pattern byte at `a` in the draw mode, its colors as tms_set_ink and
/// tms_set_paper say; the interrupts held as tms_hold_interrupts does, their state kept on the
/// stack (the ColecoVision's NMI held by its count)
asm fn _plot(a: word in HL, m: byte in C) {
#if COLECOVISION
    call tms_hold_interrupts
#else
    ld a,i
    jp pe,on
    ld a,i
on:
    di
    push af             ; P/V: whether they were on
#endif
    call tms_set_vram_read
    in a,(_VDP_DATA)
    ld b,a
    ld a,(_mode)
    or a
    jr z,set
    dec a
    jr z,reset
    ld a,b              ; TMS_DRAW_XOR
    xor c
    jr put
set:
    ld a,b
    or c
    jr put
reset:
    ld a,c
    cpl
    and b
put:
    ld b,a
    call tms_set_vram_write
    ld a,b
    out (_VDP_DATA),a
    ld a,(tms_keep_bits)
    inc a
    jr z,done           ; (TMS_KEEP: all kept)
    ld a,h
    add a,0x20          ; TMS_VRAM_COLORS
    ld h,a
    call tms_set_vram_read
    in a,(_VDP_DATA)
    ld b,a
    ld a,(tms_keep_bits)
    and b
    ld b,a
    ld a,(tms_ink_paper)
    or b
    ld b,a
    call tms_set_vram_write
    ld a,b
    out (_VDP_DATA),a
done:
#if COLECOVISION
    jp tms_release_interrupts
#else
    pop af
    ret po
    ei
    ret
#endif
}

/// a point
#if defined(_GRAPHICS_MULTI)
asm fn _draw_pixel2(x: byte in C, y: byte in B) {
#else
asm fn tms_draw_pixel(x: byte in C, y: byte in B) {
#endif
    ld a,b
    cp 192
    ret nc
    call tms_get_pixel_addr
    ld a,c
    and 7
    ld e,a
    ld d,0
    push hl
    ld hl,_BIT
    add hl,de
    ld c,(hl)
    pop hl
    jp _plot
}

/// whether the point is set (false past the bottom)
#if defined(_GRAPHICS_MULTI)
fn _get_pixel2(x: byte, y: byte): bool {
#else
fn tms_get_pixel(x: byte, y: byte): bool {
#endif
    if y >= _H { return false }
    return tms_read_vram(tms_get_pixel_addr(x, y)) & _BIT[x & 7] != 0
}

var _ldx: byte                  // tms_draw_line: how far it goes across and down
var _ldy: byte
var _lcount: byte               // the points left after the one drawn
var _lerr: byte

/// tms_draw_line's points along x, gathered while they fall in one byte (the same line, the same 8
/// pixels): drawn together when the next one does not
var _lmask: byte
var _lpx: byte
var _lpy: byte

/// the point (x, y) into the byte waiting, or the byte drawn and the point waiting alone
asm fn _lpoint(x: byte in C, y: byte in B) {
    ld a,(_lpy)
    cp b
    jr nz,new
    ld a,(_lpx)
    xor c
    and 0xF8
    jr nz,new
add:
    ld a,c
    and 7
    ld e,a
    ld d,0
    ld hl,_BIT
    add hl,de
    ld a,(_lmask)
    or (hl)
    ld (_lmask),a
    ret
new:
    push bc
    call _lflush
    pop bc
    ld a,c
    ld (_lpx),a
    ld a,b
    ld (_lpy),a
    xor a
    ld (_lmask),a
    jr add
}

/// the points waiting drawn (none past the bottom)
asm fn _lflush() {
    ld a,(_lmask)
    or a
    ret z
    ld e,a
    xor a
    ld (_lmask),a
    ld a,(_lpy)
    cp 192
    ret nc
    ld b,a
    ld a,(_lpx)
    ld c,a
    call tms_get_pixel_addr
    ld c,e
    jp _plot
}

/// a line from (x1, y1) to (x2, y2), both ends drawn, each point once (Bresenham: from the top
/// end down, the error from half the longer side, as the CPC's)
#if defined(_GRAPHICS_MULTI)
asm fn _draw_line2(x1: byte in C, y1: byte in B, x2: byte in E, y2: byte in D) {
#else
asm fn tms_draw_line(x1: byte in C, y1: byte in B, x2: byte in E, y2: byte in D) {
#endif
    ld a,d              ; the top end first
    cp b
    jr nc,top
    ld a,c
    ld c,e
    ld e,a
    ld a,b
    ld b,d
    ld d,a
top:
    ld a,d
    sub b
    ld (_ldy),a
    ld a,e              ; across: inc c or dec c
    sub c
    ld h,0x0C
    jr nc,right
    neg
    ld h,0x0D
right:
    ld (_ldx),a
    ld l,a
    ld a,h
    ld (xstep1),a
    ld (xstep2),a
    ld a,(_ldy)
    cp l
    jr c,along_x
    jr nz,along_y
along_x:
    ld a,l              ; dx + 1 points
    ld (_lcount),a
    srl a
    ld (_lerr),a
    xor a               ; no point waiting
    ld (_lmask),a
x_loop:
    push bc
    call _lpoint
    pop bc
    ld a,(_lcount)
    or a
    jp z,_lflush
    dec a
    ld (_lcount),a
xstep1:
    inc c
    ld a,(_ldy)
    ld e,a
    ld a,(_lerr)
    sub e
    jr nc,x_same
    ld hl,_ldx
    add a,(hl)
    inc b
x_same:
    ld (_lerr),a
    jr x_loop
along_y:
    ld (_lcount),a      ; dy + 1 points
    srl a
    ld (_lerr),a
y_loop:
    push bc
#if defined(_GRAPHICS_MULTI)
    call _draw_pixel2
#else
    call tms_draw_pixel
#endif
    pop bc
    ld a,(_lcount)
    or a
    ret z
    dec a
    ld (_lcount),a
    inc b
    ld a,(_ldx)
    ld e,a
    ld a,(_lerr)
    sub e
    jr nc,y_same
    ld hl,_ldy
    add a,(hl)
xstep2:
    inc c
y_same:
    ld (_lerr),a
    jr y_loop
}

/// a line of w pixels from (x, y) to the right (w 1-255, on the screen), a byte at a time
fn _span(x: byte, y: byte, w: byte) {
    var a: word = tms_get_pixel_addr(x, y)
    var last: byte = x + w - 1
    var m: byte = _FROM[x & 7]
    if x & 0xF8 == last & 0xF8 {
        _plot(a, m & _UP_TO[last & 7])
        return
    }
    _plot(a, m)
    a += 8
    var whole: byte = (last >> 3) - (x >> 3) - 1     // the bytes all of whose pixels it takes
    if whole != 0 {
        _plot_row(a, whole)
        a += (word)whole << 3
    }
    _plot(a, _UP_TO[last & 7])
}

/// n bytes from `a` (8 apart) all drawn
asm fn _plot_row(a: word in HL, n: byte in B) {
row:
    push bc
    push hl
    ld c,0xFF
    call _plot
    pop hl
    ld bc,8
    add hl,bc
    pop bc
    djnz row
    ret
}

/// the bits m of h bytes down from `a` drawn
asm fn _plot_column(a: word in HL, h: byte in B, m: byte in C) {
column:
    push bc
    push hl
    call _plot
    pop hl
    call _down
    pop bc
    djnz column
    ret
}

/// h lines of w pixels from (x, y)
fn _spans(x: byte, y: byte, w: byte, h: byte) {
    for line in y..y + h - 1 { _span(x, line, w) }
}

/// a rectangle's outline: w x h pixels from (x, y); what is past the screen is not drawn
#if defined(_GRAPHICS_MULTI)
fn _draw_rect2(x: byte, y: byte, w: byte, h: byte) {
#else
fn tms_draw_rect(x: byte, y: byte, w: byte, h: byte) {
#endif
    if w == 0 || h == 0 { return }
    var whole: bool = x == 0 || w <= 0 - x          // its right side on the screen
    if !whole { w = 0 - x }
    if y < _H { _span(x, y, w) }
    if h == 1 { return }
    var bottom: word = (word)y + (word)h - 1
    if bottom < _H { _span(x, (byte)bottom, w) }
    if h == 2 || y >= _H - 1 { return }
    var last: byte = (byte)min(bottom - 1, _H - 1)
    tms_draw_line(x, y + 1, x, last)
    if whole && w > 1 { tms_draw_line(x + w - 1, y + 1, x + w - 1, last) }
}

/// a filled rectangle: w x h pixels from (x, y); what is past the screen is not drawn
#if defined(_GRAPHICS_MULTI)
fn _fill_rect2(x: byte, y: byte, w: byte, h: byte) {
#else
fn tms_fill_rect(x: byte, y: byte, w: byte, h: byte) {
#endif
    if w == 0 || h == 0 || y >= _H { return }
    if x != 0 && w > 0 - x { w = 0 - x }
    if h > _H - y { h = _H - y }
    if _mode == TMS_DRAW_XOR {
        _spans(x, y, w, h)
        return
    }
    // set or cleared: a byte all of whose pixels it takes is written without reading it, the
    // lines of a cell one after another (the VDP's address moves on by itself)
    var last: byte = x + w - 1
    var first_col: byte = x >> 3
    var last_col: byte = last >> 3
    var value: byte = 0
    if _mode == TMS_DRAW_SET { value = 0xFF }
    for col in first_col..last_col {
        var m: byte = 0xFF
        if col == first_col { m = _FROM[x & 7] }
        if col == last_col { m &= _UP_TO[last & 7] }
        if m == 0xFF {
            _fill_column(tms_get_pixel_addr(col << 3, y), h, value)
        } else {
            _plot_column(tms_get_pixel_addr(col << 3, y), h, m)
        }
    }
}

/// h lines from `a` down its byte column all `v`, a cell's lines at a time one after another
/// (the VDP's address moving on; 43 T-states apart: the VDP's slots in the display); their
/// colors as _plot gives them; the interrupts held for each cell
asm fn _fill_column(a: word in HL, h: byte in B, v: byte in E) {
cells:
    ld a,l              ; C: the cell's lines from here, at most those left
    and 7
    ld c,a
    ld a,8
    sub c
    cp b
    jr c,some
    ld a,b
some:
    ld c,a
    push bc
    push hl
    call tms_hold_interrupts
    call tms_set_vram_write
    ld b,c
pattern:
    ld a,e
    out (_VDP_DATA),a
    inc hl
    dec hl
    djnz pattern
    pop hl
    push hl
    ld a,h              ; the colors
    xor 0x20
    ld h,a
    ld b,c
    ld a,(tms_keep_bits)
    inc a
    jr z,colored        ; (TMS_KEEP: all kept)
    dec a
    jr nz,mixed
    call tms_set_vram_write
    ld a,(tms_ink_paper)
    ld d,a
color:
    ld a,d
    out (_VDP_DATA),a
    inc hl
    dec hl
    djnz color
    jr colored
mixed:
    push bc
    call _color_byte
    inc hl
    pop bc
    djnz mixed
colored:
    call tms_release_interrupts
    pop hl
    pop bc
    ld a,l              ; the next cell row's first line
    and 0xF8
    ld l,a
    inc h
    ld a,b
    sub c
    ld b,a
    jr nz,cells
    ret
}

/// the color byte at `a` with the colors set (tms_keep_bits kept); the interrupts already held
asm fn _color_byte(a: word in HL) {
    call tms_set_vram_read
    in a,(_VDP_DATA)
    ld b,a
    ld a,(tms_keep_bits)
    and b
    ld b,a
    ld a,(tms_ink_paper)
    or b
    ld b,a
    call tms_set_vram_write
    ld a,b
    out (_VDP_DATA),a
    ret
}

/// with XOR: drawn again at the same place, it is gone and the screen as it was
#if defined(_BLIT_MULTI)
fn _draw_xor2(x: byte, y: byte, w: byte, h: byte, gfx: *byte) {
#else
fn tms_draw_xor(x: byte, y: byte, w: byte, h: byte, gfx: *byte) {
#endif
    _blit(x, y, w, h, gfx, w, TMS_DRAW_XOR)
}

/// its 1s over the screen (OR): what was there stays
#if defined(_BLIT_MULTI)
fn _draw_or2(x: byte, y: byte, w: byte, h: byte, gfx: *byte) {
#else
fn tms_draw_or(x: byte, y: byte, w: byte, h: byte, gfx: *byte) {
#endif
    _blit(x, y, w, h, gfx, w, TMS_DRAW_SET)
}

/// a masked graphic: under its mask's 1s the screen becomes its graphic
#if defined(_BLIT_MULTI)
fn _draw_mask2(x: byte, y: byte, w: byte, h: byte, gfx: *byte) {
#else
fn tms_draw_mask(x: byte, y: byte, w: byte, h: byte, gfx: *byte) {
#endif
    _blit(x, y, w, h, gfx, w * 2, 3)
}

/// the address of the byte a line down from `a`'s: from the line in its cell (the address's low
/// 3 bits), one on, or past the cell row (F9h on)
asm fn _down(a: word in HL): word in HL {
    ld a,l
    and 7
    cp 7
    jr z,cell
    inc hl
    ret
cell:
    ld a,l
    add a,0xF9
    ld l,a
    ret nc
    inc h
    ret
}

/// _blit_line's: the graphic's bytes a line (w), the shift, how they go in; the last byte's bits
/// shifted past it
var _bw: byte
var _bshift: byte
var _bhow: byte
var _bh: byte
var _bstep: byte
var _left: byte
var _left_mask: byte

/// a graphic `w` bytes wide (`step` bytes a line) at (x, y), each byte `how` (TMS_DRAW_XOR,
/// TMS_DRAW_SET: OR; 3: masked) into the screen; the colors untouched
fn _blit(x: byte, y: byte, w: byte, h: byte, gfx: *byte, step: byte, how: byte) {
    if y >= _H || w == 0 || h == 0 { return }
    if h > _H - y { h = _H - y }
    _bw = w
    _bshift = x & 7
    _bhow = how
    var cols: byte = 32 - (x >> 3)          // the screen bytes to the right edge
    var n: byte = cols                      // those it takes: w, and one more when shifted
    if w < cols {
        n = w
        if _bshift != 0 { n++ }
    }
    _bh = h
    _bstep = step
    _blit_lines(tms_get_pixel_addr(x, y), gfx, n)
}

/// _bh lines from `a`, each n screen bytes (8 apart) with the graphic's line at `g` shifted in
/// (_bstep bytes a line)
asm fn _blit_lines(a: word in HL, g: *byte in DE, n: byte in B) {
lines:
    push hl
    push de
    push bc
    call one
    pop bc
    pop de
    pop hl
    ld a,(_bstep)
    add a,e
    ld e,a
    adc a,d
    sub e
    ld d,a
    call _down
    ld a,(_bh)
    dec a
    ld (_bh),a
    jr nz,lines
    ret
one:                    ; a line, the interrupts held for it: each byte read, its ink (and mask)
    call tms_hold_interrupts    ; put in as _bhow says, written back
    xor a
    ld (_left),a
    ld (_left_mask),a
    ld c,a              ; C: the graphic's byte
byte:
    push bc
    push hl
    ld a,c              ; past its w bytes: none (what the last one shifted out)
    ld hl,_bw
    cp (hl)
    ld hl,0             ; H the mask, L the ink
    jr nc,shift
    ld a,(_bhow)
    cp 3
    jr nz,plain
    ld a,(de)
    ld h,a
    inc de
plain:
    ld a,(de)
    ld l,a
    inc de
shift:
    ld a,(_bshift)
    or a
    jr z,merge
    ld b,a              ; ink and mask shifted right, what leaves them into C and E
    ld c,0
    push de
    ld e,0
sh:
    srl l
    rr c
    srl h
    rr e
    djnz sh
    ld a,(_left)
    or l
    ld l,a
    ld a,c
    ld (_left),a
    ld a,(_left_mask)
    or h
    ld h,a
    ld a,e
    ld (_left_mask),a
    pop de
merge:
    ex (sp),hl          ; HL the address, the ink and mask on the stack
    call tms_set_vram_read
    in a,(_VDP_DATA)
    ex (sp),hl
    ld b,a
    ld a,(_bhow)
    or a
    jr z,or_in
    cp TMS_DRAW_XOR
    jr z,xor_in
    ld a,h              ; masked: the screen's bits outside the mask, the graphic's inside
    cpl
    and b
    ld b,a
    ld a,l
    and h
    or b
    jr put
xor_in:
    ld a,b
    xor l
    jr put
or_in:
    ld a,b
    or l
put:
    pop hl
    ld b,a
    call tms_set_vram_write
    ld a,b
    out (_VDP_DATA),a
    ld bc,8
    add hl,bc
    pop bc
    inc c
    djnz byte
    jp tms_release_interrupts
}

/// `w` bytes by `h` lines of the screen from pixel (x, y) (the byte that holds it) into `buf`, to
/// be put back with tms_restore_rect: their patterns and their colors, w * h * 2 bytes (fewer where
/// the screen ends)
#if defined(_BLIT_MULTI)
fn _save_rect2(x: byte, y: byte, w: byte, h: byte, buf: *byte) {
#else
fn tms_save_rect(x: byte, y: byte, w: byte, h: byte, buf: *byte) {
#endif
    _rect(x, y, w, h, buf, false)
}

/// puts back what tms_save_rect kept, at the same place
#if defined(_BLIT_MULTI)
fn _restore_rect2(x: byte, y: byte, w: byte, h: byte, buf: *byte) {
#else
fn tms_restore_rect(x: byte, y: byte, w: byte, h: byte, buf: *byte) {
#endif
    _rect(x, y, w, h, buf, true)
}

fn _rect(x: byte, y: byte, w: byte, h: byte, buf: *byte, back: bool) {
    if y >= _H || w == 0 || h == 0 { return }
    if h > _H - y { h = _H - y }
    if w > 32 - (x >> 3) { w = 32 - (x >> 3) }
    _rback = back
    _rh = h
    _rect_lines(tms_get_pixel_addr(x, y), buf, w)
}

var _rback: bool
var _rh: byte

/// _rh lines from `a`, each w screen bytes (8 apart), each its pattern then its color, into
/// `buf` or (_rback) from it
asm fn _rect_lines(a: word in HL, buf: *byte in DE, w: byte in B) {
lines:
    push hl
    push bc
    call one
    pop bc
    pop hl
    call _down
    ld a,(_rh)
    dec a
    ld (_rh),a
    jr nz,lines
    ret
one:                    ; a line, the interrupts held for it (DE moves on)
    call tms_hold_interrupts
byte:
    push bc
    ld c,2              ; the pattern, then the color (TMS_VRAM_COLORS on)
part:
    ld a,(_rback)
    or a
    jr nz,put
    call tms_set_vram_read
    in a,(_VDP_DATA)
    ld (de),a
    jr moved
put:
    call tms_set_vram_write
    ld a,(de)
    out (_VDP_DATA),a
moved:
    inc de
    ld a,h
    xor 0x20
    ld h,a
    dec c
    jr nz,part
    ld bc,8
    add hl,bc
    pop bc
    djnz byte
    jp tms_release_interrupts
}
#endif

#if defined(TMS_SCREEN_3)
/// SCREEN 3: block (bx, by)'s byte in VRAM (bx 0-63, by 0-47): the patterns of its column of
/// cells (bx / 2) in its group of four rows (by / 8), its line by & 7; bx even in bits 7-4
inline fn _block_at(bx: byte, by: byte): word {
    return word(by >> 3, bx << 2 & 0xF8 | by & 7)
}

/// block (bx, by) in the draw mode: the ink, the paper or the ink XORed
asm fn _block(bx: byte in C, by: byte in B) {
    ld a,b
    rrca
    rrca
    rrca
    and 0x1F
    ld h,a
    ld a,c
    add a,a
    add a,a
    and 0xF8
    ld l,a
    ld a,b
    and 7
    or l
    ld l,a
    ld a,c              ; the left block: bits 7-4
    rrca
    ld c,0xF0
    jr nc,left
    ld c,0x0F
left:
    call tms_hold_interrupts
    call tms_set_vram_read
    in a,(_VDP_DATA)
    ld b,a
    ld a,(_mode)
    or a
    jr z,set
    dec a
    jr z,reset
    ld a,(tms_ink_blocks)   ; TMS_DRAW_XOR
    and c
    xor b
    jr put
set:
    ld a,(tms_ink_blocks)
    jr mix
reset:
    ld a,(tms_paper_blocks)
mix:
    xor b               ; the bits C of A, the others B's
    and c
    xor b
put:
    ld b,a
    call tms_set_vram_write
    ld a,b
    out (_VDP_DATA),a
    jp tms_release_interrupts
}

/// a point: its block (none past the bottom)
#if defined(_GRAPHICS_MULTI)
asm fn _draw_pixel3(x: byte in C, y: byte in B) {
#else
asm fn tms_draw_pixel(x: byte in C, y: byte in B) {
#endif
    ld a,b
    cp 192
    ret nc
    srl b
    srl b
    srl c
    srl c
    jp _block
}

/// whether the point's block is not the paper (false past the bottom)
#if defined(_GRAPHICS_MULTI)
fn _get_pixel3(x: byte, y: byte): bool {
#else
fn tms_get_pixel(x: byte, y: byte): bool {
#endif
    if y >= _H { return false }
    var v: byte = tms_read_vram(_block_at(x >> 2, y >> 2))
    if x & 4 == 0 { v >>= 4 }
    return (v ^ tms_paper_blocks) & 15 != 0
}

/// a line of blocks from (x1, y1)'s to (x2, y2)'s, both ends drawn, each once (Bresenham: from
/// the top end down, the error from half the longer side, as SCREEN 2's); none past the bottom.
/// Its sides and its step across in its instructions (code that writes itself), or with the code
/// in the ROM its sides in H and L and its step in _lstep
#if defined(CODE_IN_ROM)
var _lstep: byte
#endif
#if defined(_GRAPHICS_MULTI)
asm fn _draw_line3(x1: byte in C, y1: byte in B, x2: byte in E, y2: byte in D) {
#else
asm fn tms_draw_line(x1: byte in C, y1: byte in B, x2: byte in E, y2: byte in D) {
#endif
    srl c               ; the blocks
    srl c
    srl b
    srl b
    srl e
    srl e
    srl d
    srl d
    ld a,d              ; the top end first
    cp b
    jr nc,top
    ld a,c
    ld c,e
    ld e,a
    ld a,b
    ld b,d
    ld d,a
top:
    ld a,d
    sub b
#if defined(CODE_IN_ROM)
    ld h,a              ; H: down
    ld a,e              ; across: 1 or -1
    sub c
    ld e,1
    jr nc,right
    neg
    ld e,0xFF
right:
    ld l,a              ; L: across
    ld a,e
    ld (_lstep),a
#else
    ld (dy1+1),a
    ld (dy2+1),a
    ld h,a
    ld a,e              ; across: inc c or dec c
    sub c
    ld e,0x0C
    jr nc,right
    neg
    ld e,0x0D
right:
    ld l,a
    ld (dx1+1),a
    ld (dx2+1),a
    ld a,e
    ld (xstep1),a
    ld (xstep2),a
#endif
    ld a,h
    cp l
    jr z,along_x
    jr nc,along_y
along_x:
    ld d,l              ; D: the points left after the one drawn
    ld a,l
    srl a
    ld e,a              ; E: the error
x_loop:
    call point
    ld a,d
    or a
    ret z
    dec d
#if defined(CODE_IN_ROM)
    ld a,(_lstep)
    add a,c
    ld c,a
    ld a,e
    sub h
    jr nc,x_same
    add a,l
#else
xstep1:
    inc c
    ld a,e
dy1:
    sub 0
    jr nc,x_same
dx1:
    add a,0
#endif
    inc b
x_same:
    ld e,a
    jr x_loop
along_y:
    ld d,h
    ld a,h
    srl a
    ld e,a
y_loop:
    call point
    ld a,d
    or a
    ret z
    dec d
    inc b
    ld a,e
#if defined(CODE_IN_ROM)
    sub l
    jr nc,y_same
    add a,h
    ld e,a
    ld a,(_lstep)
    add a,c
    ld c,a
    ld a,e
#else
dx2:
    sub 0
    jr nc,y_same
dy2:
    add a,0
xstep2:
    inc c
#endif
y_same:
    ld e,a
    jr y_loop
point:                  ; block (C, B) but past the bottom, BC and DE kept (HL too in the ROM)
    ld a,b
    cp 48
    ret nc
    push bc
    push de
#if defined(CODE_IN_ROM)
    push hl
    call _block
    pop hl
#else
    call _block
#endif
    pop de
    pop bc
    ret
}

/// a rectangle's blocks: the outline, or (fill) all of them; what is past the screen is not
/// drawn
fn _blocks(x: byte, y: byte, w: byte, h: byte, fill: bool) {
    if w == 0 || h == 0 || y >= _H { return }
    var right: bool = x == 0 || w <= 0 - x           // its right side on the screen
    var bottom: bool = h <= _H - y
    var bx: byte = x >> 2
    var by: byte = y >> 2
    var ex: byte = 63
    if right { ex = (x + w - 1) >> 2 }
    var ey: byte = 47
    if bottom { ey = (byte)(((word)y + (word)h - 1) >> 2) }
    for row in by..ey {
        if fill || row == by || (row == ey && bottom) {
            _block_row(bx, ex, row)
        } else {
            _block(bx, row)
            if right && ex != bx { _block(ex, row) }
        }
    }
}

/// blocks bx to ex of row `by`: set or cleared, two at a time where both are taken (written
/// without reading them)
fn _block_row(bx: byte, ex: byte, by: byte) {
    if _mode == TMS_DRAW_XOR {
        for b in bx..ex { _block(b, by) }
        return
    }
    var v: byte = tms_ink_blocks
    if _mode == TMS_DRAW_RESET { v = tms_paper_blocks }
    if bx & 1 != 0 {
        _block(bx, by)
        bx++
    }
    if bx < ex {
        var n: byte = (ex - bx + 1) >> 1
        _block_pairs(_block_at(bx, by), n, v)
        bx += n << 1
    }
    if bx == ex { _block(bx, by) }
}

/// n bytes of blocks from `a` (8 apart: along a row) all v
asm fn _block_pairs(a: word in HL, n: byte in B, v: byte in E) {
    call tms_hold_interrupts
pair:
    call tms_set_vram_write
    ld a,e
    out (_VDP_DATA),a
    ld a,l
    add a,8
    ld l,a
    djnz pair
    jp tms_release_interrupts
}

/// a rectangle's outline of blocks: w x h pixels from (x, y)
#if defined(_GRAPHICS_MULTI)
fn _draw_rect3(x: byte, y: byte, w: byte, h: byte) {
#else
fn tms_draw_rect(x: byte, y: byte, w: byte, h: byte) {
#endif
    _blocks(x, y, w, h, false)
}

/// a filled rectangle of blocks: w x h pixels from (x, y)
#if defined(_GRAPHICS_MULTI)
fn _fill_rect3(x: byte, y: byte, w: byte, h: byte) {
#else
fn tms_fill_rect(x: byte, y: byte, w: byte, h: byte) {
#endif
    _blocks(x, y, w, h, true)
}
#endif

/// tms_draw_circle's points: SCREEN 2 and 5's pixels or SCREEN 3's blocks, as many across (_CW)
/// and down (_CH); with more than one mode, the pixels' (SCREEN 3's past its edges left out by
/// _block_on, SCREEN 2's past its bottom by its point)
#if defined(_GRAPHICS_MULTI)
const _CW: word = 256
#if defined(TMS_SCREEN_5)
const _CH: word = 212
#else
const _CH: word = _H
#endif

/// the mode's (_aim sets it at each circle: its jump's address, or with the code in the ROM
/// _aimed)
#if defined(CODE_IN_ROM)
var _aimed: word

asm fn _point(x: byte in C, y: byte in B) {
    ld hl,(_aimed)
    jp (hl)
}
#else
asm fn _point(x: byte in C, y: byte in B) {
#if defined(TMS_SCREEN_2)
    jp _draw_pixel2
#else
    jp _draw_pixel5
#endif
}
#endif

/// tms_draw_circle's point for the mode now
asm fn _aim() {
#if defined(TMS_SCREEN_2)
    ld hl,_draw_pixel2
#else
    ld hl,_draw_pixel5
#endif
    ld a,(tms_current_screen_mode)
#if defined(TMS_SCREEN_3)
    cp 3
    jr nz,not3
    ld hl,_block_on
not3:
#endif
#if defined(TMS_SCREEN_5)
    cp 5
    jr nz,not5
    ld hl,_draw_pixel5
not5:
#endif
#if defined(CODE_IN_ROM)
    ld (_aimed),hl
#else
    ld (_point+1),hl
#endif
    ret
}

/// a block but past SCREEN 3's edges
asm fn _block_on(bx: byte in C, by: byte in B) {
    ld a,c
    cp 64
    ret nc
    ld a,b
    cp 48
    ret nc
    jp _block
}
#elif defined(TMS_SCREEN_5)
const _CW: word = 256
const _CH: word = 212

inline fn _point(x: byte, y: byte) {
    _draw_pixel5(x, y)
}
#elif defined(TMS_SCREEN_2)
const _CW: word = 256
const _CH: word = _H

inline fn _point(x: byte, y: byte) {
    tms_draw_pixel(x, y)
}
#else
const _CW: word = 64
const _CH: word = 48

inline fn _point(x: byte, y: byte) {
    _block(x, y)
}
#endif

var _ccx: byte                  // tms_draw_circle's centre
var _ccy: byte

/// the points (cx +- dx, cy +- dy), each once, those on the screen
fn _four(dx: byte, dy: byte) {
    _two(dx, (word)_ccy + (word)dy)
    if dy != 0 && _ccy >= dy { _two(dx, (word)(_ccy - dy)) }
}

fn _two(dx: byte, y: word) {
    if y >= _CH { return }
    if (word)_ccx + (word)dx < _CW { _point(_ccx + dx, (byte)y) }
    if dx != 0 && _ccx >= dx { _point(_ccx - dx, (byte)y) }
}

/// a circle's outline: its centre (cx, cy), its radius r (0: a point), each point once (a whole
/// circle with TMS_DRAW_XOR; SCREEN 3: in blocks, the centre's block and r / 4 blocks). Midpoint:
/// the eighth from the top of the right side worked out, the other seven by symmetry; what is past
/// the screen is not drawn
fn tms_draw_circle(cx: byte, cy: byte, r: byte) {
#if defined(_GRAPHICS_MULTI)
    _aim()
    if tms_current_screen_mode == 3 {
        cx >>= 2
        cy >>= 2
        r >>= 2
    }
#elif defined(TMS_SCREEN_3)
    cx >>= 2
    cy >>= 2
    r >>= 2
#endif
    _ccx = cx
    _ccy = cy
    var x: byte = r
    var y: byte = 0
    var err: sword = 1 - (sword)r
    while y <= x {
        _four(x, y)
        if x != y { _four(y, x) }
        y++
        if err < 0 {
            err += (sword)y * 2 + 1
        } else {
            x--
            err += ((sword)y - (sword)x) * 2 + 1
        }
    }
}

#if defined(TMS_SCREEN_5) && !defined(_GRAPHICS_MULTI)
/// SCREEN 5 alone: its functions
inline fn tms_draw_pixel(x: byte, y: byte) {
    _draw_pixel5(x, y)
}

inline fn tms_get_pixel(x: byte, y: byte): bool {
    return _get_pixel5(x, y)
}

inline fn tms_draw_line(x1: byte, y1: byte, x2: byte, y2: byte) {
    _draw_line5(x1, y1, x2, y2)
}

inline fn tms_draw_rect(x: byte, y: byte, w: byte, h: byte) {
    _draw_rect5(x, y, w, h)
}

inline fn tms_fill_rect(x: byte, y: byte, w: byte, h: byte) {
    _fill_rect5(x, y, w, h)
}
#endif

#if defined(TMS_SCREEN_5) && !defined(TMS_SCREEN_2)
/// SCREEN 5's graphics (screen.z51's ink, TMS_DRAW_SET or TMS_DRAW_XOR) and rectangles kept:
/// tms_draw_xor, tms_draw_or, tms_draw_mask as SCREEN 2's (the paper under a mask's 1s its
/// graphic's 0s), tms_save_rect and tms_restore_rect with 4 bytes for each of SCREEN 2's 2
inline fn tms_draw_xor(x: byte, y: byte, w: byte, h: byte, gfx: *byte) {
    _blit5(x, y, w, h, gfx, w, TMS_DRAW_XOR)
}

inline fn tms_draw_or(x: byte, y: byte, w: byte, h: byte, gfx: *byte) {
    _blit5(x, y, w, h, gfx, w, TMS_DRAW_SET)
}

inline fn tms_draw_mask(x: byte, y: byte, w: byte, h: byte, gfx: *byte) {
    _blit5(x, y, w, h, gfx, w * 2, 3)
}

inline fn tms_save_rect(x: byte, y: byte, w: byte, h: byte, buf: *byte) {
    _rect5(x, y, w, h, buf, false)
}

inline fn tms_restore_rect(x: byte, y: byte, w: byte, h: byte, buf: *byte) {
    _rect5(x, y, w, h, buf, true)
}
#endif

#if defined(_BLIT_MULTI)
/// SCREEN 2 and 5: each the mode's (SCREEN 5's rectangles kept 4 bytes for each of SCREEN 2's 2)
fn tms_draw_xor(x: byte, y: byte, w: byte, h: byte, gfx: *byte) {
    if tms_current_screen_mode == 5 {
        _blit5(x, y, w, h, gfx, w, TMS_DRAW_XOR)
    } else {
        _draw_xor2(x, y, w, h, gfx)
    }
}

fn tms_draw_or(x: byte, y: byte, w: byte, h: byte, gfx: *byte) {
    if tms_current_screen_mode == 5 {
        _blit5(x, y, w, h, gfx, w, TMS_DRAW_SET)
    } else {
        _draw_or2(x, y, w, h, gfx)
    }
}

fn tms_draw_mask(x: byte, y: byte, w: byte, h: byte, gfx: *byte) {
    if tms_current_screen_mode == 5 {
        _blit5(x, y, w, h, gfx, w * 2, 3)
    } else {
        _draw_mask2(x, y, w, h, gfx)
    }
}

fn tms_save_rect(x: byte, y: byte, w: byte, h: byte, buf: *byte) {
    if tms_current_screen_mode == 5 {
        _rect5(x, y, w, h, buf, false)
    } else {
        _save_rect2(x, y, w, h, buf)
    }
}

fn tms_restore_rect(x: byte, y: byte, w: byte, h: byte, buf: *byte) {
    if tms_current_screen_mode == 5 {
        _rect5(x, y, w, h, buf, true)
    } else {
        _restore_rect2(x, y, w, h, buf)
    }
}
#endif

#if defined(TMS_SCREEN_5)
/// SCREEN 5: w x h pixels from (sx, sy) copied to (dx, dy) by the command engine, overlapping
/// or not; y 0-1023, the VRAM's four pages of 256 lines (page 0 shown, its lines 212-231 free,
/// the sprites' tables from 232; pages 1-3 free); what is past the right edge is not copied.
/// Whole bytes (HMMM) when sx, dx and w are even, else pixel by pixel (LMMM, slower). It runs
/// on while the program goes on (what touches the VRAM next waits for it)
fn tms_copy_rect(sx: byte, sy: word, w: word, h: word, dx: byte, dy: word) {
    if w == 0 || h == 0 { return }
    if w > 256 - (word)sx { w = 256 - (word)sx }
    if w > 256 - (word)dx { w = 256 - (word)dx }
    var arg: byte = 0
    var command: byte = 0xD0
    if (sx | dx | (byte)w) & 1 != 0 { command = 0x90 }
    if dx > sx {
        var right: byte = (byte)(w - 1)
        arg = 4
        sx += right
        dx += right
    }
    if dy > sy {
        arg |= 8
        sy += h - 1
        dy += h - 1
    }
    _move((word)sx, sy, (word)dx, dy, w, h, arg, command)
}
#endif

#if defined(_GRAPHICS_MULTI)
/// more than one of SCREEN 2, 3 and 5: each function the mode's
asm fn tms_draw_pixel(x: byte in C, y: byte in B) {
    ld a,(tms_current_screen_mode)
#if defined(TMS_SCREEN_3)
    cp 3
    jp z,_draw_pixel3
#endif
#if defined(TMS_SCREEN_5)
    cp 5
    jp z,_draw_pixel5
#endif
#if defined(TMS_SCREEN_2)
    jp _draw_pixel2
#else
    ret
#endif
}

fn tms_get_pixel(x: byte, y: byte): bool {
#if defined(TMS_SCREEN_3)
    if tms_current_screen_mode == 3 { return _get_pixel3(x, y) }
#endif
#if defined(TMS_SCREEN_5)
    if tms_current_screen_mode == 5 { return _get_pixel5(x, y) }
#endif
#if defined(TMS_SCREEN_2)
    return _get_pixel2(x, y)
#else
    return false
#endif
}

fn tms_draw_line(x1: byte, y1: byte, x2: byte, y2: byte) {
    when tms_current_screen_mode {
#if defined(TMS_SCREEN_2)
        2: _draw_line2(x1, y1, x2, y2)
#endif
#if defined(TMS_SCREEN_3)
        3: _draw_line3(x1, y1, x2, y2)
#endif
#if defined(TMS_SCREEN_5)
        5: _draw_line5(x1, y1, x2, y2)
#endif
    }
}

fn tms_draw_rect(x: byte, y: byte, w: byte, h: byte) {
    when tms_current_screen_mode {
#if defined(TMS_SCREEN_2)
        2: _draw_rect2(x, y, w, h)
#endif
#if defined(TMS_SCREEN_3)
        3: _draw_rect3(x, y, w, h)
#endif
#if defined(TMS_SCREEN_5)
        5: _draw_rect5(x, y, w, h)
#endif
    }
}

fn tms_fill_rect(x: byte, y: byte, w: byte, h: byte) {
    when tms_current_screen_mode {
#if defined(TMS_SCREEN_2)
        2: _fill_rect2(x, y, w, h)
#endif
#if defined(TMS_SCREEN_3)
        3: _fill_rect3(x, y, w, h)
#endif
#if defined(TMS_SCREEN_5)
        5: _fill_rect5(x, y, w, h)
#endif
    }
}
#endif
