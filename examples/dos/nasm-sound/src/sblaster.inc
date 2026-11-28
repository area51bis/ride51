; ---------------------------------------------------------------
;  sblaster.inc — Sound Blaster at 220h, IRQ 5, DMA 1
;  (what BLASTER=A220 I5 D1 says; a real program would read it).
;  The DSP plays a block from memory by DMA and raises an IRQ at the
;  end. Sound: 8-bit unsigned, 128 = silence.
; ---------------------------------------------------------------
SB      equ     220h
LASER   equ     4096                ; bytes (0.37 s at 11 kHz)

sb_cmd:                             ; AL = byte for the DSP
        push    ax
        mov     dx, SB + 0Ch
.busy:  in      al, dx              ; bit 7 = still busy
        test    al, 80h
        jnz     .busy
        pop     ax
        out     dx, al
        ret

sb_detect:
        mov     dx, SB + 6          ; reset: 1, wait, 0
        mov     al, 1
        out     dx, al
        in      al, dx
        in      al, dx
        in      al, dx
        xor     al, al
        out     dx, al
        mov     cx, 1000
        mov     dx, SB + 0Eh
.wait:  in      al, dx              ; bit 7 = a byte to read
        test    al, 80h
        jnz     .read
        loop    .wait
        ret
.read:  mov     dx, SB + 0Ah
        in      al, dx
        cmp     al, 0AAh            ; the DSP answers AAh after a reset
        jne     .ret
        mov     byte [has_sb], 1
        mov     ax, 250Dh           ; IRQ 5 = INT 0Dh
        mov     dx, sb_irq
        int     21h
        in      al, 21h             ; unmask IRQ 5 in the PIC
        and     al, 0DFh
        out     21h, al
        mov     al, 0D1h            ; speaker on
        call    sb_cmd
.ret:   ret

; end of block: acknowledge to the DSP and to the PIC
sb_irq:
        push    ax
        push    dx
        mov     dx, SB + 0Eh
        in      al, dx
        mov     al, 20h
        out     20h, al
        pop     dx
        pop     ax
        iret

; a falling "laser": square wave whose period grows from 4 to 35 bytes
make_laser:
        push    ds
        pop     es
        mov     di, laser
        mov     bx, 4               ; period
        xor     dx, dx              ; position within the period
        mov     cx, LASER
.byte:  mov     al, 0D0h
        mov     si, bx
        shr     si, 1
        cmp     dx, si
        jb      .hi
        mov     al, 30h
.hi:    stosb
        inc     dx
        cmp     dx, bx
        jb      .same
        xor     dx, dx
        mov     ax, di              ; longer period every 128 bytes
        sub     ax, laser
        shr     ax, 7
        add     ax, 4
        mov     bx, ax
.same:  loop    .byte
        ret

sb_play:
        cmp     byte [has_sb], 0
        je      .ret
        mov     al, 40h             ; time constant: 256 - 1000000 / 11025
        call    sb_cmd
        mov     al, 0A5h
        call    sb_cmd
        ; DMA channel 1: memory -> card, single transfer
        mov     al, 5               ; mask channel 1 while programming it
        out     0Ah, al
        mov     al, 49h             ; single, read from memory, channel 1
        out     0Bh, al
        out     0Ch, al             ; reset the byte flip-flop
        mov     ax, ds              ; linear address = DS * 16 + offset
        mov     dx, ax
        shl     ax, 4
        shr     dx, 12
        add     ax, laser
        adc     dx, 0
        out     02h, al             ; address (the buffer must not cross
        mov     al, ah              ; a 64 KB boundary: DMA cannot)
        out     02h, al
        mov     al, dl
        out     83h, al             ; page (bits 16-23)
        mov     ax, LASER - 1
        out     03h, al             ; count - 1
        mov     al, ah
        out     03h, al
        mov     al, 1               ; unmask
        out     0Ah, al
        mov     al, 14h             ; DSP: 8-bit single-cycle DMA, length - 1
        call    sb_cmd
        mov     al, (LASER - 1) & 0FFh
        call    sb_cmd
        mov     al, (LASER - 1) >> 8
        call    sb_cmd
.ret:   ret

has_sb: db      0
laser:  times LASER db 80h
