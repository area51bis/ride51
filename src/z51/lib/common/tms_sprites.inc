/// tms_sprites.inc — a TMS9918's sprites (the MSX's, the SG-1000's): the text a machine's
/// sprites.z51 includes after its _modes.inc and _STATUS (or _VDP_STATUS: sprite_planes.inc's)

const TMS_SPRITE_COUNT = 32
/// the sizes
const TMS_SPRITE_8 = 0
const TMS_SPRITE_16 = 2

/// an attribute's y that hides its sprite (below the screen: 209; with SCREEN 5, 217); 208 (SCREEN
/// 5: 216) would hide the sprites after it too
#if defined(TMS_SCREEN_5)
const _HIDDEN = 0xD9
#else
const _HIDDEN = 0xD1
#endif
/// VDP register 1 as the start-up leaves it: 16 KB, the screen shown, its interrupt on (SCREEN 3:
/// and multicolor's bit; with more than one mode, the mode now's)
#if defined(_MULTI)
const _R1: byte[6] = [0xF0, 0xE0, 0xE0, 0xE8, 0xE0, 0x60]
#elif TMS_SCREEN == 3
const _R1 = 0xE8
#else
const _R1 = 0xE0
#endif

var _size: byte = TMS_SPRITE_8
/// a piece's pixels across and down on the screen (the size, magnified), and the attributes'
/// pattern numbers from one piece to the next (16 x 16: 4)
var _step: byte = 8
var _pinc: byte = 1
#if !defined(_MULTI) || !defined(TMS_SCREEN_5)
/// the first sprite whose y is still the start-up's 208 (SCREEN 5: 216; none after it is drawn;
/// with SCREEN 5 and another, screen.z51's tms_sprites_ended)
var _ends: byte = 0
#endif

/// the sprites' size, TMS_SPRITE_8 (the start's) or TMS_SPRITE_16, and whether they are magnified;
/// their patterns are set again after it changes
fn tms_set_sprite_size(size: byte, magnified: bool = false) {
    _size = size & TMS_SPRITE_16
    var r1: byte = _size
    _step = 8
    _pinc = 1
    if _size == TMS_SPRITE_16 {
        _step = 16
        _pinc = 4
    }
    if magnified {
        r1 |= 1
        _step += _step
    }
#if defined(_MULTI)
    tms_sprite_bits = r1
    tms_set_vdp_register(1, _R1[tms_current_screen_mode] | r1)
#else
    tms_set_vdp_register(1, _R1 | r1)
#endif
}

/// pattern n (0-255 at 8 x 8, 0-63 at 16 x 16) from its bytes (8 or 32) at the size set now
fn tms_set_sprite_pattern(n: byte, pattern: *byte) {
    if _size == TMS_SPRITE_16 {
        tms_copy_to_vram(TMS_VRAM_SPRITE_PATTERNS + ((word)n << 5), pattern, 32)
    } else {
        tms_copy_to_vram(TMS_VRAM_SPRITE_PATTERNS + ((word)n << 3), pattern, 8)
    }
}

/// each sprite's color byte as the VDP has it: its color, and bit 7 (EC) when it starts left of
/// the screen
var _colors: byte[TMS_SPRITE_COUNT]

/// sprite s (0-31) shown at (x, y) with pattern n in color c (1-15), as PUT SPRITE; x from -32
/// (left of the screen: the VDP draws it 32 pixels left, EC) to 255
fn tms_put_sprite_plane(s: byte, x: sword, y: byte, n: byte, c: byte) {
    var a: byte[4]
    _reach(s)
    _colors[s] = c & 15
    a[0] = y - 1                        // the VDP shows a sprite a line below its y
    a[1] = _place(s, x)
    a[2] = n
    if _size == TMS_SPRITE_16 { a[2] = n << 2 }
    a[3] = _colors[s]
    tms_copy_to_vram(_attr(s), &a[0], 4)
#if defined(TMS_SCREEN_5)
    _lines_color(s)
#endif
}

/// sprite s moved to (x, y) (x -32 to 255), its pattern and color kept
fn tms_move_sprite_plane(s: byte, x: sword, y: byte) {
    var a: byte[4]
    var ec: byte = _colors[s]
    _reach(s)
    a[0] = y - 1
    a[1] = _place(s, x)
    tms_copy_to_vram(_attr(s), &a[0], 2)
    if _colors[s] != ec { _color(s) }
}

