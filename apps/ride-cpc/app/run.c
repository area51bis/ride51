/*
 * apps/ride-cpc/app/run.c - The CPC emulator's machine and its running (see
 * ride_cpc.h).
 */
#include "ride_cpc.h"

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

static void controller_set(void *user, int controller, uint32_t held);

/* ---- Settings (D-135) ---- */

const char *const CPC_SETTING_IDS[CPC_SETTING_COUNT] = { "machine", "crtc", "fast-load",
                                                         "drive" };

static const char *model_id(int i)
{
    const CpcModel *model = cpc_model_at((unsigned)i);
    return model != NULL ? model->id : NULL;
}

static const EmuValues CPC_VALUES[1] = { { "models", model_id } };

bool front_load_ui(EmuUi *ui, CoreError *error)
{
    return emu_ui_load(ui, "ride-cpc", CPC_VALUES, 1, error) &&
           emu_ui_require(ui, CPC_SETTING_IDS, CPC_SETTING_COUNT, error);
}

int front_setting(const Options *o, int which)
{
    return emu_ui_value(&o->ui, CPC_SETTING_IDS[which]);
}

const CpcModel *front_apply_settings(Front *f)
{
    const char *id = emu_ui_value_id(&f->o->ui, CPC_SETTING_IDS[CPC_SET_MACHINE]);
    const CpcModel *model = id != NULL ? cpc_model_find(id) : &cpc_model_6128;
    int crtc = front_setting(f->o, CPC_SET_CRTC);   /* 0: the model's, else the type + 1 */
    f->crtc = crtc > 0 ? (unsigned)(crtc - 1) : model->crtc_type;
    f->tape_traps = front_setting(f->o, CPC_SET_FAST_LOAD) != 0;
    return model;
}

void front_init(Front *f, const Options *o)
{
    memset(f, 0, sizeof *f);
    f->o = o;
    f->disks.format_of = cpc_disk_format_of;
    f->disks.formats = "(.dsk)";
    f->controllers = emu_input_create("ride-cpc", CPC_CONTROLLERS, CPC_CONTROLLER_COUNT,
                                      controller_set, f);
}

void front_fini(Front *f)
{
    cpc_machine_destroy(f->m);
    f->m = NULL;
    emu_input_destroy(f->controllers);
    f->controllers = NULL;
    front_close_disks(f);
    core_free(f->input);
    f->input = NULL;
}

