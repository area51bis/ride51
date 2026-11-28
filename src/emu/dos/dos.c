/*
 * emu/dos/dos.c - The DOS object, its stubs, and how services are called.
 *
 * Every DOS interrupt (20h-2Fh) points at a stub in the ROM: the trap of
 * its vector, then IRET. The trap takes the caller's registers into a
 * frame, runs the service and gives the registers back; the IRET returns
 * to the caller. A service that calls another interrupt (the console)
 * returns DOS_CALL: the CPU goes to that vector on the DOS's own stack
 * with a return to the resume stub, whose trap goes on with the service.
 */
#include "emu/dos/dos_internal.h"

#include "core/alloc.h"
#include "core/assert.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* ---- Services ------------------------------------------------------------- */

static DosStatus int21_null(Dos *d, DosFrame *f)
{
    CORE_UNUSED(d);
    dos_set_r8(f, X86_AL, 0);   /* CP/M leftovers and unknown functions */
    return DOS_DONE;
}

/* File Control Block functions: not supported yet; their failure code. */
static DosStatus int21_fcb(Dos *d, DosFrame *f)
{
    CORE_UNUSED(d);
    dos_set_r8(f, X86_AL, 0xFF);
    return DOS_DONE;
}

static const DosService INT21[256] = {
    [0x00] = dos_int21_terminate_old, [0x01] = dos_int21_read_echo,
    [0x02] = dos_int21_write_char,    [0x03] = dos_int21_aux_in,
    [0x04] = dos_int21_nothing,       [0x05] = dos_int21_nothing,
    [0x06] = dos_int21_direct_io,     [0x07] = dos_int21_read_raw,
    [0x08] = dos_int21_read_key,      [0x09] = dos_int21_write_string,
    [0x0A] = dos_int21_read_line,     [0x0B] = dos_int21_input_status,
    [0x0C] = dos_int21_flush_input,   [0x0D] = dos_int21_disk_reset,
    [0x0E] = dos_int21_select_drive,  [0x0F] = int21_fcb,
    [0x10] = int21_fcb, [0x11] = int21_fcb, [0x12] = int21_fcb, [0x13] = int21_fcb,
    [0x14] = int21_fcb, [0x15] = int21_fcb, [0x16] = int21_fcb, [0x17] = int21_fcb,
    [0x19] = dos_int21_current_drive, [0x1A] = dos_int21_set_dta,
    [0x1B] = dos_int21_drive_info,    [0x1C] = dos_int21_drive_info,
    [0x1F] = dos_int21_dpb,
    [0x21] = int21_fcb, [0x22] = int21_fcb, [0x23] = int21_fcb, [0x24] = int21_fcb,
    [0x25] = dos_int21_set_vector,    [0x26] = dos_int21_create_psp,
    [0x27] = int21_fcb, [0x28] = int21_fcb,
    [0x29] = dos_int21_parse_name,    [0x2A] = dos_int21_get_date,
    [0x2B] = dos_int21_set_date,      [0x2C] = dos_int21_get_time,
    [0x2D] = dos_int21_set_time,      [0x2E] = dos_int21_set_verify,
    [0x2F] = dos_int21_get_dta,       [0x30] = dos_int21_version,
    [0x31] = dos_int21_keep,          [0x32] = dos_int21_dpb,
    [0x33] = dos_int21_break,         [0x34] = dos_int21_indos,
    [0x35] = dos_int21_get_vector,    [0x36] = dos_int21_free_space,
    [0x37] = dos_int21_switch_char,   [0x38] = dos_int21_country,
    [0x39] = dos_int21_mkdir,         [0x3A] = dos_int21_rmdir,
    [0x3B] = dos_int21_chdir,         [0x3C] = dos_int21_create,
    [0x3D] = dos_int21_open,          [0x3E] = dos_int21_close,
    [0x3F] = dos_int21_read,          [0x40] = dos_int21_write,
    [0x41] = dos_int21_delete,        [0x42] = dos_int21_seek,
    [0x43] = dos_int21_attributes,    [0x44] = dos_int21_ioctl,
    [0x45] = dos_int21_dup,           [0x46] = dos_int21_dup2,
    [0x47] = dos_int21_getcwd,        [0x48] = dos_int21_alloc,
    [0x49] = dos_int21_free,          [0x4A] = dos_int21_resize,
    [0x4B] = dos_int21_exec,          [0x4C] = dos_int21_exit,
    [0x4D] = dos_int21_return_code,   [0x4E] = dos_int21_find_first,
    [0x4F] = dos_int21_find_next,     [0x50] = dos_int21_set_psp,
    [0x51] = dos_int21_get_psp,       [0x52] = dos_int21_lol,
    [0x54] = dos_int21_get_verify,    [0x55] = dos_int21_child_psp,
    [0x56] = dos_int21_rename,        [0x57] = dos_int21_file_time,
    [0x58] = dos_int21_strategy,      [0x59] = dos_int21_ext_error,
    [0x5A] = dos_int21_create_temp,   [0x5B] = dos_int21_create_new,
    [0x5D] = dos_int21_network,       [0x5E] = dos_int21_network,
    [0x5F] = dos_int21_network,       [0x60] = dos_int21_truename,
    [0x62] = dos_int21_get_psp,       [0x63] = dos_int21_dbcs,
    [0x65] = dos_int21_country_ext,   [0x66] = dos_int21_code_page,
    [0x67] = dos_int21_handle_count,  [0x68] = dos_int21_commit,
    [0x6A] = dos_int21_commit,        [0x6C] = dos_int21_open_ext,
    [0x71] = dos_int21_lfn,
};

