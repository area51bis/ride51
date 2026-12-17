; A ZX81 program in SjASMPlus: a .p (what SAVE writes, from 4009h up to E_LINE),
; saved where RIDE51 says (RIDE51_OUTPUT). Its system variables, its BASIC
;   10 REM (the machine code)
;   20 RAND USR VAL "16514"
; which runs as it loads (NXTLIN: line 10), its display file and its variables.
; The machine code prints its message with the ROM's PRINT (RST 10h, ZX81
; characters) and goes back to BASIC.
        DEVICE NOSLOT64K

        ORG 4009h
VERSN:  db 0
E_PPC:  dw 20                   ; the current line
D_FILE: dw dfile
DF_CC:  dw dfile+1
VARS:   dw vars
DEST:   dw 0
E_LINE: dw last
CH_ADD: dw last-1
X_PTR:  dw 0
STKBOT: dw last
STKEND: dw last
BERG:   db 0
MEM:    dw MEMBOT
        db 0
DF_SZ:  db 2                    ; the lower screen's lines
S_TOP:  dw 10
LAST_K: dw 0FFFFh
DBOUNC: db 0
MARGIN: db 55                   ; 50 Hz
NXTLIN: dw line10               ; the line it runs from as it loads
OLDPPC: dw 0
FLAGX:  db 0
STRLEN: dw 0
T_ADDR: dw 0C8Dh
SEED:   dw 0
FRAMES: dw 0FFFFh
COORDS: db 0, 0
PR_CC:  db 0BCh
S_POSN: db 33, 24
CDFLAG: db 40h                  ; SLOW, as SAVE leaves it
PRBUFF: block 32, 0
        db 76h
MEMBOT: block 30, 0
        dw 0

; 10 REM: its line number (high byte first), its length, REM, the code
line10: db 0, 10
        dw line20-line10-4
        db 0EAh                 ; REM
main:   ld hl,message
.next:  ld a,(hl)
        cp 0FFh
        ret z                   ; back to BASIC
        push hl
        rst 10h                 ; PRINT A
        pop hl
        inc hl
        jr .next
message:
        db 2Dh, 2Ah, 31h, 31h, 34h, 1Ah, 00h        ; HELLO,
        db 3Ch, 34h, 37h, 31h, 29h, 76h             ; WORLD, a new line
        db 0FFh
        db 76h

; 20 RAND USR VAL "16514": main's address
line20: db 0, 20
        dw dfile-line20-4
        db 0F9h, 0D4h, 0C5h     ; RAND USR VAL
        db 0Bh, 1Dh, 22h, 21h, 1Dh, 20h, 0Bh       ; "16514"
        db 76h

; The display file: a NEWLINE, then 24 lines of 32 spaces, each with its own.
dfile:  db 76h
        DUP 24
        block 32, 0
        db 76h
        EDUP

vars:   db 80h                  ; no variables
last:

        ASSERT main == 16514, "the USR in line 20"
        SAVEBIN RIDE51_OUTPUT, VERSN, last-VERSN
