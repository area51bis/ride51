/*
 * emu/dos/dos_xms.c - The XMS 3.0 driver (07 §7): our HIMEM.
 *
 * Programs find it through INT 2Fh/4300h and 4310h and call its entry
 * point far, with the function in AH; it answers in AX (1: done, 0: an
 * error in BL) and the other registers. The entry starts with a short
 * jump over three NOPs, as HIMEM's does, so programs that hook XMS by
 * patching it find what they expect. Memory comes from the DOS's pool of
 * extended memory (dos_xmem.c); the A20 gate goes through the BIOS.
 * Upper memory blocks (10h-12h) are the EMM386 equivalent's (dos_emm.c),
 * as HIMEM hands out EMM386's; without it there are none.
 */
#include "emu/dos/dos_internal.h"

#include <string.h>

#define XMS_VERSION      0x0300u   /* XMS 3.00 */
#define XMS_REVISION     0x0351u   /* the driver's own */

typedef struct XmsCall {
    Dos      *d;
    X86State *s;
} XmsCall;

/* Results: AX = 1 (and BL = 0 where XMS says so), or AX = 0, BL = error. */
static void done(XmsCall *x)
{
    x86_set_reg16(x->s->regs, X86_EAX, 1);
}

static void fail(XmsCall *x, unsigned error)
{
    x86_set_reg16(x->s->regs, X86_EAX, 0);
    x86_set_reg8(x->s->regs, X86_BL, error);
}

static void result(XmsCall *x, unsigned error)
{
    if (error == XE_NONE) {
        done(x);
    } else {
        fail(x, error);
    }
}

static unsigned r16(const XmsCall *x, unsigned r)
{
    return x86_reg16(x->s->regs, r);
}

/* ---- The A20 gate and the HMA ------------------------------------------- */

static void a20_update(Dos *d)
{
    bios_set_a20(d->bios, d->xmem.a20_global || d->xmem.a20_local > 0);
}

static void xms_version(XmsCall *x)
{
    x86_set_reg16(x->s->regs, X86_EAX, XMS_VERSION);
    x86_set_reg16(x->s->regs, X86_EBX, XMS_REVISION);
    x86_set_reg16(x->s->regs, X86_EDX, x->d->xmem.hma_exists ? 1 : 0);
}

static void request_hma(XmsCall *x)
{
    DosXmem *m = &x->d->xmem;
    if (!m->hma_exists) {
        fail(x, XE_NO_HMA);
    } else if (m->hma_used) {
        fail(x, XE_HMA_USED);
    } else {
        m->hma_used = true;
        done(x);
    }
}

static void release_hma(XmsCall *x)
{
    DosXmem *m = &x->d->xmem;
    if (!m->hma_exists) {
        fail(x, XE_NO_HMA);
    } else if (!m->hma_used) {
        fail(x, XE_HMA_FREE);
    } else {
        m->hma_used = false;
        done(x);
    }
}

static void global_enable(XmsCall *x)
{
    x->d->xmem.a20_global = true;
    a20_update(x->d);
    done(x);
}

static void global_disable(XmsCall *x)
{
    x->d->xmem.a20_global = false;
    a20_update(x->d);
    result(x, x->d->xmem.a20_local > 0 ? XE_A20_STILL_ON : XE_NONE);
}

static void local_enable(XmsCall *x)
{
    x->d->xmem.a20_local++;
    a20_update(x->d);
    done(x);
}

static void local_disable(XmsCall *x)
{
    DosXmem *m = &x->d->xmem;
    if (m->a20_local > 0) {
        m->a20_local--;
    }
    a20_update(x->d);
    result(x, m->a20_global || m->a20_local > 0 ? XE_A20_STILL_ON : XE_NONE);
}

static void query_a20(XmsCall *x)
{
    x86_set_reg16(x->s->regs, X86_EAX, pc_machine_a20_gate(x->d->m) ? 1 : 0);
    x86_set_reg8(x->s->regs, X86_BL, XE_NONE);
}

/* ---- Blocks ----------------------------------------------------------------- */

static uint16_t clamp16(uint32_t v)
{
    return (uint16_t)(v > 0xFFFF ? 0xFFFF : v);
}

static void query_free(XmsCall *x)
{
    uint32_t largest = dos_xmem_largest_kb(x->d), total = dos_xmem_free_kb(x->d);
    x86_set_reg16(x->s->regs, X86_EAX, clamp16(largest));
    x86_set_reg16(x->s->regs, X86_EDX, clamp16(total));
    x86_set_reg8(x->s->regs, X86_BL, largest > 0 ? XE_NONE : XE_NO_MEMORY);
}

