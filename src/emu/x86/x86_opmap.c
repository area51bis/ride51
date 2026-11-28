/*
 * emu/x86/x86_opmap.c - The opcode map of the 386 and the 486 (see
 * x86_opmap.h).
 *
 * Cycle counts are those of the Intel 386 DX reference and of the
 * Intel486 Programmer's Reference Manual (hits in the cache) for real mode
 * (A-02: per instruction, not bus exact). Where a reference gives a range
 * (multiplications end early), the middle of the 16-bit range is used. A
 * taken jump adds its model's own cost in the executor; string
 * instructions count per iteration.
 */
#include "emu/x86/x86_opmap.h"

#include "core/assert.h"

#include <string.h>

/* The cycles of an entry: the 386's register and memory forms, then the
 * 486's. */
#define C(r3, m3, r4, m4) { { r3, m3 }, { r4, m4 } }
/* An instruction the 486 brought. */
#define NEW486(text, r4, m4) { text, C(0, 0, r4, m4), X86_MODEL_486DX }

#define ALU(op, n) \
    [n + 0] = { op " Eb,Gb", C(2, 7, 1, 3) }, [n + 1] = { op " Ev,Gv", C(2, 7, 1, 3) }, \
    [n + 2] = { op " Gb,Eb", C(2, 6, 1, 2) }, [n + 3] = { op " Gv,Ev", C(2, 6, 1, 2) }, \
    [n + 4] = { op " AL,Ib", C(2, 2, 1, 1) }, [n + 5] = { op " eAX,Iv", C(2, 2, 1, 1) }

/* Not taken; a taken jump adds the model's own cost (x86_model.c). */
#define JCC(n, form) \
    [n + 0x0] = { "jo " form, C(3, 3, 1, 1) },  [n + 0x1] = { "jno " form, C(3, 3, 1, 1) }, \
    [n + 0x2] = { "jb " form, C(3, 3, 1, 1) },  [n + 0x3] = { "jnb " form, C(3, 3, 1, 1) }, \
    [n + 0x4] = { "jz " form, C(3, 3, 1, 1) },  [n + 0x5] = { "jnz " form, C(3, 3, 1, 1) }, \
    [n + 0x6] = { "jbe " form, C(3, 3, 1, 1) }, [n + 0x7] = { "ja " form, C(3, 3, 1, 1) },  \
    [n + 0x8] = { "js " form, C(3, 3, 1, 1) },  [n + 0x9] = { "jns " form, C(3, 3, 1, 1) }, \
    [n + 0xA] = { "jp " form, C(3, 3, 1, 1) },  [n + 0xB] = { "jnp " form, C(3, 3, 1, 1) }, \
    [n + 0xC] = { "jl " form, C(3, 3, 1, 1) },  [n + 0xD] = { "jge " form, C(3, 3, 1, 1) }, \
    [n + 0xE] = { "jle " form, C(3, 3, 1, 1) }, [n + 0xF] = { "jg " form, C(3, 3, 1, 1) }

#define REGS8(op, n, form, cyc) \
    [n + 0] = { op " AL" form, cyc }, [n + 1] = { op " CL" form, cyc }, \
    [n + 2] = { op " DL" form, cyc }, [n + 3] = { op " BL" form, cyc }, \
    [n + 4] = { op " AH" form, cyc }, [n + 5] = { op " CH" form, cyc }, \
    [n + 6] = { op " DH" form, cyc }, [n + 7] = { op " BH" form, cyc }

#define REGSV(op, n, form, cyc) \
    [n + 0] = { op " eAX" form, cyc }, [n + 1] = { op " eCX" form, cyc }, \
    [n + 2] = { op " eDX" form, cyc }, [n + 3] = { op " eBX" form, cyc }, \
    [n + 4] = { op " eSP" form, cyc }, [n + 5] = { op " eBP" form, cyc }, \
    [n + 6] = { op " eSI" form, cyc }, [n + 7] = { op " eDI" form, cyc }

