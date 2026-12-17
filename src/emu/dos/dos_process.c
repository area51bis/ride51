/*
 * emu/dos/dos_process.c - Processes: PSP, EXEC and termination.
 *
 * EXEC loads .COM images and MZ executables (told apart by the signature,
 * not the extension) as DOS does: the environment copied with the
 * program's path after it, the program's block (a .COM gets the largest
 * free block; an .EXE what its header asks for, at least its minimum,
 * high in the block when both are 0), the PSP with the parent's
 * inheritable handles, the command tail and the two FCBs, the relocations
 * applied, and the registers DOS starts programs with. Subfunctions 00h
 * (load and run), 01h (load for a debugger) and 03h (overlay).
 *
 * As on DOS, EXEC saves the parent's registers on the parent's stack and
 * its stack in its PSP; when the child ends, the parent goes on at the
 * address in the child's PSP (INT 22h) with its registers back.
 *
 * The program of the configuration runs as the child of a root process
 * (the one a shell would be), whose end stops the machine.
 *
 * Limits: the CP/M call at PSP:0005h is not served.
 */
#include "emu/dos/dos_internal.h"

#include "core/alloc.h"

#include <stdio.h>
#include <string.h>

enum {
    PSP_INT20 = 0x00, PSP_TOP = 0x02, PSP_CPM = 0x05, PSP_INT22 = 0x0A, PSP_INT23 = 0x0E,
    PSP_INT24 = 0x12, PSP_PARENT = 0x16, PSP_ENV = 0x2C, PSP_STACK = 0x2E, PSP_PREVIOUS = 0x38,
    PSP_VERSION = 0x40, PSP_CALL21 = 0x50, PSP_FCB1 = 0x5C, PSP_FCB2 = 0x6C, PSP_TAIL = 0x80
};

#define ENV_MAX 0x8000u

/* ---- PSP --------------------------------------------------------------------- */

static void make_psp(Dos *d, uint16_t seg, uint16_t parent, uint16_t top, uint16_t env)
{
    uint32_t at = dos_linear(seg, 0);
    static const uint8_t CPM[] = { 0x9A, 0xF0, 0xFE, 0x1D, 0xF0 };
    static const uint8_t CALL21[] = { 0xCD, 0x21, 0xCB };
    unsigned v;
    dos_fill_guest(d, at, 0, 0x100);
    dos_poke16(d, at + PSP_INT20, 0x20CD);
    dos_poke16(d, at + PSP_TOP, top);
    dos_write_guest(d, at + PSP_CPM, CPM, sizeof(CPM));
    for (v = 0; v < 3; v++) {
        dos_poke32(d, at + PSP_INT22 + v * 4, dos_peek32(d, (0x22 + v) * 4u));
    }
    dos_poke16(d, at + PSP_PARENT, parent);
    dos_poke16(d, at + PSP_ENV, env);
    dos_poke32(d, at + PSP_PREVIOUS, 0xFFFFFFFFu);
    dos_poke16(d, at + PSP_VERSION, d->config.version_major | d->config.version_minor << 8);
    dos_write_guest(d, at + PSP_CALL21, CALL21, sizeof(CALL21));
    dos_fill_guest(d, at + PSP_FCB1 + 1, ' ', 11);
    dos_fill_guest(d, at + PSP_FCB2 + 1, ' ', 11);
    dos_poke8(d, at + PSP_TAIL + 1, '\r');
    if (parent != seg) {
        dos_files_inherit(d, parent, seg);
    } else {
        dos_fill_guest(d, at + 0x18, 0xFF, DOS_PSP_JFT);
        dos_poke16(d, at + 0x32, DOS_PSP_JFT);
        dos_poke32(d, at + 0x34, (uint32_t)seg << 16 | 0x18);
    }
}

/* ---- Images ------------------------------------------------------------------ */

