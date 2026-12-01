/// shapes.inc — rectangles and circles, the same on every machine: the text a machine's
/// graphics.z51 includes after its own points, lines and spans (draw_pixel, draw_line, _spans),
/// the x coordinate's type Px, SCREEN_H, _X_LAST (the last x) and _to_edge(x) (the pixels from
/// x to the right edge).

/// a rectangle's outline: w x h pixels from (x, y)
fn draw_rect(x: Px, y: byte, w: Px, h: byte) {
    if w == 0 || h == 0 { return }
    var whole: bool = _fit_width(x, w)  // its right side on the screen
    if !whole { w = _to_edge(x) }
    if y < SCREEN_H { _spans(x, y, w, 1) }
    if h == 1 { return }
    var bottom: word = (word)y + (word)h - 1
    if bottom < SCREEN_H { _spans(x, (byte)bottom, w, 1) }
    if h == 2 || y >= SCREEN_H - 1 { return }
    var last: byte = (byte)min(bottom - 1, SCREEN_H - 1)
    draw_line(x, y + 1, x, last)
    if whole && w > 1 { draw_line(x + w - 1, y + 1, x + w - 1, last) }
}

/// a filled rectangle: w x h pixels from (x, y)
fn fill_rect(x: Px, y: byte, w: Px, h: byte) {
    if w == 0 || h == 0 || y >= SCREEN_H { return }
    if !_fit_width(x, w) { w = _to_edge(x) }
    if h > SCREEN_H - y { h = SCREEN_H - y }
    _spans(x, y, w, h)
}

/// a circle's outline: its centre (cx, cy), its radius r (0: a point). Its points past an edge
/// are not drawn
fn draw_circle(cx: Px, cy: byte, r: byte) {
    if r == 0 {
        draw_pixel(cx, cy)
        return
    }
    var x: byte = r
    var y: byte = 0
    var err: sword = 1 - (sword)r
    while y <= x {
        _four(cx, cy, (Px)x, y)
        if x != y { _four(cx, cy, (Px)y, x) }
        y += 1
        if err < 0 {
            err += (sword)y * 2 + 1
        } else {
            x -= 1
            err += ((sword)y - (sword)x) * 2 + 1
        }
    }
}

/// the four points (cx ± a, cy ± b) on the screen, each once (a or b 0: two of them)
fn _four(cx: Px, cy: byte, a: Px, b: byte) {
    var right: bool = a <= _X_LAST - cx
    var left: bool = a != 0 && a <= cx
    if b <= 255 - cy {
        if right { draw_pixel(cx + a, cy + b) }
        if left { draw_pixel(cx - a, cy + b) }
    }
    if b != 0 && b <= cy {
        if right { draw_pixel(cx + a, cy - b) }
        if left { draw_pixel(cx - a, cy - b) }
    }
}

/// whether w pixels from x end on the screen
inline fn _fit_width(x: Px, w: Px): bool {
    return x == 0 || w <= _to_edge(x)
}
