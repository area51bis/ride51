; ---------------------------------------------------------------
;  Screen routines (no ROM use except the font at $3D00)
; ---------------------------------------------------------------
TEXT_ATTR       EQU     %01000111   ; bright, black paper, white ink
FONT            EQU     $3D00       ; ROM font (characters 32..127)

; clear_screen: clears the pixels and sets the attributes
clear_screen:
        ld      hl, $4000
        ld      de, $4001
        ld      bc, 6143
        ld      (hl), 0
        ldir
        ld      hl, $5800
        ld      de, $5801
        ld      bc, 767
        ld      (hl), TEXT_ATTR
        ldir
        ret

; print: HL = zero-terminated string, D = row (0-23), E = column (0-31)
print:
        ld      a, (hl)
        or      a
        ret     z
        push    hl
        push    de
        call    print_char
        pop     de
        pop     hl
        inc     hl
        inc     e
        jr      print

; print_char: A = ASCII code, D = row, E = column
print_char:
        ; source: FONT + (A - 32) * 8
        sub     32
        ld      l, a
        ld      h, 0
        add     hl, hl
        add     hl, hl
        add     hl, hl
        ld      bc, FONT
        add     hl, bc
        ; destination: 010T T000 RRRC CCCC (T = third, R = row within the third)
        ld      a, d
        and     %00011000
        or      %01000000
        ld      b, a
        ld      a, d
        and     %00000111
        rrca
        rrca
        rrca
        or      e
        ld      c, a
        ; copy the 8 lines of the character
        ld      a, 8
.line:
        ex      af, af'
        ld      a, (hl)
        ld      (bc), a
        inc     hl
        inc     b                   ; next pixel line: +256
        ex      af, af'
        dec     a
        jr      nz, .line
        ret
