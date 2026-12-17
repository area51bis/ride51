; An Atari 8-bit program in assembler with MADS: its text put in the screen's memory.
SAVMSC  = $58                   ; where the OS keeps the screen's address
TEXT_AT = 11*40+13              ; row 11, column 13

        org $80
screen  .ds 2

        org $2000
main    lda SAVMSC
        clc
        adc #<TEXT_AT
        sta screen
        lda SAVMSC+1
        adc #>TEXT_AT
        sta screen+1
        ldy #.len text-1
copy    lda text,y
        sta (screen),y
        dey
        bpl copy
loop    jmp loop

.local text
        dta d'Hello, world!'    ; d: the screen's codes
.endl

        run main
