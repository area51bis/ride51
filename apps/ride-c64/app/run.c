/*
 * apps/ride-c64/app/run.c - The C64 emulator's machine and its running (see
 * ride_c64.h).
 */
#include "ride_c64.h"

#include "app/roms.h"
#include "core/alloc.h"
#include "core/path.h"
#include "core/str.h"
#include "emu/c64/c64_color.h"
#include "emu/c64/c64_prg.h"
#include "emu/c64/c64_t64.h"
#include "plat/keys.h"
#include "plat/time.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

static void controller_set(void *user, int controller, uint32_t held);

/* ---- Settings (D-135) ---- */

const char *const C64_SETTING_IDS[C64_SETTING_COUNT] = { "machine", "drive", "fast-load" };

#define NO_DRIVE "none"

static const char *model_id(int i)
{
    const C64Model *model = c64_model_at((unsigned)i);
    return model != NULL ? model->id : NULL;
}

/* The drives, then none. */
static const char *drive_id(int i)
{
    const C64DriveModel *drive = c64_drive_model_at((unsigned)i);
    return drive != NULL ? drive->id : c64_drive_model_at((unsigned)i - 1u) != NULL ? NO_DRIVE
                                                                               : NULL;
}

static const EmuValues C64_VALUES[2] = { { "models", model_id }, { "drives", drive_id } };

const char *front_drive_id(const Front *f)
{
    return f->drive != NULL ? f->drive->id : NO_DRIVE;
}

bool front_load_ui(EmuUi *ui, CoreError *error)
{
    return emu_ui_load(ui, "ride-c64", C64_VALUES, CORE_ARRAY_COUNT(C64_VALUES), error) &&
           emu_ui_require(ui, C64_SETTING_IDS, C64_SETTING_COUNT, error);
}

const char *front_setting_id(const Options *o, int which)
{
    return emu_ui_value_id(&o->ui, C64_SETTING_IDS[which]);
}

/* ---- The firmware ---------------------------------------------------------------- */

typedef struct RomPart {
    const char *what;
    size_t      size;
    const char *sha1s;
    size_t      offset;          /* in C64Roms */
} RomPart;

static const RomPart ROM_PARTS[] = {
    { "BASIC", C64_BASIC_SIZE, C64_BASIC_SHA1S, offsetof(C64Roms, basic) },
    { "the KERNAL", C64_KERNAL_SIZE, C64_KERNAL_SHA1S, offsetof(C64Roms, kernal) },
    { "the characters' ROM", C64_CHARGEN_SIZE, C64_CHARGEN_SHA1S, offsetof(C64Roms, chargen) },
};

/* Each part of the firmware found in the folder, whatever its file's name. */
static bool find_roms(const Options *o, C64Roms *roms, CoreError *err)
{
    CoreStrBuf dir;
    size_t i;
    bool ok;
    core_strbuf_init(&dir);
    ok = app_rom_dir(o->rom_dir, "ride-c64", &dir, err) == CORE_STATUS_OK;
    for (i = 0; ok && i < CORE_ARRAY_COUNT(ROM_PARTS); i++) {
        const RomPart *part = &ROM_PARTS[i];
        char *data = NULL;
        if (app_rom_find(core_strbuf_cstr(&dir), part->size, part->sha1s, &data, err) !=
            CORE_STATUS_OK) {
            core_error_set(err, CORE_STATUS_NOT_FOUND, "%s is not in %s (%zu bytes, any name)",
                           part->what, core_strbuf_cstr(&dir), part->size);
            ok = false;
        } else {
            memcpy((uint8_t *)roms + part->offset, data, part->size);
        }
        core_free(data);
    }
    core_strbuf_fini(&dir);
    return ok;
}

/* The chosen drive's DOS, if it is in the folder (else no drive). */
static void find_dos(Front *f)
{
    CoreStrBuf dir;
    char *data = NULL;
    core_strbuf_init(&dir);
    f->roms.drive = NULL;
    if (f->drive != NULL && app_rom_dir(f->o->rom_dir, "ride-c64", &dir, NULL) == CORE_STATUS_OK
        && app_rom_find(core_strbuf_cstr(&dir), C64_DRIVE_ROM_SIZE, f->drive->rom_sha1s, &data,
                        NULL) == CORE_STATUS_OK) {
        memcpy(f->roms.dos, data, C64_DRIVE_ROM_SIZE);
        f->roms.drive = f->drive;
    }
    core_free(data);
    core_strbuf_fini(&dir);
}

