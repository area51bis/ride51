; The first pad's buttons (ca65): unsigned char read_pad(void), one bit each, A in bit 7
; and Right in bit 0 (the order the pad gives them in).
        .export _read_pad

JOYPAD1 = $4016

.proc _read_pad
        lda #1                  ; the buttons latched
        sta JOYPAD1
        lda #0
        sta JOYPAD1
        ldx #8
loop:   pha
        lda JOYPAD1             ; one button in bit 0
        lsr a
        pla
        rol a                   ; into the byte
        dex
        bne loop
        rts                     ; X = 0: the value's high byte
.endproc
