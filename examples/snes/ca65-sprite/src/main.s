; A sprite moved by pad 1's directions: the pads read by the 5A22's auto-read, a copy of OAM
; in the work RAM sent by DMA in each vertical blank (NMI).

        .p816
        .smart

INIDISP  = $2100
OBSEL    = $2101
OAMADD   = $2102
VMAIN    = $2115
VMADD    = $2116
VMDATAL  = $2118
VMDATAH  = $2119
CGADD    = $2121
CGDATA   = $2122
TM       = $212C
NMITIMEN = $4200
MDMAEN   = $420B
RDNMI    = $4210
HVBJOY   = $4212
JOY1H    = $4219                ; pad 1's B, Y, Select, Start, Up, Down, Left, Right
OAMDATA  = $2104
DMAP0    = $4300
BBAD0    = $4301
A1T0     = $4302
A1B0     = $4304
DAS0     = $4305

PAD_UP    = $08                ; in JOY1H
PAD_DOWN  = $04
PAD_LEFT  = $02
PAD_RIGHT = $01

OAM_SIZE = 544                  ; 128 sprites of 4 bytes, then 32 bytes of their high bits

        .segment "BSS"
Oam:    .res OAM_SIZE           ; sprite 0: X, Y, tile, attributes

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
        stz NMITIMEN
        stz OBSEL               ; sprites of 8 x 8, their tiles at VRAM 0

        lda #$80                ; VRAM's address moved after the high byte
        sta VMAIN
        ldx #0
        stx VMADD
@tile:                          ; sprite tile 0: 4 bits, 16 words
        lda Ball,x
        sta VMDATAL
        lda Ball+1,x
        sta VMDATAH
        inx
        inx
        cpx #BallEnd - Ball
        bne @tile

        stz CGADD               ; the backdrop: dark blue (BGR, 15 bits)
        stz CGDATA
        lda #$50
        sta CGDATA
        lda #129                ; the sprites' first palette's color 1: yellow
        sta CGADD
        lda #$FF
        sta CGDATA
        lda #$03
        sta CGDATA

        ldx #0                  ; every sprite below the screen
@hide:
        stz Oam,x               ; X 0
        lda #240
        sta Oam+1,x             ; Y
        stz Oam+2,x
        stz Oam+3,x
        inx
        inx
        inx
        inx
        cpx #512
        bne @hide
@high:                          ; X's ninth bits 0, all small
        stz Oam,x
        inx
        cpx #OAM_SIZE
        bne @high
        lda #124                ; sprite 0 in the middle
        sta Oam
        lda #108
        sta Oam+1
        lda #$30                ; priority 3, palette 0
        sta Oam+3

        lda #$10                ; sprites on the main screen
        sta TM
        lda #$0F
        sta INIDISP             ; full brightness
        lda #$81                ; NMI and the pads' auto-read
        sta NMITIMEN

Frame:
        wai                     ; until the NMI
@reading:
        lda HVBJOY              ; the auto-read done
        and #$01
        bne @reading
        lda JOY1H
        bit #PAD_UP
        beq :+
        dec Oam+1               ; Y
:       bit #PAD_DOWN
        beq :+
        inc Oam+1
:       bit #PAD_LEFT
        beq :+
        dec Oam                 ; X
:       bit #PAD_RIGHT
        beq :+
        inc Oam
:       bra Frame

; The vertical blank: OAM from its copy by DMA channel 0.
Nmi:
        rep #$30
        pha
        phx
        sep #$20
        lda RDNMI               ; acknowledged
        ldx #0
        stx OAMADD
        stz DMAP0               ; one register, written
        lda #<OAMDATA
        sta BBAD0
        ldx #Oam
        stx A1T0
        stz A1B0                ; bank 0 (the work RAM's first 8 KB)
        ldx #OAM_SIZE
        stx DAS0
        lda #$01
        sta MDMAEN
        rep #$30
        plx
        pla
        rti

Interrupt:
        rti

; ---- The data ----
        .segment "RODATA"

; A ball of 4 bits a pixel in color 1: rows of planes 0 and 1, then of planes 2 and 3.
Ball:
        .byte %00111100, 0, %01111110, 0, %11111111, 0, %11111111, 0
        .byte %11111111, 0, %11111111, 0, %01111110, 0, %00111100, 0
        .res 16, 0
BallEnd:

; ---- The cartridge's header ----
        .segment "HEADER"
        .byte "RIDE51 SPRITE        "   ; the title: 21 characters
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
        .word Interrupt, Interrupt, Interrupt, Nmi, 0, Interrupt        ; COP BRK ABORT NMI - IRQ
        .word 0, 0
        .word Interrupt, 0, Interrupt, Interrupt, Reset, Interrupt      ; COP - ABORT NMI RESET IRQ