/* Why there is no drive to put a disk in. */
static void no_drive(const Front *f, CoreError *err)
{
    CoreStrBuf dir;
    core_strbuf_init(&dir);
    if (f->drive == NULL) {
        core_error_set(err, CORE_STATUS_UNSUPPORTED, "no disk drive (Disk ▸ Drive)");
    } else if (app_rom_dir(f->o->rom_dir, "ride-c64", &dir, NULL) == CORE_STATUS_OK) {
        core_error_set(err, CORE_STATUS_NOT_FOUND, "the %s's DOS is not in %s (%u bytes, any name)",
                       f->drive->name, core_strbuf_cstr(&dir), (unsigned)C64_DRIVE_ROM_SIZE);
    }
    core_strbuf_fini(&dir);
}

/* ---- The machine ------------------------------------------------------------------- */

bool front_init(Front *f, const Options *o, CoreError *err)
{
    memset(f, 0, sizeof *f);
    f->o = o;
    f->fast_load = emu_ui_value(&o->ui, C64_SETTING_IDS[C64_SET_FAST_LOAD]) != 0;
    f->drive = c64_drive_model_find(front_setting_id(o, C64_SET_DRIVE));
    f->controllers = emu_input_create("ride-c64", C64_CONTROLLERS, C64_CONTROLLER_COUNT,
                                      controller_set, f);
    if (!find_roms(o, &f->roms, err)) {
        return false;
    }
    find_dos(f);
    return true;
}

/* A disk's first program loaded and run (typed when BASIC waits, a line each time). */
static const char DISK_RUN[] = "LOAD\"*\",8,1\rRUN\r";

/* The KERNAL waits for a key: what is to be typed, as BASIC takes it; then the program waiting
 * goes into memory, RUN typed for BASIC's. */
static void on_wait_key(void *user, C64Machine *m)
{
    Front *f = (Front *)user;
    uint16_t start, end;
    if (c64_typed_waiting(m) != 0) {
        return;
    }
    if (f->typing != NULL && *f->typing != '\0') {
        f->typing += c64_type(m, f->typing);
        return;
    }
    f->typing = NULL;
    c64_machine_set_trap(m, 0, NULL, NULL);
    if (f->program != NULL && c64_prg_put(m, f->program, f->program_size, &start, &end)
        && start == C64_BASIC_START) {
        c64_type(m, "RUN\r");
    } else if (f->tape_run) {
        c64_machine_press_play(m, true);
        c64_type(m, "\x83");                       /* Shift+RUN/STOP: the KERNAL's LOAD, RUN */
    }
}

/* Switched on again (a program opened, another model): the joysticks as they are held, the
 * program waiting for the KERNAL. */
static void power_on(Front *f)
{
    int c;
    c64_machine_power_on(f->m);
    memset(f->held, 0, sizeof f->held);
    for (c = 0; c < C64_CONTROLLER_COUNT; c++) {
        controller_set(f, c, emu_input_held(f->controllers, c));
    }
    c64_machine_set_trap(f->m, f->program != NULL || f->tape_run || f->typing != NULL
                               ? C64_WAIT_KEY : 0, on_wait_key, f);
}

void front_make_machine(Front *f, const C64Model *model)
{
    C64Machine *old = f->m;
    f->m = c64_machine_create(model, &f->roms);
    if (old != NULL && tape_loaded(&old->tape)) {     /* the tape and disk move to it */
        c64_machine_insert_tape(f->m, old->tape.data, old->tape.size, NULL);
        f->m->tape_written = old->tape_written;
    }
    if (old != NULL) {
        c64_machine_move_disk(f->m, old);
        c64_machine_move_cart(f->m, old);
    }
    c64_machine_destroy(old);
    c64_machine_set_fast_load(f->m, f->fast_load);
    f->pictures = 0;
    power_on(f);
}

/* ---- Files -------------------------------------------------------------------------- */

/* A file opened: its bytes, the program it holds or the tape put in (what was there before
 * kept if it fails). */
typedef bool (*OpenFn)(Front *f, uint8_t **bytes, size_t size, CoreError *err);

/* A program to put in memory once the KERNAL waits (`prg`, owned). */
static void set_program(Front *f, uint8_t *prg, size_t size)
{
    core_free(f->program);
    f->program = prg;
    f->program_size = size;
    f->tape_run = false;
    f->typing = NULL;
}

/* A PRG file: its start, its bytes, within the memory. */
static bool open_prg(Front *f, uint8_t **bytes, size_t size, CoreError *err)
{
    if (size < 3u || ((*bytes)[0] | (size_t)(*bytes)[1] << 8) + size - 2u > C64_RAM_SIZE) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT, "not a program: its bytes do not fit");
        return false;
    }
    set_program(f, *bytes, size);
    *bytes = NULL;
    return true;
}

