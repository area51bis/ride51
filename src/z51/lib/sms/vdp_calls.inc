/// vdp_calls.inc — screen.z51's VDP functions as the mode 4 texts of lib/common call them
/// (vdp.inc's names), for the Master System's modules after it.
inline fn _hold_interrupts() {
    sms_hold_interrupts()
}

inline fn _release_interrupts() {
    sms_release_interrupts()
}

inline fn _set_vdp_register(r: byte, v: byte) {
    sms_set_vdp_register(r, v)
}

inline fn _set_vram_write(a: word) {
    sms_set_vram_write(a)
}

inline fn _write_vram(a: word, v: byte) {
    sms_write_vram(a, v)
}

inline fn _fill_vram(a: word, v: byte, n: word) {
    sms_fill_vram(a, v, n)
}

inline fn _copy_to_vram(a: word, src: *byte, n: word) {
    sms_copy_to_vram(a, src, n)
}

inline fn _copy_from_vram(a: word, dst: *byte, n: word) {
    sms_copy_from_vram(a, dst, n)
}