#define SETCC(n) \
    [n + 0x0] = { "seto Eb", C(4, 5, 3, 4) },  [n + 0x1] = { "setno Eb", C(4, 5, 3, 4) }, \
    [n + 0x2] = { "setb Eb", C(4, 5, 3, 4) },  [n + 0x3] = { "setnb Eb", C(4, 5, 3, 4) }, \
    [n + 0x4] = { "setz Eb", C(4, 5, 3, 4) },  [n + 0x5] = { "setnz Eb", C(4, 5, 3, 4) }, \
    [n + 0x6] = { "setbe Eb", C(4, 5, 3, 4) }, [n + 0x7] = { "seta Eb", C(4, 5, 3, 4) },  \
    [n + 0x8] = { "sets Eb", C(4, 5, 3, 4) },  [n + 0x9] = { "setns Eb", C(4, 5, 3, 4) }, \
    [n + 0xA] = { "setp Eb", C(4, 5, 3, 4) },  [n + 0xB] = { "setnp Eb", C(4, 5, 3, 4) }, \
    [n + 0xC] = { "setl Eb", C(4, 5, 3, 4) },  [n + 0xD] = { "setge Eb", C(4, 5, 3, 4) }, \
    [n + 0xE] = { "setle Eb", C(4, 5, 3, 4) }, [n + 0xF] = { "setg Eb", C(4, 5, 3, 4) }

#define TWO(n) (0x100 + (n))

