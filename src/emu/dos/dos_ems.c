/*
 * emu/dos/dos_ems.c - EMS 4.0 (LIM), the expanded memory of the EMM386
 * equivalent (07 §7), on INT 67h.
 *
 * Programs find it as they find EMM386: the device EMMXXXX0 opens, and
 * INT 67h points into a segment whose offset 0Ah holds that name (its
 * driver header, in the DOS's data). The page frame is 64 KB at E000h,
 * four physical pages; a logical page (16 KB) is four 4 KB pages of the
 * EMM's pool, mapped into the frame by the monitor's page tables
 * (dos_emm.c). Handles (255, handle 0 the system's with no pages) keep
 * their pages after their program ends, as EMS says.
 *
 * Functions: 40h-4Eh (4.0's 3.2 set: status, frame, counts, allocate,
 * map, free, version, save and restore per handle, handle counts and
 * pages, page maps), 4Fh partial maps, 50h several pages at once (by
 * number or segment), 51h reallocate, 52h attributes (volatile only),
 * 53h and 54h names and the directory, 55h and 56h map and jump or call
 * (the call's old map kept on the caller's stack), 57h move and exchange
 * (conventional and expanded, overlaps as EMS says), 58h the mappable
 * pages, 59h hardware information, 5Ah raw pages (16 KB, as standard
 * ones), 5Bh alternate map registers (set 0 only: the software emulation
 * EMS allows through a save area), 5Ch, 5Dh the OS/E access key. DEh is
 * VCPI (dos_vcpi.c). Without EMS (NOEMS) the frame and pages are none.
 */
#include "emu/dos/dos_internal.h"

#include "core/alloc.h"

#include <string.h>

#define FRAME_SEG    0xE000u
#define EMS_PAGE     0x4000u
#define FRAME_PAGE4K 0xE0u
#define NONE         0xFFFFu

/* Status codes (AH). */
enum {
    EE_OK = 0x00, EE_INTERNAL = 0x80, EE_HANDLE = 0x83, EE_FUNCTION = 0x84,
    EE_NO_HANDLES = 0x85, EE_SAVED = 0x86, EE_TOO_MANY = 0x87, EE_NOT_ENOUGH = 0x88,
    EE_ZERO = 0x89, EE_LOGICAL = 0x8A, EE_PHYSICAL = 0x8B, EE_ALREADY_SAVED = 0x8D,
    EE_NOT_SAVED = 0x8E, EE_SUBFUNCTION = 0x8F, EE_ATTRIBUTE = 0x90, EE_NOT_SUPPORTED = 0x91,
    EE_OVERLAP_MOVED = 0x92, EE_REGION = 0x93, EE_OFFSET = 0x95, EE_LENGTH = 0x96,
    EE_OVERLAP = 0x97, EE_TYPE = 0x98, EE_NO_ALT_SETS = 0x9C, EE_NO_NAME = 0xA0,
    EE_NAME_EXISTS = 0xA1, EE_WRAP = 0xA2, EE_CONTENTS = 0xA3, EE_DENIED = 0xA4
};

typedef struct EmsCall {
    Dos      *d;
    DosEmm   *e;
    X86State *s;
} EmsCall;

static unsigned r8(const EmsCall *c, unsigned r)
{
    return x86_reg8(c->s->regs, r);
}

static unsigned r16(const EmsCall *c, unsigned r)
{
    return x86_reg16(c->s->regs, r);
}

static void set8(EmsCall *c, unsigned r, unsigned v)
{
    x86_set_reg8(c->s->regs, r, v);
}

static void set16(EmsCall *c, unsigned r, unsigned v)
{
    x86_set_reg16(c->s->regs, r, v);
}

/* Linear address of seg:reg16. */
static uint32_t at_of(const EmsCall *c, unsigned seg, unsigned r)
{
    return dos_linear(c->s->seg[seg].selector, r16(c, r));
}

static unsigned frame_pages(const Dos *d)
{
    return d->emm.ems ? EMS_FRAME_PAGES : 0;
}

uint16_t dos_ems_frame(const Dos *d)
{
    return d->emm.ems ? FRAME_SEG : 0;
}

/* ---- Handles and pages --------------------------------------------------------- */

static EmsHandle *handle_of(const EmsCall *c, unsigned handle)
{
    if (handle >= EMS_HANDLES || !c->e->handles[handle].used) {
        return NULL;
    }
    return &c->e->handles[handle];
}

/* EMS pages: allocated to handles, free (pool and extended memory), all. */
static uint32_t pages_used(const DosEmm *e)
{
    uint32_t n = 0;
    unsigned i;
    for (i = 0; i < EMS_HANDLES; i++) {
        n += e->handles[i].used ? e->handles[i].pages : 0;
    }
    return n;
}

static uint32_t pages_free(const Dos *d)
{
    return d->emm.ems ? dos_emm_pages_free(d) / 4u : 0;
}

static uint32_t pages_total(const Dos *d)
{
    return d->emm.ems ? pages_used(&d->emm) + pages_free(d) : 0;
}

