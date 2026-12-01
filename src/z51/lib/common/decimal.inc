/// decimal.inc — a number's decimal digits, for the texts that print numbers (text_common.inc,
/// the CPC's rom.z51).

const _POW10: word[5] = [10000, 1000, 100, 10, 1]

/// n's digits into out, without the 0s in front (0: "0"); how many
fn _decimal(n: word, out: *byte): byte {
    var count: byte = 0
    for k in 0..4 {
        var d: byte = _digit(&n, _POW10[k])
        if d != '0' || count != 0 || k == 4 {
            out[count] = d
            count++
        }
    }
    return count
}

/// the digit of *n for the power of ten p (*n below 10 * p), taken out of *n: subtractions, no
/// division
fn _digit(n: *word, p: word): byte {
    var d: byte = '0'
    var v: word = *n
    while v >= p {
        v -= p
        d++
    }
    *n = v
    return d
}
