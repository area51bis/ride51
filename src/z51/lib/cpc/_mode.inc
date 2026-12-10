/// _mode.inc — the program's mode (CPC_MODE) as screen.z51, graphics.z51 and text.z51 take it:
/// private names, each including file its own copy (only what is used goes into the program).
/// With more modes (CPC_MODES > 1) the mode is the one cpc_set_screen_mode set: what depends on it
/// is screen.z51's cpc_screen_shift, cpc_screen_masks... (each mode's tables there only for the
/// modes the program has).

#if CPC_MODES == 1 && CPC_MODE == 0
type _X = byte               // an x
#else
type _X = word
#endif

/// a byte of every pixel in pen 1, in the mode it starts in
#if CPC_MODE == 0
const _PEN1 = 0xC0
#elif CPC_MODE == 1
const _PEN1 = 0xF0
#else
const _PEN1 = 0xFF
#endif

#if CPC_MODES == 1
#if CPC_MODE == 0
const _SHIFT = 1             // x >> _SHIFT: the byte in the line
const _PER_BYTE = 2          // pixels in a byte
#elif CPC_MODE == 1
const _SHIFT = 2
const _PER_BYTE = 4
#else
const _SHIFT = 3
const _PER_BYTE = 8
#endif

/// the screen's bytes in a cell's line (8 pixels): 4, 2 or 1
const _CELL_BYTES = 8 >> _SHIFT

/// a byte of every pixel in the pen
#if CPC_MODE == 0
const _FILL: byte[16] = [0x00, 0xC0, 0x0C, 0xCC, 0x30, 0xF0, 0x3C, 0xFC, 0x03, 0xC3, 0x0F, 0xCF,
                         0x33, 0xF3, 0x3F, 0xFF]
#elif CPC_MODE == 1
const _FILL: byte[4] = [0x00, 0xF0, 0x0F, 0xFF]
#else
const _FILL: byte[2] = [0x00, 0xFF]
#endif

/// a pixel's bits in its byte, by its place (x & (_PER_BYTE - 1))
#if CPC_MODE == 0
const _MASK: byte[2] = [0xAA, 0x55]
#elif CPC_MODE == 1
const _MASK: byte[4] = [0x88, 0x44, 0x22, 0x11]
#else
const _MASK: byte[8] = [0x80, 0x40, 0x20, 0x10, 0x08, 0x04, 0x02, 0x01]
#endif

/// pen `pen`'s bits in every pixel of a byte
inline fn _pen_bits(pen: byte): byte {
    return _FILL[pen & (len(_FILL) - 1)]
}

/// x's byte in its line
inline fn _byte_in_line(x: _X): byte {
    return (byte)(x >> _SHIFT)
}

/// x's place in its byte (0: the byte's first pixel)
inline fn _place_in_byte(x: _X): byte {
    return (byte)x & (_PER_BYTE - 1)
}

/// a pixel's bits in its byte
inline fn _pixel_bits(x: _X): byte {
    return _MASK[_place_in_byte(x)]
}

/// n cells' bytes in a line
inline fn _cells_bytes(n: byte): word {
    return (word)n * _CELL_BYTES
}
#else
inline fn _pen_bits(pen: byte): byte {
    return cpc_screen_fills[pen & cpc_screen_pens_last]
}

inline fn _byte_in_line(x: _X): byte {
    return (byte)(x >> cpc_screen_shift)
}

inline fn _place_in_byte(x: _X): byte {
    return (byte)x & cpc_screen_px_last
}

inline fn _pixel_bits(x: _X): byte {
    return cpc_screen_masks[_place_in_byte(x)]
}

inline fn _cells_bytes(n: byte): word {
    return (word)n << cpc_screen_cell_shift
}

#endif


