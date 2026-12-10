; A Master System cartridge in SjASMPlus: a 32 KB ROM from 0000h, saved where
; RIDE51 says (RIDE51_OUTPUT). The machine starts it at 0000h; it sets the VDP
; in mode 4, gives it two colors and the tiles of its letters, writes its
; message in the name table at 3800h and turns the screen on.
        DEVICE NOSLOT64K
VDP_DATA    equ 0BEh
VDP_CONTROL equ 0BFh

        ORG 0000h
        di
        im 1
        ld sp,0DFF0h
        jp main

        ORG 0066h
        retn                    ; the pause button

main:   ld hl,registers
        ld b,registers_end-registers
        ld c,VDP_CONTROL
        otir
        ld hl,0C000h            ; CRAM 0: the colors
        call set_address
        ld a,10h                ; dark blue
        out (VDP_DATA),a
        ld a,3Fh                ; white
        out (VDP_DATA),a
        ld hl,7F00h             ; VRAM 3F00h: no sprites
        call set_address
        ld a,0D0h
        out (VDP_DATA),a
        ld hl,4000h             ; VRAM 0000h: the tiles, a font row in plane 0
        call set_address
        ld hl,font
        ld b,font_end-font
.tile:  ld a,(hl)
        out (VDP_DATA),a
        xor a
        out (VDP_DATA),a
        out (VDP_DATA),a
        out (VDP_DATA),a
        inc hl
        djnz .tile
        ld hl,7800h+(11*32+9)*2 ; the name table, row 11, column 9
        call set_address
        ld hl,message
.char:  ld a,(hl)
        cp 0FFh
        jr z,.done
        out (VDP_DATA),a        ; the tile
        xor a
        out (VDP_DATA),a        ; its attributes
        inc hl
        jr .char
.done:  ld a,0C0h               ; R1: the screen on
        out (VDP_CONTROL),a
        ld a,81h
        out (VDP_CONTROL),a
.loop:  jr .loop

; The VDP's address and code (HL: 4000h-7FFFh VRAM written, C000h-C01Fh CRAM).
set_address:
        ld a,l
        out (VDP_CONTROL),a
        ld a,h
        out (VDP_CONTROL),a
        ret

registers:
        db 04h,80h              ; R0: mode 4
        db 80h,81h              ; R1: the screen off
        db 0FFh,82h             ; R2: the name table at 3800h
        db 0FFh,85h             ; R5: the sprites' table at 3F00h
        db 0FFh,86h             ; R6: the sprites' tiles from 2000h
        db 00h,87h              ; R7: the border, color 0
        db 00h,88h,00h,89h      ; R8, R9: no scroll
        db 0FFh,8Ah             ; R10: no line interrupt
registers_end:

; The message, by its tiles below; FFh ends it.
message db 1, 2, 3, 3, 4, 5, 0, 6, 4, 7, 3, 8, 9, 0FFh

font:   db 0, 0, 0, 0, 0, 0, 0, 0                               ; 0 space
        db %01100110, %01100110, %01100110, %01111110           ; 1 H
        db %01100110, %01100110, %01100110, 0
        db %01111110, %01100000, %01100000, %01111100           ; 2 E
        db %01100000, %01100000, %01111110, 0
        db %01100000, %01100000, %01100000, %01100000           ; 3 L
        db %01100000, %01100000, %01111110, 0
        db %00111100, %01100110, %01100110, %01100110           ; 4 O
        db %01100110, %01100110, %00111100, 0
        db 0, 0, 0, 0, 0, %00011000, %00011000, %00110000      ; 5 ,
        db %01100011, %01100011, %01100011, %01101011           ; 6 W
        db %01111111, %01110111, %01100011, 0
        db %01111100, %01100110, %01100110, %01111100           ; 7 R
        db %01101100, %01100110, %01100110, 0
        db %01111000, %01101100, %01100110, %01100110           ; 8 D
        db %01100110, %01101100, %01111000, 0
        db %00011000, %00011000, %00011000, %00011000           ; 9 !
        db %00011000, 0, %00011000, 0
font_end:

        SAVEBIN RIDE51_OUTPUT, 0000h, 8000h     ; the ROM's 32 KB
