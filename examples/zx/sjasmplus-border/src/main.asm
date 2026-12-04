; ---------------------------------------------------------------
;  sjasmplus-border — interrupt mode 2 and the beam, in SjASMPlus
;  IM 2: the interrupt jumps through a table at I * 256 + the
;  data bus's byte; a 257-byte table of FDh sends any byte to
;  FDFDh, whatever the bus holds. The interrupt comes as the frame
;  begins: from there the border's color is changed every 224
;  T-states, the time the beam takes for a line (the 48K), and
;  moving bands of a color a line go down the whole frame. The
;  program waits with HALT, so the interrupt always comes at the
;  same point of an instruction and the lines do not shake.
; ---------------------------------------------------------------
        IFDEF RIDE51_ZX128
            DEVICE ZXSPECTRUM128
        ELSE
            DEVICE ZXSPECTRUM48
        ENDIF
        IFDEF RIDE51_ORG
            ORG RIDE51_ORG
        ELSE
            ORG $8000
        ENDIF

LINES   EQU     304                 ; the lines changed, of the frame's 312

start:
        di
        ld      sp, $FD00
        call    clear_screen
        ld      hl, title
        ld      de, $0A04
        call    print
        ld      hl, signature
        ld      de, $0C06
        call    print
        ld      a, high vectors
        ld      i, a
        im      2
        ei
.wait:
        halt                        ; the rest is done by the interrupt
        jr      .wait

; isr: a line's color from the table each 224 T-states, the table's
; start one on each frame: the bands move down
isr:
        push    af
        push    bc
        push    de
        push    hl
        ld      hl, frame
        dec     (hl)
        ld      l, (hl)
        ld      h, high colors
        ld      de, LINES
.line:                              ; 224 T-states a line:
        ld      a, (hl)             ;  7
        out     ($FE), a            ; 11
        inc     l                   ;  4
        ld      b, 13               ;  7
.delay:
        djnz    .delay              ; 12 * 13 + 8 = 164
        ld      a, 0                ;  7
        dec     de                  ;  6
        ld      a, d                ;  4
        or      e                   ;  4
        jp      nz, .line           ; 10
        xor     a                   ; black under the last lines
        out     ($FE), a
        pop     hl
        pop     de
        pop     bc
        pop     af
        ei
        reti

        INCLUDE "screen.inc"

frame:  db      0
title:  db      "IM 2: a color a line", 0
signature:
        db      "in the border", 0

        ALIGN   256
colors:                             ; the border's color for each line
        db      1, 1, 1, 1, 1, 1, 1, 1, 5, 5, 5, 5, 5, 5, 5, 5, 4, 4, 4, 4, 4, 4, 4, 4, 6, 6, 6, 6, 6, 6, 6, 6
        db      7, 7, 7, 7, 7, 7, 7, 7, 6, 6, 6, 6, 6, 6, 6, 6, 4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5, 5, 5, 5, 5
        db      1, 1, 1, 1, 1, 1, 1, 1, 3, 3, 3, 3, 3, 3, 3, 3, 2, 2, 2, 2, 2, 2, 2, 2, 3, 3, 3, 3, 3, 3, 3, 3
        db      1, 1, 1, 1, 1, 1, 1, 1, 5, 5, 5, 5, 5, 5, 5, 5, 4, 4, 4, 4, 4, 4, 4, 4, 6, 6, 6, 6, 6, 6, 6, 6
        db      7, 7, 7, 7, 7, 7, 7, 7, 6, 6, 6, 6, 6, 6, 6, 6, 4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5, 5, 5, 5, 5
        db      1, 1, 1, 1, 1, 1, 1, 1, 3, 3, 3, 3, 3, 3, 3, 3, 2, 2, 2, 2, 2, 2, 2, 2, 3, 3, 3, 3, 3, 3, 3, 3
        db      1, 1, 1, 1, 1, 1, 1, 1, 5, 5, 5, 5, 5, 5, 5, 5, 4, 4, 4, 4, 4, 4, 4, 4, 6, 6, 6, 6, 6, 6, 6, 6
        db      7, 7, 7, 7, 7, 7, 7, 7, 6, 6, 6, 6, 6, 6, 6, 6, 4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5, 5, 5, 5, 5

        ORG     $FDFD
        jp      isr                 ; where every vector leads
        ORG     $FE00
vectors:
        ds      257, $FD            ; I = FEh: any byte on the bus reads FDFDh

        IFDEF RIDE51_SNA
            SAVESNA RIDE51_OUTPUT, start
        ENDIF
        IFDEF RIDE51_TAP
            SAVETAP RIDE51_OUTPUT, start
        ENDIF