static void query_free32(XmsCall *x)
{
    uint32_t largest = dos_xmem_largest_kb(x->d);
    x->s->regs[X86_EAX] = largest;
    x->s->regs[X86_EDX] = dos_xmem_free_kb(x->d);
    x->s->regs[X86_ECX] = x->d->xmem.end - 1;
    x86_set_reg8(x->s->regs, X86_BL, largest > 0 ? XE_NONE : XE_NO_MEMORY);
}

static void allocate_kb(XmsCall *x, uint32_t kb)
{
    unsigned error;
    unsigned handle = dos_xmem_alloc(x->d, kb, &error);
    if (handle == 0) {
        fail(x, error);
        return;
    }
    x86_set_reg16(x->s->regs, X86_EDX, handle);
    done(x);
}

static void allocate(XmsCall *x)
{
    allocate_kb(x, r16(x, X86_EDX));
}

static void allocate32(XmsCall *x)
{
    allocate_kb(x, x->s->regs[X86_EDX]);
}

static void free_block(XmsCall *x)
{
    result(x, dos_xmem_free(x->d, r16(x, X86_EDX)));
}

static void lock(XmsCall *x)
{
    unsigned handle = r16(x, X86_EDX);
    unsigned error = dos_xmem_lock(x->d, handle);
    if (error == XE_NONE) {
        uint32_t at = dos_xmem_block(x->d, handle)->start;
        x86_set_reg16(x->s->regs, X86_EDX, at >> 16);
        x86_set_reg16(x->s->regs, X86_EBX, at & 0xFFFF);
    }
    result(x, error);
}

static void unlock(XmsCall *x)
{
    result(x, dos_xmem_unlock(x->d, r16(x, X86_EDX)));
}

static void handle_info(XmsCall *x)
{
    DosXblock *b = dos_xmem_block(x->d, r16(x, X86_EDX));
    unsigned handles = dos_xmem_free_handles(x->d);
    if (b == NULL) {
        fail(x, XE_HANDLE);
        return;
    }
    x86_set_reg8(x->s->regs, X86_BH, b->locks);
    x86_set_reg8(x->s->regs, X86_BL, handles > 0xFF ? 0xFF : handles);
    x86_set_reg16(x->s->regs, X86_EDX, clamp16(b->kb));
    done(x);
}

static void handle_info32(XmsCall *x)
{
    DosXblock *b = dos_xmem_block(x->d, r16(x, X86_EDX));
    if (b == NULL) {
        fail(x, XE_HANDLE);
        return;
    }
    x86_set_reg8(x->s->regs, X86_BH, b->locks);
    x86_set_reg16(x->s->regs, X86_ECX, dos_xmem_free_handles(x->d));
    x->s->regs[X86_EDX] = b->kb;
    done(x);
}

static void resize(XmsCall *x)
{
    result(x, dos_xmem_resize(x->d, r16(x, X86_EDX), r16(x, X86_EBX)));
}

static void resize32(XmsCall *x)
{
    result(x, dos_xmem_resize(x->d, r16(x, X86_EDX), x->s->regs[X86_EBX]));
}

/* The physical address of `offset` in `handle`'s block for `length`
 * bytes (handle 0: offset is a real-mode segment:offset, a linear
 * address); false when out of the block. */
static bool move_address(Dos *d, unsigned handle, uint32_t offset, uint32_t length,
                         uint32_t *at)
{
    DosXblock *b;
    if (handle == 0) {
        *at = dos_linear(offset >> 16, offset & 0xFFFF);
        return true;
    }
    b = dos_xmem_block(d, handle);
    if (b == NULL || offset > b->kb * 1024u || length > b->kb * 1024u - offset) {
        return false;
    }
    *at = b->start + offset;
    return true;
}

/* 0Bh: the move structure at DS:SI. */
static void move(XmsCall *x)
{
    Dos *d = x->d;
    uint32_t at = dos_linear(x->s->seg[X86_DS].selector, r16(x, X86_ESI));
    uint32_t length = dos_peek32(d, at);
    unsigned source = dos_peek16(d, at + 4), dest = dos_peek16(d, at + 10);
    uint32_t from, to;
    if (length & 1) {
        fail(x, XE_LENGTH);
        return;
    }
    if (source != 0 && dos_xmem_block(d, source) == NULL) {
        fail(x, XE_SOURCE_HANDLE);
        return;
    }
    if (dest != 0 && dos_xmem_block(d, dest) == NULL) {
        fail(x, XE_DEST_HANDLE);
        return;
    }
    if (!move_address(d, source, dos_peek32(d, at + 6), length, &from)) {
        fail(x, XE_SOURCE_OFFSET);
        return;
    }
    if (!move_address(d, dest, dos_peek32(d, at + 12), length, &to)) {
        fail(x, XE_DEST_OFFSET);
        return;
    }
    dos_copy_memory(d, to, dest == 0, from, source == 0, length);
    done(x);
}

