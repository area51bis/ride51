/// sn76489.inc — the SN76489's (the Master System's and the Game Gear's PSG; the SG-1000's and
/// the ColecoVision's) three channels of tone and one of noise, and tunes (notes.z51's) on the
/// tone channels: the text a machine's psg.z51 includes after its _get_frame_rate and its one
/// port, _PSG_PORT (the Master System's 7Fh, the ColecoVision's FFh); _psg_update gives the chip
/// what the functions wrote and moves the tunes on, once a frame (at 60 frames a second the tunes
/// skip one in six, so they keep the tempo of 50). A tone's period has 10 bits: a lower one sounds
/// an octave up, or two, until it fits.

/// the noise channel, its white noise
const _PSG_NOISE = 3
const _PSG_NOISE_WHITE = 4

/// the chip's period of each note of the octave C1-B1 (3579545 / (32 * its Hz)); an octave up is
/// half
const _PERIOD: word[12] = [3420, 3229, 3047, 2876, 2715, 2562, 2419, 2283, 2155, 2034, 1920, 1812]

/// the frames a second (_get_frame_rate's), once asked
var _rate: byte

/// whether tunes move on this frame: every one at 50 Hz, five in six at 60
inline fn _is_tune_frame(): bool {
    if _rate == 0 { _rate = _get_frame_rate() }
    return _is_tune_frame_at(_rate == 50)
}

const _EVERY_FRAME = false

/// the channels' tone periods and volumes (0-15), the noise's register, as the chip gets them at
/// the next _psg_update: all silent
var _tone: word[3]
var _level: byte[4]
var _noise: byte
/// the noise's register to be written (writing it starts the noise again)
var _noise_new: bool

#include "tunes.inc"

/// a channel's tone: its period (1-1023: 3579545 / (32 * Hz); larger, lower)
fn _psg_set_tone(ch: byte, period: word) {
    _set_tone(ch, period)
}

/// a channel's tone at a note (notes.z51: 60 the middle C; from 24)
fn _psg_set_note(ch: byte, note: byte) {
    _set_tone(ch, _note_period(note))
}

/// a channel's volume (_PSG_NOISE's too): 0 (silent) to 15
fn _psg_set_volume(ch: byte, v: byte) {
    if ch < _PSG_NOISE { _volume[ch] = v }
    _level[ch] = v
}

/// the noise: its kind (_PSG_NOISE_PERIODIC or _PSG_NOISE_WHITE) and its rate
/// (0-3: the clock / 512, / 1024, / 2048, or channel 2's tone), started again
fn _psg_set_noise(kind: byte, rate: byte) {
    _noise = (kind & _PSG_NOISE_WHITE) | (rate & 3)
    _noise_new = true
}

/// a tune on a tone channel, from its first note
fn _psg_play(ch: byte, tune: *byte) {
    _play(ch, tune)
}

/// whether the channel's tune is still playing
fn _psg_is_playing(ch: byte): bool {
    return _on[ch]
}

/// the channel silent (_PSG_NOISE's too), its tune stopped
fn _psg_stop(ch: byte) {
    if ch == _PSG_NOISE {
        _level[_PSG_NOISE] = 0
        return
    }
    _stop(ch)
}

/// every channel silent, every tune stopped
fn _psg_stop_all() {
    for ch in 0..3 { _psg_stop(ch) }
}

/// a frame: each tune a frame on (a fiftieth of a second), the channels to the chip (the noise's
/// register only after _psg_set_noise). Once a frame
fn _psg_update() {
    _step_tunes()
    _out()
}

/// a channel's tone period
inline fn _set_tone(ch: byte, period: word) {
    _tone[ch] = period
}

/// a channel's volume
inline fn _set_level(ch: byte, v: byte) {
    _level[ch] = v
}

/// (a tone channel's tone is always on)
inline fn _tone_on(ch: byte) {
}

/// the tones (a period over 1023 halved until it fits), the volumes (the chip's attenuation:
/// 15 - volume) and the noise after _psg_set_noise to the chip
asm fn _out() {
    ld hl,_tone
    ld bc,0x0380        ; B: the channels, C: channel 0's tone latch
tone:
    ld e,(hl)
    inc hl
    ld d,(hl)
    inc hl
fit:
    ld a,d
    cp 4
    jr c,fits
    srl d
    rr e
    jr fit
fits:
    ld a,e
    and 15
    or c
    out (_PSG_PORT),a        ; the latch and the period's bits 0-3
    ld a,e
    rrca
    rrca
    rrca
    rrca
    and 15
    ld e,a
    ld a,d
    rlca
    rlca
    rlca
    rlca
    or e
    out (_PSG_PORT),a        ; its bits 4-9
    ld a,c
    add a,0x20
    ld c,a
    djnz tone
    ld hl,_level
    ld bc,0x049F        ; B: the channels, C: channel 0's volume latch with 15
vol:
    ld a,c
    sub (hl)
    out (_PSG_PORT),a
    inc hl
    ld a,c
    add a,0x20
    ld c,a
    djnz vol
    ld a,(_noise_new)
    or a
    ret z
    xor a
    ld (_noise_new),a
    ld a,(_noise)
    or 0xE0
    out (_PSG_PORT),a
    ret
}