void dos_ems_apply(Dos *d, unsigned physical_page)
{
    DosEmm *e = &d->emm;
    unsigned handle = e->map[physical_page][0], logical = e->map[physical_page][1], i;
    for (i = 0; i < 4; i++) {
        uint32_t page = FRAME_PAGE4K + physical_page * 4u + i;
        dos_emm_map(d, page, handle == NONE ? page * X86_PAGE_SIZE
                                            : e->handles[handle].frames[logical * 4u + i]);
    }
}

static void unmap(Dos *d, unsigned physical_page)
{
    d->emm.map[physical_page][0] = NONE;
    d->emm.map[physical_page][1] = NONE;
    dos_ems_apply(d, physical_page);
}

/* Pages a handle no longer has leave the frame. */
static void unmap_gone(Dos *d, unsigned handle)
{
    const EmsHandle *h = &d->emm.handles[handle];
    unsigned p;
    for (p = 0; p < EMS_FRAME_PAGES; p++) {
        if (d->emm.map[p][0] == handle && (!h->used || d->emm.map[p][1] >= h->pages)) {
            unmap(d, p);
        }
    }
}

/* The handle's pages to `count`; EE_OK or why not. */
static unsigned set_pages(Dos *d, unsigned handle, uint32_t count)
{
    EmsHandle *h = &d->emm.handles[handle];
    uint32_t i;
    if (count > pages_total(d)) {
        return EE_TOO_MANY;
    }
    if (count > h->pages) {
        if (count - h->pages > pages_free(d) || !dos_emm_reserve(d, (count - h->pages) * 4u)) {
            return EE_NOT_ENOUGH;
        }
        h->frames = (uint32_t *)core_realloc(h->frames, count * 4u * sizeof(uint32_t));
        for (i = h->pages * 4u; i < count * 4u; i++) {
            if (!dos_emm_page_alloc(d, &h->frames[i])) {
                for (; i-- > h->pages * 4u;) {
                    dos_emm_page_free(d, h->frames[i]);
                }
                return EE_NOT_ENOUGH;
            }
        }
    } else {
        for (i = count * 4u; i < h->pages * 4u; i++) {
            dos_emm_page_free(d, h->frames[i]);
        }
    }
    h->pages = count;
    unmap_gone(d, handle);
    return EE_OK;
}

static int new_handle(DosEmm *e)
{
    unsigned i;
    for (i = 1; i < EMS_HANDLES; i++) {
        if (!e->handles[i].used) {
            memset(&e->handles[i], 0, sizeof(e->handles[i]));
            e->handles[i].used = true;
            return (int)i;
        }
    }
    return -1;
}

static void release(Dos *d, unsigned handle)
{
    EmsHandle *h = &d->emm.handles[handle];
    (void)set_pages(d, handle, 0);
    core_free(h->frames);
    h->frames = NULL;
    memset(h->name, 0, sizeof(h->name));
    h->saved = false;
    if (handle != 0) {
        h->used = false;
    }
    unmap_gone(d, handle);
}

/* Maps logical page `logical` of `handle` (NONE: unmaps) at physical page
 * `physical`. */
static unsigned map_page(EmsCall *c, unsigned handle, unsigned logical, unsigned physical)
{
    const EmsHandle *h = handle_of(c, handle);
    if (h == NULL) {
        return EE_HANDLE;
    }
    if (physical >= frame_pages(c->d)) {
        return EE_PHYSICAL;
    }
    if (logical == NONE) {
        unmap(c->d, physical);
        return EE_OK;
    }
    if (logical >= h->pages) {
        return EE_LOGICAL;
    }
    c->e->map[physical][0] = (uint16_t)handle;
    c->e->map[physical][1] = (uint16_t)logical;
    dos_ems_apply(c->d, physical);
    return EE_OK;
}

/* The physical page at a segment of the frame. */
static bool page_of_segment(const Dos *d, unsigned seg, unsigned *physical)
{
    unsigned p = (seg - FRAME_SEG) / (EMS_PAGE / 16u);
    if (seg < FRAME_SEG || (seg - FRAME_SEG) % (EMS_PAGE / 16u) != 0 || p >= frame_pages(d)) {
        return false;
    }
    *physical = p;
    return true;
}

/* An array of `count` (logical, physical page or segment) pairs at
 * `array` for `handle`: all mapped, or the first error. */
static unsigned map_array(EmsCall *c, unsigned handle, uint32_t array, unsigned count,
                          bool by_segment)
{
    unsigned i;
    for (i = 0; i < count; i++) {
        unsigned logical = dos_peek16(c->d, array + i * 4u);
        unsigned physical = dos_peek16(c->d, array + i * 4u + 2);
        unsigned error;
        if (by_segment && !page_of_segment(c->d, physical, &physical)) {
            return EE_PHYSICAL;
        }
        error = map_page(c, handle, logical, physical);
        if (error != EE_OK) {
            return error;
        }
    }
    return EE_OK;
}

/* ---- Saved maps ------------------------------------------------------------------ */

/* The whole map: handle and logical page per physical page, a checksum. */
#define CONTEXT_SIZE (EMS_FRAME_PAGES * 4u + 2u)