/* Upper memory blocks: the EMM's (none without it). DX is the size, in
 * paragraphs, given or the largest there is. */
static void request_umb(XmsCall *x)
{
    uint16_t seg = 0, size = 0;
    unsigned error = dos_emm_umb_alloc(x->d, (uint16_t)r16(x, X86_EDX), &seg, &size);
    x86_set_reg16(x->s->regs, X86_EDX, size);
    if (error == XE_NONE) {
        x86_set_reg16(x->s->regs, X86_EBX, seg);
    }
    result(x, error);
}

static void release_umb(XmsCall *x)
{
    result(x, dos_emm_umb_free(x->d, (uint16_t)r16(x, X86_EDX)));
}

static void resize_umb(XmsCall *x)
{
    uint16_t largest = 0;
    unsigned error = dos_emm_umb_resize(x->d, (uint16_t)r16(x, X86_EDX),
                                        (uint16_t)r16(x, X86_EBX), &largest);
    if (error == XE_SMALLER_UMB) {
        x86_set_reg16(x->s->regs, X86_EDX, largest);
    }
    result(x, error);
}

typedef void (*XmsFunction)(XmsCall *x);

static const XmsFunction FUNCTIONS[256] = {
    [0x00] = xms_version, [0x01] = request_hma, [0x02] = release_hma,
    [0x03] = global_enable, [0x04] = global_disable, [0x05] = local_enable,
    [0x06] = local_disable, [0x07] = query_a20, [0x08] = query_free, [0x09] = allocate,
    [0x0A] = free_block, [0x0B] = move, [0x0C] = lock, [0x0D] = unlock,
    [0x0E] = handle_info, [0x0F] = resize, [0x10] = request_umb, [0x11] = release_umb,
    [0x12] = resize_umb,
    [0x88] = query_free32, [0x89] = allocate32, [0x8E] = handle_info32, [0x8F] = resize32,
};

void dos_xms_call(Dos *d)
{
    XmsCall x;
    XmsFunction fn;
    x.d = d;
    x.s = x86_cpu_state(d->cpu);
    fn = FUNCTIONS[x86_reg8(x.s->regs, X86_AH)];
    if (fn == NULL) {
        fail(&x, XE_FUNCTION);
        return;
    }
    fn(&x);
}

/* ---- Installation -------------------------------------------------------------- */

/* CONFIG.SYS loaded HIMEM.SYS, and there is memory for it. */
static bool installed(const Dos *d)
{
    return d->sys.xms && (d->xmem.end > d->xmem.base || d->xmem.hma_exists);
}

void dos_xms_install(Dos *d)
{
    /* jmp short +3; nop; nop; nop; trap; retf */
    static const uint8_t ENTRY[] = { 0xEB, 0x03, 0x90, 0x90, 0x90, 0x0F, 0x3F,
                                     DOS_TRAP_XMS & 0xFF, DOS_TRAP_XMS >> 8, 0xCB };
    dos_xmem_init(d);
    if (d->sys.dos_high && d->xmem.hma_exists) {
        d->xmem.hma_used = true;   /* DOS=HIGH: the DOS's */
    }
    memcpy(d->m->rom + DR_XMS, ENTRY, sizeof(ENTRY));
    x86_memmap_touch(&d->m->memory, PC_ROM_BASE + DR_XMS, sizeof(ENTRY));
    if (installed(d)) {
        bios_claim_extended(d->bios);
    }
}

DosStatus dos_int2f_xms(Dos *d, DosFrame *f)
{
    if (!installed(d)) {
        return DOS_DONE;   /* AL unchanged: not installed */
    }
    switch (dos_r8(f, X86_AL)) {
    case 0x00:
        dos_set_r8(f, X86_AL, 0x80);
        break;
    case 0x10:
        f->r.es = BIOS_SEG;
        dos_set_r16(f, X86_EBX, DR_XMS);
        break;
    default:
        break;
    }
    return DOS_DONE;
}
