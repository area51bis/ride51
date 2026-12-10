/// ay.inc — the AY-3-8912's registers and tunes, the same on every machine: the text a
/// machine's ay.z51 includes after its _PERIOD (the octave C1-B1 at its clock), _EVERY_FRAME and
/// _is_tune_frame() (tunes.inc's), and before its _out() (registers 0-12 to the chip, and 13
/// after _ay_set_envelope).

/// the channels
const _AY_A = 0
const _AY_B = 1
const _AY_C = 2
/// a volume that follows the envelope (_ay_set_envelope)
const _AY_ENVELOPE = 16

/// each channel's bits in the mixer (register 7): its tone's; its noise's are 3 higher
const _BIT: byte[3] = [1, 2, 4]

/// registers 0-13, as the chip gets them at the next _ay_update: every tone and noise off
var _regs: byte[14] = [0, 0, 0, 0, 0, 0, 0, 0x3F, 0, 0, 0, 0, 0, 0]
/// register 13 to be written (writing it starts the envelope again)
var _shape: bool

#include "tunes.inc"

/// a channel's tone: its period (0-4095: 1773400 / (16 * Hz); larger, lower)
fn _ay_set_tone(ch: byte, period: word) {
    _set_tone(ch, period)
}

/// a channel's tone at a note (notes.z51: 60 the middle C; from 24)
fn _ay_set_note(ch: byte, note: byte) {
    _set_tone(ch, _note_period(note))
}

/// a channel's volume: 0 (silent) to 15, or _AY_ENVELOPE
fn _ay_set_volume(ch: byte, v: byte) {
    _volume[ch] = v
    _set_level(ch, v)
}

/// what a channel plays: its tone, the noise, both or neither
fn _ay_set_mix(ch: byte, tone: bool, noise: bool) {
    var m: byte = _regs[7] | _BIT[ch] | _BIT[ch] << 3
    if tone { m ^= _BIT[ch] }
    if noise { m ^= _BIT[ch] << 3 }
    _regs[7] = m
}

/// the noise's period: 0-31 (larger, lower)
fn _ay_set_noise(period: byte) {
    _regs[6] = period & 31
}

/// the envelope, started again: its period (a step every 256 * period T-states of the chip's
/// clock: 1773400 / (256 * Hz)) and its shape (0-15: 0 falls once, 8 falls again and again,
/// 10 falls and rises, 12 rises again and again, 14 rises and falls, 13 rises and stays)
fn _ay_set_envelope(period: word, shape: byte) {
    _regs[11] = lo(period)
    _regs[12] = hi(period)
    _regs[13] = shape & 15
    _shape = true
}

/// a tune on a channel, from its first note; its tone on
fn _ay_play(ch: byte, tune: *byte) {
    _play(ch, tune)
}

/// whether the channel's tune is still playing
fn _ay_is_playing(ch: byte): bool {
    return _on[ch]
}

/// the channel's tune stopped, the channel silent
fn _ay_stop(ch: byte) {
    _stop(ch)
}

/// every channel silent, every tune stopped
fn _ay_stop_all() {
    for ch in 0..2 { _ay_stop(ch) }
}

/// a frame: each tune a frame on (a fiftieth of a second), the registers to the chip (register 13
/// only after _ay_set_envelope). Once a frame
fn _ay_update() {
    _step_tunes()
    _out()
}

/// a channel's tone period into its two registers
inline fn _set_tone(ch: byte, period: word) {
    _regs[ch * 2] = lo(period)
    _regs[ch * 2 + 1] = hi(period) & 15
}

/// a channel's volume register
inline fn _set_level(ch: byte, v: byte) {
    _regs[8 + ch] = v
}

/// a channel's tone on in the mixer
inline fn _tone_on(ch: byte) {
    _regs[7] &= ~_BIT[ch]
}
