; A Game Boy program in assembly with RGBDS: its text in the background, in tiles of its own.
DEF rLCDC EQU $FF40             ; the LCD's control
DEF rLY   EQU $FF44             ; the line being drawn
DEF rBGP  EQU $FF47             ; the background's shades
DEF TEXT_AT EQU $9800 + 8 * 32 + 4   ; the map's row 8, column 4

; the text's characters are the font's tiles (0: blank)
CHARMAP " ", 0
CHARMAP "H", 1
CHARMAP "E", 2
CHARMAP "L", 3
CHARMAP "O", 4
CHARMAP "W", 5
CHARMAP "R", 6
CHARMAP "D", 7
CHARMAP "!", 8

SECTION "Header", ROM0[$100]
    nop
    jp Main
    ds $150 - @, 0              ; the header: rgbfix makes it

SECTION "Main", ROM0
Main:
.vblank:                        ; the LCD is turned off only between pictures
    ldh a, [rLY]
    cp 144
    jr c, .vblank
    xor a
    ldh [rLCDC], a
    ld hl, $8000                ; tile 0 blank
    ld b, 16
.blank:
    ld [hl+], a
    dec b
    jr nz, .blank
    ld de, Font                 ; the font from tile 1: each row in both planes
    ld b, FontEnd - Font
.font:
    ld a, [de]
    inc de
    ld [hl+], a
    ld [hl+], a
    dec b
    jr nz, .font
    ld hl, $9800                ; the map blank
    ld bc, 32 * 32
.clear:
    xor a
    ld [hl+], a
    dec bc
    ld a, b
    or c
    jr nz, .clear
    ld hl, TEXT_AT
    ld de, Text
.text:
    ld a, [de]
    inc de
    cp $FF
    jr z, .shown
    ld [hl+], a
    jr .text
.shown:
    ld a, %11100100             ; shades 3 to 0, black first
    ldh [rBGP], a
    ld a, %10010001             ; the LCD on, tiles at 8000h, the background on
    ldh [rLCDC], a
.loop:
    jr .loop

Text:
    db "HELLO WORLD!", $FF

Font:                           ; H E L O W R D !, a row a byte
    db %01100110, %01100110, %01100110, %01111110, %01100110, %01100110, %01100110, 0
    db %01111110, %01100000, %01100000, %01111100, %01100000, %01100000, %01111110, 0
    db %01100000, %01100000, %01100000, %01100000, %01100000, %01100000, %01111110, 0
    db %00111100, %01100110, %01100110, %01100110, %01100110, %01100110, %00111100, 0
    db %01100011, %01100011, %01100011, %01101011, %01111111, %01110111, %01100011, 0
    db %01111100, %01100110, %01100110, %01111100, %01101100, %01100110, %01100110, 0
    db %01111000, %01101100, %01100110, %01100110, %01100110, %01101100, %01111000, 0
    db %00011000, %00011000, %00011000, %00011000, %00011000, %00000000, %00011000, 0
FontEnd:
