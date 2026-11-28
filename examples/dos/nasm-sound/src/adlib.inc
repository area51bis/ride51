; ---------------------------------------------------------------
;  adlib.inc — AdLib (YM3812 / OPL2 at 388h)
;  Register 388h selects, 389h writes. The chip needs time between
;  accesses: reading the status port takes ~1 us on the ISA bus.
; ---------------------------------------------------------------
OPL     equ     388h

; AL = register, AH = value
opl_write:
        push    cx
        push    dx
        mov     dx, OPL
        out     dx, al
        mov     cx, 6               ; 3.3 us after the address
.w1:    in      al, dx
        loop    .w1
        inc     dx
        mov     al, ah
        out     dx, al
        dec     dx
        mov     cx, 35              ; 23 us after the data
.w2:    in      al, dx
        loop    .w2
        pop     dx
        pop     cx
        ret

; the classic detection: timer 1 must overflow and raise its flag
adlib_detect:
        mov     ax, 6004h           ; stop both timers
        call    opl_write
        mov     ax, 8004h           ; clear the flags
        call    opl_write
        mov     dx, OPL
        in      al, dx
        mov     bl, al
        mov     ax, 0FF02h          ; timer 1 = FFh: overflows in 80 us
        call    opl_write
        mov     ax, 2104h           ; start it
        call    opl_write
        mov     cx, 200
        mov     dx, OPL
.wait:  in      al, dx
        loop    .wait
        mov     bh, al
        mov     ax, 6004h
        call    opl_write
        mov     ax, 8004h
        call    opl_write
        test    bl, 0E0h            ; before: no flags
        jnz     .no
        and     bh, 0E0h            ; after: IRQ + timer 1
        cmp     bh, 0C0h
        jne     .no
        mov     byte [has_adlib], 1
.no:    ret

adlib_init:
        mov     al, 1               ; all registers to 0
.clr:   xor     ah, ah
        push    ax
        call    opl_write
        pop     ax
        inc     al
        cmp     al, 0F6h
        jb      .clr
        mov     ax, 2001h           ; enable the waveform select
        call    opl_write
        mov     si, instruments
.ins:   lodsw
        or      ax, ax
        jz      .done
        call    opl_write
        jmp     .ins
.done:  mov     byte [tick], 1
        ret

adlib_silence:
        cmp     byte [has_adlib], 0
        je      .ret
        mov     ax, 00B0h
        call    opl_write
        mov     ax, 00B1h
        call    opl_write
.ret:   ret

; one call per frame (70 Hz): a step of the tune every 10 frames
music_tick:
        cmp     byte [has_adlib], 0
        je      .ret
        dec     byte [tick]
        jnz     .ret
        mov     byte [tick], 10
        mov     bx, [step]
        mov     al, [melody + bx]
        cmp     al, 0FEh            ; end: start over
        jne     .play
        xor     bx, bx
        mov     [step], bx
        mov     al, [melody]
.play:  mov     cl, 0               ; channel 0
        call    note
        test    bx, 3               ; the bass, every 4 steps
        jnz     .next
        mov     si, bx
        shr     si, 2
        mov     al, [bass + si]
        mov     cl, 1
        call    note
.next:  inc     word [step]
.ret:   ret

; AL = octave << 4 | semitone (FFh = silence), CL = channel
note:
        push    bx
        mov     dl, al
        mov     al, 0B0h            ; key off (restarts the envelope)
        add     al, cl
        xor     ah, ah
        call    opl_write
        cmp     dl, 0FFh
        je      .out
        movzx   bx, dl
        and     bl, 0Fh
        shl     bx, 1
        mov     bx, [fnum + bx]
        mov     al, 0A0h            ; F-Number, low 8 bits
        add     al, cl
        mov     ah, bl
        call    opl_write
        mov     ah, dl              ; key on | block | F-Number high bits
        shr     ah, 2
        and     ah, 1Ch
        or      ah, bh
        or      ah, 20h
        mov     al, 0B0h
        add     al, cl
        call    opl_write
.out:   pop     bx
        ret

has_adlib: db   0
tick:      db   0
step:      dw   0

; F-Number of C..B: f * 2^(20 - block) / 49716; the block sets the octave
fnum:   dw      159h, 16Dh, 183h, 19Ah, 1B3h, 1CDh, 1E8h, 205h, 224h, 244h, 267h, 28Bh

; register, value pairs (0 = end); written as value << 8 | register
%define R(reg, val) dw (val << 8) | reg
instruments:
        ; channel 0, melody: a bright decaying tone (FM, feedback 3)
        R(20h, 01h)                 ; modulator: x1
        R(40h, 1Ah)                 ; level (modulation depth)
        R(60h, 0F4h)                ; fast attack, decay 4
        R(80h, 56h)                 ; sustain level 5, release 6
        R(23h, 01h)                 ; carrier: x1
        R(43h, 00h)                 ; full volume
        R(63h, 0F3h)                ; fast attack, decay 3
        R(83h, 57h)                 ; sustain level 5, release 7
        R(0C0h, 06h)                ; feedback 3, FM
        ; channel 1, bass
        R(21h, 01h)
        R(41h, 12h)
        R(61h, 0F5h)
        R(81h, 77h)
        R(24h, 01h)
        R(44h, 02h)
        R(64h, 0F4h)
        R(84h, 77h)
        R(0C1h, 0Ah)                ; feedback 5, FM
        dw      0

; the tune (octave << 4 | semitone, FFh = rest, FEh = end)
melody:
        db      44h, 47h, 49h, 47h, 44h, 42h, 40h, 42h
        db      44h, 47h, 49h, 50h, 4Bh, 47h, 49h, 0FFh
        db      49h, 4Bh, 50h, 4Bh, 49h, 47h, 44h, 47h
        db      49h, 47h, 44h, 42h, 40h, 42h, 40h, 0FFh
        db      0FEh
; one bass note every 4 steps
bass:   db      20h, 20h, 29h, 27h, 25h, 27h, 20h, 20h