static bool open_t64(Front *f, uint8_t **bytes, size_t size, CoreError *err)
{
    uint8_t *prg;
    size_t prg_size;
    if (c64_t64_program(*bytes, size, &prg, &prg_size, err) != CORE_STATUS_OK) {
        return false;
    }
    set_program(f, prg, prg_size);
    return true;
}

static bool open_tap(Front *f, uint8_t **bytes, size_t size, CoreError *err)
{
    if (!front_flush_tape(f, err)
        || c64_machine_insert_tape(f->m, *bytes, size, err) != CORE_STATUS_OK) {
        return false;
    }
    set_program(f, NULL, 0);
    f->tape_run = true;                             /* PLAY pressed as LOAD is typed */
    return true;
}

/* A D64 in the 1541 (the one there written back first). */
static bool insert_d64(Front *f, const uint8_t *bytes, size_t size, CoreError *err)
{
    if (f->roms.drive == NULL) {
        no_drive(f, err);
        return false;
    }
    return front_flush_disk(f, err) && c64_machine_insert_disk(f->m, bytes, size, err);
}

static bool open_d64(Front *f, uint8_t **bytes, size_t size, CoreError *err)
{
    if (!insert_d64(f, *bytes, size, err)) {
        return false;
    }
    set_program(f, NULL, 0);
    f->typing = DISK_RUN;
    return true;
}

/* A CRT in the expansion port (the one there written back first), the machine reset. */
static bool insert_crt(Front *f, const uint8_t *bytes, size_t size, CoreError *err)
{
    return front_flush_cart(f, err) && c64_machine_insert_cart(f->m, bytes, size, err);
}

static bool open_crt(Front *f, uint8_t **bytes, size_t size, CoreError *err)
{
    if (!insert_crt(f, *bytes, size, err)) {
        return false;
    }
    set_program(f, NULL, 0);
    return true;
}

static EmuTapeFile *tape_file(Front *f)
{
    return &f->tape_file;
}

static EmuTapeFile *disk_file(Front *f)
{
    return &f->disk_file;
}

static EmuTapeFile *cart_file(Front *f)
{
    return &f->cart_file;
}

/* What each kind of file is; `file` the file of its tape, disk or cartridge, written back
 * to, or NULL: none. */
static const struct FileKind {
    const char  *pattern;
    OpenFn       open;
    EmuTapeFile *(*file)(Front *f);
} FILE_KINDS[] = {
    { "*.prg", open_prg, NULL },
    { "*.t64", open_t64, NULL },
    { "*.tap", open_tap, tape_file },
    { "*.d64", open_d64, disk_file },
    { "*.crt", open_crt, cart_file },
};

static const struct FileKind *file_kind(CoreStr name)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(FILE_KINDS); i++) {
        if (core_path_match(core_str_from_cstr(FILE_KINDS[i].pattern), core_path_filename(name),
                            true)) {
            return &FILE_KINDS[i];
        }
    }
    return NULL;
}

bool front_openable(CoreStr name)
{
    return file_kind(name) != NULL;
}

bool front_open(Front *f, const char *path, const char *entry, CoreError *err)
{
    CoreStrBuf name;
    uint8_t *bytes = NULL;
    size_t size = 0;
    bool archived = false, ok;
    const struct FileKind *kind = NULL;
    core_strbuf_init(&name);
    ok = emu_read_file(path, entry, front_openable, &bytes, &size, &name, &archived, err);
    if (ok && (kind = file_kind(core_strbuf_view(&name))) == NULL) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT,
                       "%s: not a program (.prg), a tape archive (.t64), a tape (.tap), a disk "
                       "(.d64), a cartridge (.crt) or a ZIP archive of one",
                       core_strbuf_cstr(&name));
        ok = false;
    }
    if (ok) {
        ok = kind->open(f, &bytes, size, err);
    }
    if (ok) {
        CoreStr file = core_path_filename(core_strbuf_view(&name));
        snprintf(f->name, sizeof f->name, "%.*s", (int)file.len, file.ptr);
        if (kind->file != NULL) {
            emu_tape_file_set(kind->file(f), archived ? NULL : path, f->name, !archived);
        }
        power_on(f);
    }
    core_strbuf_fini(&name);
    core_free(bytes);
    return ok;
}

bool front_flush_tape(Front *f, CoreError *err)
{
    return emu_tape_file_flush(&f->tape_file, f->m->tape.data, f->m->tape.size,
                               c64_machine_tape_saved(f->m), err);
}

