/*
 * emu/x86/x86_cpu.h - The x86 CPU core (07 §2, D-012, D-048).
 *
 * An interpreter of the 386 DX and the 486 DX (x86_model.h, chosen by
 * x86_cpu_set_model): the integer instruction set with 16 and 32-bit
 * operands and addresses in real, protected and V86 mode (segmentation
 * with every protection check, privilege levels, call gates, interrupts
 * and exceptions through the IVT or the IDT with their error codes, the
 * I/O permission bitmap), task switches, paging (with a TLB in front of
 * every access), port I/O, the A20 gate and each model's cycle counts; the
 * 387 beside a 386 when there is one (x86_cpu_set_fpu), inside the 486.
 *
 * The CPU knows nothing about the PC: memory comes from an X86MemMap, ports
 * and interrupt acknowledge from an X86Host, and services written in C (the
 * HLE BIOS and DOS, D-004) are reached through the trap instruction
 * `0F 3F iw`, honoured only inside the address range given to
 * x86_cpu_set_trap_range (elsewhere it is an invalid opcode, as on a 386).
 *
 * State: X86State is the architectural state. It is exact between calls to
 * x86_cpu_run and inside trap handlers (the arithmetic flags are computed
 * lazily while running). Segment registers are loaded with
 * x86_cpu_load_segment, which also sets their hidden part.
 *
 * Ownership: x86_cpu_create allocates the CPU; it borrows the memory map and
 * the host, which must outlive it. Thread-safety: none; a CPU runs on its
 * machine's emulation thread.
 */
#ifndef EMU_X86_X86_CPU_H
#define EMU_X86_X86_CPU_H

#include "core/defs.h"
#include "emu/x86/x86_float.h"
#include "emu/x86/x86_mem.h"
#include "emu/x86/x86_model.h"

CORE_EXTERN_C_BEGIN

/* General registers, in encoding order. */
enum { X86_EAX, X86_ECX, X86_EDX, X86_EBX, X86_ESP, X86_EBP, X86_ESI, X86_EDI };

/* Segment registers, in encoding order. */
enum { X86_ES, X86_CS, X86_SS, X86_DS, X86_FS, X86_GS, X86_SEG_COUNT };

#define X86_FLAG_CF   0x00000001u
#define X86_FLAG_PF   0x00000004u
#define X86_FLAG_AF   0x00000010u
#define X86_FLAG_ZF   0x00000040u
#define X86_FLAG_SF   0x00000080u
#define X86_FLAG_TF   0x00000100u
#define X86_FLAG_IF   0x00000200u
#define X86_FLAG_DF   0x00000400u
#define X86_FLAG_OF   0x00000800u
#define X86_FLAG_IOPL 0x00003000u
#define X86_FLAG_NT   0x00004000u
#define X86_FLAG_RF   0x00010000u
#define X86_FLAG_VM   0x00020000u
#define X86_FLAG_AC   0x00040000u   /* 486: alignment check */
#define X86_FLAG_ID   0x00200000u   /* 486 with CPUID: software can change it */

#define X86_CR0_PE 0x00000001u
#define X86_CR0_MP 0x00000002u
#define X86_CR0_EM 0x00000004u
#define X86_CR0_TS 0x00000008u
#define X86_CR0_ET 0x00000010u
#define X86_CR0_NE 0x00000020u   /* 486: FPU errors as #MF, not FERR */
#define X86_CR0_WP 0x00010000u   /* 486: levels 0-2 obey read-only pages */
#define X86_CR0_AM 0x00040000u   /* 486: EFLAGS.AC checks alignment at level 3 */
#define X86_CR0_NW 0x20000000u
#define X86_CR0_CD 0x40000000u
#define X86_CR0_PG 0x80000000u

/* Hidden part of a segment register (its descriptor cache). */
#define X86_SEG_ATTR_BIG 0x4000u   /* B/D bit: 32-bit stack or code */

typedef struct X86Segment {
    uint32_t base;
    uint32_t limit;      /* last valid offset */
    uint16_t selector;
    uint16_t attr;       /* descriptor bits 40-55 (type, S, DPL, P, AVL, B/D, G) */
} X86Segment;

typedef struct X86TableReg {
    uint32_t base;
    uint16_t limit;
} X86TableReg;

/* The 387 (D-015): physical registers R0-R7 (ST(i) is R((TOP + i) & 7)),
 * control, status (TOP in bits 11-13), tag (2 bits per physical register:
 * valid, zero, special, empty), and the last instruction's address,
 * opcode and operand. */