/// each line's first byte
const _LINE: word[200] = [
    0xC000, 0xC800, 0xD000, 0xD800, 0xE000, 0xE800, 0xF000, 0xF800, 0xC050, 0xC850,
    0xD050, 0xD850, 0xE050, 0xE850, 0xF050, 0xF850, 0xC0A0, 0xC8A0, 0xD0A0, 0xD8A0,
    0xE0A0, 0xE8A0, 0xF0A0, 0xF8A0, 0xC0F0, 0xC8F0, 0xD0F0, 0xD8F0, 0xE0F0, 0xE8F0,
    0xF0F0, 0xF8F0, 0xC140, 0xC940, 0xD140, 0xD940, 0xE140, 0xE940, 0xF140, 0xF940,
    0xC190, 0xC990, 0xD190, 0xD990, 0xE190, 0xE990, 0xF190, 0xF990, 0xC1E0, 0xC9E0,
    0xD1E0, 0xD9E0, 0xE1E0, 0xE9E0, 0xF1E0, 0xF9E0, 0xC230, 0xCA30, 0xD230, 0xDA30,
    0xE230, 0xEA30, 0xF230, 0xFA30, 0xC280, 0xCA80, 0xD280, 0xDA80, 0xE280, 0xEA80,
    0xF280, 0xFA80, 0xC2D0, 0xCAD0, 0xD2D0, 0xDAD0, 0xE2D0, 0xEAD0, 0xF2D0, 0xFAD0,
    0xC320, 0xCB20, 0xD320, 0xDB20, 0xE320, 0xEB20, 0xF320, 0xFB20, 0xC370, 0xCB70,
    0xD370, 0xDB70, 0xE370, 0xEB70, 0xF370, 0xFB70, 0xC3C0, 0xCBC0, 0xD3C0, 0xDBC0,
    0xE3C0, 0xEBC0, 0xF3C0, 0xFBC0, 0xC410, 0xCC10, 0xD410, 0xDC10, 0xE410, 0xEC10,
    0xF410, 0xFC10, 0xC460, 0xCC60, 0xD460, 0xDC60, 0xE460, 0xEC60, 0xF460, 0xFC60,
    0xC4B0, 0xCCB0, 0xD4B0, 0xDCB0, 0xE4B0, 0xECB0, 0xF4B0, 0xFCB0, 0xC500, 0xCD00,
    0xD500, 0xDD00, 0xE500, 0xED00, 0xF500, 0xFD00, 0xC550, 0xCD50, 0xD550, 0xDD50,
    0xE550, 0xED50, 0xF550, 0xFD50, 0xC5A0, 0xCDA0, 0xD5A0, 0xDDA0, 0xE5A0, 0xEDA0,
    0xF5A0, 0xFDA0, 0xC5F0, 0xCDF0, 0xD5F0, 0xDDF0, 0xE5F0, 0xEDF0, 0xF5F0, 0xFDF0,
    0xC640, 0xCE40, 0xD640, 0xDE40, 0xE640, 0xEE40, 0xF640, 0xFE40, 0xC690, 0xCE90,
    0xD690, 0xDE90, 0xE690, 0xEE90, 0xF690, 0xFE90, 0xC6E0, 0xCEE0, 0xD6E0, 0xDEE0,
    0xE6E0, 0xEEE0, 0xF6E0, 0xFEE0, 0xC730, 0xCF30, 0xD730, 0xDF30, 0xE730, 0xEF30,
    0xF730, 0xFF30, 0xC780, 0xCF80, 0xD780, 0xDF80, 0xE780, 0xEF80, 0xF780, 0xFF80,
]

/// by each mode the program has, a line's pixels from one to its byte's end, by its place (also
/// the pixels a graphic's byte keeps in its own screen byte when shifted by it: a pixel's bits in
/// a byte are `pixel` apart from its neighbour's: mode 0 pixel 0 in bits 7 5 3 1, pixel 1 in 6 4
/// 2 0; mode 1 pixel p in bits 7 - p and 3 - p; mode 2 one bit)
#if defined(CPC_MODE_0)
const _FROM0: byte[2] = [0xFF, 0x55]
#endif
#if defined(CPC_MODE_1)
const _FROM1: byte[4] = [0xFF, 0x77, 0x33, 0x11]
#endif
#if defined(CPC_MODE_2)
const _FROM2: byte[8] = [0xFF, 0x7F, 0x3F, 0x1F, 0x0F, 0x07, 0x03, 0x01]
#endif

#if CPC_MODES > 1
/// by each mode, the instructions that turn a shifted graphic's byte's other pixels to their
/// places in the next byte: mode 0 RLCA RLCA, mode 1 four RRCA, mode 2 none
#if defined(CPC_MODE_0)
const _TURN0: byte[4] = [0x07, 0x07, 0x00, 0x00]
#endif
#if defined(CPC_MODE_1)
const _TURN1: byte[4] = [0x0F, 0x0F, 0x0F, 0x0F]
#endif
#if defined(CPC_MODE_2)
const _TURN2: byte[4] = [0x00, 0x00, 0x00, 0x00]
#endif
#endif