bool front_insert_tape(Front *f, const char *path, const char *entry, CoreError *err)
{
    CoreStrBuf name;
    uint8_t *bytes = NULL;
    size_t size = 0;
    bool archived = false, ok;
    core_strbuf_init(&name);
    ok = emu_read_file(path, entry, front_openable, &bytes, &size, &name, &archived, err);
    if (ok && (file_kind(core_strbuf_view(&name)) == NULL
               || file_kind(core_strbuf_view(&name))->open != open_tap)) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT,
                       "%s: not a tape (.tap) or a ZIP archive of one", core_strbuf_cstr(&name));
        ok = false;
    }
    ok = ok && front_flush_tape(f, err)
         && c64_machine_insert_tape(f->m, bytes, size, err) == CORE_STATUS_OK;
    if (ok) {
        CoreStr file = core_path_filename(core_strbuf_view(&name));
        char base[80];
        snprintf(base, sizeof base, "%.*s", (int)file.len, file.ptr);
        emu_tape_file_set(&f->tape_file, archived ? NULL : path, base, !archived);
    }
    core_strbuf_fini(&name);
    core_free(bytes);
    return ok;
}

bool front_new_tape(Front *f, const char *path, CoreError *err)
{
    if (!front_flush_tape(f, err)
        || c64_machine_insert_tape(f->m, NULL, 0, err) != CORE_STATUS_OK) {
        return false;
    }
    return emu_tape_file_save_as(&f->tape_file, path, f->m->tape.data, f->m->tape.size, err);
}

bool front_save_tape(Front *f, const char *path, CoreError *err)
{
    if (!emu_tape_file_save_as(&f->tape_file, path, f->m->tape.data, f->m->tape.size, err)) {
        return false;
    }
    c64_machine_tape_saved(f->m);                   /* written: nothing left to write back */
    return true;
}

bool front_eject_tape(Front *f, CoreError *err)
{
    if (!front_flush_tape(f, err)) {
        return false;
    }
    emu_tape_file_close(&f->tape_file);
    c64_machine_eject_tape(f->m);
    f->tape_run = false;
    return true;
}

bool front_flush_disk(Front *f, CoreError *err)
{
    uint8_t *d64 = NULL;
    size_t size = 0;
    bool ok;
    if (!c64_machine_has_disk(f->m) || !c64_machine_disk_saved(f->m)) {
        return true;
    }
    c64_disk_image(&f->m->drive.disk, &d64, &size);
    ok = emu_tape_file_flush(&f->disk_file, d64, size, true, err);
    core_free(d64);
    return ok;
}

/* A medium put in from a file of kind `open` (or a ZIP archive's): `insert` it, its file
 * `file` from then on. */
typedef bool (*InsertFn)(Front *f, const uint8_t *bytes, size_t size, CoreError *err);
static bool insert_medium(Front *f, const char *path, const char *entry, OpenFn open,
                          InsertFn insert, EmuTapeFile *file, const char *what, CoreError *err)
{
    CoreStrBuf name;
    uint8_t *bytes = NULL;
    size_t size = 0;
    bool archived = false, ok;
    const struct FileKind *kind = NULL;
    core_strbuf_init(&name);
    ok = emu_read_file(path, entry, front_openable, &bytes, &size, &name, &archived, err);
    if (ok && ((kind = file_kind(core_strbuf_view(&name))) == NULL || kind->open != open)) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT, "%s: not %s or a ZIP archive of one",
                       core_strbuf_cstr(&name), what);
        ok = false;
    }
    ok = ok && insert(f, bytes, size, err);
    if (ok) {
        CoreStr base = core_path_filename(core_strbuf_view(&name));
        char text[80];
        snprintf(text, sizeof text, "%.*s", (int)base.len, base.ptr);
        emu_tape_file_set(file, archived ? NULL : path, text, !archived);
    }
    core_strbuf_fini(&name);
    core_free(bytes);
    return ok;
}

bool front_insert_disk(Front *f, const char *path, const char *entry, CoreError *err)
{
    return insert_medium(f, path, entry, open_d64, insert_d64, &f->disk_file, "a disk (.d64)",
                         err);
}

bool front_insert_cart(Front *f, const char *path, const char *entry, CoreError *err)
{
    return insert_medium(f, path, entry, open_crt, insert_crt, &f->cart_file,
                         "a cartridge (.crt)", err);
}

