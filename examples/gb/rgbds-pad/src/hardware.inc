; The Game Boy's registers and values the example uses (as gbdev's hardware.inc names them).
DEF rP1     EQU $FF00           ; the pad
DEF rIF     EQU $FF0F           ; interrupts requested
DEF rLCDC   EQU $FF40           ; the LCD's control
DEF rLY     EQU $FF44           ; the line being drawn
DEF rOBP0   EQU $FF48           ; sprites' shades (palette 0)
DEF rIE     EQU $FFFF           ; interrupts enabled
DEF _OAMRAM EQU $FE00           ; the sprites' table: Y, X, tile, attributes each

DEF IEF_VBLANK   EQU %00000001
DEF P1F_GET_DPAD EQU %00100000  ; the D-pad's lines (P14 low)
DEF P1F_GET_BTN  EQU %00010000  ; the buttons' lines (P15 low)
DEF P1F_GET_NONE EQU %00110000

; ReadPad's bits (1: held)
DEF PADB_A      EQU 0
DEF PADB_B      EQU 1
DEF PADB_SELECT EQU 2
DEF PADB_START  EQU 3
DEF PADB_RIGHT  EQU 4
DEF PADB_LEFT   EQU 5
DEF PADB_UP     EQU 6
DEF PADB_DOWN   EQU 7
