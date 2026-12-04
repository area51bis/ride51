/*
 * apps/cpc51/app/run.c - The CPC emulator's machine and its running (see
 * cpc51.h).
 */
#include "cpc51.h"

#include "app/dirs.h"
#include "core/alloc.h"
#include "core/str.h"
#include "core/path.h"
#include "emu/cpc/cpc_amsdos.h"
#include "emu/cpc/cpc_snapshot.h"
#include "emu/cpc/cpc_text.h"
#include "rdp/rdp_screen.h"
#include "rdp/rdp_server.h"
#include "plat/fs.h"
#include "plat/keys.h"
#include "plat/time.h"

#include <stdio.h>
#include <string.h>

/* ---- The machine ------------------------------------------------------------- */

/* A ROM file in the ROMs' folder (`user`). */
static CoreStatus read_rom(void *user, const char *name, char **data, size_t *size,
                           CoreError *err)
{
    CoreStrBuf where;
    CoreStatus status;
    core_strbuf_init(&where);
    core_strbuf_append_cstr(&where, (const char *)user);
    core_path_append(&where, core_str_from_cstr(name));
    status = plat_file_read_all(core_strbuf_cstr(&where), data, size, err);
    core_strbuf_fini(&where);
    return status;
}

/* The disks of the machine there is go to `m` if it has drives, or are
 * written back and their files forgotten. */
static bool carry_disks(Front *f, CpcMachine *m, CoreError *err)
{
    unsigned i;
    if (f->m == NULL || !cpc_machine_has_disks(f->m)) {
        return true;
    }
    if (cpc_machine_has_disks(m)) {
        for (i = 0; i < CPC_DRIVES; i++) {
            if (disk_present(cpc_machine_disk(f->m, i))) {
                cpc_machine_insert_disk(m, i, cpc_machine_disk(f->m, i));
            }
        }
        return true;
    }
    if (!front_flush_disks(f, err)) {
        return false;
    }
    front_close_disks(f);
    return true;
}

bool front_make_machine(Front *f, const CpcModel *model, CoreError *err)
{
    CpcMachine *m = cpc_machine_create(model, f->crtc);
    CoreStrBuf dir;
    bool ok = true;
    core_strbuf_init(&dir);
    if (f->o->rom_dir != NULL) {
        core_strbuf_append_cstr(&dir, f->o->rom_dir);
    } else if (app_dir(APP_DIR_DATA, "cpc51", &dir, err) == CORE_STATUS_OK) {
        core_path_append(&dir, CORE_STR_LIT("cpc"));
    } else {
        ok = false;
    }
    if (ok && cpc_machine_load_roms(m, read_rom, (void *)core_strbuf_cstr(&dir), err) !=
                  CORE_STATUS_OK) {
        CoreError why = *err;
        core_error_set(err, why.code, "the %s's ROMs: %s%s", model->name, why.message,
                       f->o->rom_dir == NULL ? " (put them in data/cpc beside cpc51, or give "
                                               "--rom-dir)" : "");
        ok = false;
    }
    core_strbuf_fini(&dir);
    if (!ok || !carry_disks(f, m, err)) {
        cpc_machine_destroy(m);
        return false;
    }
    cpc_machine_set_tape_traps(m, f->tape_traps);
    cpc_machine_power_on(m);
    cpc_machine_destroy(f->m);
    f->m = m;
    f->ready = cpc_machine_now(m) + (EmuTime)model->boot_frames * CPC_FRAME_TSTATES;
    f->pictures = 0;
    memset(f->held, 0, sizeof f->held);
    return true;
}

void front_type_at_boot(Front *f, const char *text)
{
    CpcMachine *m = f->m;
    cpc_machine_type(m, text, CORE_MAX(cpc_machine_now(m), f->ready), NULL, NULL);
}

void front_set_tape_traps(Front *f, bool on)
{
    f->tape_traps = on;
    cpc_machine_set_tape_traps(f->m, on);
}

