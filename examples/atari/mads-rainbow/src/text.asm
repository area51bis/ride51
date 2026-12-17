; The text: the screen cleared through the OS's editor (CIO, its cursor hidden first), then a
; line put in the screen's memory (40 bytes a row).
CRSINH  = $2F0                  ; 1: the editor draws no cursor
ICCOM   = $342                  ; IOCB 0 (the editor, E:): its command
ICBAL   = $344                  ; its buffer
ICBLL   = $348                  ; its length
CIOV    = $E456                 ; the OS's CIO
PUT     = 11                    ; put characters
CLEAR   = $7D                   ; ATASCII's clear screen
TEXT_ROW = 11

.proc show_text
        mva #1 CRSINH
        ldx #0                  ; IOCB 0
        mva #PUT ICCOM
        mwa #cls ICBAL
        mwa #1 ICBLL
        jsr CIOV
        mwa SAVMSC screen
        adw screen #TEXT_ROW*40
        ldy #.len line-1
copy    lda line,y
        sta (screen),y
        dey
        bpl copy
        rts
cls     dta CLEAR
.endp

.local line
        dta d'          Rainbow made with MADS        '
.endl
