/// _screen5.inc — SCREEN 5's (the V9938's) clearing and scrolling, by the command engine:
/// tms_screen.inc includes it with SCREEN 5 among the program's modes

/// SCREEN 5: cells (x, y) to (x + w - 1, y + h - 1) the paper (HMMV), past the screen's edges
/// not (row 26: lines 208-211)
fn _clear_rect5(x: byte, y: byte, w: byte, h: byte) {
    if x >= 32 || y >= 27 { return }
    if w > 32 - x { w = 32 - x }
    var lines: word = (word)min(h, 27 - y) * 8
    if (word)y + (word)h >= 27 { lines -= 4 }
    _hmmv((word)(x << 3), (word)y * 8, (word)w * 8, lines, (tms_cell_color & 15) * 17)
}
/// SCREEN 5: rows 1-25 up a row (YMMM), row 25 the paper
fn _scroll5() {
    _ymmm(8, 0, 200)
    _clear_rect5(0, 25, 32, 1)
}
