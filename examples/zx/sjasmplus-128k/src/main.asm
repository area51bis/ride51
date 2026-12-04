; ---------------------------------------------------------------
;  sjasmplus-128k — the Spectrum 128K's memory in SjASMPlus
;  Port 7FFDh pages one of eight 16 KB banks at C000h (bits 0-2),
;  shows the screen of bank 5 or of bank 7 (bit 3) and chooses
;  the ROM (bit 4: the 48K BASIC's, with its font at 3D00h).
;   - each bank gets a byte of its own at C000h, then each one is
;     paged again and read back: eight banks, eight values;
;   - two screens: a wave is drawn in the one not shown while the
;     other one is seen, then they are swapped (bit 3) after the
;     frame's interrupt: no flicker, however long the drawing.
;  The stack is below C000h, where paging cannot take it away.
; ---------------------------------------------------------------
        DEVICE ZXSPECTRUM128
        IFDEF RIDE51_ORG
            ORG RIDE51_ORG
        ELSE
            ORG $8000
        ENDIF

PAGING  EQU     $7FFD
ROM48   EQU     %00010000           ; bit 4: the 48K BASIC's ROM
SHADOW  EQU     %00001000           ; bit 3: bank 7's screen shown
WAVE_Y  EQU     144                 ; the wave's middle line
POINTS  EQU     128                 ; a point every 2 pixels

start:
        di
        ld      sp, $BFF0           ; below C000h: paging leaves it there
        ld      iy, $5C3A           ; the ROM's interrupt uses IY
        im      1
        xor     a
        call    page                ; bank 0, bank 5's screen, the 48K ROM
        ei
        xor     a
        out     ($FE), a            ; a black border
        call    clear_screen
        ld      hl, title
        ld      de, $0000
        call    print
        call    banks
        call    copy_screen         ; the text on bank 7's screen too
.frame:
        halt                        ; the frame begins: swap the screens
        ld      a, (shown)
        xor     SHADOW
        ld      (shown), a
        ld      b, 7                ; bank 7 paged in, for drawing in it
        call    page_bank
        ld      a, (t)
        add     a, 3
        ld      (t), a
        call    wave                ; in the screen not shown
        jr      .frame

; page: A = the bank at C000h; the ROM and the screen shown kept
page_bank:
        ld      a, b
page:
        and     7
        ld      b, a
        ld      a, (shown)
        or      ROM48
        or      b
        ld      bc, PAGING
        out     (c), a
        ret

; banks: a byte of its own in each bank, then each read back and printed
banks:
        ld      b, 0
.write:
        push    bc
        call    page_bank
        pop     bc
        ld      a, b
        add     a, $A0              ; bank n holds A0h + n
        ld      ($C000), a
        inc     b
        ld      a, b
        cp      8
        jr      nz, .write
        ld      b, 0
.read:
        push    bc
        call    page_bank
        pop     bc
        ld      a, b                ; "bank n: A0h + n" on row 2 + n
        add     a, '0'
        ld      (bank_text + 5), a
        ld      a, ($C000)
        call    hex
        ld      (bank_text + 8), hl
        push    bc
        ld      a, b
        add     a, 2
        ld      d, a
        ld      e, 0
        ld      hl, bank_text
        call    print
        pop     bc
        inc     b
        ld      a, b
        cp      8
        jr      nz, .read
        ret

; hex: A as two characters in L (high digit) and H
hex:
        push    af
        rrca
        rrca
        rrca
        rrca
        call    .digit
        ld      l, a
        pop     af
.digit_h:
        call    .digit
        ld      h, a
        ret
.digit:
        and     15
        add     a, '0'
        cp      '9' + 1
        ret     c
        add     a, 7
        ret

; copy_screen: bank 5's screen (4000h) into bank 7's (C000h)
copy_screen:
        ld      b, 7
        call    page_bank
        ld      hl, $4000
        ld      de, $C000
        ld      bc, 6912
        ldir
        ret

; wave: in the screen not shown (bank 7's at C000h when bank 5's
; is shown, else bank 5's at 4000h), the wave drawn before is
; rubbed out byte by byte, and the new one drawn and kept
wave:
        ld      a, (shown)          ; IX: the addresses kept for this screen
        and     SHADOW
        ld      ix, old5
        ld      c, $00              ; C: added to H (80h: C000h's screen)
        jr      nz, .old
        ld      ix, old7
        ld      c, $80
.old:
        push    ix
        ld      b, POINTS
.erase:
        ld      l, (ix + 0)
        ld      h, (ix + 1)
        ld      (hl), 0
        inc     ix
        inc     ix
        djnz    .erase
        pop     ix
        ld      e, 0                ; E: x
.point:
        ld      a, (t)              ; y = WAVE_Y + sine(x + t)
        add     a, e
        ld      l, a
        ld      h, high sine
        ld      a, (hl)
        add     a, WAVE_Y
        ld      d, a
        call    address             ; HL: the byte of (E, D), A its bit
        ld      b, a
        ld      a, h
        or      c                   ; the screen drawn in
        ld      h, a
        ld      a, b
        or      (hl)
        ld      (hl), a
        ld      (ix + 0), l
        ld      (ix + 1), h
        inc     ix
        inc     ix
        inc     e
        inc     e
        jr      nz, .point
        ret

; address: the byte of pixel (E, D) in bank 5's screen in HL, its
; bit in A: 010T TLLL RRRC CCCC
address:
        ld      a, d
        and     %00000111
        or      %01000000
        ld      h, a
        ld      a, d
        rra
        rra
        rra
        and     %00011000
        or      h
        ld      h, a
        ld      a, d
        rla
        rla
        and     %11100000
        ld      l, a
        ld      a, e
        rrca
        rrca
        rrca
        and     %00011111
        or      l
        ld      l, a
        ld      a, e
        and     7
        ld      b, a
        ld      a, $80
        ret     z
.bit:
        rrca
        djnz    .bit
        ret

        INCLUDE "screen.inc"

shown:  db      0                   ; SHADOW when bank 7's screen is shown
t:      db      0
title:  db      "128K: eight banks, two screens", 0
bank_text:
        db      "bank 0: 00", 0

        ALIGN   256
sine:                               ; 40 x sin, a turn in 256
        db      0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 13, 14
        db      15, 16, 17, 18, 19, 20, 21, 21, 22, 23, 24, 25, 25, 26, 27, 28
        db      28, 29, 30, 30, 31, 32, 32, 33, 33, 34, 34, 35, 35, 36, 36, 37
        db      37, 37, 38, 38, 38, 39, 39, 39, 39, 39, 40, 40, 40, 40, 40, 40
        db      40, 40, 40, 40, 40, 40, 40, 39, 39, 39, 39, 39, 38, 38, 38, 37
        db      37, 37, 36, 36, 35, 35, 34, 34, 33, 33, 32, 32, 31, 30, 30, 29
        db      28, 28, 27, 26, 25, 25, 24, 23, 22, 21, 21, 20, 19, 18, 17, 16
        db      15, 14, 13, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1
        db      0, 255, 254, 253, 252, 251, 250, 249, 248, 247, 246, 245, 244, 243, 243, 242
        db      241, 240, 239, 238, 237, 236, 235, 235, 234, 233, 232, 231, 231, 230, 229, 228
        db      228, 227, 226, 226, 225, 224, 224, 223, 223, 222, 222, 221, 221, 220, 220, 219
        db      219, 219, 218, 218, 218, 217, 217, 217, 217, 217, 216, 216, 216, 216, 216, 216
        db      216, 216, 216, 216, 216, 216, 216, 217, 217, 217, 217, 217, 218, 218, 218, 219
        db      219, 219, 220, 220, 221, 221, 222, 222, 223, 223, 224, 224, 225, 226, 226, 227
        db      228, 228, 229, 230, 231, 231, 232, 233, 234, 235, 235, 236, 237, 238, 239, 240
        db      241, 242, 243, 243, 244, 245, 246, 247, 248, 249, 250, 251, 252, 253, 254, 255
old5:   ds      POINTS * 2, $00     ; the wave drawn in bank 5's screen
old7:   ds      POINTS * 2, $00     ; and in bank 7's (its addresses as 4000h's + 8000h)

        IFDEF RIDE51_SNA
            SAVESNA RIDE51_OUTPUT, start
        ENDIF
        IFDEF RIDE51_TAP
            SAVETAP RIDE51_OUTPUT, start
        ENDIF