typedef struct Image {
    const uint8_t *data;
    size_t         size;
    bool           exe;
    uint32_t       offset;        /* of the load image in the file */
    uint32_t       length;        /* of the load image */
    uint16_t       min_extra, max_extra;
    uint16_t       ss, sp, cs, ip;
    uint16_t       relocs, reloc_offset;
} Image;

static uint16_t word_at(const uint8_t *p, size_t at)
{
    return (uint16_t)(p[at] | p[at + 1] << 8);
}

static unsigned parse_image(const uint8_t *data, size_t size, Image *img)
{
    memset(img, 0, sizeof(*img));
    img->data = data;
    img->size = size;
    bool mz = size >= 0x1C && ((data[0] == 'M' && data[1] == 'Z') ||
                               (data[0] == 'Z' && data[1] == 'M'));
    if (mz) {
        uint32_t last = word_at(data, 2), pages = word_at(data, 4);
        uint32_t header = word_at(data, 8) * 16u;
        uint32_t file_end = pages * 512u - (last != 0 ? 512u - last : 0);
        img->exe = true;
        if (header > size || pages == 0) {
            return DE_FORMAT;
        }
        if (file_end > size) {
            file_end = (uint32_t)size;
        }
        img->offset = header;
        img->length = file_end > header ? file_end - header : 0;
        img->relocs = word_at(data, 6);
        img->min_extra = word_at(data, 0x0A);
        img->max_extra = word_at(data, 0x0C);
        img->ss = word_at(data, 0x0E);
        img->sp = word_at(data, 0x10);
        img->ip = word_at(data, 0x14);
        img->cs = word_at(data, 0x16);
        img->reloc_offset = word_at(data, 0x18);
        if ((uint32_t)img->reloc_offset + img->relocs * 4u > size) {
            return DE_FORMAT;
        }
        return 0;
    }
    if (size > 0xFF00) {
        return DE_MEMORY;   /* a .COM must fit in its segment with the PSP and a stack */
    }
    img->length = (uint32_t)size;
    return 0;
}

static unsigned image_paras(const Image *img)
{
    return (img->length + 15u) / 16u;
}

/* Copies the image to `seg` and applies the relocations with `base`. */
static void place_image(Dos *d, const Image *img, uint16_t seg, uint16_t base)
{
    unsigned i;
    dos_write_guest(d, dos_linear(seg, 0), img->data + img->offset, img->length);
    for (i = 0; i < img->relocs; i++) {
        size_t at = img->reloc_offset + i * 4u;
        uint16_t offset = word_at(img->data, at);
        uint16_t segment = word_at(img->data, at + 2);
        uint32_t where = dos_linear((uint16_t)(seg + segment), offset);
        dos_poke16(d, where, dos_peek16(d, where) + base);
    }
}

/* ---- Environment ------------------------------------------------------------- */

/* Length of the strings of an environment, with the final NUL. */
static uint32_t env_length(Dos *d, uint16_t seg)
{
    uint32_t at = dos_linear(seg, 0), n;
    if (seg == 0) {
        return 0;
    }
    for (n = 0; n + 1 < ENV_MAX; n++) {
        if (dos_peek8(d, at + n) == 0 && (n == 0 || dos_peek8(d, at + n + 1) == 0)) {
            return n == 0 ? 1 : n + 2;
        }
    }
    return ENV_MAX;
}

/* A copy of the environment at `source` with `program` after it. */
static unsigned make_env(Dos *d, uint16_t source, const char *program, uint16_t *seg)
{
    uint32_t len = env_length(d, source);
    uint32_t path_len = (uint32_t)strlen(program) + 1;
    uint32_t total = (len == 0 ? 2 : len) + 2 + path_len;
    uint16_t largest;
    uint32_t at;
    unsigned e = dos_mem_alloc(d, (uint16_t)((total + 15) / 16), 8, seg, &largest);
    if (e != 0) {
        return e;
    }
    at = dos_linear(*seg, 0);
    if (len == 0) {
        dos_poke16(d, at, 0);
        len = 2;
    } else {
        uint32_t i;
        for (i = 0; i < len; i++) {
            dos_poke8(d, at + i, dos_peek8(d, dos_linear(source, 0) + i));
        }
    }
    dos_poke16(d, at + len, 1);
    dos_write_guest(d, at + len + 2, program, path_len);
    return 0;
}

