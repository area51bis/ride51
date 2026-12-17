# emu/m68k — the 68000's CPU core

Part of `emuchips` (the chips machines share, 15 §6; D-011, D-050: linked into the emulators and the tests). C99 (D-017). Prefix (D-030): `m68k_` / `M68k` / `M68K_`.

An interpreter of the Motorola 68000 (21 §2, D-149): the Mega Drive's
first, the Atari ST's and the Amiga 500's later.

| File | Contents |
|------|----------|
| `m68k.h/.c` | The CPU: registers, the prefetch, the bus (4 KB pages with handlers), function codes, exceptions (group 0's 14-byte frame, groups 1 and 2), interrupts with times, STOP, the halt of a double fault, BR (`halt_at`), the reset, the run loop, marks |
| `m68k_exec.h` | Every instruction, its bus cycles in the chip's order; the decode table's patterns |
| `m68k_watch.h/.c` | A debugger's watches on a 68000 machine (emu_watch.h): its 4096 pages, data accesses (not the program's reads, by their function code), exceptions by their vector numbers |

Design notes:
- Exact to the bus cycle: SingleStepTests' vectors check every access of
  every instruction (kind, function code, address, size, value, the
  cycle it starts) and the idle cycles between them (test_m68k, suite
  `m68k_vectors`: about a million states, address errors among them).
- The prefetch as the chip keeps it: IRD the instruction about to run,
  IRC the word after it. An extension word is taken from IRC and IRC
  refilled (`ext`); the instruction's prefetch moves IRC to IRD (`prefetch`).
  PC names the last word taken, which is what an address error stacks.
- The decode table: 65536 entries built at init from the instruction
  patterns (masks, matches, the effective addresses allowed), an index
  into them; invalid encodings go to the illegal instruction.
- Address and bus errors end the instruction where they happen: the
  access calls longjmp back to the run loop (set once a run), which writes
  the frame. A fault while one's frame is written, or during the reset,
  halts the CPU until a reset.
- A cycle lasts `unit` of the machine's clock (the Mega Drive: 7 master
  cycles); an access 4 cycles plus what its handler adds.
- Interrupts: a level with the time it holds from; taken before an
  instruction when above the mask and there 2 cycles before its start
  (level 7 once per edge). Their
  acknowledge asks the machine for the vector (autovector by default).
- TAS's write can be dropped (`tas_write`), its cycle still taken: the
  Mega Drive's bus does not complete it.
- Marks (breakpoints) stop a run before their instruction: a page's bits
  allocated with its first mark, one test an instruction while any exists.

Limitations:
- The interrupt level is decided 2 cycles before an instruction's end
  (its last microcycle, as MAME's microcode core has it); a level that
  changes from one non-zero value to another inside those 2 cycles is
  seen changed at once.
- BR is looked at as each access starts, which is where the chip gives
  the bus; the machine's `halt` sets `t` to when the bus comes back, so
  the internal cycles before the access go on meanwhile. The
  arbitration's own cycles (BR to BG) are not counted.
- The vectors' behaviour is followed where documents differ: PC-relative
  operands read with data space's function code; ASR past the operand's
  size leaves C and X clear; ADDQ and SUBQ to an address register take 6
  cycles as a long, 8 as a word; a division's overflow keeps N and Z.
- The 68010's and later instructions are illegal, as on the 68000.