bool front_flush_cart(Front *f, CoreError *err)
{
    uint8_t *crt = NULL;
    size_t size = 0;
    bool ok;
    if (f->m->cart.type == NULL || !c64_machine_cart_saved(f->m)) {
        return true;
    }
    c64_cart_image(&f->m->cart, &crt, &size);
    ok = emu_tape_file_flush(&f->cart_file, crt, size, true, err);
    core_free(crt);
    return ok;
}

bool front_save_cart(Front *f, const char *path, CoreError *err)
{
    uint8_t *crt;
    size_t size;
    bool ok;
    c64_cart_image(&f->m->cart, &crt, &size);
    ok = emu_tape_file_save_as(&f->cart_file, path, crt, size, err);
    core_free(crt);
    if (ok) {
        c64_machine_cart_saved(f->m);               /* written: nothing left to write back */
    }
    return ok;
}

bool front_eject_cart(Front *f, CoreError *err)
{
    if (!front_flush_cart(f, err)) {
        return false;
    }
    emu_tape_file_close(&f->cart_file);
    c64_machine_eject_cart(f->m);
    return true;
}

bool front_new_disk(Front *f, const char *path, CoreError *err)
{
    return insert_d64(f, NULL, 0, err) && front_save_disk(f, path, err);
}

bool front_save_disk(Front *f, const char *path, CoreError *err)
{
    uint8_t *d64;
    size_t size;
    bool ok;
    c64_disk_image(&f->m->drive.disk, &d64, &size);
    ok = emu_tape_file_save_as(&f->disk_file, path, d64, size, err);
    core_free(d64);
    if (ok) {
        c64_machine_disk_saved(f->m);               /* written: nothing left to write back */
    }
    return ok;
}

bool front_eject_disk(Front *f, CoreError *err)
{
    if (!front_flush_disk(f, err)) {
        return false;
    }
    emu_tape_file_close(&f->disk_file);
    c64_machine_eject_disk(f->m);
    return true;
}

bool front_set_drive(Front *f, const C64DriveModel *drive, CoreError *err)
{
    const C64DriveModel *was = f->drive;
    f->drive = drive;
    find_dos(f);
    if (f->roms.drive == NULL && !front_eject_disk(f, err)) {   /* nowhere to keep the disk */
        f->drive = was;
        find_dos(f);
        return false;
    }
    front_make_machine(f, f->m->model);
    if (drive != NULL && f->roms.drive == NULL) {
        no_drive(f, err);
        return false;
    }
    return true;
}

void front_set_fast_load(Front *f, bool on)
{
    f->fast_load = on;
    c64_machine_set_fast_load(f->m, on);
}

bool front_loading(const Front *f)
{
    return f->fast_load && (c64_machine_tape_busy(f->m) || c64_machine_drive_busy(f->m));
}

void front_run(Front *f, EmuTime until)
{
    emu_sound_set_on(&f->m->sound, f->audio != NULL && !front_loading(f));
    c64_machine_run(f->m, until);
}

void front_fini(Front *f)
{
    c64_machine_destroy(f->m);
    f->m = NULL;
    emu_input_destroy(f->controllers);
    f->controllers = NULL;
    emu_tape_file_close(&f->tape_file);
    emu_tape_file_close(&f->disk_file);
    emu_tape_file_close(&f->cart_file);
    core_free(f->program);
    f->program = NULL;
}

void front_describe(const Front *f, CoreStrBuf *out)
{
    if (f->name[0] != '\0') {
        core_strbuf_append_fmt(out, "%s (%s)", f->name, f->m->model->name);
    } else {
        core_strbuf_append_cstr(out, f->m->model->name);
    }
}

/* ---- The picture ---------------------------------------------------------------------- */

bool front_picture_due(Front *f)
{
    uint64_t pictures = c64_machine_pictures(f->m);
    bool due = pictures != f->pictures;
    f->pictures = pictures;
    return due;
}

int front_picture_width(const Front *f)
{
    CORE_UNUSED(f);
    return (int)C64_PICTURE_WIDTH;
}

int front_picture_height(const Front *f)
{
    return (int)f->m->vic.chip->picture_lines;
}

void front_render(const Front *f, uint32_t *pixels, int stride)
{
    const uint8_t *in = f->m->vic.picture;
    int x, y, height = front_picture_height(f);
    for (y = 0; y < height; y++) {
        for (x = 0; x < (int)C64_PICTURE_WIDTH; x++) {
            pixels[y * stride + x] = C64_PALETTE[in[y * (int)C64_PICTURE_WIDTH + x] & 0x0Fu];
        }
    }
}