/* INT 2Fh, the multiplex interrupt: the services of the DOS's own
 * resident parts by AH. The others leave the registers as they are (AL
 * unchanged: nothing installed). */
static const DosService INT2F[256] = {
    [0x16] = dos_int2f_dpmi,
    [0x43] = dos_int2f_xms,
};

static DosStatus int2f(Dos *d, DosFrame *f)
{
    DosService fn = INT2F[dos_r8(f, X86_AH)];
    CORE_UNUSED(d);
    if (fn == NULL) {
        return DOS_DONE;
    }
    f->fn = fn;
    return DOS_AGAIN;
}

/* INT 21h: the function in AH; with BREAK on, any call sees Ctrl-C. */
static DosStatus int21(Dos *d, DosFrame *f)
{
    DosService fn = INT21[dos_r8(f, X86_AH)];
    if (d->break_on && dos_break_pending(d)) {
        return DOS_BREAK;
    }
    f->fn = fn != NULL ? fn : int21_null;
    return DOS_AGAIN;
}

typedef struct Vector {
    uint8_t    vector;
    DosService service;   /* NULL: the stub is not a trap */
    uint16_t   handler;   /* ROM offset the vector points at */
    bool       retf;      /* the stub ends with RETF (INT 25h, 26h) */
} Vector;

static const Vector VECTORS[] = {
    { 0x20, dos_int21_terminate_old, 0, false },
    { 0x21, int21, 0, false },
    { 0x22, NULL, DR_HALT, false },
    { 0x23, NULL, DR_INT23, false },
    { 0x24, NULL, DR_INT24, false },
    { 0x25, dos_int25, 0, true },
    { 0x26, dos_int25, 0, true },
    { 0x27, dos_int27, 0, false },
    { 0x28, NULL, DR_IRET, false },
    { 0x29, dos_int29, 0, false },
    { 0x2A, NULL, DR_IRET, false },
    { 0x2B, NULL, DR_IRET, false },
    { 0x2C, NULL, DR_IRET, false },
    { 0x2D, NULL, DR_IRET, false },
    { 0x2E, NULL, DR_IRET, false },
    { 0x2F, int2f, 0, false },
};

static const Vector *vector_of(unsigned number)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(VECTORS); i++) {
        if (VECTORS[i].vector == number) {
            return &VECTORS[i];
        }
    }
    return NULL;
}

/* ---- Stubs ----------------------------------------------------------------- */

static void put_trap(uint8_t *p, unsigned number)
{
    p[0] = 0x0F;
    p[1] = 0x3F;
    p[2] = (uint8_t)number;
    p[3] = (uint8_t)(number >> 8);
}

