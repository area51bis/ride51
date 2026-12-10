; A CPC program in SjASMPlus. It saves itself where RIDE51 says and as the
; settings say: RIDE51_OUTPUT, RIDE51_CDT (a tape RUN" loads) or RIDE51_SNA (a
; snapshot: the firmware is not set up in it, so it calls none), RIDE51_CPC464
; or RIDE51_CPC6128, RIDE51_ORG.
        IFDEF RIDE51_CPC464
            DEVICE AMSTRADCPC464
        ELSE
            DEVICE AMSTRADCPC6128
        ENDIF
        IFDEF RIDE51_ORG
            ORG RIDE51_ORG
        ELSE
            ORG 4000h
        ENDIF

main:   ld hl,message
.next:  ld a,(hl)
        or a
        jr z,.done
        call 0BB5Ah             ; firmware: TXT OUTPUT
        inc hl
        jr .next
.done:  jr .done

message db "Hello, world!", 0

        IFDEF RIDE51_CDT
            SAVECDT FULL RIDE51_OUTPUT, main
        ENDIF
        IFDEF RIDE51_SNA
            SAVECPCSNA RIDE51_OUTPUT, main
        ENDIF
