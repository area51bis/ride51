; ReadPad: what the pad holds, in A: the D-pad in bits 7-4, the buttons in 3-0 (PADB_*,
; 1 held). Changes B.
INCLUDE "hardware.inc"

SECTION "Pad", ROM0
ReadPad::
    ld a, P1F_GET_DPAD
    ldh [rP1], a
    ldh a, [rP1]                ; read twice: the lines settle
    ldh a, [rP1]
    cpl
    and $0F
    swap a
    ld b, a
    ld a, P1F_GET_BTN
    ldh [rP1], a
    ldh a, [rP1]
    ldh a, [rP1]
    cpl
    and $0F
    or b
    ld b, a
    ld a, P1F_GET_NONE
    ldh [rP1], a
    ld a, b
    ret