static void context_save(EmsCall *c, uint32_t at)
{
    uint16_t sum = 0;
    unsigned p;
    for (p = 0; p < EMS_FRAME_PAGES; p++) {
        dos_poke16(c->d, at + p * 4u, c->e->map[p][0]);
        dos_poke16(c->d, at + p * 4u + 2, c->e->map[p][1]);
        sum = (uint16_t)(sum + c->e->map[p][0] + c->e->map[p][1]);
    }
    dos_poke16(c->d, at + EMS_FRAME_PAGES * 4u, (uint16_t)(sum ^ 0x4D45u));
}

static unsigned context_restore(EmsCall *c, uint32_t at)
{
    uint16_t map[EMS_FRAME_PAGES][2], sum = 0;
    unsigned p;
    for (p = 0; p < EMS_FRAME_PAGES; p++) {
        map[p][0] = dos_peek16(c->d, at + p * 4u);
        map[p][1] = dos_peek16(c->d, at + p * 4u + 2);
        sum = (uint16_t)(sum + map[p][0] + map[p][1]);
        if (map[p][0] != NONE) {
            const EmsHandle *h = handle_of(c, map[p][0]);
            if (h == NULL || map[p][1] >= h->pages) {
                return EE_CONTENTS;
            }
        }
    }
    if ((uint16_t)(sum ^ 0x4D45u) != dos_peek16(c->d, at + EMS_FRAME_PAGES * 4u)) {
        return EE_CONTENTS;
    }
    for (p = 0; p < frame_pages(c->d); p++) {
        c->e->map[p][0] = map[p][0];
        c->e->map[p][1] = map[p][1];
        dos_ems_apply(c->d, p);
    }
    return EE_OK;
}

/* ---- The functions ------------------------------------------------------------------ */

static unsigned status(EmsCall *c)
{
    CORE_UNUSED(c);
    return EE_OK;
}

static unsigned frame_segment(EmsCall *c)
{
    if (!c->e->ems) {
        return EE_INTERNAL;
    }
    set16(c, X86_EBX, FRAME_SEG);
    return EE_OK;
}

static uint16_t clamp16(uint32_t v)
{
    return (uint16_t)(v > 0xFFFF ? 0xFFFF : v);
}

static unsigned page_counts(EmsCall *c)
{
    set16(c, X86_EBX, clamp16(pages_free(c->d)));
    set16(c, X86_EDX, clamp16(pages_total(c->d)));
    return EE_OK;
}

static unsigned allocate_handle(EmsCall *c, uint32_t count, bool zero_ok)
{
    int handle;
    unsigned error;
    if (count == 0 && !zero_ok) {
        return EE_ZERO;
    }
    if (count > pages_total(c->d)) {
        return EE_TOO_MANY;
    }
    if (count > pages_free(c->d)) {
        return EE_NOT_ENOUGH;
    }
    handle = new_handle(c->e);
    if (handle < 0) {
        return EE_NO_HANDLES;
    }
    error = set_pages(c->d, (unsigned)handle, count);
    if (error != EE_OK) {
        c->e->handles[handle].used = false;
        return error;
    }
    set16(c, X86_EDX, (unsigned)handle);
    return EE_OK;
}

static unsigned allocate(EmsCall *c)
{
    return allocate_handle(c, r16(c, X86_EBX), false);
}

static unsigned map(EmsCall *c)
{
    return map_page(c, r16(c, X86_EDX), r16(c, X86_EBX), r8(c, X86_AL));
}

static unsigned deallocate(EmsCall *c)
{
    unsigned handle = r16(c, X86_EDX);
    EmsHandle *h = handle_of(c, handle);
    if (h == NULL) {
        return EE_HANDLE;
    }
    if (h->saved) {
        return EE_SAVED;
    }
    release(c->d, handle);
    return EE_OK;
}

static unsigned version(EmsCall *c)
{
    set8(c, X86_AL, 0x40);
    return EE_OK;
}

static unsigned save_map(EmsCall *c)
{
    EmsHandle *h = handle_of(c, r16(c, X86_EDX));
    if (h == NULL) {
        return EE_HANDLE;
    }
    if (h->saved) {
        return EE_ALREADY_SAVED;
    }
    memcpy(h->saved_map, c->e->map, sizeof(h->saved_map));
    h->saved = true;
    return EE_OK;
}

static unsigned restore_map(EmsCall *c)
{
    EmsHandle *h = handle_of(c, r16(c, X86_EDX));
    unsigned p;
    if (h == NULL) {
        return EE_HANDLE;
    }
    if (!h->saved) {
        return EE_NOT_SAVED;
    }
    h->saved = false;
    for (p = 0; p < frame_pages(c->d); p++) {
        unsigned handle = h->saved_map[p][0];
        if (handle != NONE && (handle_of(c, handle) == NULL ||
                               h->saved_map[p][1] >= c->e->handles[handle].pages)) {
            unmap(c->d, p);   /* freed since */
            continue;
        }
        c->e->map[p][0] = h->saved_map[p][0];
        c->e->map[p][1] = h->saved_map[p][1];
        dos_ems_apply(c->d, p);
    }
    return EE_OK;
}