bool front_save_picture(const Front *f, const char *path, CoreError *err)
{
    int width = front_picture_width(f), height = front_picture_height(f);
    uint32_t *pixels = (uint32_t *)core_alloc(sizeof(uint32_t) * (size_t)width * height);
    bool ok;
    front_render(f, pixels, width);
    ok = emu_write_png(path, pixels, width, width, height);
    core_free(pixels);
    if (!ok) {
        core_error_set(err, CORE_STATUS_IO_ERROR, "%s: the picture could not be saved", path);
    }
    return ok;
}

/* ---- Headless --------------------------------------------------------------------- */

/* The text screen (its matrix at 0400h, as BASIC leaves it), trailing spaces cut. */
static void print_screen(const C64Machine *m)
{
    unsigned row, col;
    for (row = 0; row < 25u; row++) {
        char line[41];
        int end = 0;
        for (col = 0; col < 40u; col++) {
            uint8_t code = (uint8_t)(m->ram[0x0400u + row * 40u + col] & 0x7Fu);
            line[col] = code == 0 ? '@' : code <= 26u ? (char)('A' + code - 1u)
                        : code < 64u ? (char)code : '.';
            if (line[col] != ' ') {
                end = (int)col + 1;
            }
        }
        printf("%.*s\n", end, line);
    }
}

int run_headless(Front *f)
{
    const EmuOptions *c = &f->o->common;
    CoreError err;
    CoreStrBuf text;
    C64Machine *m = f->m;
    double seconds = c->screenshot != NULL ? c->screenshot_at : f->o->seconds;
    EmuTime end = c64_machine_now(m) + (EmuTime)(seconds * (double)m->model->cpu_hz);
    uint64_t start = plat_time_ns();
    while (c64_machine_now(m) < end) {
        front_run(f, c64_machine_now(m) + c64_vic_frame_cycles(&m->vic));
        if ((double)(plat_time_ns() - start) / 1e9 > c->timeout) {
            fprintf(stderr, "ride-c64: time limit reached\n");
            return EMU_EXIT_LIMIT;
        }
    }
    core_strbuf_init(&text);
    front_describe(f, &text);
    puts(core_strbuf_cstr(&text));
    core_strbuf_fini(&text);
    print_screen(m);
    fflush(stdout);
    if (c->screenshot != NULL && !front_save_picture(f, c->screenshot, &err)) {
        fprintf(stderr, "ride-c64: %s\n", err.message);
        return EMU_EXIT_FAILED;
    }
    return 0;
}

/* ---- The keyboard ------------------------------------------------------------------ */

/* The C64's keys (C64_KEY: column, row). */
enum {
    KEY_DEL = C64_KEY(0, 0), KEY_RETURN = C64_KEY(0, 1), KEY_CRSR_RIGHT = C64_KEY(0, 2),
    KEY_F7 = C64_KEY(0, 3), KEY_F1 = C64_KEY(0, 4), KEY_F3 = C64_KEY(0, 5),
    KEY_F5 = C64_KEY(0, 6), KEY_CRSR_DOWN = C64_KEY(0, 7),
    KEY_3 = C64_KEY(1, 0), KEY_W = C64_KEY(1, 1), KEY_A = C64_KEY(1, 2), KEY_4 = C64_KEY(1, 3),
    KEY_Z = C64_KEY(1, 4), KEY_S = C64_KEY(1, 5), KEY_E = C64_KEY(1, 6),
    KEY_LSHIFT = C64_KEY(1, 7),
    KEY_5 = C64_KEY(2, 0), KEY_R = C64_KEY(2, 1), KEY_D = C64_KEY(2, 2), KEY_6 = C64_KEY(2, 3),
    KEY_C = C64_KEY(2, 4), KEY_F = C64_KEY(2, 5), KEY_T = C64_KEY(2, 6), KEY_X = C64_KEY(2, 7),
    KEY_7 = C64_KEY(3, 0), KEY_Y = C64_KEY(3, 1), KEY_G = C64_KEY(3, 2), KEY_8 = C64_KEY(3, 3),
    KEY_B = C64_KEY(3, 4), KEY_H = C64_KEY(3, 5), KEY_U = C64_KEY(3, 6), KEY_V = C64_KEY(3, 7),
    KEY_9 = C64_KEY(4, 0), KEY_I = C64_KEY(4, 1), KEY_J = C64_KEY(4, 2), KEY_0 = C64_KEY(4, 3),
    KEY_M = C64_KEY(4, 4), KEY_K = C64_KEY(4, 5), KEY_O = C64_KEY(4, 6), KEY_N = C64_KEY(4, 7),
    KEY_PLUS = C64_KEY(5, 0), KEY_P = C64_KEY(5, 1), KEY_L = C64_KEY(5, 2),
    KEY_MINUS = C64_KEY(5, 3), KEY_PERIOD = C64_KEY(5, 4), KEY_COLON = C64_KEY(5, 5),
    KEY_AT = C64_KEY(5, 6), KEY_COMMA = C64_KEY(5, 7),
    KEY_POUND = C64_KEY(6, 0), KEY_ASTERISK = C64_KEY(6, 1), KEY_SEMICOLON = C64_KEY(6, 2),
    KEY_HOME = C64_KEY(6, 3), KEY_RSHIFT = C64_KEY(6, 4), KEY_EQUALS = C64_KEY(6, 5),
    KEY_UP_ARROW = C64_KEY(6, 6), KEY_SLASH = C64_KEY(6, 7),
    KEY_1 = C64_KEY(7, 0), KEY_LEFT_ARROW = C64_KEY(7, 1), KEY_CTRL = C64_KEY(7, 2),
    KEY_2 = C64_KEY(7, 3), KEY_SPACE = C64_KEY(7, 4), KEY_CBM = C64_KEY(7, 5),
    KEY_Q = C64_KEY(7, 6), KEY_STOP = C64_KEY(7, 7),
    KEY_RESTORE = C64_KEYS           /* its own line */
};