/* Writes the stubs into the ROM and points the vectors at them. */
static void install_stubs(Dos *d)
{
    uint8_t *rom = d->m->rom;
    size_t i;
    memset(rom + BIOS_ROM_FREE_FIRST, 0, DR_END - BIOS_ROM_FREE_FIRST);
    for (i = 0; i < CORE_ARRAY_COUNT(VECTORS); i++) {
        const Vector *v = &VECTORS[i];
        unsigned stub = DR_INT + (v->vector - 0x20u) * 6u;
        if (v->service != NULL) {
            put_trap(rom + stub, DOS_TRAP_INT + v->vector);
            rom[stub + 4] = v->retf ? 0xCB : 0xCF;
        }
        dos_poke16(d, v->vector * 4u, v->service != NULL ? stub : v->handler);
        dos_poke16(d, v->vector * 4u + 2, BIOS_SEG);
    }
    put_trap(rom + DR_RESUME, DOS_TRAP_RESUME);
    rom[DR_RESUME + 4] = 0xCF;
    put_trap(rom + DR_BREAK_BACK, DOS_TRAP_BREAK);
    rom[DR_BREAK_BACK + 4] = 0xCF;
    put_trap(rom + DR_HALT, DOS_TRAP_HALT);
    rom[DR_HALT + 4] = 0xEB;   /* jmp short DR_HALT: stays stopped */
    rom[DR_HALT + 5] = 0xFA;
    rom[DR_CASE_MAP] = 0xCB;   /* retf */
    rom[DR_INT23] = 0xF9;      /* stc */
    rom[DR_INT23 + 1] = 0xCB;  /* retf: abort the program */
    rom[DR_INT24] = 0xB0;      /* mov al, 3 */
    rom[DR_INT24 + 1] = 0x03;  /* fail the call */
    rom[DR_INT24 + 2] = 0xCF;  /* iret */
    rom[DR_IRET] = 0xCF;
    put_trap(rom + DR_MOUSE_INT, DOS_TRAP_MOUSE);
    rom[DR_MOUSE_INT + 4] = 0xCF;
    {   /* push bp; mov bp,sp; trap; jz +4; call far [DG_MOUSE_EVENT]; pop bp; retf */
        static const uint8_t PACKET[] = { 0x55, 0x89, 0xE5, 0, 0, 0, 0, 0x74, 0x04, 0xFF, 0x1E,
                                          DG_MOUSE_EVENT, 0x00, 0x5D, 0xCB };
        memcpy(rom + DR_MOUSE_PACKET, PACKET, sizeof(PACKET));
        put_trap(rom + DR_MOUSE_PACKET + 3, DOS_TRAP_MOUSE_PACKET);
    }
    put_trap(rom + DR_SHELL, DOS_TRAP_SHELL);
    rom[DR_SHELL + 4] = 0xCB;   /* retf */
    put_trap(rom + DR_SHELL_START, DOS_TRAP_SHELL_START);
    rom[DR_SHELL_START + 4] = 0xCB;
    x86_memmap_touch(&d->m->memory, PC_ROM_BASE + BIOS_ROM_FREE_FIRST,
                     DR_END - BIOS_ROM_FREE_FIRST);
}

bool dos_vector_is_own(const Dos *d, unsigned vector)
{
    const Vector *v = vector_of(vector);
    uint16_t offset = (uint16_t)(v->service != NULL ? DR_INT + (vector - 0x20u) * 6u : v->handler);
    return dos_peek16(d, vector * 4u) == offset && dos_peek16(d, vector * 4u + 2) == BIOS_SEG;
}

/* ---- Frames -------------------------------------------------------------- */

static void set_indos(Dos *d)
{
    dos_poke8(d, dos_linear(DOS_SEG, DG_INDOS), d->depth);
}

static void leave(Dos *d, const DosFrame *f)
{
    if (d->depth > 0 && &d->frames[d->depth - 1] == f) {
        d->depth--;
    }
    set_indos(d);
}

/* The caller gets the frame's registers back; the stub's IRET returns. */
static void give_back(Dos *d, DosFrame *f, bool live_flags)
{
    X86State *s = x86_cpu_state(d->cpu);
    unsigned i;
    for (i = 0; i < 8; i++) {
        if (i != X86_ESP) {
            s->regs[i] = f->r.r[i];
        }
    }
    x86_cpu_load_segment(d->cpu, X86_DS, f->r.ds);
    x86_cpu_load_segment(d->cpu, X86_ES, f->r.es);
    x86_cpu_load_segment(d->cpu, X86_SS, f->ss);
    x86_set_reg16(s->regs, X86_ESP, f->sp);
    if (f->flags_mask != 0 || live_flags) {
        uint32_t at = dos_linear(f->ss, f->sp + 4u);
        uint16_t flags = dos_peek16(d, at);
        flags = (uint16_t)((flags & ~f->flags_mask) | f->flags_value);
        if (live_flags) {
            s->eflags = (s->eflags & 0xFFFF0000u) | flags;
        } else {
            dos_poke16(d, at, flags);
        }
    }
}