/* ---- Loading ------------------------------------------------------------------ */

typedef struct ExecArgs {
    uint16_t env;             /* 0: the parent's */
    uint8_t  tail[128];       /* count, characters, CR */
    uint8_t  fcb1[16], fcb2[20];
    bool     parse_fcbs;      /* make the FCBs from the tail */
} ExecArgs;

typedef struct ExecResult {
    uint16_t psp;
    uint16_t image;           /* where the image starts */
    uint16_t cs, ip, ss, sp;
    uint16_t ax;
} ExecResult;

static void program_name(const DosPath *path, char name[9])
{
    const char *last = strrchr(path->path, '\\') + 1;
    size_t n = strcspn(last, ".");
    if (n > 8) {
        n = 8;
    }
    memcpy(name, last, n);
    name[n] = '\0';
}

static unsigned drive_valid_byte(Dos *d, uint32_t fcb)
{
    unsigned drive = dos_peek8(d, fcb);
    return drive == 0 || dos_drive_valid(d, drive - 1) ? 0x00 : 0xFF;
}


/* The block of a program of `img`: the largest there is (a .COM), or as
 * much as its header asks for; 0 or DE_MEMORY. */
static unsigned try_block(Dos *d, const Image *img, uint16_t *seg)
{
    uint16_t largest, block;
    unsigned e;
    dos_mem_alloc(d, 0xFFFF, 8, seg, &largest);   /* only to learn the largest */
    if (img->exe) {
        uint32_t need = image_paras(img) + 0x10u + img->min_extra;
        uint32_t want = img->min_extra == 0 && img->max_extra == 0
                            ? 0xFFFFu
                            : image_paras(img) + 0x10u + img->max_extra;
        block = (uint16_t)(want < largest ? want : largest);
        e = need > largest ? DE_MEMORY : 0;
    } else {
        block = largest;
        e = image_paras(img) + 0x10u + 0x10u > largest ? DE_MEMORY : 0;
    }
    return e == 0 ? dos_mem_alloc(d, block, 8, seg, &largest) : e;
}

/* With upper memory linked and a strategy that wants it (LH), the
 * program goes there when it fits, else (80h) low; as DOS 5 does. */
static unsigned program_block(Dos *d, const Image *img, uint16_t *seg)
{
    uint8_t strategy = d->strategy;
    unsigned e;
    if (!d->umb_linked || !(strategy & 0xC0)) {
        return try_block(d, img, seg);
    }
    d->strategy = (uint8_t)((strategy & 0x03) | 0x40);   /* upper memory only */
    e = try_block(d, img, seg);
    if (e != 0 && !(strategy & 0x40)) {
        d->strategy = (uint8_t)(strategy & 0x03);
        e = try_block(d, img, seg);
    }
    d->strategy = strategy;
    return e;
}