typedef struct X86FpuState {
    uint16_t control, status, tag;
    uint16_t opcode;
    uint32_t ip, dp;
    uint16_t cs, ds;
    X86F80   st[8];
} X86FpuState;

typedef struct X86State {
    uint32_t    regs[8];
    uint32_t    eip;
    uint32_t    eflags;
    X86Segment  seg[X86_SEG_COUNT];
    uint32_t    cr[5];           /* CR0, CR1 (reserved), CR2, CR3, CR4 (486) */
    uint32_t    dr[8];
    uint32_t    tr[8];           /* test registers TR6, TR7 */
    X86TableReg gdtr;
    X86TableReg idtr;
    X86Segment  ldtr;
    X86Segment  task;
    X86FpuState fpu;
} X86State;

/* 8-bit registers in encoding order, and their access in a register file
 * (for HLE services, which work on registers by name). */
enum { X86_AL, X86_CL, X86_DL, X86_BL, X86_AH, X86_CH, X86_DH, X86_BH };

CORE_INLINE unsigned x86_reg8(const uint32_t regs[8], unsigned r)
{
    return (regs[r & 3] >> ((r >> 2) * 8)) & 0xFF;
}

CORE_INLINE void x86_set_reg8(uint32_t regs[8], unsigned r, unsigned v)
{
    unsigned shift = (r >> 2) * 8;
    regs[r & 3] = (regs[r & 3] & ~(0xFFu << shift)) | ((v & 0xFFu) << shift);
}

CORE_INLINE unsigned x86_reg16(const uint32_t regs[8], unsigned r)
{
    return regs[r] & 0xFFFF;
}

CORE_INLINE void x86_set_reg16(uint32_t regs[8], unsigned r, unsigned v)
{
    regs[r] = (regs[r] & 0xFFFF0000u) | (v & 0xFFFFu);
}

typedef enum X86StopReason {
    X86_STOP_NONE,          /* the cycle budget ran out */
    X86_STOP_HALT,          /* HLT with interrupts disabled: nothing can wake it */
    X86_STOP_TRAP,          /* a trap handler asked to stop */
    X86_STOP_SHUTDOWN,      /* triple fault */
    X86_STOP_BREAK,         /* at an execution breakpoint, before its instruction */
    X86_STOP_WATCH,         /* a watch was met (x86_cpu_watch_hit) */
    X86_STOP_UNSUPPORTED    /* something not emulated yet */
} X86StopReason;

/* How an interrupt was raised: INT n, INT3 and INTO (they check the
 * gate's privilege); a hardware interrupt; an exception (which pushes its
 * error code in protected mode). */
typedef enum X86InterruptKind {
    X86_INT_SOFTWARE,
    X86_INT_EXTERNAL,
    X86_INT_EXCEPTION
} X86InterruptKind;

typedef enum X86TrapResult {
    X86_TRAP_CONTINUE,
    X86_TRAP_STOP
} X86TrapResult;

typedef struct X86Cpu X86Cpu;

/* The machine around the CPU. Every callback may be NULL: ports then read
 * all ones and ignore writes, and traps stop the CPU. */
typedef struct X86Host {
    void    *user;
    uint32_t (*port_in)(void *user, uint16_t port, unsigned size);
    void     (*port_out)(void *user, uint16_t port, uint32_t value, unsigned size);
    /* Acknowledges the interrupt asserted on INTR and gives its vector. */
    uint8_t  (*int_ack)(void *user);
    /* Runs the HLE service `number`; EIP is already after the trap. */
    X86TrapResult (*trap)(void *user, X86Cpu *cpu, uint16_t number);
    /* The 387's FERR: an unmasked exception is pending (a PC raises IRQ 13). */
    void     (*ferr)(void *user, bool asserted);
} X86Host;

X86Cpu *x86_cpu_create(X86MemMap *memory, const X86Host *host);
void    x86_cpu_destroy(X86Cpu *cpu);

/* Reset state of the 386: CS:IP = F000:FFF0 (base FFFF0000), A20 on;
 * CR0.ET set when a 387 is there, which is initialized. */
void x86_cpu_reset(X86Cpu *cpu);

/* A 387 beside the 386, or none (the default: ESC instructions then do
 * nothing, as with no coprocessor); a 486 DX has its own inside. Takes
 * effect at the next reset. */
void x86_cpu_set_fpu(X86Cpu *cpu, bool present);

/* The CPU model (x86_model.h; the 386 DX by default): its instructions,
 * flags, control registers and cycle counts. Takes effect at the next
 * reset. */
void x86_cpu_set_model(X86Cpu *cpu, X86Model model);
X86Model x86_cpu_model(const X86Cpu *cpu);

