; ---------------------------------------------------------------
;  nasm-sound — mode X, AdLib and Sound Blaster (NASM, .COM)
;  320x240 unchained with two pages (page flipping), a tune on the
;  AdLib and a sound effect through the Sound Blaster (DMA).
;  SPACE: laser.  ESC: quit.
; ---------------------------------------------------------------
        org     100h

start:
        call    adlib_detect
        call    sb_detect
        call    make_laser
        cmp     byte [has_adlib], 0
        je      .no_adlib
        call    adlib_init
.no_adlib:
        call    modex_init

main_loop:
        call    draw_frame          ; into the hidden page
        call    flip                ; show it at the next retrace
        call    music_tick
        inc     word [frame]

        mov     ah, 1               ; key pressed?
        int     16h
        jz      main_loop
        xor     ah, ah
        int     16h
        cmp     al, 27              ; ESC
        je      quit
        cmp     al, ' '
        jne     main_loop
        call    sb_play
        jmp     main_loop

quit:
        call    adlib_silence
        mov     ax, 3
        int     10h
        mov     dx, msg_adlib
        call    print
        mov     dx, msg_yes
        cmp     byte [has_adlib], 0
        jne     .a
        mov     dx, msg_no
.a:     call    print
        mov     dx, msg_sb
        call    print
        mov     dx, msg_yes
        cmp     byte [has_sb], 0
        jne     .b
        mov     dx, msg_no
.b:     call    print
        mov     ax, 4C00h
        int     21h

print:
        mov     ah, 9
        int     21h
        ret

        %include "modex.inc"
        %include "adlib.inc"
        %include "sblaster.inc"

; ---- data ----
frame:     dw   0
msg_adlib: db   "AdLib: $"
msg_sb:    db   "Sound Blaster: $"
msg_yes:   db   "yes", 13, 10, "$"
msg_no:    db   "no", 13, 10, "$"
