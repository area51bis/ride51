# rdp — the RIDE51 debug protocol

C99 (D-017). Prefix (D-030): `rdp_` / `Rdp` / `RDP_`. Depends on `core` and
`plat` (sockets) only: no emulator and no IDE code (D-050, 08 §3).

| File | Contents |
|------|----------|
| `rdp.h` | What an emulator offers: its description (registers, flags, address spaces, capabilities, fields, views, pointers), goals, stops, and the `RdpTarget` it implements |
| `rdp_wire.h/.c` | The wire format: payload writer and reader, framed messages on a socket |
| `rdp_server.h/.c` | The emulator's side: accepts the debugger, answers requests, runs the target in slices, sends events |
| `rdp_client.h/.c` | The debugger's side: requests that wait for their answers, events kept in order |
| `rdp_cond.h/.c` | Conditions of breakpoints: a small stack machine over numbers, the target's registers and memory, that the debugger compiles its expressions into |
| `rdp_screen.h/.c` | The emulator's screen in memory shared with the IDE: a header and three buffers of pixels, the newest swapped with the shown one by one atomic word (a triple buffer, no lock) |
| `rdp_translate.h/.c` | A target's TRANSLATE from a table: each row where the CPU's address goes in one space as the machine is paged now; the way back the first of the CPU's windows that goes there, for a CPU of 64 KB or another size (`msx_debug`, `sms_debug`, `nes_debug`, `snes_debug`) |
| `rdp_goals.h/.c` | The stepping goals every target shares (into, over, out, source-line ranges; interrupts and halts during steps; temporary breakpoints at a stack depth), over a few CPU operations a target gives (`RdpGoalOps`): used by `pc_debug` and `zx_debug` |

Design notes:
- Nothing per instruction crosses the socket: breakpoints and every
  stepping goal run in the emulator (08 §3); requests are batched.
- The emulator describes itself, so a debugger needs no code for any
  platform: registers of any width up to 128 bits, address spaces with
  segments or banks, flags, translation between spaces, and (version 2)
  named fields, views of them, and the pointers worth looking at.
- Version 3: breakpoints of every kind (execution, memory, I/O,
  interrupts) with a condition program and a hit rule, checked in the
  emulator by `rdp_goals` (the target only reports what its CPU met); hits
  counted there and asked for (HITS), told with each stop.
- Version 4: INPUT, the user's keys (by position) and mouse over the
  IDE's screen panel, taken while the target runs too, handed to the
  emulator's front (`rdp_server_set_input`); FRAME, an event with each new
  picture of the shared screen; `rdp_server_wait` answers requests without
  running (the emulator between frames). The client is used by one thread
  and no other waits on its connection (on Windows that held its requests
  up for seconds): the IDE takes the events every few milliseconds.
- Version 6: tracepoints, a breakpoint's trace (`rdp_cond.h`: what its
  message's expressions take) captured by `rdp_goals` instead of a stop,
  sent as a TRACE event while the goal goes on.
- Loopback only, with a token in HELLO; one debugger at a time.