static unsigned exec_load(Dos *d, const DosPath *path, const ExecArgs *args, ExecResult *out)
{
    uint8_t *data;
    size_t size;
    Image img;
    char full[DOS_PATH_MAX + 3], name[9];
    uint16_t env, seg, block, load;
    unsigned e = dos_file_load(d, path, &data, &size);
    uint32_t psp;
    if (e != 0) {
        return e;
    }
    e = parse_image(data, size, &img);
    full[0] = (char)('A' + path->drive);
    full[1] = ':';
    strcpy(full + 2, path->path);
    if (e == 0) {
        e = make_env(d, args->env != 0 ? args->env : dos_peek16(d, dos_linear(d->psp, PSP_ENV)),
                     full, &env);
    }
    if (e != 0) {
        core_free(data);
        return e;
    }
    /* the program's block */
    e = program_block(d, &img, &seg);
    if (e != 0) {
        dos_mem_free(d, env);
        core_free(data);
        return e;
    }
    block = dos_mem_size(d, seg);
    dos_mem_set_owner(d, seg, seg);
    dos_mem_set_owner(d, env, seg);
    program_name(path, name);
    dos_mem_set_name(d, seg, name);
    make_psp(d, seg, d->psp, (uint16_t)(seg + block), env);
    psp = dos_linear(seg, 0);
    /* command tail and FCBs */
    dos_write_guest(d, psp + PSP_TAIL, args->tail, 128);
    if (args->parse_fcbs) {
        uint32_t p = psp + PSP_TAIL + 1;
        dos_parse_fcb_name(d, &p, psp + PSP_FCB1, 0x01);
        dos_parse_fcb_name(d, &p, psp + PSP_FCB2, 0x01);
    } else {
        dos_write_guest(d, psp + PSP_FCB1, args->fcb1, sizeof(args->fcb1));
        dos_write_guest(d, psp + PSP_FCB2, args->fcb2, sizeof(args->fcb2));
    }
    out->psp = seg;
    out->ax = (uint16_t)(drive_valid_byte(d, psp + PSP_FCB1) |
                         drive_valid_byte(d, psp + PSP_FCB2) << 8);
    if (img.exe) {
        bool high = img.min_extra == 0 && img.max_extra == 0;
        load = (uint16_t)(high ? seg + block - image_paras(&img) : seg + 0x10u);
        place_image(d, &img, load, load);
        out->image = load;
        out->cs = (uint16_t)(load + img.cs);
        out->ip = img.ip;
        out->ss = (uint16_t)(load + img.ss);
        out->sp = img.sp;
    } else {
        uint32_t bytes = (uint32_t)block * 16u;
        place_image(d, &img, (uint16_t)(seg + 0x10), 0);
        out->image = seg;
        out->cs = out->ss = seg;
        out->ip = 0x100;
        out->sp = bytes >= 0x10000u ? 0xFFFE : (uint16_t)(bytes - 2);
        dos_poke16(d, dos_linear(seg, out->sp), 0);   /* RET goes to INT 20h */
    }
    core_free(data);
    return 0;
}

/* Starts a loaded program. */
static void start(Dos *d, const ExecResult *r)
{
    X86State *s = x86_cpu_state(d->cpu);
    d->psp = r->psp;
    d->dta_seg = r->psp;
    d->dta_off = 0x80;
    x86_cpu_load_segment(d->cpu, X86_DS, r->psp);
    x86_cpu_load_segment(d->cpu, X86_ES, r->psp);
    x86_cpu_load_segment(d->cpu, X86_SS, r->ss);
    x86_cpu_load_segment(d->cpu, X86_CS, r->cs);
    s->eip = r->ip;
    /* the registers DOS starts programs with */
    s->regs[X86_EAX] = r->ax;
    s->regs[X86_EBX] = 0;
    s->regs[X86_ECX] = 0x00FF;
    s->regs[X86_EDX] = r->psp;
    s->regs[X86_ESI] = r->ip;
    s->regs[X86_EDI] = r->sp;
    s->regs[X86_EBP] = 0x091C;
    s->regs[X86_ESP] = r->sp;
    s->eflags = (s->eflags & (X86_FLAG_VM | X86_FLAG_IOPL)) | 0x0202;   /* V86 stays */
}

/* ---- Boot --------------------------------------------------------------------- */

