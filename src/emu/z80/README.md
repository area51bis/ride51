# emu/z80 — the Z80 CPU core

Part of `emuchips` (the chips machines share, 15 §6; D-011, D-050: linked into the emulators and the tests). C99 (D-017). Prefix (D-030): `z80_` / `Z80` / `Z80_`.

An interpreter of the NMOS Z80 (06 §1-2, D-052 step 1).

| File | Contents |
|------|----------|
| `z80.h/.c` | The CPU: registers, the bus interface (16 KB pages, hooks, I/O), interrupts, NMI, HALT, marks, the run loop and every instruction |
| `z80_watch.h/.c` | The common watches (emu_watch) over the Z80's pages, stopping it; its interrupts numbered as vectors (RST n, IM 1 38h, IM 2 100h + the bus's byte) |

Design notes:
- Time is counted per bus access: M1 4 T-states, memory 3, I/O 4, and the
  internal T-states with the address the CPU leaves on the bus, which is
  what the Spectrum's contention delays (06 §2). FUSE's vectors check every
  access of every instruction at its T-state.
- Memory is four pages of direct host pointers. Only pages marked `hooked`
  call the machine (contention, lazy video before a write, memory
  breakpoints); the others cost a pointer and a mask per access.
- The unprefixed and the DD/FD instructions are one piece of code
  (`exec_main`), instantiated with HL and with IX/IY: nothing is written
  twice. The instruction set's data (`src/z80isa`, a library of its own,
  shared with the Z51 assembler and compiler) describes the same
  instructions for the debugger and the IDE; test_z80 (suite `z80_isa`)
  runs every opcode of every table and checks its length, T-states, flow
  and effects against the executor.
- Undocumented behaviour: bits 3 and 5 of F everywhere, MEMPTR, Q (SCF and
  CCF), SLL, IXH/IXL, DDCB results copied to a register, `out (c),0`, the
  block instructions' flags when they repeat and the I/O ones' MEMPTR then
  (David Banks 2018; 2022-2023), LD A,I/R's P/V cleared when an interrupt
  follows. Patrik Rak's z80test (full, doc, flags, docflags, ccf, memptr)
  passes on the Spectrum (test_zx).
- Marks (a 64 Kbit map) call the machine before an instruction at a
  marked address: breakpoints and ROM traps cost one test per instruction
  while any exists, nothing when none does.

Limitations:
- IM 0 runs the instruction on the data bus: any of one byte, and CALL nn
  and JP nn with their address read from the device (what interrupt
  controllers give). A longer one (a prefix, other operands) takes its
  further bytes from memory at PC, as MAME does: no device gives them and
  the chip's behaviour then is not documented. The Spectrum's bus reads
  FFh (RST 38h).
- While halted the M1 cycles read the byte after the HALT, as the chip
  does; PC stays on the HALT (as FUSE, snapshots and the debugger have it)
  and the interrupt returns after it. The refresh address is the machine's
  to use (the Spectrum's ULA snow, zx_ula_refresh).
- CMOS Z80 differences (`out (c),0` writes FFh there) are not modelled.