void front_run_to_boot(Front *f)
{
    while (cpc_machine_now(f->m) < f->ready) {
        cpc_machine_run(f->m, f->ready);
    }
}

/* ---- Files ------------------------------------------------------------------------ */

typedef enum FileKind { FILE_SNAPSHOT, FILE_TAPE, FILE_DISK, FILE_UNKNOWN } FileKind;

static const struct {
    const char *pattern;
    FileKind    kind;
} KINDS[] = {
    { "*.sna", FILE_SNAPSHOT },
    { "*.cdt", FILE_TAPE },
    { "*.tzx", FILE_TAPE },
    { "*.dsk", FILE_DISK },
};

static FileKind kind_of(CoreStr name)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(KINDS); i++) {
        if (core_path_match(core_str_from_cstr(KINDS[i].pattern), core_path_filename(name),
                            true)) {
            return KINDS[i].kind;
        }
    }
    return FILE_UNKNOWN;
}

bool front_openable(CoreStr name)
{
    return kind_of(name) != FILE_UNKNOWN;
}

/* A snapshot: in a machine of its model and CRTC type. */
static bool open_snapshot(Front *f, const uint8_t *data, size_t size, CoreError *err)
{
    const CpcModel *model;
    int crtc;
    if (!cpc_snapshot_model(data, size, &model, &crtc, err)) {
        return false;
    }
    if (crtc >= 0) {
        f->crtc = (unsigned)crtc;
    }
    if ((model != f->m->model || f->crtc != f->m->crtc.type) &&
        !front_make_machine(f, model, err)) {
        return false;
    }
    return cpc_snapshot_load(f->m, data, size, err) == CORE_STATUS_OK;
}

/* What runs the disk in drive A: RUN" and its program (cpc_amsdos_program), DISC if it
 * has none that AMSDOS shows. */
static void append_run_disk(Front *f, CoreStrBuf *text)
{
    char name[CPC_AMSDOS_NAME_MAX];
    if (!cpc_amsdos_program(cpc_machine_disk(f->m, 0), name)) {
        strcpy(name, "DISC");
    }
    core_strbuf_append_fmt(text, "run\"%s\r", name);
}

static bool insert_disk(Front *f, unsigned drive, const char *name, const uint8_t *data,
                        size_t size, const char *path, CoreError *err);

/* A file's bytes, `name` its name (from a ZIP archive: `path` NULL, its disk not written
 * back). */
static bool open_bytes(Front *f, const char *name, const uint8_t *data, size_t size,
                       const char *path, bool auto_load, const char *type, CoreError *err)
{
    FileKind kind = kind_of(core_str_from_cstr(name));
    bool typing = type != NULL && type[0] != '\0', started = false, ok;
    CoreStrBuf text;
    if (kind == FILE_UNKNOWN) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT,
                       "%s: not a snapshot (.sna), a tape (.cdt, .tzx), a disk (.dsk) or a ZIP "
                       "archive of them", name);
        return false;
    }
    core_strbuf_init(&text);
    if (kind == FILE_DISK) {
        ok = insert_disk(f, 0, name, data, size, path, err);
        if (ok && auto_load) {   /* BASIC's prompt reached at once: RUN" if not started */
            front_run_to_boot(f);
            started = cpc_machine_start_disk_program(f->m);
            if (!started) {
                append_run_disk(f, &text);
            }
        }
    } else if (kind == FILE_SNAPSHOT) {
        ok = open_snapshot(f, data, size, err);
        started = true;
    } else {
        ok = cpc_machine_insert_tape(f->m, data, size, err) == CORE_STATUS_OK;
        if (ok && auto_load) {   /* BASIC's prompt reached at once: RUN" if not started */
            front_run_to_boot(f);
            started = cpc_machine_start_tape_program(f->m);
        }
        core_strbuf_append_cstr(&text, ok && auto_load && !started ? f->m->model->tape_keys
                                                                   : "");
    }
    if (ok && started && typing) {   /* typed at once into what runs */
        cpc_machine_type(f->m, type, cpc_machine_now(f->m), NULL, NULL);
    }
    typing = typing && !started;
    core_strbuf_append_cstr(&text, ok && typing ? type : "");
    if (text.len > 0) {
        front_type_at_boot(f, core_strbuf_cstr(&text));
    }
    core_strbuf_fini(&text);
    if (ok) {
        CoreStr base = core_path_filename(core_str_from_cstr(name));
        snprintf(f->name, sizeof f->name, "%.*s", (int)base.len, base.ptr);
    }
    return ok;
}

