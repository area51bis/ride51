; An MSX cartridge in SjASMPlus: a 16 KB ROM at 4000h, saved where RIDE51 says
; (RIDE51_OUTPUT). The BIOS finds its "AB" header as the machine starts and
; calls its INIT, with the BIOS in page 0 and the cartridge in page 1.
        DEVICE NOSLOT64K
        ORG 4000h
        db "AB"
        dw main                 ; INIT
        dw 0, 0, 0              ; STATEMENT, DEVICE, TEXT
        ds 6

main:   ld hl,message
.next:  ld a,(hl)
        or a
        jr z,.done
        call 00A2h              ; BIOS: CHPUT
        inc hl
        jr .next
.done:  jr .done

message db "Hello, world!", 0

        SAVEBIN RIDE51_OUTPUT, 4000h, 4000h     ; the ROM's 16 KB
