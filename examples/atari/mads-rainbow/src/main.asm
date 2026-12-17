; Atari's classic rainbow with MADS: each scan line's colors written as ANTIC draws it
; (WSYNC waits for the line's end), from the line (VCOUNT) and the frame (RTCLOK), so
; the bands move: the border's whole, the text's background dark in the same hue; text
; over them in the screen's codes (text.asm, icl). The trigger of joystick 1 freezes them.
RTCLOK  = $14                   ; the frame counter's low byte (the OS's)
SAVMSC  = $58                   ; the screen's address
COLOR1  = $2C5                  ; the text's luminance (the OS's shadow of COLPF1)
COLPF2  = $D018                 ; the text's background
COLBK   = $D01A                 ; the border
TRIG0   = $D010                 ; joystick 1's trigger: 0 when held
VCOUNT  = $D40B                 ; the line ANTIC draws, halved
WSYNC   = $D40A                 ; a write waits for the line's end

screen  = $80                   ; a pointer in page zero

        org $2000

main    jsr show_text
        mva #$0F COLOR1         ; the text white on any color
        ldx #0                  ; the bands' shift
rainbow lda TRIG0
        beq hold                ; held: the bands stay
        ldx RTCLOK
hold    txa
        clc
        adc VCOUNT
        sta WSYNC
        sta COLBK
        and #$F0                ; the hue alone: dark
        sta COLPF2
        jmp rainbow

        icl 'text.asm'

        run main