static unsigned handle_count(EmsCall *c)
{
    unsigned n = 0, i;
    for (i = 0; i < EMS_HANDLES; i++) {
        n += c->e->handles[i].used ? 1 : 0;
    }
    set16(c, X86_EBX, n);
    return EE_OK;
}

static unsigned handle_pages(EmsCall *c)
{
    const EmsHandle *h = handle_of(c, r16(c, X86_EDX));
    if (h == NULL) {
        return EE_HANDLE;
    }
    set16(c, X86_EBX, h->pages);
    return EE_OK;
}

static unsigned all_handle_pages(EmsCall *c)
{
    uint32_t at = at_of(c, X86_ES, X86_EDI);
    unsigned n = 0, i;
    for (i = 0; i < EMS_HANDLES; i++) {
        if (c->e->handles[i].used) {
            dos_poke16(c->d, at + n * 4u, i);
            dos_poke16(c->d, at + n * 4u + 2, c->e->handles[i].pages);
            n++;
        }
    }
    set16(c, X86_EBX, n);
    return EE_OK;
}

static unsigned page_map(EmsCall *c)
{
    switch (r8(c, X86_AL)) {
    case 0x00:
        context_save(c, at_of(c, X86_ES, X86_EDI));
        return EE_OK;
    case 0x01:
        return context_restore(c, at_of(c, X86_DS, X86_ESI));
    case 0x02:
        context_save(c, at_of(c, X86_ES, X86_EDI));
        return context_restore(c, at_of(c, X86_DS, X86_ESI));
    case 0x03:
        set8(c, X86_AL, CONTEXT_SIZE);
        return EE_OK;
    default:
        return EE_SUBFUNCTION;
    }
}

/* 4Fh: a partial map is a count, then (segment, handle, logical page). */
static unsigned partial_map(EmsCall *c)
{
    switch (r8(c, X86_AL)) {
    case 0x00: {
        uint32_t list = at_of(c, X86_DS, X86_ESI), out = at_of(c, X86_ES, X86_EDI);
        unsigned count = dos_peek16(c->d, list), i;
        if (count > frame_pages(c->d)) {
            return EE_CONTENTS;
        }
        dos_poke16(c->d, out, count);
        for (i = 0; i < count; i++) {
            unsigned seg = dos_peek16(c->d, list + 2 + i * 2u), p;
            if (!page_of_segment(c->d, seg, &p)) {
                return EE_PHYSICAL;
            }
            dos_poke16(c->d, out + 2 + i * 6u, seg);
            dos_poke16(c->d, out + 4 + i * 6u, c->e->map[p][0]);
            dos_poke16(c->d, out + 6 + i * 6u, c->e->map[p][1]);
        }
        return EE_OK;
    }
    case 0x01: {
        uint32_t in = at_of(c, X86_DS, X86_ESI);
        unsigned count = dos_peek16(c->d, in), i;
        if (count > frame_pages(c->d)) {
            return EE_CONTENTS;
        }
        for (i = 0; i < count; i++) {
            unsigned seg = dos_peek16(c->d, in + 2 + i * 6u), p, error;
            unsigned handle = dos_peek16(c->d, in + 4 + i * 6u);
            if (!page_of_segment(c->d, seg, &p)) {
                return EE_PHYSICAL;
            }
            if (handle == NONE) {
                unmap(c->d, p);
                continue;
            }
            error = map_page(c, handle, dos_peek16(c->d, in + 6 + i * 6u), p);
            if (error != EE_OK) {
                return EE_CONTENTS;
            }
        }
        return EE_OK;
    }
    case 0x02:
        if (r16(c, X86_EBX) > frame_pages(c->d)) {
            return EE_PHYSICAL;
        }
        set8(c, X86_AL, 2 + r16(c, X86_EBX) * 6u);
        return EE_OK;
    default:
        return EE_SUBFUNCTION;
    }
}

static unsigned map_multiple(EmsCall *c)
{
    if (r8(c, X86_AL) > 1) {
        return EE_SUBFUNCTION;
    }
    if (handle_of(c, r16(c, X86_EDX)) == NULL) {
        return EE_HANDLE;
    }
    return map_array(c, r16(c, X86_EDX), at_of(c, X86_DS, X86_ESI), r16(c, X86_ECX),
                     r8(c, X86_AL) == 1);
}

static unsigned reallocate(EmsCall *c)
{
    unsigned handle = r16(c, X86_EDX), error;
    const EmsHandle *h = handle_of(c, handle);
    if (h == NULL) {
        return EE_HANDLE;
    }
    error = set_pages(c->d, handle, r16(c, X86_EBX));
    set16(c, X86_EBX, h->pages);
    return error;
}

static unsigned attributes(EmsCall *c)
{
    if (r8(c, X86_AL) <= 1 && handle_of(c, r16(c, X86_EDX)) == NULL) {
        return EE_HANDLE;
    }
    switch (r8(c, X86_AL)) {
    case 0x00:
        set8(c, X86_AL, 0);   /* volatile */
        return EE_OK;
    case 0x01:
        return r8(c, X86_BL) == 0 ? EE_OK : r8(c, X86_BL) == 1 ? EE_NOT_SUPPORTED : EE_ATTRIBUTE;
    case 0x02:
        set8(c, X86_AL, 0);   /* only volatile handles */
        return EE_OK;
    default:
        return EE_SUBFUNCTION;
    }
}