static X86TrapResult run(Dos *d, DosFrame *f)
{
    for (;;) {
        DosStatus status = f->fn(d, f);
        switch (status) {
        case DOS_AGAIN:
            continue;
        case DOS_BREAK:
            f->fn = dos_break;
            memset(f->pc, 0, sizeof(f->pc));
            continue;
        case DOS_CALL:
            return X86_TRAP_CONTINUE;
        case DOS_DONE:
            give_back(d, f, f->fn == dos_int25);
            leave(d, f);
            return X86_TRAP_CONTINUE;
        case DOS_JUMP:
            leave(d, f);
            return X86_TRAP_CONTINUE;
        case DOS_STOP:
            leave(d, f);
            return X86_TRAP_STOP;
        }
    }
}

static void take_registers(Dos *d, DosRegs *r)
{
    const X86State *s = x86_cpu_state_const(d->cpu);
    memcpy(r->r, s->regs, sizeof(r->r));
    r->ds = s->seg[X86_DS].selector;
    r->es = s->seg[X86_ES].selector;
}

/* A DOS interrupt: a new frame for its service. */
static X86TrapResult enter(Dos *d, DosService service)
{
    X86State *s = x86_cpu_state(d->cpu);
    DosFrame *f;
    if (d->depth == DOS_DEPTH) {
        /* Hooks calling the DOS too deep: fail the call. */
        uint32_t at = dos_linear(s->seg[X86_SS].selector, x86_reg16(s->regs, X86_ESP) + 4u);
        x86_set_reg16(s->regs, X86_EAX, DE_FUNCTION);
        dos_poke16(d, at, dos_peek16(d, at) | X86_FLAG_CF);
        return X86_TRAP_CONTINUE;
    }
    f = &d->frames[d->depth++];
    set_indos(d);
    f->fn = service;
    take_registers(d, &f->in);
    f->r = f->in;
    f->ss = s->seg[X86_SS].selector;
    f->sp = (uint16_t)x86_reg16(s->regs, X86_ESP);
    f->flags_mask = f->flags_value = 0;
    memset(f->pc, 0, sizeof(f->pc));
    return run(d, f);
}

void dos_call_out(Dos *d, DosFrame *f, unsigned vector)
{
    X86State *s = x86_cpu_state(d->cpu);
    unsigned index = (unsigned)(f - d->frames);
    uint16_t sp = (uint16_t)(DG_STACKS + DOS_STACK_SIZE * (index + 1));
    unsigned i;
    for (i = 0; i < 8; i++) {
        if (i != X86_ESP) {
            s->regs[i] = f->in.r[i];
        }
    }
    x86_set_reg16(s->regs, X86_EAX, f->call_ax);
    x86_set_reg16(s->regs, X86_EBX, f->call_bx);
    x86_set_reg16(s->regs, X86_ECX, f->call_cx);
    x86_set_reg16(s->regs, X86_EDX, f->call_dx);
    x86_cpu_load_segment(d->cpu, X86_DS, f->in.ds);
    x86_cpu_load_segment(d->cpu, X86_ES, f->in.es);
    x86_cpu_load_segment(d->cpu, X86_SS, DOS_SEG);
    /* As INT would: flags, CS, IP of the resume stub; interrupts are on
     * while the DOS waits, as on a real one. */
    sp = (uint16_t)(sp - 6);
    dos_poke16(d, dos_linear(DOS_SEG, sp + 4u),
               ((s->eflags | X86_FLAG_IF) & ~X86_FLAG_TF) & 0xFFFF);
    dos_poke16(d, dos_linear(DOS_SEG, sp + 2u), BIOS_SEG);
    dos_poke16(d, dos_linear(DOS_SEG, sp), DR_RESUME);
    x86_set_reg16(s->regs, X86_ESP, sp);
    s->eflags &= ~(X86_FLAG_IF | X86_FLAG_TF);
    x86_cpu_load_segment(d->cpu, X86_CS, dos_peek16(d, vector * 4u + 2));
    s->eip = dos_peek16(d, vector * 4u);
}

