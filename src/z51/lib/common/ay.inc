/// ay.inc — the AY-3-8912's registers and tunes, the same on every machine: the text a
/// machine's ay.z51 includes after its _PERIOD (the octave C1-B1 at its clock) and before its
/// _out() (registers 0-12 to the chip, and 13 after ay_set_envelope).

/// the channels
const AY_A = 0
const AY_B = 1
const AY_C = 2
/// a volume that follows the envelope (ay_set_envelope)
const AY_ENVELOPE = 16

/// each channel's bits in the mixer (register 7): its tone's; its noise's are 3 higher
const _BIT: byte[3] = [1, 2, 4]

/// registers 0-13, as the chip gets them at the next ay_update: every tone and noise off
var _regs: byte[14] = [0, 0, 0, 0, 0, 0, 0, 0x3F, 0, 0, 0, 0, 0, 0]
/// register 13 to be written (writing it starts the envelope again)
var _shape: bool
/// each channel's volume (ay_set_volume): its tune's notes are played with it
var _volume: byte[3] = { 15 }
/// each channel's tune: playing, its start, its next note, the frames left of the note it plays
var _on: bool[3]
var _tune: *byte[3]
var _at: *byte[3]
var _left: byte[3]

/// a channel's tone: its period (0-4095: 1773400 / (16 * Hz); larger, lower)
fn ay_set_tone(ch: byte, period: word) {
    _set_tone(ch, period)
}

/// a channel's tone at a note (notes.z51: 60 the middle C; from 24)
fn ay_set_note(ch: byte, note: byte) {
    _set_tone(ch, _note_period(note))
}

/// a channel's volume: 0 (silent) to 15, or AY_ENVELOPE
fn ay_set_volume(ch: byte, v: byte) {
    _volume[ch] = v
    _regs[8 + ch] = v
}

/// what a channel plays: its tone, the noise, both or neither
fn ay_set_mix(ch: byte, tone: bool, noise: bool) {
    var m: byte = _regs[7] | _BIT[ch] | _BIT[ch] << 3
    if tone { m ^= _BIT[ch] }
    if noise { m ^= _BIT[ch] << 3 }
    _regs[7] = m
}

/// the noise's period: 0-31 (larger, lower)
fn ay_set_noise(period: byte) {
    _regs[6] = period & 31
}

/// the envelope, started again: its period (a step every 256 * period T-states of the chip's
/// clock: 1773400 / (256 * Hz)) and its shape (0-15: 0 falls once, 8 falls again and again,
/// 10 falls and rises, 12 rises again and again, 14 rises and falls, 13 rises and stays)
fn ay_set_envelope(period: word, shape: byte) {
    _regs[11] = lo(period)
    _regs[12] = hi(period)
    _regs[13] = shape & 15
    _shape = true
}

/// a tune on a channel, from its first note; its tone on
fn ay_play(ch: byte, tune: *byte) {
    _on[ch] = false
    _tune[ch] = tune
    _at[ch] = tune
    _left[ch] = 0
    _regs[7] &= ~_BIT[ch]
    _on[ch] = true
}

/// whether the channel's tune is still playing
fn ay_is_playing(ch: byte): bool {
    return _on[ch]
}

/// the channel's tune stopped, the channel silent
fn ay_stop(ch: byte) {
    _on[ch] = false
    _regs[8 + ch] = 0
}

/// every channel silent, every tune stopped
fn ay_stop_all() {
    for ch in 0..2 { ay_stop(ch) }
}

/// a frame: each tune a frame on, the registers to the chip (register 13 only after
/// ay_set_envelope). 50 times a second
fn ay_update() {
    for ch in 0..2 { _step(ch) }
    _out()
}

/// a frame of a channel's tune: its next note when the last one is over
fn _step(ch: byte) {
    if !_on[ch] { return }
    if _left[ch] == 0 {
        var p: *byte = _at[ch]
        if p[0] == TUNE_LOOP { p = _tune[ch] }
        if p[0] >= TUNE_LOOP {              // its end (or a loop with no notes)
            _on[ch] = false
            _regs[8 + ch] = 0
            return
        }
        _left[ch] = max(p[1], 1)
        if p[0] < NOTE_C1 {
            _regs[8 + ch] = 0
        } else {
            _set_tone(ch, _note_period(p[0]))
            _regs[8 + ch] = _volume[ch]
        }
        _at[ch] = p + 2
    }
    _left[ch] -= 1
}

/// a channel's tone period into its two registers
inline fn _set_tone(ch: byte, period: word) {
    _regs[ch * 2] = lo(period)
    _regs[ch * 2 + 1] = hi(period) & 15
}

/// the chip's period of a note from 24 (C1), rounded
inline fn _note_period(note: byte): word {
    var octave: byte = (note - NOTE_C1) / 12
    var p: word = _PERIOD[(note - NOTE_C1) % 12]
    if octave == 0 { return p }
    return ((p >> (octave - 1)) + 1) >> 1     // (halved once more, rounded)
}