static bool name_empty(const char *name)
{
    unsigned i;
    for (i = 0; i < EMS_NAME_SIZE; i++) {
        if (name[i] != 0) {
            return false;
        }
    }
    return true;
}

/* The handle named `name`, or -1. */
static int named(const DosEmm *e, const char *name)
{
    unsigned i;
    for (i = 0; i < EMS_HANDLES; i++) {
        if (e->handles[i].used && memcmp(e->handles[i].name, name, EMS_NAME_SIZE) == 0) {
            return (int)i;
        }
    }
    return -1;
}

static unsigned handle_name(EmsCall *c)
{
    unsigned handle = r16(c, X86_EDX);
    EmsHandle *h = handle_of(c, handle);
    char name[EMS_NAME_SIZE];
    int other;
    if (r8(c, X86_AL) > 1) {
        return EE_SUBFUNCTION;
    }
    if (h == NULL) {
        return EE_HANDLE;
    }
    if (r8(c, X86_AL) == 0) {
        dos_write_guest(c->d, at_of(c, X86_ES, X86_EDI), h->name, EMS_NAME_SIZE);
        return EE_OK;
    }
    dos_read_guest(c->d, at_of(c, X86_DS, X86_ESI), name, EMS_NAME_SIZE);
    other = named(c->e, name);
    if (!name_empty(name) && other >= 0 && (unsigned)other != handle) {
        return EE_NAME_EXISTS;
    }
    memcpy(h->name, name, EMS_NAME_SIZE);
    return EE_OK;
}

static unsigned handle_directory(EmsCall *c)
{
    switch (r8(c, X86_AL)) {
    case 0x00: {
        uint32_t at = at_of(c, X86_ES, X86_EDI);
        unsigned n = 0, i;
        for (i = 0; i < EMS_HANDLES; i++) {
            if (c->e->handles[i].used) {
                dos_poke16(c->d, at + n * 10u, i);
                dos_write_guest(c->d, at + n * 10u + 2, c->e->handles[i].name, EMS_NAME_SIZE);
                n++;
            }
        }
        set8(c, X86_AL, n);
        return EE_OK;
    }
    case 0x01: {
        char name[EMS_NAME_SIZE];
        int handle;
        dos_read_guest(c->d, at_of(c, X86_DS, X86_ESI), name, EMS_NAME_SIZE);
        if (name_empty(name)) {
            return EE_NAME_EXISTS;   /* a null name is never searched */
        }
        handle = named(c->e, name);
        if (handle < 0) {
            return EE_NO_NAME;
        }
        set16(c, X86_EDX, (unsigned)handle);
        return EE_OK;
    }
    case 0x02:
        set16(c, X86_EBX, EMS_HANDLES);
        return EE_OK;
    default:
        return EE_SUBFUNCTION;
    }
}

/* 55h and 56h: the structure's map (a count byte, then a far pointer to
 * its pairs) applied for handle DX. */
static unsigned map_from(EmsCall *c, uint32_t count_at, uint32_t pointer_at)
{
    uint32_t far = dos_peek32(c->d, pointer_at);
    unsigned count = dos_peek8(c->d, count_at);
    if (count > frame_pages(c->d)) {
        return EE_CONTENTS;
    }
    return map_array(c, r16(c, X86_EDX), dos_linear(far >> 16, far & 0xFFFF), count,
                     r8(c, X86_AL) == 1);
}

/* The caller's interrupt frame on its stack (IP, CS, FLAGS). */
static uint32_t caller_frame(const EmsCall *c)
{
    return dos_linear(c->s->seg[X86_SS].selector, r16(c, X86_ESP));
}

static unsigned alter_and_jump(EmsCall *c)
{
    uint32_t in = at_of(c, X86_DS, X86_ESI), frame = caller_frame(c), target;
    unsigned error;
    if (r8(c, X86_AL) > 1) {
        return EE_SUBFUNCTION;
    }
    if (handle_of(c, r16(c, X86_EDX)) == NULL) {
        return EE_HANDLE;
    }
    error = map_from(c, in + 4, in + 5);
    if (error != EE_OK) {
        return error;
    }
    target = dos_peek32(c->d, in);
    dos_poke16(c->d, frame, target & 0xFFFF);   /* the IRET goes there */
    dos_poke16(c->d, frame + 2, target >> 16);
    return EE_OK;
}

/* What 5600h keeps on the caller's stack under the return address: the
 * old map's pairs, their count and form, the handle. */
#define CALL_STACK (4u + 6u + EMS_FRAME_PAGES * 4u)