/// sprite s's color byte to the VDP: its attribute's (SCREEN 5: its 16 lines')
fn _color(s: byte) {
#if defined(TMS_SCREEN_5) && defined(_TMS_SPRITES)
    if tms_current_screen_mode == 5 {
        _lines_color(s)
        return
    }
#endif
#if defined(TMS_SCREEN_5) && !defined(_TMS_SPRITES)
    _lines_color(s)
#else
    tms_write_vram(_attr(s) + 3, _colors[s])
#endif
}

#if defined(TMS_SCREEN_5)
/// SCREEN 5: sprite s's 16 lines' colors its color byte (in another mode, nothing: its
/// attribute's)
fn _lines_color(s: byte) {
#if defined(_TMS_SPRITES)
    if tms_current_screen_mode != 5 { return }
#endif
    tms_fill_vram(TMS_VRAM_SPRITE_COLORS + ((word)s << 4), _colors[s], 16)
}
#endif

/// the attribute's x for x, EC set in _colors[s] left of the screen (x + 32 there)
fn _place(s: byte, x: sword): byte {
    if x < 0 {
        _colors[s] |= 0x80
        return (byte)(x + 32)
    }
    _colors[s] &= 0x7F
    return (byte)x
}

/// sprite s's color (1-15)
fn tms_set_sprite_plane_color(s: byte, c: byte) {
    _colors[s] = (_colors[s] & 0x80) | (c & 15)
    _color(s)
}

/// sprite s hidden (tms_put_sprite_plane or tms_move_sprite_plane shows it again)
fn tms_hide_sprite_plane(s: byte) {
    _reach(s)
    tms_write_vram(_attr(s), _HIDDEN)
}

/// every sprite hidden
fn tms_hide_all_sprite_planes() {
    for s in 0..<TMS_SPRITE_COUNT { tms_write_vram(_attr(s), _HIDDEN) }
#if defined(_MULTI) && defined(TMS_SCREEN_5)
    tms_sprites_ended = TMS_SPRITE_COUNT
#else
    _ends = TMS_SPRITE_COUNT
#endif
}

/// sprite s's attributes in VRAM
inline fn _attr(s: byte): word {
    return TMS_VRAM_SPRITES + ((word)s << 2)
}

/// the sprites before s hidden where they still end the list (the start-up's 208; SCREEN 5's
/// 216), so that the VDP gets to s
fn _reach(s: byte) {
#if defined(_MULTI) && defined(TMS_SCREEN_5)
    if s < tms_sprites_ended { return }
    for k in tms_sprites_ended..<s { tms_write_vram(_attr(k), _HIDDEN) }
    tms_sprites_ended = s + 1
#else
    if s < _ends { return }
    for k in _ends..<s { tms_write_vram(_attr(k), _HIDDEN) }
    _ends = s + 1
#endif
}

// ---- The sprites (D-102): images made of the planes

#ifndef SPRITES
#define SPRITES 8
#endif
const _PLANES = TMS_SPRITE_COUNT

/// an image made of the planes' patterns (the size tms_set_sprite_size set: pieces of 8 x 8 or
/// 16 x 16): `w` by `h` pieces, `layers` of them laid over each other, each in its color
/// (`colors`: one plane has one color; more colors, more layers); its patterns from `pattern` on
/// (pattern numbers as tms_set_sprite_pattern's: layer by layer, each layer's pieces by rows),
/// their bytes at `data` (8 or 32 each), set there by tms_load_image
struct TmsImage {
    w: byte
    h: byte
    layers: byte
    pattern: byte
    colors: *byte
    data: *byte
}

/// a sprite: what the program set (_gather and _planes read it by its offsets)
struct _Sprite {
    shown: bool
    image: *TmsImage
    x: sword
    y: byte
}
const _SIZE = sizeof(_Sprite)

var _spr: _Sprite[SPRITES]
#include "sprite_planes.inc"

/// the planes' attributes as tms_update_sprites makes them, for the VRAM at once
var _sat: byte[TMS_SPRITE_COUNT * 4]

/// image img's patterns into the VRAM (tms_set_sprite_pattern's, from its `pattern` on), at the
/// size set now
fn tms_load_image(img: *TmsImage) {
    var d = img->data
    var bytes: word = 8
    if _size == TMS_SPRITE_16 { bytes = 32 }
    var n: byte = img->w * img->h * img->layers
    for i in 0..<n {
        tms_set_sprite_pattern(img->pattern + i, d)
        d += bytes
    }
}

/// sprite s (0 to SPRITES - 1) is `img` (a frame of an animation is another image)
fn tms_set_sprite_image(s: byte, img: *TmsImage) {
    _spr[s].image = img
}

