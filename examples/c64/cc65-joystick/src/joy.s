; Port 2's joystick (ca65): unsigned char read_joystick(void), one bit each, 1 when held:
; Up in bit 0, Down, Left, Right, Fire in bit 4 (CIA 1's port A, its lines low when held).
        .export _read_joystick

CIA1_PRA = $DC00

.proc _read_joystick
        lda CIA1_PRA
        eor #$FF                ; held: 1
        and #$1F
        ldx #0                  ; the value's high byte
        rts
.endproc