/* The root process: its environment, PSP and standard handles. */
static void make_root(Dos *d)
{
    char blaster[32], defaults[96];
    const char *text = d->environment;
    uint16_t env, psp, largest;
    uint32_t at, n = 0;
    int con, aux, prn;
    if (text == NULL) {   /* the defaults, with the sound card's BLASTER */
        pc_sound_blaster(d->m, blaster);
        snprintf(defaults, sizeof(defaults), "COMSPEC=C:\\COMMAND.COM\nPATH=C:\\\n%s%s%s",
                 blaster[0] != '\0' ? "BLASTER=" : "", blaster, blaster[0] != '\0' ? "\n" : "");
        text = defaults;
    }
    dos_mem_alloc(d, 0x20, 8, &env, &largest);   /* 512 bytes */
    dos_mem_alloc(d, 0x10, 8, &psp, &largest);
    at = dos_linear(env, 0);
    {
        const char *parts[2];   /* then CONFIG.SYS's SET lines */
        size_t k;
        parts[0] = text;
        parts[1] = d->sys.environment;
        for (k = 0; k < 2; k++) {
            for (text = parts[k]; *text != '\0' && n < 0x200 - 3; text++) {
                dos_poke8(d, at + n++, *text == '\n' ? 0 : (uint8_t)*text);
            }
        }
    }
    dos_poke8(d, at + n++, 0);
    dos_poke16(d, at + n, 0);   /* no program path after it */
    dos_mem_set_owner(d, env, psp);
    dos_mem_set_owner(d, psp, psp);
    dos_mem_set_name(d, psp, "RIDE_DOS");
    d->root_psp = psp;
    d->psp = psp;
    make_psp(d, psp, psp, (uint16_t)(psp + 0x10), env);
    con = dos_file_open_device(d, DOS_DEV_CON);
    aux = dos_file_open_device(d, DOS_DEV_AUX);
    prn = dos_file_open_device(d, DOS_DEV_PRN);
    d->files[con].refs = 3;
    dos_poke8(d, dos_linear(psp, 0x18), (unsigned)con);
    dos_poke8(d, dos_linear(psp, 0x19), (unsigned)con);
    dos_poke8(d, dos_linear(psp, 0x1A), (unsigned)con);
    dos_poke8(d, dos_linear(psp, 0x1B), (unsigned)aux);
    dos_poke8(d, dos_linear(psp, 0x1C), (unsigned)prn);
    d->dta_seg = psp;
    d->dta_off = 0x80;
}

DosStatus dos_process_boot(Dos *d)
{
    uint16_t top = (uint16_t)(dos_peek16(d, 0x413) * 64u);   /* the BIOS's memory size */
    DosPath path;
    ExecArgs args;
    ExecResult r;
    unsigned e, i;
    size_t len;
    const char *boot, *tail;
    d->drive = (uint8_t)d->config.current_drive;
    for (i = 0; i < DOS_DRIVES && !dos_drive_valid(d, d->drive); i++) {
        d->drive = (uint8_t)i;
    }
    d->strategy = 0;
    d->break_on = d->sys.break_on;
    if (d->sys.numlock >= 0) {   /* NUMLOCK= */
        uint8_t flags = dos_peek8(d, 0x417);
        dos_poke8(d, 0x417, d->sys.numlock ? flags | 0x20u : flags & ~0x20u);
    }
    d->con_scan = 0;
    d->con_column = 0;
    d->con_line_len = d->con_line_at = 0;
    d->con_template_len = 0;
    d->return_code = 0;
    dos_info_init(d);
    dos_files_init(d);
    dos_mem_init(d, DOS_FIRST_MCB, top);
    if (d->sys.umb) {   /* DOS=UMB */
        dos_mem_add_umbs(d);
    }
    for (i = 0; i < DOS_DRIVES; i++) {
        dos_cds_update(d, i);
    }
    make_root(d);
    if (!dos_drive_valid(d, d->drive)) {
        return dos_fail_boot(d, "no drive is mounted");
    }
    /* The program, or the shell; with an AUTOEXEC.BAT, the shell that runs
     * it and then the program (D-059); CONFIG.SYS's SHELL= at the prompt. */
    d->boot_command = d->autoexec_bat != NULL && d->program != NULL;
    d->boot_exec = d->boot_failed = false;
    boot = d->boot_command ? NULL : d->program;
    tail = d->boot_command ? "/P" : d->arguments;
    if (boot == NULL && !d->boot_command && d->sys.shell[0] != '\0') {
        boot = d->sys.shell;
        tail = d->sys.shell_args;
    }
    if (boot == NULL) {
        boot = "C:\\COMMAND.COM";
    }
    e = dos_path_parse_text(d, boot, &path);
    if (e != 0) {
        return dos_fail_boot(d, "invalid program path '%s'", boot);
    }
    memset(&args, 0, sizeof(args));
    len = strlen(tail);
    if (len > 125) {
        return dos_fail_boot(d, "the command tail is longer than 126 characters");
    }
    args.tail[0] = (uint8_t)(len > 0 ? len + 1 : 0);
    if (len > 0) {
        args.tail[1] = ' ';
        memcpy(args.tail + 2, tail, len);
    }
    args.tail[1 + args.tail[0]] = '\r';
    args.parse_fcbs = true;
    e = exec_load(d, &path, &args, &r);
    if (e != 0) {
        return dos_fail_boot(d, "cannot run '%s': DOS error %u", boot, e);
    }
    /* Its end comes back to the root, which stops the machine. */
    dos_poke16(d, dos_linear(r.psp, PSP_INT22), DR_HALT);
    dos_poke16(d, dos_linear(r.psp, PSP_INT22 + 2), BIOS_SEG);
    start(d, &r);
    if (d->config.started != NULL && !d->boot_command) {   /* else at the shell's EXEC */
        d->config.started(d->config.console_user, boot, r.psp, r.image);
    }
    return DOS_JUMP;
}