/// sprite s's top left corner at (x, y): x from -32 (left of the screen, its right part shown)
fn tms_set_sprite_pos(s: byte, x: sword, y: byte) {
    _spr[s].x = x
    _spr[s].y = y
}

/// sprite s shown (its image set, and loaded, first)
fn tms_show_sprite(s: byte) {
    _spr[s].shown = true
}

fn tms_hide_sprite(s: byte) {
    _spr[s].shown = false
}

/// the sprites' planes always in their order: more than the VDP shows on a line, those after
/// are left out there (the default: they take turns, a frame each)
fn tms_set_sprites_no_turns() {
    _turns = false
    _first = 0
}

/// the sprites on the screen as the program left them: their planes from plane 0, sprite 0's
/// first (in front), the list ended after them; with turns, while the VDP left planes out (its
/// status, as the last interrupt read it), the first sprite moves on a frame each. The planes
/// are the sprites': tms_put_sprite_plane on one of them lasts until the next update.
fn tms_update_sprites() {
    var k = _gather()
#if defined(TMS_SCREEN_5)
#if defined(_TMS_SPRITES)
    if tms_current_screen_mode == 5 { _lines_colors(k) }
#else
    _lines_colors(k)
#endif
#endif
    var n = k
    if k < TMS_SPRITE_COUNT {
        _sat[k << 2] = _END
#if defined(_MULTI) && defined(TMS_SCREEN_5) && defined(_TMS_SPRITES)
        if tms_current_screen_mode != 5 { _sat[k << 2] = 0xD0 }
#endif
        n += 1
    }
    tms_copy_to_vram(TMS_VRAM_SPRITES, &_sat[0], (word)n << 2)
#if defined(_MULTI) && defined(TMS_SCREEN_5)
    tms_sprites_ended = k
#else
    _ends = k
#endif
}

#if defined(TMS_SCREEN_5)
/// SCREEN 5: the 16 lines' colors of the planes before k their attributes' color bytes, where
/// those changed
fn _lines_colors(k: byte) {
    for j in 0..<k {
        var c = _sat[((word)j << 2) + 3]
        if _colors[j] != c {
            _colors[j] = c
            _lines_color(j)
        }
    }
}
#endif

/// the list's end: the y that hides a plane and those after it
#if defined(TMS_SCREEN_5)
const _END = 0xD8
#else
const _END = 0xD0
#endif

