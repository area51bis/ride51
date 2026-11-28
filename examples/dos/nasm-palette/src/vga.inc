; ---------------------------------------------------------------
;  VGA routines for mode 13h
; ---------------------------------------------------------------
TEXT_COLOR      equ     255         ; outside the rotation (1..254)

; make_palette: 256-color gradient in "table" and white text color
make_palette:
        mov     di, table
        xor     cx, cx
.color: mov     al, cl              ; R = i / 4
        shr     al, 2
        mov     [di], al
        mov     al, cl              ; G = (i * 2) mod 64
        add     al, al
        and     al, 63
        mov     [di+1], al
        mov     al, cl              ; B = 63 - i / 4
        shr     al, 2
        neg     al
        add     al, 63
        mov     [di+2], al
        add     di, 3
        inc     cl
        jnz     .color
        mov     dx, 3C8h            ; color 255 = white
        mov     al, TEXT_COLOR
        out     dx, al
        inc     dx
        mov     al, 63
        out     dx, al
        out     dx, al
        out     dx, al
        ret

; draw_background: color = ((x + y) / 2) mod 254 + 1
draw_background:
        push    es
        push    0A000h
        pop     es
        xor     di, di
        xor     dx, dx              ; y
.row:   xor     cx, cx              ; x
.pixel: mov     ax, cx
        add     ax, dx
        shr     ax, 1
        xor     ah, ah
        mov     bl, 254
        div     bl
        mov     al, ah
        inc     al
        stosb
        inc     cx
        cmp     cx, 320
        jb      .pixel
        inc     dx
        cmp     dx, 200
        jb      .row
        pop     es
        ret

; write_text: centered string using the BIOS teletype
write_text:
        mov     ah, 2               ; cursor at row 12, column 10
        xor     bh, bh
        mov     dx, 0C0Ah
        int     10h
        mov     si, text
.char:  lodsb
        or      al, al
        jz      .done
        mov     ah, 0Eh
        mov     bl, TEXT_COLOR
        int     10h
        jmp     .char
.done:  ret

; wait_retrace: waits for the start of the vertical retrace
wait_retrace:
        mov     dx, 3DAh
.leave: in      al, dx
        test    al, 8
        jnz     .leave
.enter:
        in      al, dx
        test    al, 8
        jz      .enter
        ret

; rotate_palette: colors 1..254 = table shifted by "phase"
rotate_palette:
        mov     dx, 3C8h
        mov     al, 1
        out     dx, al
        inc     dx
        mov     bl, [phase]
        mov     cx, 254
.color: inc     bl
        xor     bh, bh
        mov     si, bx
        add     si, si
        add     si, bx              ; si = bl * 3
        add     si, table
        lodsb
        out     dx, al
        lodsb
        out     dx, al
        lodsb
        out     dx, al
        loop    .color
        ret
