/// mode4_sprites.inc — the hardware sprites of a VDP in mode 4 (the Master System's, the Game
/// Gear's) and the sprites made of them (D-102), the same on both: the text a machine's
/// sprites.z51 includes after its mode4.inc and vdp_calls.inc, and its _set_sprite_bits (the size
/// bits of register 1, screen.z51's). x and y are the screen's: on the Game Gear its LCD's, the
/// VDP's x + _X0 and y + _Y0 (a byte: a sprite at x 250 is 6 pixels left of the LCD).

const _SPRITE_COUNT = 64
const _SPRITE_8X16 = 2

/// a y that hides its sprite (below the screen); D0h would end the list there
const _HIDDEN = 0xE0
const _END = 0xD0

/// a piece's pixels across and down on the screen (the size, magnified), and the tiles from one
/// piece to the next (8 x 16: 2)
var _sx: byte = 8
var _sy: byte = 8
var _tinc: byte = 1

/// the sprites the VDP looks at: those before _ends (the one at it ends the list); 0 at the start,
/// where every sprite is at the top (the cleared VRAM) with a blank tile
var _ends: byte

/// n sprite tiles from `first` (0-191), 32 bytes each (tiles.z51's), from `data`
fn _set_sprite_tiles(first: byte, data: *byte, n: byte) {
    _copy_to_vram(_VRAM_SPRITE_TILES + ((word)first << 5), data, (word)n << 5)
}

/// the sprites' size, 8 x 8 or 8 x 16 (_SPRITE_8X16: tile n above n + 1, n even), and whether
/// they are magnified
fn _set_sprite_size(size: byte, magnified: bool) {
    var size_bits: byte = size & _SPRITE_8X16
    _sx = 8
    _sy = 8
    _tinc = 1
    if size_bits != 0 {
        _sy = 16
        _tinc = 2
    }
    if magnified {
        size_bits |= 1
        _sx += _sx
        _sy += _sy
    }
    _set_sprite_bits(size_bits)
}

/// sprite s (0-63) shown at (x, y) with sprite tile n
fn _put_sprite_plane(s: byte, x: byte, y: byte, n: byte) {
    _reach(s)
    _write_vram(_VRAM_SPRITES + (word)s, _y(y))
#if GAME_GEAR
    x += _X0
#endif
    _write_xn(s, x, n)
}

/// sprite s moved to (x, y), its tile kept
fn _move_sprite_plane(s: byte, x: byte, y: byte) {
    _reach(s)
    _write_vram(_VRAM_SPRITES + (word)s, _y(y))
#if GAME_GEAR
    x += _X0
#endif
    _write_vram(_VRAM_SPRITES + 0x80 + ((word)s << 1), x)
}

/// sprite s's tile
fn _set_sprite_plane_tile(s: byte, n: byte) {
    _write_vram(_VRAM_SPRITES + 0x81 + ((word)s << 1), n)
}

/// sprite s hidden (_put_sprite_plane or _move_sprite_plane shows it again)
fn _hide_sprite_plane(s: byte) {
    if s < _ends { _write_vram(_VRAM_SPRITES + (word)s, _HIDDEN) }
}

/// every sprite hidden
fn _hide_all_sprite_planes() {
    _write_vram(_VRAM_SPRITES, _END)
    _ends = 0
}

/// whether two sprites' pixels met in the last frame drawn (the VDP's collision flag, as the last
/// interrupt read it)
asm fn _is_sprite_collision(): bool in A {
    ld a,(@vdp.status)
    rlca
    rlca
    rlca                ; (bit 5 in 0)
    and 1
    ret
}