const X86OpDef x86_opmap[512] = {
    ALU("add", 0x00), [0x06] = { "push ES", C(2, 2, 3, 3) }, [0x07] = { "pop ES", C(7, 7, 3, 3) },
    ALU("or",  0x08), [0x0E] = { "push CS", C(2, 2, 3, 3) }, [0x0F] = { "!two", C(0, 0, 0, 0) },
    ALU("adc", 0x10), [0x16] = { "push SS", C(2, 2, 3, 3) }, [0x17] = { "pop SS", C(7, 7, 3, 3) },
    ALU("sbb", 0x18), [0x1E] = { "push DS", C(2, 2, 3, 3) }, [0x1F] = { "pop DS", C(7, 7, 3, 3) },
    ALU("and", 0x20), [0x26] = { "!seg ES", C(0, 0, 0, 0) }, [0x27] = { "daa", C(4, 4, 2, 2) },
    ALU("sub", 0x28), [0x2E] = { "!seg CS", C(0, 0, 0, 0) }, [0x2F] = { "das", C(4, 4, 2, 2) },
    ALU("xor", 0x30), [0x36] = { "!seg SS", C(0, 0, 0, 0) }, [0x37] = { "aaa", C(4, 4, 3, 3) },
    [0x38] = { "cmp Eb,Gb", C(2, 5, 1, 2) }, [0x39] = { "cmp Ev,Gv", C(2, 5, 1, 2) },
    [0x3A] = { "cmp Gb,Eb", C(2, 6, 1, 2) }, [0x3B] = { "cmp Gv,Ev", C(2, 6, 1, 2) },
    [0x3C] = { "cmp AL,Ib", C(2, 2, 1, 1) }, [0x3D] = { "cmp eAX,Iv", C(2, 2, 1, 1) },
    [0x3E] = { "!seg DS", C(0, 0, 0, 0) }, [0x3F] = { "aas", C(4, 4, 3, 3) },
    REGSV("inc", 0x40, "", C(2, 2, 1, 1)), REGSV("dec", 0x48, "", C(2, 2, 1, 1)),
    REGSV("push", 0x50, "", C(2, 2, 1, 1)), REGSV("pop", 0x58, "", C(4, 4, 4, 4)),
    [0x60] = { "pusha|pushad", C(18, 18, 11, 11) }, [0x61] = { "popa|popad", C(24, 24, 9, 9) },
    [0x62] = { "bound Gv,Ma", C(10, 10, 7, 7) }, [0x63] = { "arpl Ew,Gw", C(20, 21, 9, 9) },
    [0x64] = { "!seg FS", C(0, 0, 0, 0) }, [0x65] = { "!seg GS", C(0, 0, 0, 0) },
    [0x66] = { "!opsize", C(0, 0, 0, 0) }, [0x67] = { "!adsize", C(0, 0, 0, 0) },
    [0x68] = { "push Iv", C(2, 2, 1, 1) }, [0x69] = { "imul Gv,Ev,Iv", C(17, 20, 15, 16) },
    [0x6A] = { "push Ix", C(2, 2, 1, 1) }, [0x6B] = { "imul Gv,Ev,Ix", C(17, 20, 15, 16) },
    [0x6C] = { "insb", C(15, 15, 17, 17) }, [0x6D] = { "insw|insd", C(15, 15, 17, 17) },
    [0x6E] = { "outsb", C(14, 14, 17, 17) }, [0x6F] = { "outsw|outsd", C(14, 14, 17, 17) },
    JCC(0x70, "Jb"),
    [0x80] = { "#1 Eb,Ib", C(2, 7, 1, 3) }, [0x81] = { "#1 Ev,Iv", C(2, 7, 1, 3) },
    [0x82] = { "#1 Eb,Ib", C(2, 7, 1, 3) }, [0x83] = { "#1 Ev,Ix", C(2, 7, 1, 3) },
    [0x84] = { "test Eb,Gb", C(2, 5, 1, 2) }, [0x85] = { "test Ev,Gv", C(2, 5, 1, 2) },
    [0x86] = { "xchg Eb,Gb", C(3, 5, 3, 5) }, [0x87] = { "xchg Ev,Gv", C(3, 5, 3, 5) },
    [0x88] = { "mov Eb,Gb", C(2, 2, 1, 1) }, [0x89] = { "mov Ev,Gv", C(2, 2, 1, 1) },
    [0x8A] = { "mov Gb,Eb", C(2, 4, 1, 1) }, [0x8B] = { "mov Gv,Ev", C(2, 4, 1, 1) },
    [0x8C] = { "mov Ew,Sw", C(2, 2, 3, 3) }, [0x8D] = { "lea Gv,M", C(2, 2, 1, 1) },
    [0x8E] = { "mov Sw,Ew", C(2, 5, 3, 3) }, [0x8F] = { "pop Ev", C(5, 5, 6, 6) },
    [0x90] = { "nop", C(3, 3, 1, 1) }, [0x91] = { "xchg eCX,eAX", C(3, 3, 3, 3) },
    [0x92] = { "xchg eDX,eAX", C(3, 3, 3, 3) }, [0x93] = { "xchg eBX,eAX", C(3, 3, 3, 3) },
    [0x94] = { "xchg eSP,eAX", C(3, 3, 3, 3) }, [0x95] = { "xchg eBP,eAX", C(3, 3, 3, 3) },
    [0x96] = { "xchg eSI,eAX", C(3, 3, 3, 3) }, [0x97] = { "xchg eDI,eAX", C(3, 3, 3, 3) },
    [0x98] = { "cbw|cwde", C(3, 3, 3, 3) }, [0x99] = { "cwd|cdq", C(2, 2, 3, 3) },
    [0x9A] = { "call Ap", C(17, 17, 18, 18) }, [0x9B] = { "wait", C(6, 6, 1, 1) },
    [0x9C] = { "pushf|pushfd", C(4, 4, 4, 4) }, [0x9D] = { "popf|popfd", C(5, 5, 9, 9) },
    [0x9E] = { "sahf", C(3, 3, 2, 2) }, [0x9F] = { "lahf", C(2, 2, 3, 3) },
    [0xA0] = { "mov AL,Ob", C(4, 4, 1, 1) }, [0xA1] = { "mov eAX,Ov", C(4, 4, 1, 1) },
    [0xA2] = { "mov Ob,AL", C(2, 2, 1, 1) }, [0xA3] = { "mov Ov,eAX", C(2, 2, 1, 1) },
    [0xA4] = { "movsb", C(7, 7, 7, 7) }, [0xA5] = { "movsw|movsd", C(7, 7, 7, 7) },
    [0xA6] = { "cmpsb", C(10, 10, 8, 8) }, [0xA7] = { "cmpsw|cmpsd", C(10, 10, 8, 8) },
    [0xA8] = { "test AL,Ib", C(2, 2, 1, 1) }, [0xA9] = { "test eAX,Iv", C(2, 2, 1, 1) },
    [0xAA] = { "stosb", C(4, 4, 5, 5) }, [0xAB] = { "stosw|stosd", C(4, 4, 5, 5) },
    [0xAC] = { "lodsb", C(5, 5, 5, 5) }, [0xAD] = { "lodsw|lodsd", C(5, 5, 5, 5) },
    [0xAE] = { "scasb", C(7, 7, 6, 6) }, [0xAF] = { "scasw|scasd", C(7, 7, 6, 6) },
    REGS8("mov", 0xB0, ",Ib", C(2, 2, 1, 1)), REGSV("mov", 0xB8, ",Iv", C(2, 2, 1, 1)),
    [0xC0] = { "#2 Eb,Ib", C(3, 7, 2, 4) }, [0xC1] = { "#2 Ev,Ib", C(3, 7, 2, 4) },
    [0xC2] = { "ret Iw", C(10, 10, 5, 5) }, [0xC3] = { "ret", C(10, 10, 5, 5) },
    [0xC4] = { "les Gv,Mp", C(7, 7, 6, 6) }, [0xC5] = { "lds Gv,Mp", C(7, 7, 6, 6) },
    [0xC6] = { "mov Eb,Ib", C(2, 2, 1, 1) }, [0xC7] = { "mov Ev,Iv", C(2, 2, 1, 1) },
    [0xC8] = { "enter Iw,Ib", C(10, 10, 14, 14) }, [0xC9] = { "leave", C(4, 4, 5, 5) },
    [0xCA] = { "retf Iw", C(18, 18, 13, 13) }, [0xCB] = { "retf", C(18, 18, 13, 13) },
    [0xCC] = { "int3", C(33, 33, 26, 26) }, [0xCD] = { "int Ib", C(37, 37, 30, 30) },
    [0xCE] = { "into", C(3, 3, 3, 3) }, [0xCF] = { "iret|iretd", C(22, 22, 15, 15) },
    [0xD0] = { "#2 Eb,1", C(3, 7, 3, 4) }, [0xD1] = { "#2 Ev,1", C(3, 7, 3, 4) },
    [0xD2] = { "#2 Eb,CL", C(3, 7, 3, 4) }, [0xD3] = { "#2 Ev,CL", C(3, 7, 3, 4) },
    [0xD4] = { "aam Ib", C(17, 17, 15, 15) }, [0xD5] = { "aad Ib", C(19, 19, 14, 14) },
    [0xD6] = { "salc", C(2, 2, 2, 2) }, [0xD7] = { "xlat", C(5, 5, 4, 4) },
    [0xD8] = { "esc E", C(2, 2, 1, 1) }, [0xD9] = { "esc E", C(2, 2, 1, 1) },
    [0xDA] = { "esc E", C(2, 2, 1, 1) }, [0xDB] = { "esc E", C(2, 2, 1, 1) },
    [0xDC] = { "esc E", C(2, 2, 1, 1) }, [0xDD] = { "esc E", C(2, 2, 1, 1) },
    [0xDE] = { "esc E", C(2, 2, 1, 1) }, [0xDF] = { "esc E", C(2, 2, 1, 1) },
    [0xE0] = { "loopnz Jb", C(11, 11, 6, 6) }, [0xE1] = { "loopz Jb", C(11, 11, 6, 6) },
    [0xE2] = { "loop Jb", C(11, 11, 6, 6) }, [0xE3] = { "~jcxz|jecxz Jb", C(5, 5, 5, 5) },
    [0xE4] = { "in AL,Ib", C(12, 12, 14, 14) }, [0xE5] = { "in eAX,Ib", C(12, 12, 14, 14) },
    [0xE6] = { "out Ib,AL", C(10, 10, 16, 16) }, [0xE7] = { "out Ib,eAX", C(10, 10, 16, 16) },
    [0xE8] = { "call Jv", C(7, 7, 3, 3) }, [0xE9] = { "jmp Jv", C(7, 7, 3, 3) },
    [0xEA] = { "jmp Ap", C(12, 12, 17, 17) }, [0xEB] = { "jmp Jb", C(7, 7, 3, 3) },
    [0xEC] = { "in AL,DX", C(13, 13, 14, 14) }, [0xED] = { "in eAX,DX", C(13, 13, 14, 14) },
    [0xEE] = { "out DX,AL", C(11, 11, 16, 16) }, [0xEF] = { "out DX,eAX", C(11, 11, 16, 16) },
    [0xF0] = { "!lock", C(0, 0, 0, 0) }, [0xF1] = { "icebp", C(33, 33, 26, 26) },
    [0xF2] = { "!repne", C(0, 0, 0, 0) }, [0xF3] = { "!rep", C(0, 0, 0, 0) },
    [0xF4] = { "hlt", C(5, 5, 4, 4) }, [0xF5] = { "cmc", C(2, 2, 2, 2) },
    [0xF6] = { "#3 Eb", C(2, 2, 1, 1) }, [0xF7] = { "#4 Ev", C(2, 2, 1, 1) },
    [0xF8] = { "clc", C(2, 2, 2, 2) }, [0xF9] = { "stc", C(2, 2, 2, 2) },
    [0xFA] = { "cli", C(3, 3, 5, 5) }, [0xFB] = { "sti", C(3, 3, 5, 5) },
    [0xFC] = { "cld", C(2, 2, 2, 2) }, [0xFD] = { "std", C(2, 2, 2, 2) },
    [0xFE] = { "#5 Eb", C(2, 2, 1, 1) }, [0xFF] = { "#6 Ev", C(2, 2, 1, 1) },

    [TWO(0x00)] = { "#7 Ew", C(2, 2, 2, 2) }, [TWO(0x01)] = { "#8", C(2, 2, 2, 2) },
    [TWO(0x02)] = { "lar Gv,Ew", C(15, 16, 11, 11) },
    [TWO(0x03)] = { "lsl Gv,Ew", C(24, 27, 10, 10) },
    [TWO(0x06)] = { "clts", C(5, 5, 7, 7) },
    [TWO(0x08)] = NEW486("invd", 4, 4), [TWO(0x09)] = NEW486("wbinvd", 5, 5),
    [TWO(0x20)] = { "mov Rd,Cd", C(6, 6, 4, 4) }, [TWO(0x21)] = { "mov Rd,Dd", C(22, 22, 10, 10) },
    [TWO(0x22)] = { "mov Cd,Rd", C(10, 10, 17, 17) },
    [TWO(0x23)] = { "mov Dd,Rd", C(22, 22, 11, 11) },
    [TWO(0x24)] = { "mov Rd,Td", C(12, 12, 4, 4) }, [TWO(0x26)] = { "mov Td,Rd", C(12, 12, 4, 4) },
    [TWO(0x3F)] = { "hle Iw", C(2, 2, 2, 2) },
    JCC(TWO(0x80), "Jv"),
    SETCC(TWO(0x90)),
    [TWO(0xA0)] = { "push FS", C(2, 2, 3, 3) }, [TWO(0xA1)] = { "pop FS", C(7, 7, 3, 3) },
    [TWO(0xA2)] = NEW486("cpuid", 14, 14),
    [TWO(0xA3)] = { "bt Ev,Gv", C(3, 12, 3, 8) },
    [TWO(0xA4)] = { "shld Ev,Gv,Ib", C(3, 7, 2, 3) },
    [TWO(0xA5)] = { "shld Ev,Gv,CL", C(3, 7, 3, 4) },
    [TWO(0xA8)] = { "push GS", C(2, 2, 3, 3) }, [TWO(0xA9)] = { "pop GS", C(7, 7, 3, 3) },
    [TWO(0xAB)] = { "bts Ev,Gv", C(6, 13, 6, 13) },
    [TWO(0xAC)] = { "shrd Ev,Gv,Ib", C(3, 7, 2, 3) },
    [TWO(0xAD)] = { "shrd Ev,Gv,CL", C(3, 7, 3, 4) },
    [TWO(0xAF)] = { "imul Gv,Ev", C(17, 20, 15, 16) },
    [TWO(0xB0)] = NEW486("cmpxchg Eb,Gb", 6, 7), [TWO(0xB1)] = NEW486("cmpxchg Ev,Gv", 6, 7),
    [TWO(0xB2)] = { "lss Gv,Mp", C(7, 7, 6, 6) }, [TWO(0xB3)] = { "btr Ev,Gv", C(6, 13, 6, 13) },
    [TWO(0xB4)] = { "lfs Gv,Mp", C(7, 7, 6, 6) }, [TWO(0xB5)] = { "lgs Gv,Mp", C(7, 7, 6, 6) },
    [TWO(0xB6)] = { "movzx Gv,Eb", C(3, 6, 3, 3) }, [TWO(0xB7)] = { "movzx Gv,Ew", C(3, 6, 3, 3) },
    [TWO(0xBA)] = { "#9 Ev,Ib", C(3, 6, 3, 3) }, [TWO(0xBB)] = { "btc Ev,Gv", C(6, 13, 6, 13) },
    [TWO(0xBC)] = { "bsf Gv,Ev", C(11, 11, 10, 10) },
    [TWO(0xBD)] = { "bsr Gv,Ev", C(11, 11, 10, 10) },
    [TWO(0xBE)] = { "movsx Gv,Eb", C(3, 6, 3, 3) }, [TWO(0xBF)] = { "movsx Gv,Ew", C(3, 6, 3, 3) },
    [TWO(0xC0)] = NEW486("xadd Eb,Gb", 3, 4), [TWO(0xC1)] = NEW486("xadd Ev,Gv", 3, 4),
    [TWO(0xC8)] = NEW486("bswap EAX", 1, 1), [TWO(0xC9)] = NEW486("bswap ECX", 1, 1),
    [TWO(0xCA)] = NEW486("bswap EDX", 1, 1), [TWO(0xCB)] = NEW486("bswap EBX", 1, 1),
    [TWO(0xCC)] = NEW486("bswap ESP", 1, 1), [TWO(0xCD)] = NEW486("bswap EBP", 1, 1),
    [TWO(0xCE)] = NEW486("bswap ESI", 1, 1), [TWO(0xCF)] = NEW486("bswap EDI", 1, 1),
};

