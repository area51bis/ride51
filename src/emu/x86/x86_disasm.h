/*
 * emu/x86/x86_disasm.h - Disassembler (Intel syntax, MASM style).
 *
 * Decodes with the same decoder as the CPU (x86_decode.h) and prints the
 * opcode map's mnemonic and operands: lowercase names, hexadecimal numbers
 * with an 'h' suffix ("mov word ptr [bp-2],0Ah"), the size of a memory
 * operand only when no register gives it, absolute targets for jumps and
 * calls. Instructions that do not exist print as "(bad)".
 *
 * Thread-safety: none needed; the decoder is read-only.
 */
#ifndef EMU_X86_X86_DISASM_H
#define EMU_X86_X86_DISASM_H

#include "core/defs.h"
#include "emu/x86/x86_decode.h"

CORE_EXTERN_C_BEGIN

/* Disassembles the instruction at `code` (`avail` bytes), which sits at
 * offset `eip` of a code segment of default size `code32`. Writes the text,
 * always NUL-terminated, to `out` and returns the instruction's length, or
 * 0 when the bytes end before it does (`out` then holds "??"). */
size_t x86_disasm(const X86Decoder *decoder, const uint8_t *code, size_t avail, bool code32,
                  uint32_t eip, char *out, size_t out_size);

CORE_EXTERN_C_END

#endif /* EMU_X86_X86_DISASM_H */