/// x and the tile of sprite s, its second table's two bytes
asm fn _write_xn(s: byte in L, x: byte in E, n: byte in D) {
    call _hold_interrupts
    ld a,l
    add a,a
    add a,0x80
    out (_VDP_CONTROL),a
    ld a,0x7F             ; (_VRAM_SPRITES's high byte, to write)
    out (_VDP_CONTROL),a
    ld a,e
    out (_VDP_DATA),a
    ld a,d
    jr next
next:
    out (_VDP_DATA),a
    jp _release_interrupts
}

/// the VDP's y for the screen's y: a line above (the VDP shows a sprite a line below it); never
/// the list's end (the VDP's 209, off the screen: hidden)
fn _y(y: byte): byte {
#if GAME_GEAR
    y += _Y0
#endif
    if y == _END + 1 { return _HIDDEN }
    return y - 1
}

/// the sprites up to s in the list: those before s not yet in it hidden, the list ended after s
fn _reach(s: byte) {
    if s < _ends { return }
    for k in _ends..<s { _write_vram(_VRAM_SPRITES + (word)k, _HIDDEN) }
    _ends = s + 1
    if _ends < _SPRITE_COUNT { _write_vram(_VRAM_SPRITES + (word)_ends, _END) }
}

// ---- The sprites (D-102): images made of the planes

#ifndef SPRITES
#define SPRITES 8
#endif
const _PLANES = _SPRITE_COUNT
#define _VDP_STATUS

/// an image made of the planes' tiles (the size _set_sprite_size set: pieces of 8 x 8 or 8 x 16,
/// each pixel one of the sprites' palette's colors, 0 what is behind): `w` by `h` pieces, its
/// sprite tiles from `tile` on (by rows; 8 x 16: two a piece), their bytes at `data`, set there
/// by _load_image
struct _Image {
    w: byte
    h: byte
    tile: byte
    data: *byte
}

/// a sprite: what the program set (_gather and _planes read it by its offsets)
struct _Sprite {
    shown: bool
    image: *_Image
    x: byte
    y: byte
}
const _SIZE = sizeof(_Sprite)

var _spr: _Sprite[SPRITES]
#include "sprite_planes.inc"

/// the planes' y, and their x and tile, as _update_sprites makes them, for the VRAM at once
var _ys: byte[_SPRITE_COUNT]
var _xn: byte[_SPRITE_COUNT * 2]

/// image img's tiles into the VRAM (_set_sprite_tiles's, from its `tile` on), at the size set
/// now
fn _load_image(img: *_Image) {
    _set_sprite_tiles(img->tile, img->data, img->w * img->h * _tinc)
}

/// sprite s (0 to SPRITES - 1) is `img` (a frame of an animation is another image)
fn _set_sprite_image(s: byte, img: *_Image) {
    _spr[s].image = img
}

/// sprite s's top left corner at (x, y); its pieces past the right edge are not shown
fn _set_sprite_pos(s: byte, x: byte, y: byte) {
    _spr[s].x = x
    _spr[s].y = y
}

/// sprite s shown (its image set, and loaded, first)
fn _show_sprite(s: byte) {
    _spr[s].shown = true
}

fn _hide_sprite(s: byte) {
    _spr[s].shown = false
}

/// the sprites' planes always in their order: more than the VDP shows on a line, those after
/// are left out there (the default: they take turns, a frame each)
fn _set_sprites_no_turns() {
    _turns = false
    _first = 0
}

/// the sprites on the screen as the program left them: their planes from plane 0, sprite 0's
/// first (in front), the list ended after them; with turns, while the VDP left planes out, the
/// first sprite moves on a frame each. The planes are the sprites': _put_sprite_plane on one of
/// them lasts until the next update.
fn _update_sprites() {
    var k = _gather()
    var n = k
    if k < _SPRITE_COUNT {
        _ys[k] = _END
        n += 1
    }
    _copy_to_vram(_VRAM_SPRITES, &_ys[0], (word)n)
    _copy_to_vram(_VRAM_SPRITES + 0x80, &_xn[0], (word)k << 1)
    _ends = k
}

/// _planes's, for the row it puts (the code is in the ROM): the sprite's x and the row's y (255:
/// past the lines), the pieces a row, the rows left, the row's first tile and the tiles a row, the
/// planes left as it started, where its planes' y go
var _px: byte
var _py: byte
var _pw: byte
var _prows: byte
var _ptile: byte
var _pstep: byte
var _pbefore: byte
var _pyat: *byte

/// sprite p's planes from plane k (below _SPRITE_COUNT), those on the screen, while there are
/// planes; the plane after them (a row's pieces from its x, those past the right edge left out; a
/// row at or past the screen's lines, and those after it, left out)
asm fn _planes(p: *_Sprite in HL, k: byte in A): byte in A {
    inc hl              ; past shown
    ld b,a
    ld a,_SPRITE_COUNT
    sub b
    ld ixh,a            ; the planes left
    ld e,(hl)           ; its image
    inc hl
    ld d,(hl)
    inc hl
    ld a,(hl)
#if GAME_GEAR
    add a,_X0           ; the LCD's x, the VDP's
#endif
    ld (_px),a
    inc hl
    ld a,(hl)
#if GAME_GEAR
    add a,_Y0
#endif
    ld (_py),a
    ld a,(de)           ; w
    ld (_pw),a
    ld c,a
    inc de
    ld a,(de)           ; h
    ld (_prows),a
    inc de
    ld a,(de)           ; the first tile
    ld (_ptile),a
    ld a,(_tinc)
    ld ixl,a
    dec a
    ld a,c
    jr z,single
    add a,a             ; 8 x 16: two tiles a piece
single:
    ld (_pstep),a
    ld l,b
    ld h,0
    ld de,_ys
    add hl,de
    ld (_pyat),hl
    ld l,b
    ld h,0
    add hl,hl
    ld de,_xn
    add hl,de           ; HL: plane k's x and tile
    ld a,(_sx)
    ld e,a
row:
    ld a,(_py)
    cp 192
    jr nc,done
    ld a,ixh
    ld (_pbefore),a
    ld a,(_px)
    ld d,a
    ld a,(_ptile)
    ld c,a
    ld a,(_pw)
    ld b,a
col:
    ld (hl),d
    inc hl
    ld (hl),c
    inc hl
    dec ixh
    jr z,full
    ld a,c
    add a,ixl
    ld c,a
    ld a,d
    add a,e
    ld d,a
    jr c,ended          ; the rest past the right edge
    djnz col
ended:
    ld a,(_pbefore)
    sub ixh
    call fill
    ld a,(_pstep)
    ld b,a
    ld a,(_ptile)
    add a,b
    ld (_ptile),a
    ld a,(_sy)
    ld b,a
    ld a,(_py)
    add a,b
    jr nc,below
    ld a,255
below:
    ld (_py),a
    ld a,(_prows)
    dec a
    ld (_prows),a
    jr nz,row
done:
    ld a,_SPRITE_COUNT
    sub ixh
    ret
full:
    ld a,(_pbefore)
    call fill
    ld a,_SPRITE_COUNT
    ret
fill:                   ; A (not 0) planes' y the row's, a line above (the VDP shows a plane a
    push hl             ; line below its y)
    ld b,a
    ld a,(_py)
    dec a
    ld hl,(_pyat)
filled:
    ld (hl),a
    inc hl
    djnz filled
    ld (_pyat),hl
    pop hl
    ret
}