bool front_make_machine(Front *f, const CpcModel *model, CoreError *err)
{
    CpcMachine *m = cpc_machine_create(model, f->crtc);
    CoreStrBuf dir;
    bool ok = true;
    core_strbuf_init(&dir);
    if (f->o->rom_dir != NULL) {
        core_strbuf_append_cstr(&dir, f->o->rom_dir);
    } else if (app_dir(APP_DIR_DATA, "ride-cpc", &dir, err) == CORE_STATUS_OK) {
        core_path_append(&dir, CORE_STR_LIT("cpc"));
    } else {
        ok = false;
    }
    if (ok && cpc_machine_load_roms(m, read_rom, (void *)core_strbuf_cstr(&dir), err) !=
                  CORE_STATUS_OK) {
        CoreError why = *err;
        core_error_set(err, why.code, "the %s's ROMs: %s%s", model->name, why.message,
                       f->o->rom_dir == NULL ? " (put them in data/cpc beside ride-cpc, or give "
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
    memset(f->joystick, 0, sizeof f->joystick);
    controller_set(f, CPC_JOYSTICK_1, emu_input_held(f->controllers, CPC_JOYSTICK_1));
    controller_set(f, CPC_JOYSTICK_2, emu_input_held(f->controllers, CPC_JOYSTICK_2));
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

/* Drive `drive`'s disk, or NULL on a model without drives. */
static Disk *drive_disk(Front *f, unsigned drive)
{
    return cpc_machine_has_disks(f->m) ? cpc_machine_disk(f->m, drive) : NULL;
}

/* Drive `drive`'s disk written back to its file if it changed. */
static bool flush_disk(Front *f, unsigned drive, CoreError *err)
{
    return emu_disk_flush(&f->disks, drive, drive_disk(f, drive), err);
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
    emu_disk_files_close(&f->disks);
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
    emu_disk_set_file(&f->disks, drive, path);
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
    emu_disk_set_file(&f->disks, drive, NULL);
    return true;
}

bool front_save_disk(Front *f, unsigned drive, const char *path, CoreError *err)
{
    drive %= CPC_DRIVES;
    return emu_disk_save_as(&f->disks, drive, drive_disk(f, drive), path, err);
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
            fprintf(stderr, "ride-cpc: time limit reached\n");
            return EMU_EXIT_LIMIT;
        }
    }
    print_screen(m);
    fflush(stdout);
    if (c->screenshot != NULL && !front_save_picture(f, c->screenshot, &err)) {
        fprintf(stderr, "ride-cpc: %s\n", err.message);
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

/* A CPC key held once more or once less (a host key, a joystick's button). */
static void press(Front *f, CpcKey key, bool down)
{
    if (down) {
        f->held[key]++;
    } else if (f->held[key] > 0) {
        f->held[key]--;
    }
    cpc_machine_set_key(f->m, key, f->held[key] > 0);
}

#define CPC_JOYSTICK_BUTTONS(gamepad)                                                          \
    {                                                                                          \
        { "up", "Up", { EMU_NONE, EMU_PAD(gamepad, DPAD_UP), EMU_PAD(gamepad, LEFT_UP) } },    \
        { "down", "Down",                                                                      \
          { EMU_NONE, EMU_PAD(gamepad, DPAD_DOWN), EMU_PAD(gamepad, LEFT_DOWN) } },            \
        { "left", "Left",                                                                      \
          { EMU_NONE, EMU_PAD(gamepad, DPAD_LEFT), EMU_PAD(gamepad, LEFT_LEFT) } },            \
        { "right", "Right",                                                                    \
          { EMU_NONE, EMU_PAD(gamepad, DPAD_RIGHT), EMU_PAD(gamepad, LEFT_RIGHT) } },          \
        { "fire1", "Fire 1", { EMU_NONE, EMU_PAD(gamepad, SOUTH), EMU_NONE } },               \
        { "fire2", "Fire 2", { EMU_NONE, EMU_PAD(gamepad, EAST), EMU_NONE } },                \
    }

static const EmuInputButton JOYSTICK_1[] = CPC_JOYSTICK_BUTTONS(0);
static const EmuInputButton JOYSTICK_2[] = CPC_JOYSTICK_BUTTONS(1);

const EmuController CPC_CONTROLLERS[CPC_CONTROLLER_COUNT] = {
    { "joystick1", "Joystick 1", JOYSTICK_1, (int)CORE_ARRAY_COUNT(JOYSTICK_1) },
    { "joystick2", "Joystick 2", JOYSTICK_2, (int)CORE_ARRAY_COUNT(JOYSTICK_2) },
};

/* Each joystick's buttons (up, down, left, right, fire 1, fire 2) as the matrix's keys. */
static const CpcKey JOYSTICK_KEYS[CPC_CONTROLLER_COUNT][6] = {
    { CPC_KEY_JOY_UP, CPC_KEY_JOY_DOWN, CPC_KEY_JOY_LEFT, CPC_KEY_JOY_RIGHT, CPC_KEY_JOY_FIRE1,
      CPC_KEY_JOY_FIRE2 },
    { CPC_KEY_6, CPC_KEY_5, CPC_KEY_R, CPC_KEY_T, CPC_KEY_F, CPC_KEY_G },
};

/* What a joystick holds (EmuInputSetFn): its keys pressed and released as it changes. */
static void controller_set(void *user, int controller, uint32_t held)
{
    Front *f = (Front *)user;
    uint32_t was = f->joystick[controller];
    unsigned i;
    if (f->m == NULL) {
        return;   /* applied when the machine is made */
    }
    f->joystick[controller] = held;
    for (i = 0; i < CORE_ARRAY_COUNT(JOYSTICK_KEYS[0]); i++) {
        bool down = (held >> i) & 1u;
        if (down != (((was >> i) & 1u) != 0)) {
            press(f, JOYSTICK_KEYS[controller][i], down);
        }
    }
}

void front_key(Front *f, unsigned scancode, bool down)
{
    size_t i;
    if (emu_input_key(f->controllers, scancode, down)) {
        return;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(HOST_KEYS); i++) {
        if ((unsigned)HOST_KEYS[i].scancode == scancode) {
            press(f, HOST_KEYS[i].key, down);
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
        colors[x] = cpc_color_rgb(x);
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

bool debug_start(Front *f)
{
    f->debug = cpc_debug_create(f->m);
    f->server = emu_debug_start(cpc_debug_target(f->debug), &f->o->common, "ride-cpc", f->o->entry,
                                NULL, NULL,
                                f->name[0] != '\0' ? f->name : "BASIC", CPC_SPACE_MEMORY);
    return f->server != NULL;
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
    EmuScreen *screen = emu_screen_open(f->o->common.screen, "ride-cpc");
    EmuScreenMachine machine;
    EmuPace pace;
    if (screen == NULL) {
        return false;
    }
    machine.user = f;
    machine.now = machine_now;
    machine.draw = machine_draw;
    machine.picture_at = machine_picture_at;   /* its pictures end at the CRTC's VSYNC */
    machine.input = f->controllers;
    rdp_server_set_input(f->server, front_input, f);
    emu_pace_init(&pace, CPC_CPU_HZ, CPC_FRAME_TSTATES, cpc_machine_now(f->m));
    emu_screen_run(screen, f->server, &pace, &machine, f->o->common.unlimited);
    emu_screen_close(screen);
    return true;
}