X86State       *x86_cpu_state(X86Cpu *cpu);
const X86State *x86_cpu_state_const(const X86Cpu *cpu);

/* After a service written in C changed the state by hand (CR0, EFLAGS,
 * the segment registers' caches, CS:EIP) inside a trap or between runs:
 * the CPU takes its mode from CR0 and EFLAGS.VM, its privilege from CS's
 * RPL in protected mode, and checks segments by their new caches. */
void x86_cpu_sync(X86Cpu *cpu);

/* The last interrupt or exception the CPU entered and how it was raised:
 * a host that serves several kinds through one gate tells them apart (the
 * vectors of IRQ 0-7 are those of exceptions 8-15 on a PC). */
void x86_cpu_last_interrupt(const X86Cpu *cpu, unsigned *vector, X86InterruptKind *kind);

/* Loads a segment register for a service written in C, in the current
 * mode: real mode as a MOV (base = selector * 16, the limit kept), V86
 * mode the same with a 64 KB limit, protected mode from the selector's
 * descriptor without privilege checks (null when it has none). */
void x86_cpu_load_segment(X86Cpu *cpu, unsigned seg, uint16_t selector);
/* All six at once (ES, CS, SS, DS, FS, GS), the mode looked at once. */
void x86_cpu_load_segments(X86Cpu *cpu, const uint16_t selectors[X86_SEG_COUNT]);

/* Runs until `cycles` CPU cycles have been spent (the last instruction may
 * overrun it) or something stops it. x86_cpu_run(cpu, 1) executes exactly
 * one instruction, one iteration of a repeated string instruction, or the
 * entry into one interrupt. */
X86StopReason x86_cpu_run(X86Cpu *cpu, int64_t cycles);

/* Cycles executed since the CPU was made (a reset does not clear them:
 * they are the machine's time). Exact also during a run (from a
 * port or trap handler): it then includes the instruction being executed,
 * whose cycles are counted when it starts. */
uint64_t x86_cpu_cycles(const X86Cpu *cpu);

/* Makes the current run end once the cycle count reaches `cycles` (after
 * the instruction that reaches it), if that is sooner than its budget: a
 * device called during the run scheduled something earlier. Outside a run
 * it does nothing. */
void x86_cpu_limit_run(X86Cpu *cpu, uint64_t cycles);

/* The INTR line, driven by the interrupt controller. */
void x86_cpu_set_intr(X86Cpu *cpu, bool asserted);

/* The A20 gate: when off, linear address bit 20 is forced to zero. */
void x86_cpu_set_a20(X86Cpu *cpu, bool enabled);
bool x86_cpu_a20(const X86Cpu *cpu);

/* Linear address range [first, last] where `0F 3F iw` calls the trap
 * handler. Empty (the default) means the instruction is always invalid. */
void x86_cpu_set_trap_range(X86Cpu *cpu, uint32_t first, uint32_t last);

/* ---- Debugging -------------------------------------------------------------- */

/* Execution breakpoints, at the physical addresses where instructions
 * start; replaces the set. The CPU stops with X86_STOP_BREAK before
 * running an instruction at one. Decoded blocks end before breakpoints, so
 * they are only looked at when a block is entered: they cost nothing per
 * instruction. Changing them drops the decoded code of the pages they are
 * in. */
void x86_cpu_set_breakpoints(X86Cpu *cpu, const uint32_t *physical, size_t count);

/* The instruction at CS:EIP runs even if a breakpoint or an interrupt
 * watch is there (going on from a stop at it). */
void x86_cpu_skip_breakpoint(X86Cpu *cpu);

/* Watches: a debugger's data, port and interrupt breakpoints. A run stops with X86_STOP_WATCH
 *   memory     after an instruction (or an iteration of a repeated one) that read or wrote
 *              physical bytes [first, last], or after a service that wrote there directly
 *              (x86_memmap_touch); their pages take the slow path, the others pay nothing;
 *   port       after an IN or OUT (also INS and OUTS) of ports [first, last];
 *   interrupt  of vectors [first, last]: before the INT n, INT3 or INTO instruction (CS:EIP
 *              still at it), and at the handler of a hardware interrupt or an exception.
 * Accesses made between runs (a debugger's) are not watched. Replaces the set. */
typedef enum X86WatchKind {
    X86_WATCH_MEMORY,
    X86_WATCH_PORT,
    X86_WATCH_INTERRUPT,
    X86_WATCH_MODE      /* after a far transfer into 32-bit code of another selector (CS:EIP
                         * at its first instruction) */
} X86WatchKind;

