; ---------------------------------------------------------------
;  modex.inc — 320x240 unchained (mode X) with two pages
;  Each byte of a plane is one pixel; pixel x lives in plane x & 3
;  at offset y * 80 + x / 4. With the 4 planes enabled, one byte
;  written paints 4 pixels.
; ---------------------------------------------------------------
SEQ     equ     3C4h
CRTC    equ     3D4h
STATUS  equ     3DAh
PAGE    equ     80 * 240            ; bytes of one page in each plane

modex_init:
        mov     ax, 13h
        int     10h
        mov     dx, SEQ
        mov     ax, 0604h           ; chain-4 off
        out     dx, ax
        mov     dx, CRTC
        mov     ax, 0014h           ; doubleword mode off
        out     dx, ax
        mov     ax, 0E317h          ; byte mode
        out     dx, ax
        mov     dx, 3C2h            ; 480-line timing (240 doubled)
        mov     al, 0E3h
        out     dx, al
        mov     dx, CRTC
        mov     si, crtc240
        mov     cx, crtc240_n
.regs:  lodsw
        out     dx, ax
        loop    .regs
        mov     dx, SEQ             ; clear the whole memory (4 planes)
        mov     ax, 0F02h
        out     dx, ax
        mov     ax, 0A000h
        mov     es, ax
        xor     di, di
        xor     ax, ax
        mov     cx, 8000h
        rep     stosw
        ret

; draws the scene into the hidden page
draw_frame:
        mov     dx, SEQ             ; 4 planes: 4 pixels per byte
        mov     ax, 0F02h
        out     dx, ax
        mov     ax, 0A000h
        mov     es, ax
        ; background: rainbow bands that scroll
        mov     di, [back]
        xor     bx, bx              ; y
.band:  mov     ax, bx
        add     ax, [frame]
        shr     ax, 2
        xor     dx, dx
        mov     si, 24
        div     si                  ; the 24 bright hues of the default palette
        mov     al, dl
        add     al, 32
        mov     cx, 80
        rep     stosb
        inc     bx
        cmp     bx, 240
        jb      .band
        ; bouncing box: white, with stripes only in planes 0 and 2
        call    move_box
        mov     al, 15
        call    box
        mov     dx, SEQ
        mov     ax, 0502h           ; planes 0 and 2 -> vertical stripes
        out     dx, ax
        mov     al, 4
        call    box
        ret

; 64x48 box of color AL at (box_x * 4, box_y) through the current map mask
box:
        mov     di, [box_y]
        imul    di, di, 80
        add     di, [box_x]
        add     di, [back]
        mov     bx, 48
.row:   mov     cx, 16
        rep     stosb
        add     di, 80 - 16
        dec     bx
        jnz     .row
        ret

move_box:
        mov     ax, [box_x]
        add     ax, [box_dx]
        cmp     ax, 0
        jl      .bx
        cmp     ax, 80 - 16
        jle     .x_ok
.bx:    neg     word [box_dx]
        add     ax, [box_dx]
        add     ax, [box_dx]
.x_ok:  mov     [box_x], ax
        mov     ax, [box_y]
        add     ax, [box_dy]
        cmp     ax, 0
        jl      .by
        cmp     ax, 240 - 48
        jle     .y_ok
.by:    neg     word [box_dy]
        add     ax, [box_dy]
        add     ax, [box_dy]
.y_ok:  mov     [box_y], ax
        ret

; shows the hidden page: start address, wait for the retrace, swap
flip:
        mov     bx, [back]
        mov     dx, CRTC
        mov     al, 0Ch
        mov     ah, bh
        out     dx, ax
        mov     al, 0Dh
        mov     ah, bl
        out     dx, ax
        mov     dx, STATUS
.end:   in      al, dx              ; wait for the current retrace to end...
        test    al, 8
        jnz     .end
.start: in      al, dx              ; ...and for the next one to start
        test    al, 8
        jz      .start
        xor     word [back], PAGE   ; 0 <-> PAGE (the other page)
        ret

crtc240:
        dw      2C11h               ; unprotect registers 0-7
        dw      0D06h, 3E07h, 4109h, 0EA10h, 0AC11h, 0DF12h, 0E715h, 0616h
crtc240_n equ   ($ - crtc240) / 2

back:   dw      PAGE                ; hidden page (the first one is shown)
box_x:  dw      10
box_y:  dw      30
box_dx: dw      1
box_dy: dw      2