bool front_open(Front *f, const char *path, const char *entry, bool auto_load, const char *type,
                CoreError *err)
{
    uint8_t *bytes = NULL;
    size_t size = 0;
    CoreStrBuf name;
    bool archived = false, ok;
    core_strbuf_init(&name);
    ok = emu_read_file(path, entry, front_openable, &bytes, &size, &name, &archived, err) &&
         open_bytes(f, core_strbuf_cstr(&name), bytes, size, archived ? NULL : path, auto_load,
                    type, err);
    core_free(bytes);
    core_strbuf_fini(&name);
    return ok;
}

/* ---- Disks ------------------------------------------------------------------------- */

static void set_disk_path(Front *f, unsigned drive, const char *path)
{
    core_free(f->disk_path[drive]);
    f->disk_path[drive] = path != NULL ? core_str_dup(path) : NULL;
}

/* Drive `drive`'s disk as an image at `path`, of the format its extension gives. */
static bool write_disk(Front *f, unsigned drive, const char *path, CoreError *err)
{
    const DiskFormat *format = cpc_disk_format_of(path);
    bool ok;
    if (format == NULL) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT, "not a disk image (.dsk)");
        ok = false;
    } else {
        ok = emu_disk_save(cpc_machine_disk(f->m, drive), format, path, err);
    }
    if (!ok) {
        CoreError why = *err;
        core_error_set(err, why.code, "drive %c's disk, %s: %s", 'A' + drive, path,
                       why.message);
    }
    return ok;
}

/* Drive `drive`'s disk written back to its file if it changed. */
static bool flush_disk(Front *f, unsigned drive, CoreError *err)
{
    const Disk *disk;
    if (!cpc_machine_has_disks(f->m)) {
        return true;
    }
    disk = cpc_machine_disk(f->m, drive);
    if (!disk_present(disk) || !disk->modified || f->disk_path[drive] == NULL) {
        return true;
    }
    return write_disk(f, drive, f->disk_path[drive], err);
}

bool front_flush_disks(Front *f, CoreError *err)
{
    bool ok = true;
    unsigned i;
    for (i = 0; i < CPC_DRIVES; i++) {
        CoreError why;
        if (!flush_disk(f, i, &why) && ok) {
            *err = why;
            ok = false;
        }
    }
    return ok;
}

void front_close_disks(Front *f)
{
    unsigned i;
    for (i = 0; i < CPC_DRIVES; i++) {
        set_disk_path(f, i, NULL);
    }
}

/* A disk image's bytes into drive `drive`; `path` its file (NULL: from an archive, not
 * written back). */
static bool insert_disk(Front *f, unsigned drive, const char *name, const uint8_t *data,
                        size_t size, const char *path, CoreError *err)
{
    const DiskFormat *format = cpc_disk_format_of(name);
    Disk disk;
    drive %= CPC_DRIVES;
    if (format == NULL) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT, "%s: not a disk image (.dsk)", name);
        return false;
    }
    if (disk_open(&disk, format, data, size, err) != CORE_STATUS_OK) {
        return false;
    }
    if ((!cpc_machine_has_disks(f->m) && !front_make_machine(f, &cpc_model_6128, err)) ||
        !flush_disk(f, drive, err)) {
        disk_free(&disk);
        return false;
    }
    cpc_machine_insert_disk(f->m, drive, &disk);
    set_disk_path(f, drive, path);
    return true;
}

