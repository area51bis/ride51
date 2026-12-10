/// sprite_planes.inc — the sprites (D-102) made of a VDP's sprite planes, the same on the MSX
/// and the Master System: the order their planes take, sprite 0's first or, with turns, from
/// _first on. The machine's sprites.z51 has before it _Sprite (`shown` first, _SIZE bytes),
/// _spr[SPRITES], _PLANES (the VDP's planes), the address _STATUS where the last interrupt left
/// the VDP's status (or _VDP_STATUS defined: the start-up's @vdp.status) and _planes(p in HL, k in A): the plane after
/// sprite p's, put in its list from plane k.

/// the sprite whose planes come first, the others' after it in their order (the turns: it moves
/// on while the VDP leaves planes out); whether the turns are taken
var _first: byte
var _turns: bool = true

/// the shown sprites' planes into the machine's list (_planes), from _first's on (sprite 0 after
/// the last), while there are planes; their count. _first moves on to the next sprite first when
/// the VDP left planes out on a line (bit 6 of its status, as the last interrupt read it) and the
/// turns are taken.
asm fn _gather(): byte in A {
#if defined(_VDP_STATUS)
    ld a,(@vdp.status)
#else
    ld a,(_STATUS)
#endif
    and 0x40
    jr z,order
    ld a,(_turns)
    or a
    jr z,order
    ld a,(_first)
    inc a
    cp SPRITES
    jr c,turned
    xor a
turned:
    ld (_first),a
order:
    ld a,(_first)
    ld c,a
    ld hl,_spr
    ld de,_SIZE
    or a
    jr z,from
    ld b,a
before:
    add hl,de
    djnz before
from:
    ld a,SPRITES
    sub c
    ld b,a
    xor a
    call each           ; _first to the last
    ld b,c
    inc b
    dec b
    ret z
    ld hl,_spr          ; then sprite 0 to _first
each:
    bit 0,(hl)          ; shown
    jr z,next
    cp _PLANES
    ret nc
    push bc
    push hl
    call _planes
    pop hl
    pop bc
next:
    ld de,_SIZE
    add hl,de
    djnz each
    ret
}