const X86OpDef x86_opmap_group[X86_OPMAP_GROUPS][8] = {
    [1] = { { "add", C(2, 7, 1, 3) }, { "or", C(2, 7, 1, 3) }, { "adc", C(2, 7, 1, 3) },
            { "sbb", C(2, 7, 1, 3) }, { "and", C(2, 7, 1, 3) }, { "sub", C(2, 7, 1, 3) },
            { "xor", C(2, 7, 1, 3) }, { "cmp", C(2, 5, 1, 2) } },
    [2] = { { "rol", C(3, 7, 3, 4) }, { "ror", C(3, 7, 3, 4) }, { "rcl", C(9, 10, 8, 10) },
            { "rcr", C(9, 10, 8, 10) }, { "shl", C(3, 7, 3, 4) }, { "shr", C(3, 7, 3, 4) },
            { "sal", C(3, 7, 3, 4) }, { "sar", C(3, 7, 3, 4) } },
    [3] = { { "test Eb,Ib", C(2, 5, 1, 2) }, { "test Eb,Ib", C(2, 5, 1, 2) },
            { "not Eb", C(2, 6, 1, 3) }, { "neg Eb", C(2, 6, 1, 3) },
            { "mul Eb", C(12, 15, 15, 15) }, { "imul Eb", C(12, 15, 15, 15) },
            { "div Eb", C(14, 17, 16, 16) }, { "idiv Eb", C(19, 22, 19, 20) } },
    [4] = { { "test Ev,Iv", C(2, 5, 1, 2) }, { "test Ev,Iv", C(2, 5, 1, 2) },
            { "not Ev", C(2, 6, 1, 3) }, { "neg Ev", C(2, 6, 1, 3) },
            { "mul Ev", C(17, 20, 19, 19) }, { "imul Ev", C(17, 20, 19, 19) },
            { "div Ev", C(22, 25, 24, 24) }, { "idiv Ev", C(27, 30, 27, 28) } },
    [5] = { { "inc Eb", C(2, 6, 1, 3) }, { "dec Eb", C(2, 6, 1, 3) } },
    [6] = { { "inc Ev", C(2, 6, 1, 3) }, { "dec Ev", C(2, 6, 1, 3) },
            { "call Ev", C(7, 10, 5, 5) }, { "call Mp", C(22, 22, 17, 17) },
            { "jmp Ev", C(7, 10, 5, 5) }, { "jmp Mp", C(17, 17, 13, 13) },
            { "push Ev", C(5, 5, 4, 4) } },
    [7] = { { "sldt Ew", C(2, 2, 2, 3) }, { "str Ew", C(2, 2, 2, 3) },
            { "lldt Ew", C(20, 20, 11, 11) }, { "ltr Ew", C(23, 27, 20, 20) },
            { "verr Ew", C(10, 11, 11, 11) }, { "verw Ew", C(15, 16, 11, 11) } },
    [8] = { { "sgdt Ms", C(9, 9, 10, 10) }, { "sidt Ms", C(9, 9, 10, 10) },
            { "lgdt Ms", C(11, 11, 11, 11) }, { "lidt Ms", C(11, 11, 11, 11) },
            { "smsw Ew", C(2, 3, 2, 3) }, { NULL, C(0, 0, 0, 0) },
            { "lmsw Ew", C(10, 13, 13, 13) }, NEW486("invlpg M", 12, 12) },
    [9] = { { NULL, C(0, 0, 0, 0) }, { NULL, C(0, 0, 0, 0) }, { NULL, C(0, 0, 0, 0) },
            { NULL, C(0, 0, 0, 0) }, { "bt", C(3, 6, 3, 3) }, { "bts", C(6, 8, 6, 8) },
            { "btr", C(6, 8, 6, 8) }, { "btc", C(6, 8, 6, 8) } },
};

size_t x86_opmap_parse(const char *text, const char **mnemonic, size_t *mnemonic_length,
                       X86Operand operands[X86_MAX_OPERANDS])
{
    const char *p = text;
    size_t count = 0;
    /* "!seg ES" keeps its argument as an operand, like any other entry. */
    *mnemonic = p;
    while (*p != '\0' && *p != ' ') {
        p++;
    }
    *mnemonic_length = (size_t)(p - text);
    while (*p == ' ' || *p == ',') {
        const char *start = ++p;
        X86Operand *o;
        while (*p != '\0' && *p != ',') {
            p++;
        }
        CORE_ASSERT(count < X86_MAX_OPERANDS && p > start);
        o = &operands[count++];
        memset(o, 0, sizeof(*o));
        if (start[0] >= 'A' && start[0] <= 'Z' && (p - start == 1 ||
                                                  (start[1] >= 'a' && start[1] <= 'z'))) {
            o->kind = start[0];
            o->size = p - start > 1 ? start[1] : 0;
        } else {
            o->fixed = start;
            o->fixed_length = (uint8_t)(p - start);
        }
    }
    return count;
}