bool front_insert_disk(Front *f, unsigned drive, const char *path, const char *entry,
                       CoreError *err)
{
    uint8_t *bytes = NULL;
    size_t size = 0;
    CoreStrBuf name;
    bool archived = false, ok;
    core_strbuf_init(&name);
    ok = emu_read_file(path, entry, front_openable, &bytes, &size, &name, &archived, err) &&
         insert_disk(f, drive, core_strbuf_cstr(&name), bytes, size, archived ? NULL : path,
                     err);
    core_free(bytes);
    core_strbuf_fini(&name);
    return ok;
}

bool front_eject_disk(Front *f, unsigned drive, CoreError *err)
{
    drive %= CPC_DRIVES;
    if (!flush_disk(f, drive, err)) {
        return false;
    }
    cpc_machine_eject_disk(f->m, drive);
    set_disk_path(f, drive, NULL);
    return true;
}

bool front_save_disk(Front *f, unsigned drive, const char *path, CoreError *err)
{
    drive %= CPC_DRIVES;
    if (!write_disk(f, drive, path, err)) {
        return false;
    }
    set_disk_path(f, drive, path);
    return true;
}

bool front_save(Front *f, const char *path, CoreError *err)
{
    uint8_t *data;
    size_t size;
    bool ok;
    cpc_snapshot_save(f->m, &data, &size);
    ok = plat_file_write_atomic(path, data, size, err) == CORE_STATUS_OK;
    core_free(data);
    return ok;
}

/* ---- Headless ----------------------------------------------------------------- */

/* The screen's text, its blank rows at the end and spaces at the ends of
 * rows left out. */
static void print_screen(const CpcMachine *m)
{
    unsigned rows = cpc_text_rows(m), last = 0, r;
    char line[CPC_TEXT_MAX_COLUMNS + 1];
    for (r = 0; r < rows; r++) {
        cpc_text_row(m, r, line);
        if (strspn(line, " ") != strlen(line)) {
            last = r + 1;
        }
    }
    for (r = 0; r < last; r++) {
        size_t n, i;
        cpc_text_row(m, r, line);
        for (n = strlen(line); n > 0 && line[n - 1] == ' '; n--) {
        }
        line[n] = '\0';
        for (i = 0; i < n; i++) {
            if ((unsigned char)line[i] == CPC_TEXT_COPYRIGHT) {
                fputs("\xC2\xA9", stdout);
            } else {
                putchar(line[i]);
            }
        }
        putchar('\n');
    }
}

bool front_save_picture(const Front *f, const char *path, CoreError *err)
{
    uint32_t *pixels = (uint32_t *)core_alloc(sizeof(uint32_t) * CPC_PICTURE_WIDTH *
                                              FRONT_PICTURE_HEIGHT);
    bool ok;
    front_render(f, pixels, CPC_PICTURE_WIDTH);
    ok = emu_write_png(path, pixels, CPC_PICTURE_WIDTH, CPC_PICTURE_WIDTH, FRONT_PICTURE_HEIGHT);
    core_free(pixels);
    if (!ok) {
        core_error_set(err, CORE_STATUS_IO_ERROR, "%s: the picture could not be saved", path);
    }
    return ok;
}

int run_headless(Front *f)
{
    const EmuOptions *c = &f->o->common;
    CoreError err;
    CpcMachine *m = f->m;
    double seconds = c->screenshot != NULL ? c->screenshot_at : f->o->seconds;
    EmuTime end = cpc_machine_now(m) + (EmuTime)(seconds * (double)CPC_CPU_HZ);
    uint64_t start = plat_time_ns();
    while (cpc_machine_now(m) < end) {
        cpc_machine_run_frame(m);
        if ((double)(plat_time_ns() - start) / 1e9 > c->timeout) {
            fprintf(stderr, "cpc51: time limit reached\n");
            return EMU_EXIT_LIMIT;
        }
    }
    print_screen(m);
    fflush(stdout);
    if (c->screenshot != NULL && !front_save_picture(f, c->screenshot, &err)) {
        fprintf(stderr, "cpc51: %s\n", err.message);
        return EMU_EXIT_FAILED;
    }
    return 0;
}

