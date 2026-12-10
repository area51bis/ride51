; A Spectrum program in SjASMPlus. It saves itself where RIDE51 says and as
; the settings say (D-064): RIDE51_OUTPUT, RIDE51_SNA, RIDE51_TAP, or
; RIDE51_DISK (a TR-DOS or +3DOS disk: the code alone, RIDE51 makes the disk),
; RIDE51_ZX48 or RIDE51_ZX128, RIDE51_ORG.
        IFDEF RIDE51_ZX128
            DEVICE ZXSPECTRUM128
        ELSE
            DEVICE ZXSPECTRUM48
        ENDIF
        IFDEF RIDE51_ORG
            ORG RIDE51_ORG
        ELSE
            ORG 8000h
        ENDIF

main:   ld a,2                  ; the upper screen's stream
        call 1601h              ; ROM: CHAN-OPEN
        ld hl,message
.next:  ld a,(hl)
        or a
        jr z,.done
        rst 10h                 ; ROM: PRINT-A
        inc hl
        jr .next
.done:  jr .done

message db "Hello, world!", 0

        IFDEF RIDE51_SNA
            SAVESNA RIDE51_OUTPUT, main
        ENDIF
        IFDEF RIDE51_TAP
            SAVETAP RIDE51_OUTPUT, main
        ENDIF
        IFDEF RIDE51_DISK
            SAVETAP RIDE51_OUTPUT, CODE, "main", main, $ - main
        ENDIF