static unsigned alter_and_call(EmsCall *c)
{
    uint32_t in = at_of(c, X86_DS, X86_ESI), target, pairs;
    unsigned error, count, i;
    uint16_t ss = c->s->seg[X86_SS].selector, sp = (uint16_t)r16(c, X86_ESP);
    if (r8(c, X86_AL) == 2) {
        set16(c, X86_EBX, CALL_STACK);
        return EE_OK;
    }
    if (r8(c, X86_AL) > 1) {
        return EE_SUBFUNCTION;
    }
    if (handle_of(c, r16(c, X86_EDX)) == NULL) {
        return EE_HANDLE;
    }
    count = dos_peek8(c->d, in + 9);
    if (count > frame_pages(c->d)) {
        return EE_CONTENTS;
    }
    error = map_from(c, in + 4, in + 5);
    if (error != EE_OK) {
        return error;
    }
    pairs = dos_peek32(c->d, in + 10);
    pairs = dos_linear(pairs >> 16, pairs & 0xFFFF);
    for (i = count; i-- > 0;) {
        sp = (uint16_t)(sp - 4);
        dos_poke32(c->d, dos_linear(ss, sp), dos_peek32(c->d, pairs + i * 4u));
    }
    sp = (uint16_t)(sp - 6);
    dos_poke16(c->d, dos_linear(ss, sp), count);
    dos_poke16(c->d, dos_linear(ss, sp + 2u), r8(c, X86_AL));
    dos_poke16(c->d, dos_linear(ss, sp + 4u), r16(c, X86_EDX));
    sp = (uint16_t)(sp - 4);   /* the target's RETF comes back to the ROM */
    dos_poke16(c->d, dos_linear(ss, sp), DR_EMS_BACK);
    dos_poke16(c->d, dos_linear(ss, sp + 2u), BIOS_SEG);
    target = dos_peek32(c->d, in);
    /* the target runs with the caller's flags (its interrupt frame's) */
    c->s->eflags = (c->s->eflags & ~0xFFFFu) | dos_peek16(c->d, caller_frame(c) + 4);
    x86_set_reg16(c->s->regs, X86_ESP, sp);
    x86_set_reg8(c->s->regs, X86_AH, EE_OK);
    x86_cpu_load_segment(c->d->cpu, X86_CS, (uint16_t)(target >> 16));
    c->s->eip = target & 0xFFFF;
    return NONE;   /* the CPU goes to the target */
}

X86TrapResult dos_ems_back(Dos *d)
{
    X86State *s = x86_cpu_state(d->cpu);
    EmsCall c;
    uint16_t ss = s->seg[X86_SS].selector, sp = (uint16_t)x86_reg16(s->regs, X86_ESP);
    unsigned count, by_segment, handle, i;
    uint8_t ah;
    c.d = d;
    c.e = &d->emm;
    c.s = s;
    if (!d->emm.active) {
        return X86_TRAP_STOP;
    }
    count = dos_peek16(d, dos_linear(ss, sp));
    by_segment = dos_peek16(d, dos_linear(ss, sp + 2u));
    handle = dos_peek16(d, dos_linear(ss, sp + 4u));
    sp = (uint16_t)(sp + 6);
    ah = EE_OK;
    for (i = 0; i < count && i < EMS_FRAME_PAGES; i++) {
        uint32_t at = dos_linear(ss, (uint16_t)(sp + i * 4u));
        unsigned logical = dos_peek16(d, at), physical = dos_peek16(d, at + 2);
        unsigned error = EE_PHYSICAL;
        if (!by_segment || page_of_segment(d, physical, &physical)) {
            error = map_page(&c, handle, logical, physical);
        }
        ah = ah == EE_OK ? (uint8_t)error : ah;
    }
    sp = (uint16_t)(sp + count * 4u);
    x86_set_reg16(s->regs, X86_ESP, sp);   /* the stub's IRET goes back to the caller */
    x86_set_reg8(s->regs, X86_AH, ah);
    return X86_TRAP_CONTINUE;
}

/* ---- 57h: move and exchange --------------------------------------------------------- */

/* One side of a region: conventional memory (linear) or a handle's pages. */
typedef struct Region {
    bool     expanded;
    unsigned handle;
    uint32_t start;    /* conventional: linear; expanded: byte in the handle */
} Region;

static unsigned region_read(EmsCall *c, uint32_t at, uint32_t length, Region *r)
{
    unsigned type = dos_peek8(c->d, at);
    unsigned handle = dos_peek16(c->d, at + 1), offset = dos_peek16(c->d, at + 3);
    unsigned seg_page = dos_peek16(c->d, at + 5);
    if (type > 1) {
        return EE_TYPE;
    }
    r->expanded = type == 1;
    r->handle = handle;
    if (!r->expanded) {
        r->start = dos_linear(seg_page, 0) + offset;
        return r->start + length > 0x100000u ? EE_WRAP : EE_OK;
    }
    if (handle_of(c, handle) == NULL) {
        return EE_HANDLE;
    }
    if (offset >= EMS_PAGE) {
        return EE_OFFSET;
    }
    if (seg_page >= c->e->handles[handle].pages) {
        return EE_LOGICAL;
    }
    r->start = (uint32_t)seg_page * EMS_PAGE + offset;
    if (r->start + length > c->e->handles[handle].pages * EMS_PAGE) {
        return EE_REGION;
    }
    return EE_OK;
}

