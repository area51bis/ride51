; ---------------------------------------------------------------
;  sjasmplus-rasters — a color a line on the CPC, in SjASMPlus
;  The Gate Array (port 7Fxxh) gives a pen its color: 00h-0Fh
;  chooses the pen (10h the border), 40h + a hardware color sets
;  it. Here pen 0, the screen's background, is given a new color
;  on each line: after the frame's VSYNC (PPI port B, F5xxh, bit
;  0) the loop takes 64 microseconds a line, the time of a line,
;  counted in NOPs (an instruction's time is rounded to 4 T-states,
;  a microsecond). The bands move up one line a frame. The text is
;  in pen 1 over them. Interrupts are off: they would shift lines.
; ---------------------------------------------------------------
        IFDEF RIDE51_CPC464
            DEVICE AMSTRADCPC464
        ELSE
            DEVICE AMSTRADCPC6128
        ENDIF
        IFDEF RIDE51_ORG
            ORG RIDE51_ORG
        ELSE
            ORG $4000
        ENDIF

TXT_OUTPUT      EQU $BB5A
TXT_SET_CURSOR  EQU $BB75
TXT_SET_PEN     EQU $BB90
SCR_SET_MODE    EQU $BC0E
SCR_SET_INK     EQU $BC32
SCR_SET_BORDER  EQU $BC38

GATE_ARRAY      EQU $7F
PPI_B           EQU $F5
LINES           EQU 250             ; from the top border to the bottom one

start:
        ld      a, 1
        call    SCR_SET_MODE
        ld      bc, 0
        call    SCR_SET_BORDER      ; black
        ld      a, 1
        ld      bc, $1A1A
        call    SCR_SET_INK         ; pen 1 bright white
        ld      a, 1
        call    TXT_SET_PEN
        ld      hl, $0C0B
        call    TXT_SET_CURSOR
        ld      hl, title
        call    print
        ld      hl, $0A0D
        call    TXT_SET_CURSOR
        ld      hl, signature
        call    print
        ld      b, 12               ; two frames: the firmware gives the
.inks:                              ; pens their inks at its interrupts
        halt
        djnz    .inks
        di                          ; the lines are counted by hand
        ld      bc, GATE_ARRAY * 256 + $00
        out     (c), c              ; pen 0 chosen, for good
.frame:
        ld      b, PPI_B
.not_vsync:                         ; the VSYNC's start: first wait out the one now
        in      a, (c)
        rra
        jr      c, .not_vsync
.vsync:
        in      a, (c)
        rra
        jr      nc, .vsync
        ld      d, 40               ; to the top of what is seen
.skip:
        ld      e, 15
.skip_wait:
        dec     e
        jr      nz, .skip_wait
        dec     d
        jr      nz, .skip
        ld      hl, frame
        inc     (hl)
        ld      l, (hl)
        ld      h, high colors
        ld      b, GATE_ARRAY
        ld      d, LINES
.line:                              ; 64 NOPs a line:
        ld      a, (hl)             ;  2
        out     (c), a              ;  4
        inc     l                   ;  1
        ld      e, 13               ;  2
.wait:
        dec     e                   ;  13 x 1
        jr      nz, .wait           ;  12 x 3 + 2: the wait 51
        dec     d                   ;  1
        jr      nz, .line           ;  3
        ld      a, $54              ; black below
        out     (c), a
        jr      .frame

; Prints the text at HL up to its 0.
print:  ld      a, (hl)
        or      a
        ret     z
        call    TXT_OUTPUT
        inc     hl
        jr      print

frame:  db      0
title:  db      "a color a line", 0
signature:
        db      "behind the text", 0

        ALIGN   256
colors:                             ; pen 0's hardware color on each line
        db      $54, $54, $54, $54, $44, $44, $44, $44, $55, $55, $55, $55, $57, $57, $57, $57
        db      $5F, $5F, $5F, $5F, $57, $57, $57, $57, $55, $55, $55, $55, $44, $44, $44, $44
        db      $54, $54, $54, $54, $5C, $5C, $5C, $5C, $4C, $4C, $4C, $4C, $4E, $4E, $4E, $4E
        db      $4A, $4A, $4A, $4A, $4E, $4E, $4E, $4E, $4C, $4C, $4C, $4C, $5C, $5C, $5C, $5C
        db      $54, $54, $54, $54, $56, $56, $56, $56, $52, $52, $52, $52, $5A, $5A, $5A, $5A
        db      $53, $53, $53, $53, $5A, $5A, $5A, $5A, $52, $52, $52, $52, $56, $56, $56, $56
        db      $54, $54, $54, $54, $44, $44, $44, $44, $55, $55, $55, $55, $57, $57, $57, $57
        db      $5F, $5F, $5F, $5F, $57, $57, $57, $57, $55, $55, $55, $55, $44, $44, $44, $44
        db      $54, $54, $54, $54, $5C, $5C, $5C, $5C, $4C, $4C, $4C, $4C, $4E, $4E, $4E, $4E
        db      $4A, $4A, $4A, $4A, $4E, $4E, $4E, $4E, $4C, $4C, $4C, $4C, $5C, $5C, $5C, $5C
        db      $54, $54, $54, $54, $56, $56, $56, $56, $52, $52, $52, $52, $5A, $5A, $5A, $5A
        db      $53, $53, $53, $53, $5A, $5A, $5A, $5A, $52, $52, $52, $52, $56, $56, $56, $56
        db      $54, $54, $54, $54, $44, $44, $44, $44, $55, $55, $55, $55, $57, $57, $57, $57
        db      $5F, $5F, $5F, $5F, $57, $57, $57, $57, $55, $55, $55, $55, $44, $44, $44, $44
        db      $54, $54, $54, $54, $5C, $5C, $5C, $5C, $4C, $4C, $4C, $4C, $4E, $4E, $4E, $4E
        db      $4A, $4A, $4A, $4A, $4E, $4E, $4E, $4E, $4C, $4C, $4C, $4C, $5C, $5C, $5C, $5C

        IFDEF RIDE51_CDT
            SAVECDT FULL RIDE51_OUTPUT, start
        ENDIF
        IFDEF RIDE51_SNA
            SAVECPCSNA RIDE51_OUTPUT, start
        ENDIF
