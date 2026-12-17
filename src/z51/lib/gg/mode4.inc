/// mode4.inc — the Game Gear's for the mode 4 texts of lib/common (mode4_*.inc): its VDP's
/// ports and tables, the cells and pixels the screen shows: the LCD's 160 x 144, the VDP's
/// columns 6-25 and rows 3-20 (pixels 48-207, lines 24-167).
const _VDP_DATA = 0xBE
const _VDP_CONTROL = 0xBF
const _VRAM_TILES = 0x0000
const _VRAM_SPRITE_TILES = 0x2000
const _VRAM_NAMES = 0x3800
const _VRAM_SPRITES = 0x3F00
const _COLUMNS = 20
const _ROWS = 18
/// the text's first ink (tile_text.inc's): white
const _START_INK = 15
/// the screen's first cell and pixel in the VDP's
const _COL0 = 6
const _ROW0 = 3
const _X0 = 48
const _Y0 = 24