static void region_copy(EmsCall *c, const Region *r, uint8_t *bytes, uint32_t length, bool write)
{
    const EmsHandle *h = &c->e->handles[r->handle];
    uint32_t done = 0;
    if (!r->expanded) {
        if (write) {
            dos_write_guest(c->d, r->start, bytes, length);
        } else {
            dos_read_guest(c->d, r->start, bytes, length);
        }
        return;
    }
    while (done < length) {
        uint32_t at = r->start + done, in_page = at & (X86_PAGE_SIZE - 1);
        uint32_t piece = X86_PAGE_SIZE - in_page;
        uint32_t physical = h->frames[at / X86_PAGE_SIZE] + in_page;
        piece = piece < length - done ? piece : length - done;
        if (write) {
            memcpy(c->d->m->ram + physical, bytes + done, piece);
            x86_memmap_touch(&c->d->m->memory, physical, piece);
        } else {
            memcpy(bytes + done, c->d->m->ram + physical, piece);
        }
        done += piece;
    }
}

static bool regions_overlap(const Region *a, const Region *b, uint32_t length)
{
    return a->expanded == b->expanded && (!a->expanded || a->handle == b->handle) &&
           a->start < b->start + length && b->start < a->start + length;
}

static unsigned move_exchange(EmsCall *c)
{
    uint32_t in = at_of(c, X86_DS, X86_ESI), length = dos_peek32(c->d, in);
    bool exchange = r8(c, X86_AL) == 1;
    Region from, to;
    unsigned error;
    uint8_t *a, *b;
    bool overlap;
    if (r8(c, X86_AL) > 1) {
        return EE_SUBFUNCTION;
    }
    if (length > 0x100000u) {
        return EE_LENGTH;
    }
    error = region_read(c, in + 4, length, &from);
    if (error == EE_OK) {
        error = region_read(c, in + 11, length, &to);
    }
    if (error != EE_OK) {
        return error;
    }
    overlap = regions_overlap(&from, &to, length);
    if (overlap && exchange) {
        return EE_OVERLAP;
    }
    if (length == 0) {
        return EE_OK;
    }
    a = (uint8_t *)core_alloc(length);
    region_copy(c, &from, a, length, false);
    if (exchange) {
        b = (uint8_t *)core_alloc(length);
        region_copy(c, &to, b, length, false);
        region_copy(c, &from, b, length, true);
        core_free(b);
    }
    region_copy(c, &to, a, length, true);
    core_free(a);
    return overlap ? EE_OVERLAP_MOVED : EE_OK;
}

/* ---- The rest ------------------------------------------------------------------------ */

static unsigned mappable_array(EmsCall *c)
{
    unsigned n = frame_pages(c->d), i;
    switch (r8(c, X86_AL)) {
    case 0x00: {
        uint32_t at = at_of(c, X86_ES, X86_EDI);
        for (i = 0; i < n; i++) {
            dos_poke16(c->d, at + i * 4u, FRAME_SEG + i * (EMS_PAGE / 16u));
            dos_poke16(c->d, at + i * 4u + 2, i);
        }
        set16(c, X86_ECX, n);
        return EE_OK;
    }
    case 0x01:
        set16(c, X86_ECX, n);
        return EE_OK;
    default:
        return EE_SUBFUNCTION;
    }
}

static unsigned hardware_info(EmsCall *c)
{
    if (c->e->os_disabled) {
        return EE_DENIED;
    }
    switch (r8(c, X86_AL)) {
    case 0x00: {
        uint32_t at = at_of(c, X86_ES, X86_EDI);
        dos_poke16(c->d, at, EMS_PAGE / 16u);   /* raw pages: 16 KB */
        dos_poke16(c->d, at + 2, 0);            /* alternate register sets */
        dos_poke16(c->d, at + 4, CONTEXT_SIZE);
        dos_poke16(c->d, at + 6, 0);            /* DMA register sets */
        dos_poke16(c->d, at + 8, 0);            /* DMA channels: the usual way */
        return EE_OK;
    }
    case 0x01:
        return page_counts(c);
    default:
        return EE_SUBFUNCTION;
    }
}

static unsigned allocate_raw(EmsCall *c)
{
    if (r8(c, X86_AL) > 1) {
        return EE_SUBFUNCTION;
    }
    return allocate_handle(c, r16(c, X86_EBX), true);
}

