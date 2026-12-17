; A ZX80 program in SjASMPlus: a .o (what SAVE writes, from 4000h up to E_LINE),
; saved where RIDE51 says (RIDE51_OUTPUT). Its system variables and its BASIC
;   10 RANDOMISE USR(16446)
;   20 STOP
;   30 REM
; with the machine code after it
; and its variables; RUN runs it (RIDE51 types it as LOAD ends: a ZX80's tape
; cannot). The machine code prints its message with the ROM's PRINT (RST 10h,
; ZX80 characters; the print position in BC' and DE' while it prints, taken from
; S_POSN and DF_EA and put back, as the ROM's PRINT does) and goes back to
; BASIC.
        DEVICE NOSLOT64K

        ORG 4000h
ERR_NR: db 0FFh
FLAGS:  db 88h
PPC:    dw 0FFFEh               ; no line running
P_PTR:  dw last+1
E_PPC:  dw 30                   ; the current line
VARS:   dw vars
E_LINE: dw last
D_FILE: dw last+2               ; the ROM makes the display file again after E_LINE
DF_EA:  dw last+3
DF_END: dw last+3
DF_SZ:  db 2                    ; the lower screen's lines
S_TOP:  dw 1
X_PTR:  dw 0
OLDPPC: dw 0
FLAGX:  db 0
T_ADDR: dw 07B0h
SEED:   dw 0
FRAMES: dw 1388h
DEST:   dw last+2
RESULT: dw 0
S_POSN: db 33, 23
CH_ADD: dw last+1

; 10 RANDOMISE USR(16446): main's address (USR spelled, its brackets tokens)
line10: db 0, 10, 0EFh          ; RANDOMISE
        db 3Ah, 38h, 37h, 0DAh  ; USR(
        db 1Dh, 22h, 20h, 20h, 22h                  ; 16446
        db 0D9h, 76h            ; )

; 20 STOP: the program goes no further
line20: db 0, 20, 0F8h, 76h     ; STOP

; 30 REM: its line number (high byte first), REM, NEWLINE; the code after it,
; up to the variables, where the ROM looks for no line (a line holding code
; would leave its listing lost)
line30: db 0, 30, 0FEh, 76h     ; REM
main:   exx
        ld hl,(DF_EA)           ; where the next character goes
        ex de,hl
        ld hl,(S_POSN)
        ld b,h
        ld c,l
        exx
        ld hl,message
.next:  ld a,(hl)
        cp 0FFh
        jr z,.done
        push hl
        rst 10h                 ; PRINT A
        pop hl
        inc hl
        jr .next
.done:  exx
        ld h,b
        ld l,c
        ld (S_POSN),hl
        ex de,hl
        ld (DF_EA),hl
        ld (DF_END),hl
        exx
        ret                     ; back to BASIC
message:
        db 2Dh, 2Ah, 31h, 31h, 34h, 1Ah, 00h        ; HELLO,
        db 3Ch, 34h, 37h, 31h, 29h                  ; WORLD
        db 0FFh

vars:   db 80h                  ; no variables
last:

        ASSERT main == 16446, "the USR in line 10"
        SAVEBIN RIDE51_OUTPUT, ERR_NR, last-ERR_NR
