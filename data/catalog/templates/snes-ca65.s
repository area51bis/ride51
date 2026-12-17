; A SNES cartridge in ca65: LoROM (32 KB, snes.cfg), "HELLO, WORLD!" on background 1 in
; mode 0 with tiles of its own.

        .p816
        .smart

INIDISP  = $2100
BGMODE   = $2105
BG1SC    = $2107
BG12NBA  = $210B
BG1HOFS  = $210D
BG1VOFS  = $210E
VMAIN    = $2115
VMADD    = $2116
VMDATAL  = $2118
VMDATAH  = $2119
CGADD    = $2121
CGDATA   = $2122
TM       = $212C
NMITIMEN = $4200

MAP      = $0400                ; the background's map in VRAM (words); its tiles at 0

; ---- The program ----
        .segment "CODE"

Reset:
        sei
        clc
        xce                     ; native mode
        rep #$10                ; 16-bit X and Y
        sep #$20                ; 8-bit A
        ldx #$1FFF
        txs
        lda #$80
        sta INIDISP             ; forced blank: VRAM open
        stz NMITIMEN            ; no NMI
        stz BGMODE              ; mode 0, 8 x 8 tiles
        lda #>MAP
        sta BG1SC               ; the map at MAP (its bits 15-10), 32 x 32
        stz BG12NBA             ; the tiles at 0
        stz BG1HOFS             ; no scroll (each written twice)
        stz BG1HOFS
        stz BG1VOFS
        stz BG1VOFS

        lda #$80                ; VRAM's address moved after the high byte
        sta VMAIN
        ldx #0                  ; the tiles
        stx VMADD
@tiles:
        lda Tiles,x
        sta VMDATAL
        lda Tiles+1,x
        sta VMDATAH
        inx
        inx
        cpx #TilesEnd - Tiles
        bne @tiles

        ldx #MAP                ; the map cleared (tile 0)
        stx VMADD
        ldx #32 * 32
@clear:
        stz VMDATAL
        stz VMDATAH
        dex
        bne @clear

        ldx #MAP + 14 * 32 + 10 ; the message at row 14, column 10
        stx VMADD
        ldx #0
@text:
        lda Message,x
        sta VMDATAL
        stz VMDATAH
        inx
        cpx #MessageEnd - Message
        bne @text

        stz CGADD               ; colors 0 and 1: black and white (BGR, 15 bits)
        stz CGDATA
        stz CGDATA
        lda #$FF
        sta CGDATA
        lda #$7F
        sta CGDATA

        lda #$01                ; background 1 on the main screen
        sta TM
        lda #$0F                ; full brightness
        sta INIDISP
Forever:
        bra Forever

Interrupt:
        rti

; ---- The data ----
        .segment "RODATA"

Message:                        ; the tiles of "HELLO, WORLD!"
        .byte 1, 2, 3, 3, 4, 5, 0, 6, 4, 7, 3, 8, 9
MessageEnd:

; The tiles of 2 bits: each row its two planes (color 1: plane 0 alone).
.macro ROWS r0, r1, r2, r3, r4, r5, r6, r7
        .byte r0, 0, r1, 0, r2, 0, r3, 0, r4, 0, r5, 0, r6, 0, r7, 0
.endmacro
Tiles:
        .res 16, 0                                                              ; 0: blank
        ROWS %01100110, %01100110, %01100110, %01111110, %01100110, %01100110, %01100110, 0 ; H
        ROWS %01111110, %01100000, %01100000, %01111100, %01100000, %01100000, %01111110, 0 ; E
        ROWS %01100000, %01100000, %01100000, %01100000, %01100000, %01100000, %01111110, 0 ; L
        ROWS %00111100, %01100110, %01100110, %01100110, %01100110, %01100110, %00111100, 0 ; O
        ROWS 0, 0, 0, 0, 0, %00011000, %00011000, %00110000                                 ; ,
        ROWS %01100011, %01100011, %01100011, %01101011, %01111111, %01110111, %01100011, 0 ; W
        ROWS %01111100, %01100110, %01100110, %01111100, %01111000, %01101100, %01100110, 0 ; R
        ROWS %01111000, %01101100, %01100110, %01100110, %01100110, %01101100, %01111000, 0 ; D
        ROWS %00011000, %00011000, %00011000, %00011000, %00011000, 0, %00011000, 0         ; !
TilesEnd:

; ---- The cartridge's header ----
        .segment "HEADER"
        .byte "RIDE51 HELLO         "   ; the title: 21 characters
        .byte $20               ; LoROM, slow ROM
        .byte $00               ; ROM alone
        .byte $05               ; 32 KB of ROM (2^5 KB)
        .byte $00               ; no RAM
        .byte $01               ; North America
        .byte $00               ; the maker
        .byte $00               ; the version
        .word $FFFF, $0000      ; the checksum's complement and the checksum (not worked out)

; ---- The vectors: the native mode's, then the emulation mode's ----
        .segment "VECTORS"
        .word 0, 0
        .word Interrupt, Interrupt, Interrupt, Interrupt, 0, Interrupt  ; COP BRK ABORT NMI - IRQ
        .word 0, 0
        .word Interrupt, 0, Interrupt, Interrupt, Reset, Interrupt      ; COP - ABORT NMI RESET IRQ