typedef struct HostKey {
    PlatScancode scancode;
    uint8_t      key;
    bool         shift;              /* with Left Shift: the cursor keys' other way */
} HostKey;

#define K(host, c64) { PLAT_SCANCODE_##host, KEY_##c64, false }
#define S(host, c64) { PLAT_SCANCODE_##host, KEY_##c64, true }

/* By position, as on the C64's keyboard; the other cursor ways shifted. */
static const HostKey HOST_KEYS[] = {
    K(A, A), K(B, B), K(C, C), K(D, D), K(E, E), K(F, F), K(G, G), K(H, H), K(I, I),
    K(J, J), K(K, K), K(L, L), K(M, M), K(N, N), K(O, O), K(P, P), K(Q, Q), K(R, R),
    K(S, S), K(T, T), K(U, U), K(V, V), K(W, W), K(X, X), K(Y, Y), K(Z, Z),
    K(1, 1), K(2, 2), K(3, 3), K(4, 4), K(5, 5), K(6, 6), K(7, 7), K(8, 8), K(9, 9),
    K(0, 0), K(GRAVE, LEFT_ARROW), K(MINUS, PLUS), K(EQUALS, MINUS), K(INSERT, POUND),
    K(HOME, HOME), K(BACKSPACE, DEL), K(LEFTBRACKET, AT), K(RIGHTBRACKET, ASTERISK),
    K(DELETE, UP_ARROW), K(PAGEUP, RESTORE), K(SEMICOLON, COLON), K(APOSTROPHE, SEMICOLON),
    K(BACKSLASH, EQUALS), K(NONUSHASH, EQUALS), K(RETURN, RETURN), K(KP_ENTER, RETURN),
    K(COMMA, COMMA), K(PERIOD, PERIOD), K(SLASH, SLASH), K(LSHIFT, LSHIFT),
    K(RSHIFT, RSHIFT), K(ESCAPE, STOP), K(TAB, CTRL), K(LCTRL, CBM), K(SPACE, SPACE),
    K(F1, F1), K(F3, F3), K(F5, F5), K(F7, F7), K(RIGHT, CRSR_RIGHT), K(DOWN, CRSR_DOWN),
    S(LEFT, CRSR_RIGHT), S(UP, CRSR_DOWN), S(F2, F1), S(F4, F3), S(F6, F5), S(F8, F7),
};

#undef K
#undef S

#define C64_JOYSTICK_BUTTONS(gamepad, up, down, left, right, fire)                            \
    {                                                                                          \
        { "up", "Up", { up, EMU_PAD(gamepad, DPAD_UP), EMU_PAD(gamepad, LEFT_UP) } },          \
        { "down", "Down", { down, EMU_PAD(gamepad, DPAD_DOWN), EMU_PAD(gamepad, LEFT_DOWN) } }, \
        { "left", "Left", { left, EMU_PAD(gamepad, DPAD_LEFT), EMU_PAD(gamepad, LEFT_LEFT) } }, \
        { "right", "Right",                                                                    \
          { right, EMU_PAD(gamepad, DPAD_RIGHT), EMU_PAD(gamepad, LEFT_RIGHT) } },             \
        { "fire", "Fire", { fire, EMU_PAD(gamepad, SOUTH), EMU_NONE } },                       \
    }

