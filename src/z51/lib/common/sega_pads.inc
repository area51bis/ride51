/// sega_pads.inc — the joypads of Sega's consoles of a TMS9918 kind (the Master System's, the
/// SG-1000's and the SC-3000's): two, each four directions and two buttons, at ports DCh and DDh,
/// and the pause button's flag (its NMI's, the start-up's @pause). The text a machine's pads.z51
/// includes; it names them with inline fns.

/// a pad's bits
const _PAD_UP = 0x01
const _PAD_DOWN = 0x02
const _PAD_LEFT = 0x04
const _PAD_RIGHT = 0x08
const _PAD_BUTTON_1 = 0x10
const _PAD_BUTTON_2 = 0x20

/// pad 1 or 2's buttons down now (the _PAD_ bits; 0 with none). Ports DCh and DDh have them, a bit 0
/// for a button down: pad 1 in DCh's bits 0-5, pad 2 in DCh's 6-7 and DDh's 0-3 (the SC-3000's
/// 8255 with its keyboard's row 7 chosen)
asm fn _get_pad(n: byte in A): byte in A {
#if SC3000
    ld l,a
    ld a,7
    out (0xDE),a        ; the 8255's port C: row 7, the pads
    ld a,l
#endif
    dec a
    jr nz,two
    in a,(0xDC)
    cpl
    and 0x3F
    ret
two:
    in a,(0xDD)
    add a,a
    add a,a             ; DDh's bits 0-3 in 2-5
    ld l,a
    in a,(0xDC)
    rlca
    rlca                ; DCh's bits 6-7 in 0-1
    xor l
    and 3
    xor l
    cpl
    and 0x3F
    ret
}

/// whether the pause button was pressed since the last call (the SC-3000's RESET key: its
/// interrupt, the NMI, sets a flag the start-up keeps)
asm fn _is_pause_pressed(): bool in A {
    ld hl,@pause
    xor a
    or (hl)
    ld (hl),0
    ret
}
