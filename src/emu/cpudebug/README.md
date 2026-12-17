# emu/cpudebug — a machine's debug target, the part every CPU shares

Library `cpudebug`. C99 (D-017). Prefix (D-030): `cpu_debug_` / `CpuDebug` / `CPU_DEBUG_`.

What every machine's debug target (D-050) has whatever its CPU: disassembly from the
memory the CPU sees (by the CPU's decoder), the position, the goals (`rdp_goals`) over the
CPU's operations, execution breakpoints as the machine's, memory, port and interrupt
breakpoints as its watches (`emu/common/emu_watch`). A CPU's part (`z80debug`,
`m6502debug`, `w65816debug`) embeds a `CpuDebug` first and a machine's target that part
first. Addresses are the CPU's, masked by `address_mask` (64 KB; the 65816's 16 MB).

| File | Contents |
|------|----------|
| `cpu_debug.h/.c` | `CpuDebug`: the target's disassembly, position and run; the goals' code addresses, breakpoints, watches and execution; other CPUs of the target (`cpu_debug_add_cpu`, `cpu_debug_select`: the Mega Drive's Z80) |
