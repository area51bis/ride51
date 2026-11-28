; ---------------------------------------------------------------
;  nasm-palette — a .COM program in NASM
;  Mode 13h with palette rotation synchronized with the retrace.
;  ESC to quit.
; ---------------------------------------------------------------
        org     100h

start:
        mov     ax, 13h             ; 320x200, 256 colors
        int     10h

        call    make_palette
        call    draw_background
        call    write_text

main_loop:
        call    wait_retrace
        call    rotate_palette
        inc     byte [phase]

        mov     ah, 1               ; key pressed?
        int     16h
        jz      main_loop
        xor     ah, ah              ; read it
        int     16h
        cmp     al, 27              ; ESC
        jne     main_loop

        mov     ax, 3               ; back to text mode
        int     10h
        mov     ah, 9
        mov     dx, goodbye
        int     21h
        mov     ax, 4C00h           ; exit with code 0
        int     21h

        %include "vga.inc"

; ---- data ----
phase:  db      0
text:   db      "Hello from RIDE51!", 0
goodbye: db     "See you soon.", 13, 10, "$"
table:  times 768 db 0              ; base palette (R, G, B) x 256