/* ---- The keyboard ------------------------------------------------------------------ */

typedef struct HostKey {
    PlatScancode scancode;
    CpcKey       key;
} HostKey;

#define K(host, cpc) { PLAT_SCANCODE_##host, CPC_KEY_##cpc }

static const HostKey HOST_KEYS[] = {
    K(A, A), K(B, B), K(C, C), K(D, D), K(E, E), K(F, F), K(G, G), K(H, H), K(I, I),
    K(J, J), K(K, K), K(L, L), K(M, M), K(N, N), K(O, O), K(P, P), K(Q, Q), K(R, R),
    K(S, S), K(T, T), K(U, U), K(V, V), K(W, W), K(X, X), K(Y, Y), K(Z, Z),
    K(1, 1), K(2, 2), K(3, 3), K(4, 4), K(5, 5), K(6, 6), K(7, 7), K(8, 8), K(9, 9),
    K(0, 0), K(MINUS, MINUS), K(EQUALS, CARET), K(LEFTBRACKET, AT),
    K(RIGHTBRACKET, LEFT_BRACKET), K(SEMICOLON, COLON), K(APOSTROPHE, SEMICOLON),
    K(NONUSHASH, RIGHT_BRACKET), K(BACKSLASH, RIGHT_BRACKET), K(COMMA, COMMA),
    K(PERIOD, DOT), K(SLASH, SLASH), K(NONUSBACKSLASH, BACKSLASH),
    K(RETURN, RETURN), K(KP_ENTER, ENTER), K(SPACE, SPACE), K(LSHIFT, SHIFT),
    K(RSHIFT, SHIFT), K(LCTRL, CONTROL), K(CAPSLOCK, CAPS_LOCK), K(TAB, TAB),
    K(ESCAPE, ESC), K(BACKSPACE, DEL), K(DELETE, CLR), K(INSERT, COPY), K(LALT, COPY),
    K(UP, UP), K(DOWN, DOWN), K(LEFT, LEFT), K(RIGHT, RIGHT),
    K(KP_0, F0), K(KP_1, F1), K(KP_2, F2), K(KP_3, F3), K(KP_4, F4), K(KP_5, F5),
    K(KP_6, F6), K(KP_7, F7), K(KP_8, F8), K(KP_9, F9), K(KP_PERIOD, F_DOT),
    K(F1, F1), K(F2, F2), K(F3, F3), K(F4, F4), K(F5, F5), K(F6, F6), K(F7, F7), K(F8, F8),
    K(F9, F9), K(F10, F0),
};

#undef K

void front_key(Front *f, unsigned scancode, bool down)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(HOST_KEYS); i++) {
        if ((unsigned)HOST_KEYS[i].scancode == scancode) {
            CpcKey key = HOST_KEYS[i].key;
            if (down) {
                f->held[key]++;
            } else if (f->held[key] > 0) {
                f->held[key]--;
            }
            cpc_machine_set_key(f->m, key, f->held[key] > 0);
        }
    }
}

/* ---- The picture ---------------------------------------------------------------------- */

bool front_picture_due(Front *f)
{
    uint64_t pictures = cpc_machine_pictures(f->m);
    bool due = pictures != f->pictures;
    f->pictures = pictures;
    return due;
}

void front_render(const Front *f, uint32_t *pixels, int stride)
{
    const uint8_t *picture = cpc_machine_picture(f->m);
    uint32_t colors[CPC_COLORS];
    unsigned x, y;
    for (x = 0; x < CPC_COLORS; x++) {
        colors[x] = f->green ? cpc_color_green(x) : cpc_color_rgb(x);
    }
    for (y = 0; y < CPC_PICTURE_HEIGHT; y++) {
        uint32_t *row = pixels + (size_t)y * (size_t)stride;
        const uint8_t *from = picture + (size_t)y * CPC_PICTURE_WIDTH;
        for (x = 0; x < CPC_PICTURE_WIDTH; x++) {
            row[x] = colors[from[x]];
        }
    }
}