/// sprite p's planes from plane k (below TMS_SPRITE_COUNT), those on the screen, while there are
/// planes; the plane after them (each piece's x at its row's x0 plus the pieces before it; a row
/// at or past the screen's lines, and those after it, left out). Its values in its instructions
/// (code that writes itself), or with the code in the ROM in these variables
#if defined(CODE_IN_ROM)
var _px: word                   // x
var _py: byte                   // y
var _pw: byte                   // the pieces across
var _ph: byte                   // the rows
var _pl: byte                   // the layers left
var _pc: *byte                  // the next layer's color
var _pyv: byte                  // the row's y (255: past the lines)
var _prc: byte                  // the rows left
var _pyy: byte                  // the row's attribute y
#endif
asm fn _planes(p: *_Sprite in HL, k: byte in A): byte in A {
    inc hl              ; past shown
    ld b,a
    ld a,TMS_SPRITE_COUNT
    sub b
    ld ixh,a            ; the planes left
    ld a,b
    add a,a
    add a,a
    ld e,a
    ld d,0
    ld c,(hl)           ; its image
    inc hl
    ld b,(hl)
    inc hl
    ld a,(hl)           ; x
#if defined(CODE_IN_ROM)
    ld (_px),a
    inc hl
    ld a,(hl)
    ld (_px+1),a
    inc hl
    ld a,(hl)           ; y
    ld (_py),a
#else
    ld (x0+1),a
    inc hl
    ld a,(hl)
    ld (x0+2),a
    inc hl
    ld a,(hl)           ; y
    ld (y0+1),a
#endif
    ld hl,_sat
    add hl,de
    ex de,hl            ; DE: plane k's attributes
    ld l,c
    ld h,b
    ld a,(hl)           ; w
#if defined(CODE_IN_ROM)
    ld (_pw),a
    inc hl
    ld a,(hl)           ; h
    ld (_ph),a
    inc hl
    ld a,(hl)           ; layers
    ld (_pl),a
    inc hl
    ld c,(hl)           ; the first pattern, as an attribute's (16 x 16: n * 4)
    ld a,(_pinc)
#else
    ld (w0+1),a
    ld (w1+1),a
    inc hl
    ld a,(hl)           ; h
    ld (h0+1),a
    inc hl
    ld a,(hl)           ; layers
    ld (lc+1),a
    inc hl
    ld c,(hl)           ; the first pattern, as an attribute's (16 x 16: n * 4)
    ld a,(_step)
    ld (sx+1),a
    ld (sy+1),a
    ld a,(_pinc)
    ld (pinc+1),a
    ld (pinc2+1),a
#endif
    cp 1
    jr z,small
    sla c
    sla c
small:
    inc hl
    ld a,(hl)           ; colors
    inc hl
    ld h,(hl)
    ld l,a
#if defined(CODE_IN_ROM)
    ld (_pc),hl
layer:
    ld hl,(_pc)
    ld a,(hl)
    inc hl
    ld (_pc),hl
    and 15
    ld ixl,a            ; the layer's color
    ld a,(_py)
    ld (_pyv),a
    ld a,(_ph)
    ld (_prc),a
row:
    ld a,(_pyv)         ; the row's y (255: past the lines)
#else
    ld (cl+1),hl
layer:
cl:
    ld hl,0
    ld a,(hl)
    inc hl
    ld (cl+1),hl
    and 15
    ld ixl,a            ; the layer's color
y0:
    ld a,0
    ld (yv+1),a
h0:
    ld a,0
    ld (rc+1),a
row:
yv:
    ld a,0              ; the row's y (255: past the lines)
#endif
#if defined(_MULTI) && defined(TMS_SCREEN_5)
    ld hl,TMS_SCREEN_H
    cp (hl)
#else
    cp TMS_SCREEN_H
#endif
    jr nc,skip
    dec a               ; the VDP shows a plane a line below its y
#if defined(CODE_IN_ROM)
    ld (_pyy),a
    ld hl,(_px)
    ld a,(_pw)
    ld b,a
#else
    ld (yright+1),a
    ld (yleft+1),a
x0:
    ld hl,0
w0:
    ld b,0
#endif
col:
    ld a,h
    or a
    jr nz,left
#if defined(CODE_IN_ROM)
    ld a,(_pyy)
#else
yright:
    ld a,0
#endif
    ld (de),a
    inc de
    ld a,l
    ld (de),a
    inc de
    ld a,c
    ld (de),a
    inc de
    ld a,ixl
    jr put
left:
    inc a
    jr nz,next          ; past the right edge, or more than 32 pixels left
    ld a,l
    cp 0xE0
    jr c,next
#if defined(CODE_IN_ROM)
    ld a,(_pyy)
#else
yleft:
    ld a,0
#endif
    ld (de),a
    inc de
    ld a,l
    add a,32            ; EC: drawn 32 pixels left
    ld (de),a
    inc de
    ld a,c
    ld (de),a
    inc de
    ld a,ixl
    or 0x80
put:
    ld (de),a
    inc de
    dec ixh
    jr z,full
next:
#if defined(CODE_IN_ROM)
    ld a,(_pinc)
    add a,c
    ld c,a
    ld a,(_step)
    add a,l
#else
    ld a,c
pinc:
    add a,0
    ld c,a
    ld a,l
sx:
    add a,0
#endif
    ld l,a
    jr nc,same
    inc h
same:
    djnz col
down:
#if defined(CODE_IN_ROM)
    ld a,(_step)
    ld b,a
    ld a,(_pyv)
    add a,b
#else
    ld a,(yv+1)
sy:
    add a,0
#endif
    jr nc,below
    ld a,255
below:
#if defined(CODE_IN_ROM)
    ld (_pyv),a
    ld hl,_prc
    dec (hl)
    jr nz,row
    ld hl,_pl
    dec (hl)
#else
    ld (yv+1),a
rc:
    ld a,0
    dec a
    ld (rc+1),a
    jr nz,row
lc:
    ld a,0
    dec a
    ld (lc+1),a
#endif
    jp nz,layer
    ld a,TMS_SPRITE_COUNT
    sub ixh
    ret
full:
    ld a,TMS_SPRITE_COUNT
    ret
skip:
#if defined(CODE_IN_ROM)
    ld a,(_pw)
    ld b,a
skipped:
    ld a,(_pinc)
    add a,c
#else
w1:
    ld b,0
skipped:
    ld a,c
pinc2:
    add a,0
#endif
    ld c,a
    djnz skipped
    jr down
}
