; The pad moves a ball: a sprite where the D-pad takes it, moved once a picture (woken by
; VBlank's interrupt). ReadPad is in pad.asm.
INCLUDE "hardware.inc"

SECTION "VBlank", ROM0[$40]
    reti                        ; it only ends the HALT

SECTION "Header", ROM0[$100]
    nop
    jp Main
    ds $150 - @, 0              ; the header: rgbfix makes it

SECTION "Position", WRAM0
wX: ds 1
wY: ds 1

SECTION "Main", ROM0
Main:
.vblank:                        ; the LCD is turned off only between pictures
    ldh a, [rLY]
    cp 144
    jr c, .vblank
    xor a
    ldh [rLCDC], a
    ld hl, _OAMRAM              ; every sprite off the screen
    ld b, 4 * 40
.hide:
    ld [hl+], a
    dec b
    jr nz, .hide
    ld hl, $8000                ; tile 0: the ball, in both planes
    ld de, Ball
    ld b, 8
.ball:
    ld a, [de]
    inc de
    ld [hl+], a
    ld [hl+], a
    dec b
    jr nz, .ball
    ld a, 8 + 76                ; the middle (a sprite's X is 8 to the right, Y 16 down)
    ld [wX], a
    ld a, 16 + 68
    ld [wY], a
    ld a, %11100100             ; shades: 3 black
    ldh [rOBP0], a
    ld a, %10000010             ; the LCD on, sprites on, no background
    ldh [rLCDC], a
    ld a, IEF_VBLANK
    ldh [rIE], a
    xor a
    ldh [rIF], a
    ei
.frame:
    halt                        ; until VBlank
    ld hl, _OAMRAM              ; sprite 0: Y, X, tile 0, attributes 0
    ld a, [wY]
    ld [hl+], a
    ld a, [wX]
    ld [hl+], a
    xor a
    ld [hl+], a
    ld [hl], a
    call ReadPad
    ld hl, wX
    bit PADB_RIGHT, a
    jr z, .left
    inc [hl]
.left:
    bit PADB_LEFT, a
    jr z, .down
    dec [hl]
.down:
    ld hl, wY
    bit PADB_DOWN, a
    jr z, .up
    inc [hl]
.up:
    bit PADB_UP, a
    jr z, .frame
    dec [hl]
    jr .frame

Ball:                           ; a row a byte
    db %00111100, %01111110, %11111111, %11111111
    db %11111111, %11111111, %01111110, %00111100
