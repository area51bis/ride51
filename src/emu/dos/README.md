# emu/dos — the HLE DOS

Part of `pccore` (D-011). C99 (D-017). Prefix (D-030): `dos_` / `Dos` / `DOS_`.

Our own DOS kernel (07 §7, D-004, D-048 step 3), written in C behind trap
stubs in the BIOS ROM's free part. It boots from the BIOS's INT 19h and
runs the program of its configuration, or its own shell, C:\COMMAND.COM.

| File | Contents |
|------|----------|
| `dos.h/.c` | The object, the stubs of INT 20h-2Fh, frames and calls out, the INT 21h table, errors |
| `dos_mem.c` | Copies to and from guest memory; the MCB chain, INT 21h/48h-4Ah, 58h |
| `dos_path.c` | Canonical DOS paths, devices by name, current directories (CDS), FCB names (29h) |
| `dos_host.c` | Host directories mounted at DOS directories (whole drives or `C:\GAME`), the system drive's own root, listings, 8.3 names, the sandbox, find first/next |
| `dos_file.c` | Handles (JFT, SFT), files and directories, IOCTL |
| `dos_console.c` | CON, the character functions, INT 29h, Ctrl-C and INT 23h |
| `dos_process.c` | PSP, EXEC (.COM, MZ), termination, the root process and the boot |
| `dos_info.c` | List of Lists, devices, DPBs, country tables, date and time, small functions |
| `dos_config.c` | CONFIG.SYS: its lines read at boot (a table of keywords), the edit of its memory managers' lines |
| `dos_xmem.c` | Extended memory: the HMA and the pool above it, blocks of whole pages (for XMS and the DPMI host) |
| `dos_xms.c` | The XMS 3.0 driver (our HIMEM): INT 2Fh/43h, its entry point, A20, HMA, blocks, moves |
| `dos_dpmi.c` | The DPMI 0.9 host: INT 2Fh/1687h, the mode switch, its GDT/IDT/LDT/TSS, interrupts and exceptions (client handlers, reflection to real mode, exception handlers), switches between modes, real-mode callbacks, raw switches |
| `dos_dpmi31.c` | The host's INT 31h services |
| `dos_emm.c` | The EMM386 equivalent's V86 monitor: its tables, the DOS in V86 mode, interrupts reflected to the IVT, HLT and privileged instructions, A20 and DMA through its page tables, the pool of pages, upper memory blocks |
| `dos_ems.c` | EMS 4.0 on INT 67h: the EMMXXXX0 driver, the page frame, handles, maps, moves, names |
| `dos_vcpi.c` | VCPI 1.0 (INT 67h/DEh): pages, the switches to and from a client's protected mode |
| `dos_mouse.c` | The mouse driver: INT 33h over the BIOS's pointing device, its cursor |
| `dos_shell.c` | COMMAND.COM: a few bytes of program calling the ROM, the interpreter in C asking the DOS through INT 21h/10h/16h: its loop, helpers, the trap |
| `dos_shell_commands.c` | COMMAND.COM's internal commands, the running of programs |
| `dos_shell_batch.c` | Batch files: their lines, parameters and variables; CALL, FOR, GOTO, IF, PAUSE, REM, SHIFT |
| `dos_shell_edit.c` | COMMAND.COM's line editor (DOSKEY's, built in): editing keys, history, Tab completion |
| `dos_shell_internal.h` | The shell's state, its coroutines (DOS_SH_*), the helpers its files share |
| `dos_internal.h` | Shared internals: guest layout, frames, coroutine steps, errors |

Design notes:
- Structures programs read are in guest memory and kept exact: PSP, MCB
  chain, List of Lists, device chain, SFT, CDS, DPBs, InDOS, country
  tables. Host-side state (open host files, directory listings) is only
  what has no place there.
- A service runs on a frame holding the caller's registers. Services that
  call other interrupts (the console through INT 16h, 28h, 29h, 10h;
  Ctrl-C through INT 23h; the clock through INT 1Ah) are coroutines
  (`DOS_CO_*`): they set up the call, the DOS runs it on its own stack
  with a return to the resume stub, and the service goes on there.
- When a vector the DOS would call is still the DOS's or the BIOS's own,
  the DOS calls the BIOS in C instead (`bios_vector_is_own`), which gives
  the same result faster.
- EXEC keeps the parent's registers on the parent's stack and its stack in
  its PSP, as DOS does; no host state lives while a child runs.
- With the EMM386 equivalent the DOS runs in V86 mode: every guest access
  of the DOS goes through the page tables (dos_read_guest and the peeks),
  so services see the page frame and upper memory as programs do; the
  DPMI host's and VCPI's "real mode" is V86 mode (dos_emm_enter_real).
- DOS names come from host listings, never from what a program asks for,
  and every path is checked to really lie inside its mount.
- A drive is a tree of mounts: C:'s root is the DOS's own (COMMAND.COM)
  unless a directory is mounted at C:\ (then COMMAND.COM still shows in
  it); a mount at C:\GAME shows as a directory over whatever is there,
  and the directories leading to deeper mounts show too. Nothing can be
  made or changed where only mounts are, nor the mount points themselves.