/* ---- INT 21h/4Bh -------------------------------------------------------------- */

static unsigned overlay(Dos *d, const DosPath *path, uint32_t params)
{
    uint8_t *data;
    size_t size;
    Image img;
    unsigned e = dos_file_load(d, path, &data, &size);
    if (e != 0) {
        return e;
    }
    e = parse_image(data, size, &img);
    if (e == 0) {
        if (!img.exe) {
            img.length = (uint32_t)size;
        }
        place_image(d, &img, dos_peek16(d, params), dos_peek16(d, params + 2));
    }
    core_free(data);
    return e;
}

/* Saves the caller's registers on its stack, as DOS does for EXEC. */
static uint16_t save_caller(Dos *d, const DosFrame *f)
{
    static const uint8_t ORDER[] = { X86_EAX, X86_EBX, X86_ECX, X86_EDX, X86_ESI, X86_EDI,
                                     X86_EBP };
    uint16_t sp = (uint16_t)(f->sp - 18);
    unsigned i;
    for (i = 0; i < CORE_ARRAY_COUNT(ORDER); i++) {
        dos_poke16(d, dos_linear(f->ss, sp + i * 2u), x86_reg16(f->in.r, ORDER[i]));
    }
    dos_poke16(d, dos_linear(f->ss, sp + 14u), f->in.ds);
    dos_poke16(d, dos_linear(f->ss, sp + 16u), f->in.es);
    return sp;
}