/* 5Bh: set 0 only, which EMS lets software keep in a save area. */
static unsigned alternate_maps(EmsCall *c)
{
    uint32_t area;
    if (c->e->os_disabled) {
        return EE_DENIED;
    }
    switch (r8(c, X86_AL)) {
    case 0x00:
        set8(c, X86_BL, 0);
        x86_cpu_load_segment(c->d->cpu, X86_ES, (uint16_t)(c->e->alt_map >> 16));
        set16(c, X86_EDI, c->e->alt_map & 0xFFFF);
        if (c->e->alt_map != 0) {
            context_save(c, dos_linear(c->e->alt_map >> 16, c->e->alt_map & 0xFFFF));
        }
        return EE_OK;
    case 0x01:
        if (r8(c, X86_BL) != 0) {
            return EE_NO_ALT_SETS;
        }
        area = (uint32_t)c->s->seg[X86_ES].selector << 16 | r16(c, X86_EDI);
        c->e->alt_map = area;
        return area != 0 ? context_restore(c, dos_linear(area >> 16, area & 0xFFFF)) : EE_OK;
    case 0x02:
        set16(c, X86_EDX, CONTEXT_SIZE);
        return EE_OK;
    case 0x03:
    case 0x05:
        set8(c, X86_BL, 0);   /* none to give */
        return EE_OK;
    case 0x04:
    case 0x06:
    case 0x07:
    case 0x08:
        return r8(c, X86_BL) == 0 ? EE_OK : EE_NO_ALT_SETS;
    default:
        return EE_SUBFUNCTION;
    }
}

static unsigned warm_boot(EmsCall *c)
{
    CORE_UNUSED(c);
    return EE_OK;
}

/* 5Dh: the first call gives the access key; the others need it. */
static unsigned os_functions(EmsCall *c)
{
    uint32_t key = (uint32_t)r16(c, X86_EBX) << 16 | r16(c, X86_ECX);
    if (r8(c, X86_AL) > 2) {
        return EE_SUBFUNCTION;
    }
    if (c->e->os_key == 0) {
        if (r8(c, X86_AL) == 2) {
            return EE_DENIED;
        }
        c->e->os_key = 0x52494445u;
        set16(c, X86_EBX, c->e->os_key >> 16);
        set16(c, X86_ECX, c->e->os_key & 0xFFFF);
    } else if (key != c->e->os_key) {
        return EE_DENIED;
    }
    switch (r8(c, X86_AL)) {
    case 0x00: c->e->os_disabled = false; break;
    case 0x01: c->e->os_disabled = true; break;
    default:
        c->e->os_disabled = false;
        c->e->os_key = 0;   /* given back: the next call gets a new one */
        break;
    }
    return EE_OK;
}

typedef unsigned (*EmsFunction)(EmsCall *c);

static const EmsFunction FUNCTIONS[0x1E] = {
    status, frame_segment, page_counts, allocate, map, deallocate, version, save_map,
    restore_map, NULL, NULL, handle_count, handle_pages, all_handle_pages, page_map,
    partial_map, map_multiple, reallocate, attributes, handle_name, handle_directory,
    alter_and_jump, alter_and_call, move_exchange, mappable_array, hardware_info,
    allocate_raw, alternate_maps, warm_boot, os_functions,
};

void dos_ems_call(Dos *d)
{
    EmsCall c;
    unsigned ah, result;
    c.d = d;
    c.e = &d->emm;
    c.s = x86_cpu_state(d->cpu);
    ah = r8(&c, X86_AH);
    if (!d->emm.active) {
        set8(&c, X86_AH, EE_FUNCTION);
        return;
    }
    if (ah == 0xDE) {
        dos_vcpi_call(d, c.s);
        return;
    }
    if (ah < 0x40 || ah >= 0x40 + CORE_ARRAY_COUNT(FUNCTIONS) || FUNCTIONS[ah - 0x40] == NULL) {
        set8(&c, X86_AH, EE_FUNCTION);
        return;
    }
    result = FUNCTIONS[ah - 0x40](&c);
    if (result != NONE) {
        set8(&c, X86_AH, result);
    }
}

/* ---- The driver and its state ---------------------------------------------------------- */

void dos_ems_put_device(Dos *d, uint32_t next)
{
    uint32_t at = dos_linear(DOS_EMM_SEG, 0);
    static const uint8_t ENTRY[] = { 0xEA, DR_EMS & 0xFF, DR_EMS >> 8, 0x00, 0xF0, 0xCB };
    dos_poke32(d, at, next);
    dos_poke16(d, at + 4, 0xC000);   /* character device, IOCTL */
    dos_poke16(d, at + 6, DG_EMM_ENTRY + 5);   /* strategy, interrupt: RETF */
    dos_poke16(d, at + 8, DG_EMM_ENTRY + 5);
    dos_write_guest(d, at + 10, d->emm.ems ? "EMMXXXX0" : "EMMQXXX0", 8);
    dos_write_guest(d, at + DG_EMM_ENTRY, ENTRY, sizeof(ENTRY));
}

void dos_ems_init(Dos *d)
{
    DosEmm *e = &d->emm;
    unsigned p;
    e->handles = CORE_NEW_ARRAY(EmsHandle, EMS_HANDLES);
    e->handles[0].used = true;   /* the system's, with no pages */
    for (p = 0; p < EMS_FRAME_PAGES; p++) {
        e->map[p][0] = NONE;
        e->map[p][1] = NONE;
    }
}

void dos_ems_fini(Dos *d)
{
    DosEmm *e = &d->emm;
    unsigned i;
    if (e->handles == NULL) {
        return;
    }
    for (i = 0; i < EMS_HANDLES; i++) {
        core_free(e->handles[i].frames);
    }
    core_free(e->handles);
    e->handles = NULL;
}
