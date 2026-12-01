; ---------------------------------------------------------------
;  sjasmplus-hello — a CPC program in SjASMPlus
;  Text in mode 1 through the firmware, the border changing each
;  frame. It saves itself where RIDE51 says and as the project's
;  settings say: RIDE51_OUTPUT, RIDE51_CDT / RIDE51_SNA,
;  RIDE51_CPC464 / RIDE51_CPC6128, RIDE51_ORG.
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

; The firmware's jumpblock (the same on the 464 and the 6128)
TXT_OUTPUT      EQU $BB5A
TXT_SET_CURSOR  EQU $BB75
TXT_SET_PEN     EQU $BB90
SCR_SET_MODE    EQU $BC0E
SCR_SET_BORDER  EQU $BC38
MC_WAIT_FLYBACK EQU $BD19

start:
        ld      a, 1
        call    SCR_SET_MODE        ; 40 columns, 4 colours; clears the screen

        ld      a, 2
        call    TXT_SET_PEN
        ld      hl, $0B0A           ; column 11, row 10
        call    TXT_SET_CURSOR
        ld      hl, message
        call    print

        ld      a, 3
        call    TXT_SET_PEN
        ld      hl, $0F0C
        call    TXT_SET_CURSOR
        ld      hl, signature
        call    print

main_loop:
        call    MC_WAIT_FLYBACK     ; sync with the frame (50 Hz)
        ld      a, (colour)
        inc     a
        cp      27                  ; the hardware's 27 colours
        jr      c, .set
        xor     a
.set:   ld      (colour), a
        ld      b, a
        ld      c, a                ; both of the border's flashing colours
        call    SCR_SET_BORDER
        jr      main_loop

; Prints the text at HL up to its 0.
print:  ld      a, (hl)
        or      a
        ret     z
        call    TXT_OUTPUT
        inc     hl
        jr      print

colour: db      0
message:
        db      "Hello from RIDE51!", 0
signature:
        db      "Amstrad CPC", 0

        IFDEF RIDE51_CDT
            SAVECDT FULL RIDE51_OUTPUT, start
        ENDIF
        IFDEF RIDE51_SNA
            SAVECPCSNA RIDE51_OUTPUT, start
        ENDIF
