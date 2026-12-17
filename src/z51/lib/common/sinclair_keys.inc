/// sinclair_keys.inc — a Sinclair keyboard read by half-rows (the Spectrum's, the ZX81's: 8 of 5
/// keys at port FEh, the half-row's bit 0 in the port's high byte): the text a machine's keys.z51
/// includes. A key is its half-row's port (the high byte) and its bit (the low byte).

/// a key down now
fn _is_key_down(k: word): bool {
    return in((k & 0xFF00) | 0xFE) & lo(k) == 0
}

/// any key down now
fn _is_any_key_down(): bool {
    return in(0x00FE) & 0x1F != 0x1F
}

/// a key down now, 0 with none (the first found: for a program's "press a key for left")
fn _get_key_down(): word {
    var port: byte = 0xFE
    for row in 0..7 {
        var down: byte = ~in(((word)port << 8) | 0xFE) & 0x1F
        if down != 0 { return ((word)port << 8) | (word)(down & (~down + 1)) }
        port = (port << 1) | 1
    }
    return 0
}

/// waits for every key up, then for one down
fn _wait_key() {
    while _is_any_key_down() { }
    while !_is_any_key_down() { }
}
