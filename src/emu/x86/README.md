# emu/x86 — the x86 CPU core

Part of `pccore` (D-011). C99 (D-017). Prefix (D-030): `x86_` / `X86` / `X86_`.

An interpreter of the 386 DX and the 486 DX (07 §2, D-012, D-062): real,
protected and V86 mode, task switches, paging; and the 387 (D-015), beside
the 386 or inside the 486.

| File | Contents |
|------|----------|
| `x86_cpu.h/.c` | The public API: the CPU object, its architectural state, the run loop, interrupts and exceptions |
| `x86_mem.h/.c` | The physical memory map: 4 KB pages with direct host pointers, slow handlers for the rest, write protection of pages holding decoded code |
| `x86_cache.c` | Blocks of decoded instructions (uops): lookup, building, chaining, invalidation by code writes, the arena |
| `x86_model.h/.c` | The CPU models as data: what the 486 DX adds to the 386 DX (EFLAGS and CR0 bits, its 387 inside, the queue, test registers, CPUID's answers, the costs of protected mode) |
| `x86_opmap.h/.c` | The opcode map as data: mnemonic, operands in Intel's notation, each model's cycle counts and the first model of each instruction |
| `x86_decode.h/.c` | The decoder, derived from the opcode map; shared by execution and disassembly |
| `x86_disasm.h/.c` | The disassembler (MASM style) |
| `x86_internal.h` | The CPU structure, lazy flags, memory access with limit checks (inline) |
| `x86_flags.c` | Lazy arithmetic flags, conditions |
| `x86_exec.c` | The handlers, one inline function per family instantiated per operand size and form, and the tables that choose them for a decoded instruction |
| `x86_paging.c` | Linear memory: the TLBs (supervisor and user), the page walk with its accessed and dirty bits and page faults, the slow paths of linear accesses, supervisor accesses, side-effect-free peeks for debuggers and services, translations and TLB invalidation for a monitor written in C |
| `x86_float.c` | The 387's arithmetic in software: 80-bit values, rounding, precision control, exceptions, conversions, transcendentals on 128-bit significands |
| `x86_fpu.c` | The 387: registers, stack and tags, control and status words, the instructions of D8-DF by tables, the environment and FSAVE/FRSTOR, FERR |
| `x86_task.c` | Task switches: JMP/CALL to a TSS or task gate, interrupts and exceptions through task gates, IRET with NT; 16 and 32-bit TSSs |
| `x86_protect.c` | Segmentation and protection: descriptors, segment loads and their checks, far transfers and call gates, interrupts and exceptions in every mode (IVT, IDT, stack switches through the TSS, V86 mode), the I/O permission bitmap, LAR/LSL/VERR/VERW/LLDT/LTR, CR0 |

Design notes:
- Nothing about an opcode is written twice: whether it has a ModR/M byte and
  which immediates follow are derived from the operands in the opcode map,
  the cycle counts come from the same entry, and the disassembler prints it.
- Nothing is decoded twice while a program runs: instructions become uops
  (handler specialized by operand size and register/memory form, register
  pointers for the address) in blocks chained to each other; the speed
  budget is in 07 §2 and test_x86 reports the speed on every run.
- Self-modifying code behaves as on the 386: the 16-byte prefetch queue
  keeps the old bytes after the instruction until a jump (07 §2).
- Execution breakpoints cost nothing while running: blocks end before
  them, so they are only looked at when a block is entered; changing them
  drops the decoded code of their pages only.
- Watches (a debugger's data, port and interrupt breakpoints,
  `x86_cpu_set_watches`) cost nothing either where they are not: a watched
  page loses the fast pointers of the accesses watched (as decoded code
  takes the write pointer), so only its accesses take the slow path, which
  tells the watcher and still reaches the memory by the page's host
  pointer; instruction fetches read the host pointer, not the watcher; IN
  and OUT look at one flag, interrupts at one more. A run stops after the
  instruction that met one (before a watched INT n). Measured: the speed
  test's figures are the same with and without them.
- Faults longjmp back to the run loop, which restores EIP and ESP and enters
  the exception, so every instruction restarts as on the real CPU. Far
  transfers build their stack frames in a copy of the stack segment and
  change registers only after the last check that can fault.
- Every linear access goes through the TLB of the current privilege, whose
  entries hold a host address for RAM and ROM: the fast path is one
  comparison of the tag with the page of the access's last byte (which
  also rules out crossing a page) and an add. Without paging the TLB maps
  pages to themselves (A20 applied), so real mode pays nothing for paging.
  Pages that hold decoded code lose their fast write tag in every entry
  that maps them (each physical page knows the entry that writes it, or
  that several may).
- Blocks are chained, and found again by a jump cache, by linear address
  under a key of the TLB's generation and privilege, so following them
  needs no translation; a CR3 load, paging or A20 switched make a new
  generation. Under paging a block keeps to its page.
- Segment checks cost one comparison: each segment register keeps the
  range of offsets it accepts for reads and for writes, derived from its
  descriptor cache and the mode (limit, expand-down, access rights, null
  selectors), so protected mode costs nothing more per access than real
  mode.
- Services written in C (HLE BIOS and DOS, D-004) are reached through the
  trap instruction `0F 3F iw`, valid only inside the range the machine gives
  (its ROM); anywhere else it is an invalid opcode, as on a 386.
