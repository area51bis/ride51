/// vdp_calls.inc — screen.z51's VDP functions as the mode 4 texts of lib/common call them
/// (vdp.inc's names), for the Game Gear's modules after it.
inline fn _hold_interrupts() {
    gg_hold_interrupts()
}

inline fn _release_interrupts() {
    gg_release_interrupts()
}

inline fn _set_vdp_register(r: byte, v: byte) {
    gg_set_vdp_register(r, v)
}

inline fn _set_vram_write(a: word) {
    gg_set_vram_write(a)
}

inline fn _write_vram(a: word, v: byte) {
    gg_write_vram(a, v)
}

inline fn _fill_vram(a: word, v: byte, n: word) {
    gg_fill_vram(a, v, n)
}

inline fn _copy_to_vram(a: word, src: *byte, n: word) {
    gg_copy_to_vram(a, src, n)
}

inline fn _copy_from_vram(a: word, dst: *byte, n: word) {
    gg_copy_from_vram(a, dst, n)
}
