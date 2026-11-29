; ---------------------------------------------------------------
;  sjasmplus-hello — a Spectrum program in SjASMPlus
;  Prints some text with the ROM's font and animates the border.
;  It saves itself where RIDE51 says and as the project's settings
;  say: RIDE51_OUTPUT, RIDE51_SNA / RIDE51_TAP / RIDE51_DISK,
;  RIDE51_ZX48 / RIDE51_ZX128, RIDE51_ORG.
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

        INCLUDE "screen.inc"

start:
        di
        ld      sp, $FF00
        ld      iy, $5C3A           ; IY = system variables (the ROM ISR uses it)
        im      1
        ei

        call    clear_screen

        ld      hl, message
        ld      de, $0A06           ; row 10, column 6
        call    print

        ld      hl, signature
        ld      de, $0C09
        call    print

main_loop:
        halt                        ; sync with the frame (50 Hz)
        ld      a, (color)
        inc     a
        and     7
        ld      (color), a
        out     ($FE), a            ; border color
        jr      main_loop

color:  db      0
message:
        db      "Hello from RIDE51!", 0
signature:
        db      "ZX Spectrum 48K", 0

        IFDEF RIDE51_SNA
            SAVESNA RIDE51_OUTPUT, start
        ENDIF
        IFDEF RIDE51_TAP
            SAVETAP RIDE51_OUTPUT, start
        ENDIF
        IFDEF RIDE51_DISK
            SAVETAP RIDE51_OUTPUT, CODE, "hello", start, $ - start
        ENDIF
