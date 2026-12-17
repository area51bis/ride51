/*
 * emu/md/md_z80.h - The Mega Drive's Z80 and its bus (21 §1, D-149 step 4).
 *
 * The Z80 (emu/z80) at a fifteenth of the master clock, its time kept
 * apart and caught up to the 68000's: after each slice the 68000 runs, and
 * before the 68000 or an event touches it (its space, BUSREQ, RESET, /INT).
 * It runs while out of reset and its bus is not asked for; asked, it gives
 * the bus once its instruction ends (BUSACK then reads 0).
 *
 * While it runs the two go in step: the 68000 an instruction at a time, the
 * Z80 caught up after each; so each sees the other as it was within an
 * instruction of the 68000's. Each access through its window takes the
 * 68000's bus: the Z80 waits 3 T-states more (and while a DMA holds the
 * bus), the 68000 loses 11 cycles (the hardware's, as measured: 9 to 11).
 *
 * Its space, as it and the 68000 (A00000h-A0FFFFh, with the bus) see it:
 *   0000h-3FFFh  its 8 KB of RAM, mirrored once
 *   4000h-5FFFh  the YM2612, its four ports mirrored (held in reset with the
 *                Z80: written to nothing, read as 0)
 *   6000h-60FFh  the bank register: a write shifts its bit 0 into A23
 *   7F00h-7F1Fh  the VDP's ports (the Z80's; the PSG among them)
 *   8000h-FFFFh  the Z80's window on the 68000's space (32 KB at the bank);
 *                open bus from the 68000
 * The rest reads FFh. Its RAM's page is hooked to keep both halves alike;
 * the others are hooked to their devices.
 *
 * VINT asserts its /INT for a line.
 *
 * Thread-safety: none; the machine's thread.
 */
#ifndef EMU_MD_MD_Z80_H
#define EMU_MD_MD_Z80_H

CORE_EXTERN_C_BEGIN

/* When the Z80's `t` is now. */
CORE_INLINE EmuTime md_z80_now(const MdMachine *m)
{
    return m->z80_base + (EmuTime)m->z80.t * MD_Z80_UNIT;
}

/* Running: out of reset, its bus not asked for. The machine then runs the 68000 an
 * instruction at a time, the Z80 caught up after each. */
CORE_INLINE bool md_z80_running(const MdMachine *m)
{
    return !m->z80_reset && !m->z80_busreq;
}

/* The CPU made (once, after the scheduler) and the machine's reset: held in reset (the
 * YM2612 with it), its bus not asked, the bank 0, /INT released. */
void md_z80_init(MdMachine *m);
void md_z80_reset(MdMachine *m);

/* Run (or, held, its time passed) up to `now`. */
void md_z80_catch_up(MdMachine *m, EmuTime now);

/* VINT at `now`: its /INT for a line. */
void md_z80_vint(MdMachine *m, EmuTime now);

/* A byte of its RAM written (both halves). */
void md_z80_ram_write(MdMachine *m, uint16_t address, uint8_t value);

/* A debugger's: its breakpoints (marks: the machine's run stops before their instruction,
 * EMU_STOP_OTHER_CPU); its next instruction made alone, the run then stopping
 * (EMU_STOP_OTHER_CPU); a byte of its space as it would read it, without effects (the
 * YM2612, the bank register and the VDP's ports FFh), and written where it is memory (its
 * RAM, and through its window where the 68000 writes memory). Stopped, it stays there
 * (within an instruction of the 68000's) till the next run. */
void    md_z80_set_breakpoint(MdMachine *m, uint16_t address, bool on);
void    md_z80_step(MdMachine *m);
uint8_t md_z80_peek(const MdMachine *m, uint16_t address);
void    md_z80_poke(MdMachine *m, uint16_t address, uint8_t value);

/* Its watches (copied; none: count 0): memory by its addresses (its reads and writes, not its
 * fetches), interrupts by z80_watch.h's vectors; one met stops the run after its instruction
 * (EMU_STOP_OTHER_CPU), md_z80_watch_hit telling which. */
void md_z80_set_watches(MdMachine *m, const EmuWatch *watches, unsigned count);
bool md_z80_watch_hit(const MdMachine *m, unsigned *index);

/* The 68000's handlers: A00000h-A0FFFFh, BUSREQ (A11100h), RESET (A11200h). */
uint16_t md_z80_bus_read(MdMachine *m, uint32_t address, unsigned flags);
void     md_z80_bus_write(MdMachine *m, uint32_t address, uint16_t value, unsigned flags);
uint16_t md_z80_busreq_read(MdMachine *m, uint32_t address, unsigned flags);
void     md_z80_busreq_write(MdMachine *m, uint32_t address, uint16_t value, unsigned flags);
void     md_z80_reset_write(MdMachine *m, uint32_t address, uint16_t value, unsigned flags);

CORE_EXTERN_C_END

#endif /* EMU_MD_MD_Z80_H */