/* A call made by a service has returned. The stack it returned on tells
 * whose call it was (frames left by a hook that never returned go). */
static X86TrapResult resume(Dos *d)
{
    X86State *s = x86_cpu_state(d->cpu);
    unsigned sp = x86_reg16(s->regs, X86_ESP);
    DosFrame *f;
    if (s->seg[X86_SS].selector == DOS_SEG && sp > DG_STACKS && sp <= DG_END) {
        unsigned index = (sp - DG_STACKS) / DOS_STACK_SIZE - 1;
        if (index < d->depth) {
            d->depth = index + 1;
        }
    }
    if (d->depth == 0) {
        return X86_TRAP_STOP;   /* nothing waits: the stub was reached by hand */
    }
    f = &d->frames[d->depth - 1];
    set_indos(d);
    f->ret_ax = (uint16_t)x86_reg16(s->regs, X86_EAX);
    f->ret_flags = s->eflags;
    return run(d, f);
}

static X86TrapResult trap(void *user, PcMachine *m, uint16_t number)
{
    Dos *d = (Dos *)user;
    const Vector *v;
    CORE_UNUSED(m);
    switch (number) {
    case DOS_TRAP_RESUME: return resume(d);
    case DOS_TRAP_BREAK:  return dos_break_return(d);
    case DOS_TRAP_HALT:   return X86_TRAP_STOP;
    case DOS_TRAP_MOUSE:  dos_mouse_int33(d); return X86_TRAP_CONTINUE;
    case DOS_TRAP_MOUSE_PACKET: dos_mouse_packet(d); return X86_TRAP_CONTINUE;
    case DOS_TRAP_SHELL:  return dos_shell_trap(d, false);
    case DOS_TRAP_SHELL_START: return dos_shell_trap(d, true);
    case DOS_TRAP_XMS:    dos_xms_call(d); return X86_TRAP_CONTINUE;
    case DOS_TRAP_EMS:    dos_ems_call(d); return X86_TRAP_CONTINUE;
    case DOS_TRAP_EMS_BACK: return dos_ems_back(d);
    case DOS_TRAP_EMM_GATE: return dos_emm_gate(d);
    case DOS_TRAP_VCPI_PM: return dos_vcpi_pm(d);
    default: break;
    }
    if (number >= DOS_TRAP_DPMI_SWITCH && number < DOS_TRAP_DPMI_CALLBACK + DPMI_CALLBACKS) {
        return dos_dpmi_trap(d, number);
    }
    v = vector_of(number - DOS_TRAP_INT);
    if (v == NULL || v->service == NULL) {
        return X86_TRAP_STOP;
    }
    return enter(d, v->service);
}

/* Restarts a call as if just made (INT 23h asked for it). */
X86TrapResult dos_restart_int21(Dos *d)
{
    return enter(d, int21);
}

DosStatus dos_ok(DosFrame *f)
{
    dos_set_flag(f, X86_FLAG_CF, false);
    return DOS_DONE;
}

/* Class, suggested action and locus of each error (INT 21h/59h). */
static void error_details(Dos *d, unsigned code)
{
    static const struct { uint8_t code, cls, action, locus; } DETAILS[] = {
        { DE_FUNCTION, 7, 4, 1 },       { DE_FILE_NOT_FOUND, 8, 3, 2 },
        { DE_PATH_NOT_FOUND, 8, 3, 2 }, { DE_TOO_MANY_FILES, 1, 4, 1 },
        { DE_ACCESS, 3, 3, 1 },         { DE_HANDLE, 7, 4, 1 },
        { DE_MCB, 7, 5, 5 },            { DE_MEMORY, 1, 4, 5 },
        { DE_BLOCK, 7, 4, 5 },          { DE_DRIVE, 8, 3, 2 },
        { DE_NO_MORE_FILES, 8, 3, 2 },  { DE_EXISTS, 12, 3, 2 },
    };
    size_t i;
    d->error = (uint16_t)code;
    d->error_class = 13;   /* unknown */
    d->error_action = 4;
    d->error_locus = 1;
    for (i = 0; i < CORE_ARRAY_COUNT(DETAILS); i++) {
        if (DETAILS[i].code == code) {
            d->error_class = DETAILS[i].cls;
            d->error_action = DETAILS[i].action;
            d->error_locus = DETAILS[i].locus;
        }
    }
}

