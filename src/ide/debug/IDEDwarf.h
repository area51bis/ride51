/*
 * ide/debug/IDEDwarf.h - DWARF 2 for the debugger (08 §5): Open Watcom's
 * (the "watcom-dwarf" reader of IDESymbols) and DJGPP's GCC's
 * ("djgpp-dwarf").
 *
 * Where it is:
 *   Open Watcom  wlink's `debug dwarf` (with wcc's -d2 -hd) appends to the
 *                program an ELF image of DWARF 2 sections, found by the
 *                "TIS" trailer that ends the file;
 *   DJGPP        GCC's -g, sections of the program's COFF image
 *                (IDECoff.h), DWARF 2 as DJGPP's GCC writes it;
 *   m68k-elf     GCC's -gdwarf-3 (and GNU as's), sections of the program's
 *                ELF image (IDEElf.h), big-endian (IDEVariables'
 *                setBigEndian).
 * From it:
 *   .debug_line   source lines (Open Watcom: with its own opcode for the
 *                 segment of the addresses);
 *   .debug_info   (with .debug_abbrev, .debug_str) the types, the globals,
 *                 each function and the blocks inside it with their
 *                 parameters and locals (in memory, or in the frame:
 *                 DW_OP_fbreg from the frame base, DW_OP_breg from the
 *                 frame register), where the frame is ready (where
 *                 the function's line rows first name a line other than
 *                 its first, DW_AT_start_scope without one);
 *   frame base    (GCC for the 68000) DW_OP_call_frame_cfa: the CFA over
 *                 the function's body, from .debug_frame (A6 + 8);
 *   .debug_loc    (GCC) the frame base, a location list: the one over the
 *                 function's body is taken (EBP + 8; GCC's main, which
 *                 realigns its stack, the pointer saved at EBP - 16, so
 *                 its parameters are found there and its locals from EBP);
 *   .debug_frame  (GCC) how each function's frame is unwound: the CFA and
 *                 the rules of the return address and EBP, made rows of
 *                 IDEUnwind where the CFA is ESP or EBP plus an offset,
 *                 or computed with EBP's frame chain kept (main's body).
 * Registers are DWARF's numbers of the processor (the ELF image's machine; a
 * table of each: its names, its frame and stack registers' columns, its
 * segment registers): for the i386 (eax..edi, eip, eflags, st0..st7) and
 * Open Watcom's after them (al..dh, ax..sp, the segment registers); for the
 * 68000 d0..d7, a0..a7 (A6 the frame register, A7 the stack pointer).
 * Open Watcom's pointers say near, far or huge by
 * DW_AT_address_class; 32-bit near pointers are offsets in DS (CS for
 * functions).
 *
 * Open Watcom writes no .debug_frame: how its frames are unwound is read
 * from each function's own code, which it lays out the same way in every
 * function it gives frames (-d2): pushes, push bp, mov bp,sp, sub sp,n,
 * and at the end mov sp,bp, pop bp, pops, ret. The code is found in the
 * program's image (an MZ executable, or a .COM image that starts at 100h).
 *
 * Limits: one compilation unit's tree at a time (every unit is read);
 * units of DWARF 4 and later are left out (DJGPP's GCC writes DWARF 2);
 * variables with location lists (optimized code) are taken as "optimized
 * out", a variable in several registers (DW_OP_piece) too, and so is a
 * variable in the frame of a function without a frame register (GCC's
 * -fomit-frame-pointer, -O2).
 * Thread-safety: none (called by IDESymbols on the UI thread).
 */
#ifndef IDE_DEBUG_DWARF_H
#define IDE_DEBUG_DWARF_H

#include "ide/debug/IDESymbols.h"

/* Reads the lines, the types and the variables of the program `data` (the whole file). False
 * (with why) when it has no DWARF or it is broken. */
bool ideReadWatcomDwarf(IDESymbols &s, const uint8_t *data, size_t size, UIString *why);
bool ideReadDjgppDwarf(IDESymbols &s, const uint8_t *data, size_t size, UIString *why);
/* GCC's for the 68000 ("elf-dwarf"): the sections of the program's ELF image (IDEElf.h),
 * big-endian, DWARF 2 or 3 (-gdwarf-3). */
bool ideReadElfDwarf(IDESymbols &s, const uint8_t *data, size_t size, UIString *why);

#endif /* IDE_DEBUG_DWARF_H */
