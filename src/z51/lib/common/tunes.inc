/// tunes.inc — tunes (notes.z51's) played on three channels of a sound chip, the same on every
/// chip: the text its module includes. The module has _PERIOD (the chip's period of each note of
/// C1-B1; _FREQUENCIES defined: its frequency, the SID's and the DSP's, doubled while under
/// _FREQUENCY_LIMIT), _EVERY_FRAME (true: tunes move on
/// every frame; else when _is_tune_frame() says: 50 times a second on every machine), and the
/// channel's _set_tone(ch, period), _set_level(ch, volume) and _tone_on(ch).

/// each channel's volume (the chip's set_volume): its tune's notes are played with it
var _volume: byte[3] = { 15 }
/// each channel's tune: playing, its start, its next note, the frames left of the note it plays
var _on: bool[3]
var _tune: *byte[3]
var _at: *byte[3]
var _left: byte[3]

/// a tune on a channel, from its first note; its tone on
inline fn _play(ch: byte, tune: *byte) {
    _on[ch] = false
    _tune[ch] = tune
    _at[ch] = tune
    _left[ch] = 0
    _tone_on(ch)
    _on[ch] = true
}

/// the channel's tune stopped, the channel silent
inline fn _stop(ch: byte) {
    _on[ch] = false
    _set_level(ch, 0)
}

/// each tune a frame on (a fiftieth of a second)
inline fn _step_tunes() {
    if _EVERY_FRAME || _is_tune_frame() {
        for ch in 0..2 { _step(ch) }
    }
}

/// a frame of a channel's tune: its next note when the last one is over
fn _step(ch: byte) {
    if !_on[ch] { return }
    if _left[ch] == 0 {
        var p: *byte = _at[ch]
        if p[0] == TUNE_LOOP { p = _tune[ch] }
        if p[0] >= TUNE_LOOP {              // its end (or a loop with no notes)
            _on[ch] = false
            _set_level(ch, 0)
            return
        }
        _left[ch] = max(p[1], 1)
        if p[0] < NOTE_C1 {
            _set_level(ch, 0)
        } else {
            _set_tone(ch, _note_period(p[0]))
            _set_level(ch, _volume[ch])
        }
        _at[ch] = p + 2
    }
    _left[ch] -= 1
}

/// frames since the tunes last skipped one (at 60 Hz)
var _frames: byte

/// whether tunes move on this frame (_is_tune_frame's, at 60 Hz or 50): every one at 50, five in
/// six at 60
fn _is_tune_frame_at(fifty: bool): bool {
    if fifty { return true }
    _frames += 1
    if _frames < 6 { return true }
    _frames = 0
    return false
}

#ifdef _FREQUENCIES
/// the chip's frequency of a note from 24 (C1): twice as much an octave up, while it fits (a
/// higher note sounds an octave down, or two)
inline fn _note_period(note: byte): word {
    var octave: byte = (note - NOTE_C1) / 12
    var f: word = _PERIOD[(note - NOTE_C1) % 12]
    while octave != 0 && f < _FREQUENCY_LIMIT {
        f <<= 1
        octave -= 1
    }
    return f
}
#else
/// the chip's period of a note from 24 (C1), rounded
inline fn _note_period(note: byte): word {
    var octave: byte = (note - NOTE_C1) / 12
    var p: word = _PERIOD[(note - NOTE_C1) % 12]
    if octave == 0 { return p }
    return ((p >> (octave - 1)) + 1) >> 1     // (halved once more, rounded)
}
#endif