DosStatus dos_int21_exec(Dos *d, DosFrame *f)
{
    unsigned mode = dos_r8(f, X86_AL);
    uint32_t params = dos_linear(f->r.es, dos_r16(f, X86_EBX));
    DosPath path;
    ExecArgs args;
    ExecResult r;
    uint32_t tail, return_ip;
    unsigned e = dos_path_parse(d, dos_linear(f->r.ds, dos_r16(f, X86_EDX)), &path);
    if (e != 0) {
        return dos_error(d, f, e);
    }
    if (mode == 3) {
        e = overlay(d, &path, params);
        return e != 0 ? dos_error(d, f, e) : dos_ok(f);
    }
    if (mode > 1) {
        return dos_error(d, f, DE_FUNCTION);
    }
    memset(&args, 0, sizeof(args));
    args.env = dos_peek16(d, params);
    tail = dos_peek32(d, params + 2);
    dos_read_guest(d, dos_linear(tail >> 16, tail & 0xFFFF), args.tail, sizeof(args.tail));
    if (args.tail[0] > 126) {
        args.tail[0] = 126;
    }
    args.tail[1 + args.tail[0]] = '\r';
    tail = dos_peek32(d, params + 6);
    dos_read_guest(d, dos_linear(tail >> 16, tail & 0xFFFF), args.fcb1, sizeof(args.fcb1));
    tail = dos_peek32(d, params + 10);
    dos_read_guest(d, dos_linear(tail >> 16, tail & 0xFFFF), args.fcb2, sizeof(args.fcb2));
    e = exec_load(d, &path, &args, &r);
    if (e != 0) {
        return dos_error(d, f, e);
    }
    /* The child ends where the parent called: INT 22h and the child's PSP. */
    return_ip = dos_peek32(d, dos_linear(f->ss, f->sp));
    dos_poke32(d, 0x22 * 4u, return_ip);
    dos_poke32(d, dos_linear(r.psp, PSP_INT22), return_ip);
    if (mode == 1) {
        /* for a debugger: AX on the child's stack, its SS:SP and CS:IP */
        r.sp = (uint16_t)(r.sp - 2);
        dos_poke16(d, dos_linear(r.ss, r.sp), r.ax);
        dos_poke16(d, params + 0x0E, r.sp);
        dos_poke16(d, params + 0x10, r.ss);
        dos_poke16(d, params + 0x12, r.ip);
        dos_poke16(d, params + 0x14, r.cs);
        d->psp = r.psp;
        return dos_ok(f);
    }
    {
        uint16_t sp = save_caller(d, f);
        uint16_t parent = d->psp;
        dos_poke16(d, dos_linear(parent, PSP_STACK), sp);
        dos_poke16(d, dos_linear(parent, PSP_STACK + 2), f->ss);
    }
    start(d, &r);
    if (d->boot_exec) {   /* the shell runs the program of the configuration */
        d->boot_exec = false;
        if (d->config.started != NULL) {
            d->config.started(d->config.console_user, d->program, r.psp, r.image);
        }
    }
    return DOS_JUMP;
}

/* ---- Termination ---------------------------------------------------------------- */

DosStatus dos_terminate(Dos *d, unsigned code, unsigned type, uint16_t keep)
{
    X86State *s = x86_cpu_state(d->cpu);
    uint16_t psp = d->psp;
    uint32_t at = dos_linear(psp, 0);
    uint16_t parent = dos_peek16(d, at + PSP_PARENT);
    uint16_t ss, sp, largest;
    unsigned v;
    dos_dpmi_process_ended(d, psp);   /* a DPMI client's PSP gets its environment back */
    d->return_code = (uint16_t)(type << 8 | (code & 0xFF));
    for (v = 0; v < 3; v++) {
        dos_poke32(d, (0x22 + v) * 4u, dos_peek32(d, at + PSP_INT22 + v * 4));
    }
    if (type == 3) {
        dos_mem_resize(d, psp, keep < 6 ? 6 : keep, &largest);
    } else {
        dos_files_close_all(d, psp);
        dos_mem_free_owned(d, psp);
    }
    d->depth = 0;
    dos_poke8(d, dos_linear(DOS_SEG, DG_INDOS), 0);
    if (parent == d->root_psp || parent == psp) {
        /* the program run at boot has ended */
        d->finished = true;
        d->exit_code = d->boot_failed ? -1 : (int)(code & 0xFF);
        d->psp = d->root_psp;
        x86_cpu_load_segment(d->cpu, X86_CS, BIOS_SEG);
        s->eip = DR_HALT;
        return DOS_STOP;
    }
    d->psp = parent;
    d->dta_seg = parent;
    d->dta_off = 0x80;
    /* The parent's stack as EXEC left it: its registers, then its INT 21h
     * frame; it goes on at INT 22h's address. */
    sp = dos_peek16(d, dos_linear(parent, PSP_STACK));
    ss = dos_peek16(d, dos_linear(parent, PSP_STACK + 2));
    {
        static const uint8_t ORDER[] = { X86_EAX, X86_EBX, X86_ECX, X86_EDX, X86_ESI, X86_EDI,
                                         X86_EBP };
        unsigned i;
        for (i = 0; i < CORE_ARRAY_COUNT(ORDER); i++) {
            x86_set_reg16(s->regs, ORDER[i], dos_peek16(d, dos_linear(ss, sp + i * 2u)));
        }
        x86_cpu_load_segment(d->cpu, X86_DS, dos_peek16(d, dos_linear(ss, sp + 14u)));
        x86_cpu_load_segment(d->cpu, X86_ES, dos_peek16(d, dos_linear(ss, sp + 16u)));
    }
    s->eflags = (s->eflags & 0xFFFF0000u) |
                (dos_peek16(d, dos_linear(ss, sp + 22u)) & ~X86_FLAG_CF);
    x86_cpu_load_segment(d->cpu, X86_SS, ss);
    x86_set_reg16(s->regs, X86_ESP, sp + 24u);
    x86_cpu_load_segment(d->cpu, X86_CS, dos_peek16(d, 0x22 * 4u + 2));
    s->eip = dos_peek16(d, 0x22 * 4u);
    return DOS_JUMP;
}

