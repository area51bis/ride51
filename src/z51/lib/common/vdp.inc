/// vdp.inc — the VRAM and the registers of a TMS9918's kind of VDP (the MSX's, the Master
/// System's, the SG-1000's, the ColecoVision's), the same on all: the text a machine's screen.z51
/// includes after its ports, _VDP_DATA and _VDP_CONTROL. Everything with the interrupts held: an
/// interrupt that reads the VDP's status in between would break the address being set.

#if COLECOVISION
/// the ColecoVision's interrupt is the NMI, which DI cannot hold: the start-up's handler only
/// notes one that comes while @nmi.held is not 0 (its status left unread, so no other comes) and
/// the release takes it. Nested holds count: each release gives one back (A and F changed)
asm fn _hold_interrupts() {
    ld a,(@nmi.held)
    inc a
    ld (@nmi.held),a
    ret
}

asm fn _release_interrupts() {
    ld a,(@nmi.held)
    dec a
    ld (@nmi.held),a
    ret nz
    ld a,(@nmi.pending)
    or a
    ret z
    xor a
    ld (@nmi.pending),a
    jp @nmi             ; the NMI noted meanwhile, taken now (its RETN returns from here)
}
#else
/// 0 in _ints when _hold_interrupts found the interrupts off
var _ints: byte

/// the interrupts held (A and F changed); _release_interrupts gives them back as they were (one
/// at a time: not nested). P/V read twice: an NMOS Z80 (the MSX's, the Master System's) gives
/// P/V 0 when it takes an interrupt during LD A,I
asm fn _hold_interrupts() {
    ld a,i
    jp pe,on
    ld a,i
on:
    di
    ld a,0
    jp po,off
    inc a
off:
    ld (_ints),a
    ret
}

asm fn _release_interrupts() {
    ld a,(_ints)
    or a
    ret z
    ei
    ret
}
#endif

/// a VDP register
asm fn _set_vdp_register(r: byte in C, v: byte in E) {
    call _hold_interrupts
    ld a,e
    out (_VDP_CONTROL),a
    ld a,c
    or 0x80
    out (_VDP_CONTROL),a
    jp _release_interrupts
}

/// the VDP's address for writing, then a byte at a time on its data port (with the interrupts
/// held). The MSX2's: the address's bits 14-15 in register 14 (the V9938's 128 KB: a word reaches
/// its first 64 KB)
asm fn _set_vram_write(a: word in HL) {
#if MSX2
    call _set_r14
#endif
    ld a,l
    out (_VDP_CONTROL),a
    ld a,h
    and 0x3F
    or 0x40
    out (_VDP_CONTROL),a
    ret
}

#if MSX2
/// register 14: the address's bits 14-15
asm fn _set_r14(a: word in HL) {
    ld a,h
    rlca
    rlca
    and 3
    out (_VDP_CONTROL),a
    ld a,0x8E
    out (_VDP_CONTROL),a
    ret
}
#endif

/// the VDP's address for reading (the interrupts held): the VDP reads the byte ahead, so it waits
asm fn _set_vram_read(a: word in HL) {
#if MSX2
    call _set_r14
#endif
    ld a,l
    out (_VDP_CONTROL),a
    ld a,h
    and 0x3F
    out (_VDP_CONTROL),a
    ex (sp),hl
    ex (sp),hl
    ret
}

/// a VRAM byte
asm fn _write_vram(a: word in HL, v: byte in E) {
    call _hold_interrupts
    call _set_vram_write
    ld a,e
    out (_VDP_DATA),a
    jp _release_interrupts
}

/// a VRAM byte's value
asm fn _read_vram(a: word in HL): byte in A {
    call _hold_interrupts
    call _set_vram_read
    in a,(_VDP_DATA)
    push af
    call _release_interrupts
    pop af
    ret
}

/// n VRAM bytes from `a` all v (each write 41 T-states after the last: the VDP's slots in the
/// display, the TMS9918's and the Master System's)
asm fn _fill_vram(a: word in HL, v: byte in E, n: word in BC) {
    ld a,b
    or c
    ret z
    call _hold_interrupts
    call _set_vram_write
fill:
    ld a,e
    out (_VDP_DATA),a
    dec bc
    ld a,b
    or c
    jr nz,fill
    jp _release_interrupts
}

/// n bytes from `src` to the VRAM at `a`
asm fn _copy_to_vram(a: word in HL, src: *byte in DE, n: word in BC) {
    ld a,b
    or c
    ret z
    call _hold_interrupts
    call _set_vram_write
copy:
    ld a,(de)
    out (_VDP_DATA),a
    inc de
    dec bc
    ld a,b
    or c
    jr nz,copy
    jp _release_interrupts
}

/// n bytes of the VRAM at `a` to `dst`
asm fn _copy_from_vram(a: word in HL, dst: *byte in DE, n: word in BC) {
    ld a,b
    or c
    ret z
    call _hold_interrupts
    call _set_vram_read
copy:
    in a,(_VDP_DATA)
    ld (de),a
    inc de
    dec bc
    ld a,b
    or c
    jr nz,copy
    jp _release_interrupts
}