/* ---- Debugging ------------------------------------------------------------- */

/* Frames allowed to reach --entry when debugging (a minute). */
#define ENTRY_FRAMES (60u * 50u)

/* Runs to --entry (a breakpoint there), where the debugger finds it. */
static bool run_to_entry(Front *f)
{
    CpcMachine *m = f->m;
    uint16_t entry = (uint16_t)f->o->entry;
    bool was = cpc_machine_breakpoint(m, entry);
    unsigned frames = 0;
    CpcStop stop = CPC_STOP_TIME;
    cpc_machine_set_breakpoint(m, entry, true);
    while (stop != CPC_STOP_BREAK && frames++ < ENTRY_FRAMES) {
        stop = cpc_machine_run_frame(m);
    }
    cpc_machine_set_breakpoint(m, entry, was);
    if (stop != CPC_STOP_BREAK) {
        fprintf(stderr, "cpc51: the program did not reach %04Xh\n", (unsigned)entry);
    }
    return stop == CPC_STOP_BREAK;
}

bool debug_start(Front *f)
{
    RdpAddress base;
    f->debug = cpc_debug_create(f->m);
    f->server = emu_debug_listen(cpc_debug_target(f->debug), f->o->common.debug_port, "cpc51",
                                 f->o->common.debug_token);
    if (f->server == NULL || (f->o->entry >= 0 && !run_to_entry(f))) {
        return false;
    }
    base.space = CPC_SPACE_MEMORY;   /* programs are at their own addresses */
    base.segment = 0;
    base.offset = 0;
    rdp_server_module(f->server, f->name[0] != '\0' ? f->name : "BASIC", &base);
    return true;
}

void debug_end(Front *f)
{
    rdp_server_destroy(f->server);
    f->server = NULL;
    cpc_debug_destroy(f->debug);
    f->debug = NULL;
}

void front_input(void *user, const RdpInput *in)
{
    if (in->kind == RDP_INPUT_KEY_DOWN || in->kind == RDP_INPUT_KEY_UP) {
        front_key((Front *)user, in->scancode, in->kind == RDP_INPUT_KEY_DOWN);
    }
}

/* ---- In the IDE's screen ------------------------------------------------------------ */

static EmuTime machine_now(void *user)
{
    return cpc_machine_now(((Front *)user)->m);
}

static EmuTime machine_picture_at(void *user)
{
    return cpc_machine_picture_at(((Front *)user)->m);
}

static bool machine_draw(void *user, RdpScreenWriter *screen, bool now)
{
    Front *f = (Front *)user;
    RdpScreenFrame frame;
    uint32_t *pixels;
    if (!front_picture_due(f) && !now) {
        return false;
    }
    memset(&frame, 0, sizeof(frame));
    pixels = rdp_screen_back(screen, CPC_PICTURE_WIDTH, FRONT_PICTURE_HEIGHT);
    if (pixels != NULL) {
        front_render(f, pixels, (int)rdp_screen_stride(screen));
        frame.width = CPC_PICTURE_WIDTH;   /* each line twice: the monitor's proportions */
        frame.height = FRONT_PICTURE_HEIGHT;
    }
    rdp_screen_publish(screen, &frame);
    return true;
}

bool run_integrated(Front *f)
{
    EmuScreen *screen = emu_screen_open(f->o->common.screen, "cpc51");
    EmuScreenMachine machine;
    EmuPace pace;
    if (screen == NULL) {
        return false;
    }
    machine.user = f;
    machine.now = machine_now;
    machine.draw = machine_draw;
    machine.picture_at = machine_picture_at;   /* its pictures end at the CRTC's VSYNC */
    rdp_server_set_input(f->server, front_input, f);
    emu_pace_init(&pace, CPC_CPU_HZ, CPC_FRAME_TSTATES, cpc_machine_now(f->m));
    emu_screen_run(screen, f->server, &pace, &machine, f->o->common.unlimited);
    emu_screen_close(screen);
    return true;
}