DosStatus dos_error(Dos *d, DosFrame *f, unsigned code)
{
    error_details(d, code);
    dos_set_r16(f, X86_EAX, code);
    dos_set_flag(f, X86_FLAG_CF, true);
    return DOS_DONE;
}

/* ---- Boot ---------------------------------------------------------------- */

DosStatus dos_fail_boot(Dos *d, const char *fmt, ...)
{
    X86State *s = x86_cpu_state(d->cpu);
    va_list args;
    va_start(args, fmt);
    vsnprintf(d->failure, sizeof(d->failure), fmt, args);
    va_end(args);
    d->finished = true;
    d->exit_code = -1;
    x86_cpu_load_segment(d->cpu, X86_CS, BIOS_SEG);
    s->eip = DR_HALT;
    return DOS_JUMP;
}

static void boot(void *user, PcMachine *m)
{
    Dos *d = (Dos *)user;
    CORE_UNUSED(m);
    d->finished = false;
    d->exit_code = 0;
    d->failure[0] = '\0';
    d->depth = 0;
    dos_config_read(d);   /* CONFIG.SYS as it is now */
    install_stubs(d);
    dos_mouse_install(d);
    dos_xms_install(d);
    dos_dpmi_install(d);
    dos_emm_install(d);   /* last: the CPU goes on in V86 mode */
    (void)dos_process_boot(d);
}

/* ---- Object ------------------------------------------------------------- */

CoreStatus dos_create(PcMachine *m, Bios *bios, const DosConfig *config, Dos **out,
                      CoreError *err)
{
    Dos *d = CORE_NEW(Dos);
    CoreStatus status = CORE_STATUS_OK;
    unsigned i;
    d->m = m;
    d->cpu = m->cpu;
    d->bios = bios;
    d->config = *config;
    d->config_sys = core_str_dup(config->config_sys);
    d->autoexec_bat = core_str_dup(config->autoexec_bat);
    d->program = core_str_dup(config->program);
    d->arguments = core_str_dup(config->arguments != NULL ? config->arguments : "");
    d->environment = core_str_dup(config->environment);
    if (d->config.version_major == 0) {
        d->config.version_major = 5;
        d->config.version_minor = 0;
    }
    for (i = 0; i < DOS_DRIVES && status == CORE_STATUS_OK; i++) {
        if (config->drives[i].host_dir != NULL) {
            char where[4] = { (char)('A' + i), ':', '\\', '\0' };
            status = dos_mount(d, where, config->drives[i].host_dir, config->drives[i].read_only,
                               err);
        }
    }
    for (i = 0; i < DOS_DRIVES; i++) {
        strcpy(d->drives[i].cwd, "\\");
    }
    if (status == CORE_STATUS_OK) {
        status = dos_host_create(d, err);
    }
    if (status != CORE_STATUS_OK) {
        dos_destroy(d);
        *out = NULL;
        return status;
    }
    pc_machine_add_traps(m, DOS_TRAP_FIRST, DOS_TRAP_LAST, trap, d);
    bios_set_boot(bios, boot, d);
    *out = d;
    return CORE_STATUS_OK;
}

void dos_destroy(Dos *d)
{
    if (d == NULL) {
        return;
    }
    dos_files_fini(d);
    dos_host_destroy(d);
    pc_machine_remove_traps(d->m, trap, d);
    bios_set_boot(d->bios, NULL, NULL);
    dos_mounts_free(d);
    dos_shell_destroy(d);
    dos_emm_destroy(d);
    core_free(d->config_sys);
    core_free(d->autoexec_bat);
    core_free(d->program);
    core_free(d->arguments);
    core_free(d->environment);
    core_free(d);
}

void dos_set_memory_fixed(Dos *d, bool fixed)
{
    d->config.memory_fixed = fixed;
}

bool dos_finished(const Dos *d)
{
    return d->finished;
}

int dos_exit_code(const Dos *d)
{
    return d->exit_code;
}

const char *dos_failure(const Dos *d)
{
    return d->failure;
}
