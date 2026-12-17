; A ColecoVision cartridge in SjASMPlus: its ROM from 8000h, saved where
; RIDE51 says (RIDE51_OUTPUT). The BIOS (or ride-sms's own boot without it) starts
; it at its header's address; it sets the TMS9918's graphics I mode (32 x 24
; characters), gives its characters two colors and the patterns of its
; letters, writes its message in the name table at 1800h and turns the screen
; on.
        DEVICE NOSLOT64K
VDP_DATA    equ 0BEh
VDP_CONTROL equ 0BFh

        ORG 8000h
        db 55h, 0AAh            ; the header: 55h AAh starts at once (AAh 55h: the title first)
        dw 0, 0, 0, 0           ; the BIOS's tables and buffers: none
        dw start                ; where the program starts
        ds 7*3, 0C9h            ; RST 08h-38h: RET
        jp nmi                  ; the VDP's interrupt

start:  di
        ld sp,7400h             ; the RAM's top (1 KB at 7000h)

main:   ld hl,registers
        ld b,registers_end-registers
        ld c,VDP_CONTROL
        otir
        ld hl,4000h             ; VRAM 0000h: the patterns
        call set_address
        ld hl,font
        ld b,font_end-font
        ld c,VDP_DATA
        otir
        ld hl,6000h             ; VRAM 2000h: the colors, 8 characters a byte
        ld bc,32
        ld a,0F4h               ; white on dark blue
        call fill
        ld hl,5B00h             ; VRAM 1B00h: no sprites
        call set_address
        ld a,0D0h
        out (VDP_DATA),a
        ld hl,5800h             ; VRAM 1800h: the name table, cleared (pattern 0)
        ld bc,32*24
        xor a
        call fill
        ld hl,5800h+11*32+9     ; row 11, column 9
        call set_address
        ld hl,message
.char:  ld a,(hl)
        cp 0FFh
        jr z,.done
        out (VDP_DATA),a        ; the character
        inc hl
        jr .char
.done:  ld a,0C0h               ; R1: the screen on (16 KB of VRAM)
        out (VDP_CONTROL),a
        ld a,81h
        out (VDP_CONTROL),a
.loop:  jr .loop

nmi:    push af
        in a,(VDP_CONTROL)      ; the status read: the VDP's interrupt goes off
        pop af
        retn

; The VDP's address (HL: 4000h-7FFFh to write VRAM 0000h-3FFFh).
set_address:
        ld a,l
        out (VDP_CONTROL),a
        ld a,h
        out (VDP_CONTROL),a
        ret

; BC bytes of A from the VRAM's address in HL.
fill:   ld d,a
        call set_address
.byte:  ld a,d
        out (VDP_DATA),a
        dec bc
        ld a,b
        or c
        jr nz,.byte
        ret

registers:
        db 00h,80h              ; R0: graphics I
        db 80h,81h              ; R1: 16 KB of VRAM, the screen off
        db 06h,82h              ; R2: the name table at 1800h
        db 80h,83h              ; R3: the colors at 2000h
        db 00h,84h              ; R4: the patterns at 0000h
        db 36h,85h              ; R5: the sprites' table at 1B00h
        db 07h,86h              ; R6: the sprites' patterns at 3800h
        db 04h,87h              ; R7: the border, dark blue
registers_end:

; The message, by its patterns below; FFh ends it.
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

rom_end:
        SAVEBIN RIDE51_OUTPUT, 8000h, rom_end-8000h     ; the ROM, as long as it is
