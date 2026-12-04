; ---------------------------------------------------------------
;  sjasmplus-scroll — the CRTC's hardware scroll, in SjASMPlus
;  The CRTC (6845) starts the screen at registers 12 and 13: bits
;  4-5 of R12 choose the 16 KB the screen is in (11: C000h), the
;  rest is where it starts, in words (two bytes: 8 pixels in mode
;  1). The screen moves by changing them, with no byte copied: +1
;  a word to the left, +40 a line of characters up (a line is 80
;  bytes). Written at the frame's flyback, when nothing is shown.
;  The arrows change where it goes; it starts to the left. The
;  screen is 1000 words of the 1024 the start goes round in: the
;  24 left over show as a step where the screen's end meets its
;  start, as on the real machine.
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
MC_WAIT_FLYBACK EQU $BD19
KM_TEST_KEY     EQU $BB1E

CRTC_SELECT     EQU $BC
CRTC_WRITE      EQU $BD

start:
        ld      a, 1
        call    SCR_SET_MODE
        ld      bc, 0
        call    SCR_SET_BORDER
        ld      a, 0
        ld      bc, $0101           ; pen 0 dark blue
        call    SCR_SET_INK
        call    fill
.frame:
        call    MC_WAIT_FLYBACK
        call    keys
        ld      hl, (offset)
        ld      de, (step)
        add     hl, de
        ld      a, h
        and     3                   ; 1024 words: the screen's 16 KB goes round
        ld      h, a
        ld      (offset), hl
        ld      bc, CRTC_SELECT * 256 + 12
        out     (c), c
        ld      a, h
        or      %00110000           ; the screen at C000h
        ld      b, CRTC_WRITE
        out     (c), a
        ld      bc, CRTC_SELECT * 256 + 13
        out     (c), c
        ld      b, CRTC_WRITE
        out     (c), l
        jr      .frame

; keys: an arrow held sets the step
keys:
        ld      hl, steps
.key:
        ld      a, (hl)             ; the key's number; FFh ends
        cp      $FF
        ret     z
        push    hl
        call    KM_TEST_KEY
        pop     hl
        inc     hl
        jr      z, .next            ; not held
        ld      e, (hl)
        inc     hl
        ld      d, (hl)
        ld      (step), de
        ret
.next:
        inc     hl
        inc     hl
        jr      .key

; fill: 25 lines of 40 characters, each in its pen (1000: the last
; does not make the firmware scroll)
fill:
        ld      b, 25
        ld      c, 'A'
.row:
        ld      a, b
        and     3
        jr      nz, .pen
        inc     a
.pen:
        call    TXT_SET_PEN
        push    bc
        ld      hl, line
        call    print
        pop     bc
        ld      a, c                ; the row's letter on its line
        call    TXT_OUTPUT
        inc     c
        djnz    .row
        ret

; Prints the text at HL up to its 0.
print:  ld      a, (hl)
        or      a
        ret     z
        call    TXT_OUTPUT
        inc     hl
        jr      print

offset: dw      0
step:   dw      1
steps:                              ; key number, the step it sets
        db      8
        dw      1                   ; left: the screen goes left
        db      1
        dw      -1                  ; right
        db      0
        dw      40                  ; up
        db      2
        dw      -40                 ; down
        db      $FF
line:   db      "CRTC R12 and R13: a hardware scroll,   ", 0          ; 39 characters, then the row's letter: 40

        IFDEF RIDE51_CDT
            SAVECDT FULL RIDE51_OUTPUT, start
        ENDIF
        IFDEF RIDE51_SNA
            SAVECPCSNA RIDE51_OUTPUT, start
        ENDIF