DosStatus dos_int21_terminate_old(Dos *d, DosFrame *f)
{
    CORE_UNUSED(f);
    return dos_terminate(d, 0, 0, 0);
}

DosStatus dos_int21_exit(Dos *d, DosFrame *f)
{
    return dos_terminate(d, dos_r8(f, X86_AL), 0, 0);
}

DosStatus dos_int21_keep(Dos *d, DosFrame *f)
{
    return dos_terminate(d, dos_r8(f, X86_AL), 3, (uint16_t)dos_r16(f, X86_EDX));
}

DosStatus dos_int27(Dos *d, DosFrame *f)
{
    return dos_terminate(d, 0, 3, (uint16_t)((dos_r16(f, X86_EDX) + 15u) / 16u));
}

DosStatus dos_int21_return_code(Dos *d, DosFrame *f)
{
    dos_set_r16(f, X86_EAX, d->return_code);
    d->return_code = 0;   /* given once */
    return dos_ok(f);
}

DosStatus dos_int21_set_psp(Dos *d, DosFrame *f)
{
    d->psp = (uint16_t)dos_r16(f, X86_EBX);
    return DOS_DONE;
}

DosStatus dos_int21_get_psp(Dos *d, DosFrame *f)
{
    dos_set_r16(f, X86_EBX, d->psp);
    return DOS_DONE;
}

DosStatus dos_int21_child_psp(Dos *d, DosFrame *f)
{
    uint16_t seg = (uint16_t)dos_r16(f, X86_EDX);
    make_psp(d, seg, d->psp, (uint16_t)dos_r16(f, X86_ESI),
             dos_peek16(d, dos_linear(d->psp, PSP_ENV)));
    d->psp = seg;
    return DOS_DONE;
}

DosStatus dos_int21_create_psp(Dos *d, DosFrame *f)
{
    uint16_t seg = (uint16_t)dos_r16(f, X86_EDX);
    uint8_t copy[0x100];
    unsigned v;
    dos_read_guest(d, dos_linear(d->psp, 0), copy, sizeof(copy));
    dos_write_guest(d, dos_linear(seg, 0), copy, sizeof(copy));
    for (v = 0; v < 3; v++) {
        dos_poke32(d, dos_linear(seg, PSP_INT22 + v * 4), dos_peek32(d, (0x22 + v) * 4u));
    }
    return DOS_DONE;
}
