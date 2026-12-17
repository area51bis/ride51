; emu/snes/snes_ipl.s - RIDE51's own IPL ROM for the SNES's APU (D-145): the 64 bytes the
; S-SMP runs from FFC0h after a reset, written for ride-snes from the boot protocol the
; programs use; snes_apu.c holds its bytes (snes_apu_ipl_own), test_z51's z51_asm assembles
; this file and compares them.
;
; The protocol, as the CPU sees it through 2140h-2143h (ports 0 to 3):
;   - ready: the APU shows AAh, BBh in ports 0 and 1;
;   - the CPU writes the address in ports 2-3, a command in port 1 (non-zero: a block of
;     data to that address; zero: run from that address) and then the kick in port 0: CCh
;     the first time, later any value 2 to 129 ahead of the last index it wrote, never 0;
;     the APU echoes the kick in port 0;
;   - a block: each byte in port 1 with its index in port 0, 0 first, one more each time;
;     the APU stores it and echoes the index in port 0; the next kick ends the block.
; As it jumps to a program: A, X and Y 0, SP EFh, the address in 00h-01h, 02h-EFh cleared.
;
; Its timing is the one programs expect: the echo 12 cycles after the index is seen, a byte
; every 25 cycles; a port is read twice before a block ends (a read as the CPU writes it may
; be wrong). The reset vector at FFFEh.

        cpu     spc700
        org     0FFC0h

reset:  mov     x,#$ef
        mov     sp,x
        mov     a,#0
clear:  mov     (x),a                   ; 01h-EFh
        dec     x
        bne     clear                   ; X 0 from here on
        mov     $f4,#$aa                ; ready
        mov     $f5,#$bb
wait:   cmp     $f4,#$cc
        bne     wait

command:
        movw    ya,$f6                  ; the address
        movw    $00,ya
        movw    ya,$f4                  ; A the kick, Y the command
        mov     $f4,a
        mov     a,y
        bne     block
        jmp     [!$0000+x]              ; run it, A, X and Y 0

block:  mov     y,$f4                   ; the first byte's index, 0
        bne     block
byte:   cmp     y,$f4
        bne     other
        mov     a,$f5
        mov     $f4,y                   ; the echo
        mov     [$00]+y,a
        inc     y
        bne     byte
        inc     $01                     ; the next page (falls into other: its port is read
                                        ; again, so either way it goes on as it should)
other:  bpl     byte                    ; behind the index: the byte is not there yet
        cmp     y,$f4
        bpl     byte
        bra     command                 ; ahead: the next kick

        db      0
        dw      reset
