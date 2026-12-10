; A NES cartridge in asm6f: NROM (32 KB of program, 8 KB of tiles), "HELLO, WORLD!" on the
; screen with tiles of its own.

; ---- The iNES header ----
        .db "NES", $1A
        .db 2                   ; 16 KB banks of program
        .db 1                   ; 8 KB banks of tiles
        .db $01, $00            ; mapper 0 (NROM), vertical mirroring
        .dsb 8, $00

PPUCTRL   = $2000
PPUMASK   = $2001
PPUSTATUS = $2002
PPUSCROLL = $2005
PPUADDR   = $2006
PPUDATA   = $2007

; ---- The program ----
        .base $8000

Reset:
        sei
        cld
        ldx #$FF
        txs
        inx                     ; X = 0
        stx PPUCTRL             ; no NMI
        stx PPUMASK             ; nothing shown
        bit PPUSTATUS
@vblank1:                       ; the PPU is ready after two frames
        bit PPUSTATUS
        bpl @vblank1
@vblank2:
        bit PPUSTATUS
        bpl @vblank2

        lda #$3F                ; the background's first colors
        sta PPUADDR
        lda #$00
        sta PPUADDR
        ldx #0
@palette:
        lda Palette,x
        sta PPUDATA
        inx
        cpx #4
        bne @palette

        lda #$20                ; the first name table cleared (tile 0)
        sta PPUADDR
        lda #$00
        sta PPUADDR
        ldy #4
        ldx #0
@clear:
        sta PPUDATA
        inx
        bne @clear
        dey
        bne @clear

        lda #$21                ; the message at row 14, column 10 ($2000 + 14 * 32 + 10)
        sta PPUADDR
        lda #$CA
        sta PPUADDR
        ldx #0
@text:
        lda Message,x
        sta PPUDATA
        inx
        cpx #MessageEnd - Message
        bne @text

        lda #0                  ; no scroll; the background shown
        sta PPUSCROLL
        sta PPUSCROLL
        lda #%00001010
        sta PPUMASK
Forever:
        jmp Forever

Interrupt:
        rti

Palette:
        .db $0F, $30, $30, $30  ; black, white

Message:                        ; the tiles of "HELLO, WORLD!"
        .db 1, 2, 3, 3, 4, 5, 0, 6, 4, 7, 3, 8, 9
MessageEnd:

        .org $FFFA              ; the vectors: NMI, reset, IRQ
        .dw Interrupt, Reset, Interrupt

; ---- The tiles: 8 rows of pixels (color 1), then 8 rows of the second plane (none) ----
        .base $0000
        .dsb 16, $00            ; 0: blank
        .db %01100110, %01100110, %01100110, %01111110   ; 1: H
        .db %01100110, %01100110, %01100110, %00000000
        .dsb 8, $00
        .db %01111110, %01100000, %01100000, %01111100   ; 2: E
        .db %01100000, %01100000, %01111110, %00000000
        .dsb 8, $00
        .db %01100000, %01100000, %01100000, %01100000   ; 3: L
        .db %01100000, %01100000, %01111110, %00000000
        .dsb 8, $00
        .db %00111100, %01100110, %01100110, %01100110   ; 4: O
        .db %01100110, %01100110, %00111100, %00000000
        .dsb 8, $00
        .db %00000000, %00000000, %00000000, %00000000   ; 5: ,
        .db %00000000, %00011000, %00011000, %00110000
        .dsb 8, $00
        .db %01100011, %01100011, %01100011, %01101011   ; 6: W
        .db %01111111, %01110111, %01100011, %00000000
        .dsb 8, $00
        .db %01111100, %01100110, %01100110, %01111100   ; 7: R
        .db %01111000, %01101100, %01100110, %00000000
        .dsb 8, $00
        .db %01111000, %01101100, %01100110, %01100110   ; 8: D
        .db %01100110, %01101100, %01111000, %00000000
        .dsb 8, $00
        .db %00011000, %00011000, %00011000, %00011000   ; 9: !
        .db %00011000, %00000000, %00011000, %00000000
        .dsb 8, $00
        .pad $2000, $00