/* C64_JOY_UP... C64_JOY_FIRE, in order. */
static const EmuInputButton JOYSTICK_2[] =
    C64_JOYSTICK_BUTTONS(0, EMU_KEY(KP_8), EMU_KEY(KP_2), EMU_KEY(KP_4), EMU_KEY(KP_6),
                         EMU_KEY(KP_0));
static const EmuInputButton JOYSTICK_1[] =
    C64_JOYSTICK_BUTTONS(1, EMU_NONE, EMU_NONE, EMU_NONE, EMU_NONE, EMU_NONE);

const EmuController C64_CONTROLLERS[C64_CONTROLLER_COUNT] = {
    { "joystick2", "Joystick 2", JOYSTICK_2, (int)CORE_ARRAY_COUNT(JOYSTICK_2) },
    { "joystick1", "Joystick 1", JOYSTICK_1, (int)CORE_ARRAY_COUNT(JOYSTICK_1) },
};

/* What a joystick holds (EmuInputSetFn), into its port. */
static void controller_set(void *user, int controller, uint32_t held)
{
    Front *f = (Front *)user;
    if (f->m != NULL) {
        c64_machine_set_joystick(f->m, controller == C64_JOYSTICK_2 ? 2u : 1u, (uint8_t)held);
    }
}

/* A key held by one more host key, or one less. */
static void hold(Front *f, unsigned key, bool down)
{
    if (key == KEY_RESTORE) {
        c64_machine_set_restore(f->m, down);
        return;
    }
    if (down) {
        f->held[key]++;
    } else if (f->held[key] > 0) {
        f->held[key]--;
    }
    c64_machine_set_key(f->m, key, f->held[key] > 0);
}

void front_key(Front *f, unsigned scancode, bool down)
{
    size_t i;
    if (emu_input_key(f->controllers, scancode, down)) {
        return;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(HOST_KEYS); i++) {
        if ((unsigned)HOST_KEYS[i].scancode == scancode) {
            if (HOST_KEYS[i].shift) {
                hold(f, KEY_LSHIFT, down);
            }
            hold(f, HOST_KEYS[i].key, down);
        }
    }
}

/* ---- Debugging ------------------------------------------------------------------- */

bool debug_start(Front *f)
{
    c64_machine_start(f->m);   /* at the reset vector */
    f->debug = c64_debug_create(f->m);
    f->server = emu_debug_start(c64_debug_target(f->debug), &f->o->common, "ride-c64",
                                f->o->entry, NULL, NULL, f->name[0] != '\0' ? f->name : "C64",
                                C64_SPACE_MEMORY);
    return f->server != NULL;
}

void debug_end(Front *f)
{
    rdp_server_destroy(f->server);
    f->server = NULL;
    c64_debug_destroy(f->debug);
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
    return c64_machine_now(((Front *)user)->m);
}

static EmuTime machine_picture_at(void *user)
{
    return ((Front *)user)->m->vic.picture_at;
}

static bool machine_draw(void *user, RdpScreenWriter *screen, bool now)
{
    Front *f = (Front *)user;
    RdpScreenFrame frame;
    int width = front_picture_width(f), height = front_picture_height(f);
    uint32_t *pixels;
    if (!front_picture_due(f) && !now) {
        return false;
    }
    memset(&frame, 0, sizeof(frame));
    pixels = rdp_screen_back(screen, (unsigned)width, (unsigned)height);
    if (pixels != NULL) {
        front_render(f, pixels, (int)rdp_screen_stride(screen));
        frame.width = (uint32_t)width;
        frame.height = (uint32_t)height;
    }
    rdp_screen_publish(screen, &frame);
    return true;
}

bool run_integrated(Front *f)
{
    EmuScreen *screen = emu_screen_open(f->o->common.screen, "ride-c64");
    EmuScreenMachine machine;
    EmuPace pace;
    if (screen == NULL) {
        return false;
    }
    machine.user = f;
    machine.now = machine_now;
    machine.draw = machine_draw;
    machine.picture_at = machine_picture_at;   /* its pictures end at the VIC-II's last line */
    machine.input = f->controllers;
    rdp_server_set_input(f->server, front_input, f);
    emu_pace_init(&pace, f->m->model->cpu_hz, c64_vic_frame_cycles(&f->m->vic),
                  c64_machine_now(f->m));
    emu_screen_run(screen, f->server, &pace, &machine, f->o->common.unlimited);
    emu_screen_close(screen);
    return true;
}
