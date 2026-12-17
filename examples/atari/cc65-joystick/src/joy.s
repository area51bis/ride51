; Joystick 1 (ca65): unsigned char read_joystick(void), one bit each, 1 when held: Up in
; bit 0, Down, Left, Right, the trigger in bit 4 (the PIA's port A, TRIG0 in GTIA; low when
; held).
        .export _read_joystick

PORTA = $D300
TRIG0 = $D010

.proc _read_joystick
        lda TRIG0               ; bit 0: the trigger, 0 when held
        lsr a                   ; into the carry
        lda PORTA
        and #$0F                ; joystick 1: the low nibble
        bcs :+
        ora #$10                ; the trigger held
:       eor #$0F                ; the directions held: 1
        ldx #0                  ; the value's high byte
        rts
.endproc
