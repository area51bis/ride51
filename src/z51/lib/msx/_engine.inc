/// _engine.inc — the V9938's command engine (SCREEN 5; screen.z51's): its registers 32-46
/// written through register 17 (port 9Bh, counting up), a command once the one before has ended
/// (S#2's CE), with the interrupts held for each step (the interrupt reads S#0: register 15 is
/// put back to 0 before they are released). x and the widths in pixels, y 0-1023 (the VRAM's 4
/// pages of 256 lines; page 0 shown). screen.z51 clears and scrolls with it, graphics.z51 draws
/// and copies; a program may give it commands of its own.

/// registers 32-46, what msx_run_engine gives the engine: SX, SY, DX, DY, NX, NY (a word each, low
/// first), the color, the argument (bit 0: Y the long side; bit 2: X down; bit 3: Y up), the
/// command
var msx_engine_regs: byte[15]

/// until the command running ends (S#2's CE)
asm fn msx_wait_engine() {
wait:
    call msx_hold_interrupts
    ld a,2
    out (0x99),a
    ld a,0x8F
    out (0x99),a
    in a,(0x99)
    ld b,a
    xor a
    out (0x99),a
    ld a,0x8F
    out (0x99),a
    call msx_release_interrupts
    bit 0,b
    jr nz,wait
    ret
}

/// msx_engine_regs given to the engine with its argument and command (registers 45 and 46),
/// once the command before has ended; it runs on while the program goes on
asm fn msx_run_engine(arg: byte in C, command: byte in B) {
    ld a,c
    ld (msx_engine_regs+13),a
    ld a,b
    ld (msx_engine_regs+14),a
    call msx_wait_engine
    call msx_hold_interrupts
    ld a,32
    out (0x99),a
    ld a,0x91
    out (0x99),a
    ld hl,msx_engine_regs
    ld bc,0x0F9B
    otir
    jp msx_release_interrupts
}

/// msx_engine_regs' source (SX, SY)
fn msx_set_engine_source(x: word, y: word) {
    msx_engine_regs[0] = (byte)x
    msx_engine_regs[1] = (byte)(x >> 8)
    msx_engine_regs[2] = (byte)y
    msx_engine_regs[3] = (byte)(y >> 8)
}

/// msx_engine_regs' destination (DX, DY), size (NX, NY) and color
fn msx_set_engine_area(x: word, y: word, w: word, h: word, c: byte) {
    msx_engine_regs[4] = (byte)x
    msx_engine_regs[5] = (byte)(x >> 8)
    msx_engine_regs[6] = (byte)y
    msx_engine_regs[7] = (byte)(y >> 8)
    msx_engine_regs[8] = (byte)w
    msx_engine_regs[9] = (byte)(w >> 8)
    msx_engine_regs[10] = (byte)h
    msx_engine_regs[11] = (byte)(h >> 8)
    msx_engine_regs[12] = c
}

/// HMMV: w x h pixels from (x, y) all bytes v (x and w taken even: two pixels a byte)
fn _hmmv(x: word, y: word, w: word, h: word, v: byte) {
    msx_set_engine_area(x, y, w, h, v)
    msx_run_engine(0, 0xC0)
}

/// YMMM: h lines from sy to dy, from x 0 to the right edge (lines up: dy < sy)
fn _ymmm(sy: word, dy: word, h: word) {
    msx_set_engine_source(0, sy)
    msx_set_engine_area(0, dy, 0, h, 0)
    msx_run_engine(0, 0xE0)
}