typedef struct X86Watch {
    uint8_t  kind;      /* X86WatchKind */
    uint8_t  access;    /* memory and ports: X86_PAGE_WATCH_READ (IN), _WRITE (OUT) */
    uint32_t first, last;
} X86Watch;

void x86_cpu_set_watches(X86Cpu *cpu, const X86Watch *list, size_t count);

/* The watch that stopped the last run (X86_STOP_WATCH): its index in the set, and the
 * address, port or vector it met. False when none did. */
bool x86_cpu_watch_hit(const X86Cpu *cpu, size_t *index, uint32_t *where, bool *write);

/* What the instruction at CS:EIP does to the flow of the program, for
 * stepping over and out. */
typedef enum X86Flow {
    X86_FLOW_NEXT,     /* goes on after it, or jumps */
    X86_FLOW_CALL,     /* comes back after it: CALL, INT, INTO, a repeated string op */
    X86_FLOW_RETURN    /* RET, RETF, IRET */
} X86Flow;

/* *length gets the instruction's length. */
X86Flow x86_cpu_flow(const X86Cpu *cpu, unsigned *length);
/* The same for the instruction at `eip` from `base` (its segment's), 32-bit code or not. */
X86Flow x86_cpu_flow_at(const X86Cpu *cpu, uint32_t base, uint32_t eip, bool code32,
                        unsigned *length);

/* Disassembles the instruction at CS-relative `eip` of the code segment
 * with base `base` (16 or 32-bit code); its length (0: undecodable). */
size_t x86_cpu_disassemble(const X86Cpu *cpu, uint32_t base, uint32_t eip, bool code32,
                           char *out, size_t out_size);

/* Hardware interrupts delivered since the CPU was made (a debugger that
 * steps sees whether one came in before the instruction). */
uint64_t x86_cpu_interrupts(const X86Cpu *cpu);

/* True while halted (HLT) waiting for an interrupt. */
bool x86_cpu_halted(const X86Cpu *cpu);

/* Leaves the halted state without an interrupt (a debugger that moves EIP). */
void x86_cpu_wake(X86Cpu *cpu);

/* Enters the halted state as HLT does (a V86 monitor emulating the HLT
 * that faulted): it waits for an interrupt, or stops the CPU for good when
 * interrupts are disabled. */
void x86_cpu_halt(X86Cpu *cpu);

/* What the cache of decoded instructions has done since the CPU was made
 * (for tests and measurements). */
typedef struct X86CacheStats {
    uint64_t blocks_built;
    uint64_t instructions_decoded;
    uint64_t blocks_dropped;      /* by writes to their code */
    uint64_t invalidations;       /* pages whose code was written */
    uint64_t flushes;             /* the whole cache emptied (full) */
} X86CacheStats;

const X86CacheStats *x86_cpu_cache_stats(const X86Cpu *cpu);

/* Reads and writes guest memory at a linear address as the CPU sees it
 * (through the page tables, A20 applied), for HLE services and debuggers.
 * No fault is raised and the page tables are not changed: a page that is
 * not present reads FFh and ignores writes. */
uint8_t  x86_cpu_peek8(const X86Cpu *cpu, uint32_t linear);
uint16_t x86_cpu_peek16(const X86Cpu *cpu, uint32_t linear);
uint32_t x86_cpu_peek32(const X86Cpu *cpu, uint32_t linear);
void     x86_cpu_poke8(X86Cpu *cpu, uint32_t linear, uint8_t value);
void     x86_cpu_poke16(X86Cpu *cpu, uint32_t linear, uint16_t value);
void     x86_cpu_poke32(X86Cpu *cpu, uint32_t linear, uint32_t value);

/* Where selector `selector` points as the CPU's mode sees it, for debuggers (no fault, no
 * accessed bit): real and V86 mode, selector * 16 with 64 KB, 16-bit; protected mode, its
 * descriptor's base, limit and B/D bit. False when it has no descriptor. */
bool x86_cpu_selector(const X86Cpu *cpu, uint16_t selector, uint32_t *base, uint32_t *limit,
                      bool *big);

/* The physical address of `linear` as the CPU sees it (page tables, A20),
 * without faulting; false when its page is not present. */
bool x86_cpu_physical(const X86Cpu *cpu, uint32_t linear, uint32_t *physical);

/* A service written in C changed the page tables in memory (or CR3 by
 * hand): the CPU forgets the translation of one linear page, or all of
 * them (a TLB flush, as a load of CR3 does). */
void x86_cpu_invalidate_page(X86Cpu *cpu, uint32_t linear);
void x86_cpu_flush_tlb(X86Cpu *cpu);

CORE_EXTERN_C_END

#endif /* EMU_X86_X86_CPU_H */
