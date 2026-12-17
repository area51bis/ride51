/*
 * apps/ride-atari/app/run.c - The Atari 8-bit emulator's machine and its running (see
 * ride_atari.h).
 */
#include "ride_atari.h"

#include "app/dirs.h"
#include "app/roms.h"
#include "core/alloc.h"
#include "core/path.h"
#include "core/str.h"
#include "emu/atari/atari_xex.h"
#include "plat/fs.h"
#include "plat/keys.h"
#include "plat/time.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

static void controller_set(void *user, int controller, uint32_t held);
static void enable_port(Front *f, unsigned port);
static void apply_port(Front *f, unsigned port);

/* ---- Settings (D-135) ---- */

const char *const ATARI_SETTING_IDS[ATARI_SETTING_COUNT] = {
    "machine", "video", "basic", "fast-load", "drive", "port1", "port2",
};

static const char *model_id(int i)
{
    const AtariModel *model = atari_model_at((unsigned)i);
    return model != NULL ? model->id : NULL;
}

static const EmuValues ATARI_VALUES[1] = { { "models", model_id } };

bool front_load_ui(EmuUi *ui, CoreError *error)
{
    return emu_ui_load(ui, "ride-atari", ATARI_VALUES, CORE_ARRAY_COUNT(ATARI_VALUES), error) &&
           emu_ui_require(ui, ATARI_SETTING_IDS, ATARI_SETTING_COUNT, error);
}

const char *front_setting_id(const Options *o, int which)
{
    return emu_ui_value_id(&o->ui, ATARI_SETTING_IDS[which]);
}

/* ---- The firmware ---------------------------------------------------------------- */

static bool on_xl(const AtariModel *m) { return m->family == ATARI_XL; }
static bool on_800(const AtariModel *m) { return m->family == ATARI_800; }
static bool with_basic(const AtariModel *m) { return m->basic; }
static bool with_game(const AtariModel *m) { return m->game; }

/* Each part of a model's firmware: Atari's (by its SHA-1s) or else Altirra's (data/atari's
 * file; NULL: none, the part left empty). */
typedef struct RomPart {
    bool      (*wanted)(const AtariModel *model);
    size_t      size;
    const char *sha1s;
    const char *altirra;
    size_t      offset;          /* in AtariRoms */
} RomPart;

static const RomPart ROM_PARTS[] = {
    { on_xl, ATARI_OS_SIZE, ATARI_OS_XL_SHA1S, ATARI_ALTIRRA_OS_XL, offsetof(AtariRoms, os) },
    { on_800, ATARI_OS_800_SIZE, ATARI_OS_800_SHA1S, ATARI_ALTIRRA_OS_800,
      offsetof(AtariRoms, os) + ATARI_OS_SIZE - ATARI_OS_800_SIZE },
    { with_basic, ATARI_BASIC_SIZE, ATARI_BASIC_SHA1S, ATARI_ALTIRRA_BASIC,
      offsetof(AtariRoms, basic) },
    { with_game, ATARI_GAME_SIZE, ATARI_GAME_SHA1S, NULL, offsetof(AtariRoms, game) },
};

/* Where Atari's firmware is: --rom-dir or config/ride-atari/roms. */
static bool rom_dir(const Options *o, CoreStrBuf *dir)
{
    if (o->rom_dir != NULL) {
        core_strbuf_append_cstr(dir, o->rom_dir);
        return true;
    }
    if (app_dir(APP_DIR_CONFIG, "ride-atari", dir, NULL) != CORE_STATUS_OK) {
        return false;
    }
    core_path_append(dir, CORE_STR_LIT("roms"));
    return true;
}

/* A part, Atari's if it is in the folder, else Altirra's. */
static bool find_part(const RomPart *part, const char *dir, AtariRoms *roms, CoreError *err)
{
    char *data = NULL, name[48];
    size_t size = 0;
    bool ok = true;
    if (dir == NULL || app_rom_find(dir, part->size, part->sha1s, &data, NULL) != CORE_STATUS_OK) {
        core_free(data);
        data = NULL;
        if (part->altirra == NULL) {
            return true;                                /* none: left empty */
        }
        snprintf(name, sizeof name, "atari/%s", part->altirra);
        ok = app_dir_read(APP_DIR_DATA, name, &data, &size, err) == CORE_STATUS_OK;
        if (ok && size != part->size) {
            core_error_set(err, CORE_STATUS_INVALID_ARGUMENT, "%s: not %zu bytes", name,
                           part->size);
            ok = false;
        }
    }
    if (ok) {
        memcpy((uint8_t *)roms + part->offset, data, part->size);
    }
    core_free(data);
    return ok;
}

static bool find_roms(const Options *o, const AtariModel *model, AtariRoms *roms,
                      CoreError *err)
{
    CoreStrBuf dir;
    size_t i;
    bool ok = true, has_dir;
    core_strbuf_init(&dir);
    has_dir = rom_dir(o, &dir);
    memset(roms, 0xFF, sizeof *roms);
    for (i = 0; ok && i < CORE_ARRAY_COUNT(ROM_PARTS); i++) {
        if (ROM_PARTS[i].wanted(model)) {
            ok = find_part(&ROM_PARTS[i], has_dir ? core_strbuf_cstr(&dir) : NULL, roms, err);
        }
    }
    core_strbuf_fini(&dir);
    return ok;
}

/* ---- The machine ------------------------------------------------------------------- */

void front_init(Front *f, const Options *o)
{
    unsigned port;
    memset(f, 0, sizeof *f);
    f->o = o;
    f->basic = emu_ui_value(&o->ui, ATARI_SETTING_IDS[ATARI_SET_BASIC]) != 0;
    f->fast_load = emu_ui_value(&o->ui, ATARI_SETTING_IDS[ATARI_SET_FAST_LOAD]) != 0;
    f->controllers = emu_input_create("ride-atari", ATARI_CONTROLLERS, ATARI_CONTROLLER_COUNT,
                                      controller_set, f);
    for (port = 0; port < ATARI_PORTS; port++) {
        f->paddles[port] = strcmp(front_setting_id(o, ATARI_SET_PORT1 + (int)port),
                                  "paddles") == 0;
        enable_port(f, port);
    }
}

/* What the machine boots as it is switched on. */
typedef enum Boot { BOOT_NONE, BOOT_FILE, BOOT_TAPE } Boot;

static void apply_boot(Front *f);
static void machine_ran(void *user);

/* Switched on again: the joysticks as they are held, Option held while the OS boots if BASIC
 * is to be off (a file opened: `boot`), Start and Space while a tape boots. */
static void power_on(Front *f, Boot boot)
{
    unsigned port;
    atari_machine_power_on(f->m);
    memset(f->held, 0, sizeof f->held);
    for (port = 0; port < ATARI_PORTS; port++) {
        apply_port(f, port);
    }
    f->boot_option = boot != BOOT_NONE || !f->basic;
    f->boot_tape = boot == BOOT_TAPE;
    f->boot_commands = f->m->sio.commands;
    apply_boot(f);
    atari_machine_start(f->m);
}

bool front_make_machine(Front *f, const AtariModel *model, bool pal, CoreError *err)
{
    AtariRoms *roms = CORE_NEW(AtariRoms);
    AtariMachine *old = f->m;
    bool ok = find_roms(f->o, model, roms, err);
    if (ok) {
        f->m = atari_machine_create(model, pal, roms);
        atari_machine_set_ran(f->m, machine_ran, f);
        if (old != NULL) {
            atari_machine_move_media(f->m, old);
        }
        atari_machine_destroy(old);
        atari_machine_set_fast_load(f->m, f->fast_load);
        f->pal = pal;
        atari_color_palette(pal, f->palette);
        f->pictures = 0;
        power_on(f, BOOT_NONE);
    }
    core_free(roms);
    return ok;
}

void front_run(Front *f, EmuTime until)
{
    emu_sound_set_on(&f->m->sound, f->audio != NULL);
    atari_machine_run(f->m, until);
}

/* After each run (the window's, the debugger's): the boot's keys let go once it is past. */
static void machine_ran(void *user)
{
    Front *f = (Front *)user;
    if (f->boot_option && !f->boot_tape && f->m->sio.commands != f->boot_commands) {
        f->boot_option = false;                                      /* the OS boots */
        apply_boot(f);
    }
    if (f->boot_tape && f->m->motor) {                               /* the tape's turning */
        f->boot_tape = f->boot_option = false;
        apply_boot(f);
    }
}

void front_set_fast_load(Front *f, bool on)
{
    f->fast_load = on;
    atari_machine_set_fast_load(f->m, on);
}

void front_set_basic(Front *f, bool on)
{
    f->basic = on;
    power_on(f, BOOT_NONE);
}

void front_set_paddles(Front *f, unsigned port, bool paddles)
{
    f->paddles[port] = paddles;
    enable_port(f, port);
    apply_port(f, port);
}

/* ---- Files -------------------------------------------------------------------------- */

/* A file opened: its bytes into the machine (what was there kept if it fails). */
typedef bool (*OpenFn)(Front *f, const uint8_t *bytes, size_t size, CoreError *err);

static bool open_xex(Front *f, const uint8_t *bytes, size_t size, CoreError *err)
{
    if (!atari_xex_check(bytes, size, err)) {
        return false;
    }
    atari_machine_load_xex(f->m, bytes, size);
    return true;
}

static bool flush_disk(Front *f, unsigned drive, CoreError *err);
static bool flush_tape(Front *f, CoreError *err);

/* An ATR in drive `drive` (the one there written back first; kept if this one is not an
 * ATR). */
static bool insert_atr(Front *f, unsigned drive, const uint8_t *bytes, size_t size,
                       CoreError *err)
{
    return flush_disk(f, drive, err) && atari_machine_insert_disk(f->m, drive, bytes, size, err);
}

static bool open_atr(Front *f, const uint8_t *bytes, size_t size, CoreError *err)
{
    return insert_atr(f, 0, bytes, size, err);
}

/* A CAS in the recorder (the one there written back first; kept if this one is not a CAS). */
static bool open_cas(Front *f, const uint8_t *bytes, size_t size, CoreError *err)
{
    return flush_tape(f, err) && atari_machine_insert_tape(f->m, bytes, size, err);
}

/* A cartridge (CAR or a raw ROM) put in. */
static bool open_car(Front *f, const uint8_t *bytes, size_t size, CoreError *err)
{
    return atari_machine_insert_cart(f->m, bytes, size, err);
}

/* The file a kind's medium is written back to (NULL: a program's, none). */
static EmuTapeFile *disk_file(Front *f)
{
    return &f->disk_files[0];
}

static EmuTapeFile *tape_file(Front *f)
{
    return &f->tape_file;
}

/* What each kind of file is: how it opens, its medium's file, how it boots. */
static const struct FileKind {
    const char  *pattern;
    OpenFn       open;
    EmuTapeFile *(*file)(Front *f);
    Boot         boot;
} FILE_KINDS[] = {
    { "*.xex", open_xex, NULL, BOOT_FILE },
    { "*.com", open_xex, NULL, BOOT_FILE },
    { "*.obx", open_xex, NULL, BOOT_FILE },
    { "*.atr", open_atr, disk_file, BOOT_FILE },
    { "*.cas", open_cas, tape_file, BOOT_TAPE },
    { "*.car", open_car, NULL, BOOT_NONE },
    { "*.rom", open_car, NULL, BOOT_NONE },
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

/* A file (or a ZIP archive's) read: its bytes, its name, its kind (`only`: that one, else
 * any). False with why in `error`. */
static bool read_kind(const char *path, const char *entry, OpenFn only, const char *what,
                      uint8_t **bytes, size_t *size, char *name, bool *archived,
                      const struct FileKind **kind, CoreError *err)
{
    CoreStrBuf full;
    bool ok;
    core_strbuf_init(&full);
    ok = emu_read_file(path, entry, front_openable, bytes, size, &full, archived, err);
    if (ok) {
        CoreStr file = core_path_filename(core_strbuf_view(&full));
        *kind = file_kind(core_strbuf_view(&full));
        snprintf(name, 80, "%.*s", (int)file.len, file.ptr);
        if (*kind == NULL || (only != NULL && (*kind)->open != only)) {
            core_error_set(err, CORE_STATUS_INVALID_ARGUMENT, "%s: not %s or a ZIP archive of one",
                           name, what);
            ok = false;
        }
    }
    core_strbuf_fini(&full);
    return ok;
}

bool front_open(Front *f, const char *path, const char *entry, CoreError *err)
{
    uint8_t *bytes = NULL;
    size_t size = 0;
    char name[80];
    bool archived = false, ok;
    const struct FileKind *kind = NULL;
    ok = read_kind(path, entry, NULL,
                   "a program (.xex, .com, .obx), a disk (.atr), a tape (.cas), a cartridge "
                   "(.car, .rom)", &bytes, &size, name, &archived, &kind, err)
         && kind->open(f, bytes, size, err);
    if (ok) {
        snprintf(f->name, sizeof f->name, "%s", name);
        if (kind->file != NULL) {
            emu_tape_file_set(kind->file(f), archived ? NULL : path, name, !archived);
        }
        if (kind->boot == BOOT_TAPE) {
            atari_machine_press_play(f->m, true);
        }
        power_on(f, kind->boot);
    }
    core_free(bytes);
    return ok;
}

bool front_insert_disk(Front *f, unsigned drive, const char *path, const char *entry,
                       CoreError *err)
{
    uint8_t *bytes = NULL;
    size_t size = 0;
    char name[80];
    bool archived = false, ok;
    const struct FileKind *kind = NULL;
    ok = read_kind(path, entry, open_atr, "a disk (.atr)", &bytes, &size, name, &archived,
                   &kind, err)
         && insert_atr(f, drive, bytes, size, err);
    if (ok) {
        emu_tape_file_set(&f->disk_files[drive], archived ? NULL : path, name, !archived);
    }
    core_free(bytes);
    return ok;
}

/* Drive `drive`'s disk written back to its file if it changed. */
static bool flush_disk(Front *f, unsigned drive, CoreError *err)
{
    AtariDisk *disk = atari_sio_disk(&f->m->sio, drive);
    uint8_t *atr;
    size_t size;
    bool ok;
    if (disk == NULL || !disk->modified) {
        return true;
    }
    atari_disk_image(disk, &atr, &size);
    ok = emu_tape_file_flush(&f->disk_files[drive], atr, size, true, err);
    core_free(atr);
    disk->modified = !ok;
    return ok;
}

bool front_flush_media(Front *f, CoreError *err)
{
    unsigned d;
    bool ok = flush_tape(f, err);
    for (d = 0; d < ATARI_DRIVES; d++) {
        ok = flush_disk(f, d, err) && ok;
    }
    return ok;
}

bool front_eject_disk(Front *f, unsigned drive, CoreError *err)
{
    if (!flush_disk(f, drive, err)) {
        return false;
    }
    emu_tape_file_close(&f->disk_files[drive]);
    atari_machine_eject_disk(f->m, drive);
    return true;
}

bool front_new_disk(Front *f, unsigned drive, const char *path, CoreError *err)
{
    return insert_atr(f, drive, NULL, 0, err) && front_save_disk(f, drive, path, err);
}

bool front_save_disk(Front *f, unsigned drive, const char *path, CoreError *err)
{
    AtariDisk *disk = atari_sio_disk(&f->m->sio, drive);
    uint8_t *atr;
    size_t size;
    bool ok;
    if (disk == NULL) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT, "no disk in D%u", drive + 1u);
        return false;
    }
    atari_disk_image(disk, &atr, &size);
    ok = emu_tape_file_save_as(&f->disk_files[drive], path, atr, size, err);
    core_free(atr);
    if (ok) {
        disk->modified = false;                      /* written: nothing left to write back */
    }
    return ok;
}

/* ---- The tape ---- */

/* The tape as a CAS written to `save_as` (its file from then on), or (NULL) back to its
 * file if recorded on since. */
static bool write_tape(Front *f, const char *save_as, CoreError *err)
{
    uint8_t *cas;
    size_t size;
    bool ok;
    if (!f->m->tape_loaded) {
        if (save_as == NULL) {
            return true;
        }
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT, "no tape");
        return false;
    }
    if (save_as == NULL && !f->m->tape.modified) {
        return true;
    }
    atari_cas_image(&f->m->tape, &cas, &size);
    ok = save_as != NULL ? emu_tape_file_save_as(&f->tape_file, save_as, cas, size, err)
                         : emu_tape_file_flush(&f->tape_file, cas, size, true, err);
    core_free(cas);
    if (ok) {
        f->m->tape.modified = false;                  /* written: nothing left to write back */
    }
    return ok;
}

static bool flush_tape(Front *f, CoreError *err)
{
    return write_tape(f, NULL, err);
}

bool front_insert_tape(Front *f, const char *path, const char *entry, CoreError *err)
{
    uint8_t *bytes = NULL;
    size_t size = 0;
    char name[80];
    bool archived = false, ok;
    const struct FileKind *kind = NULL;
    ok = read_kind(path, entry, open_cas, "a tape (.cas)", &bytes, &size, name, &archived,
                   &kind, err)
         && open_cas(f, bytes, size, err);
    if (ok) {
        emu_tape_file_set(&f->tape_file, archived ? NULL : path, name, !archived);
    }
    core_free(bytes);
    return ok;
}

bool front_new_tape(Front *f, const char *path, CoreError *err)
{
    return open_cas(f, NULL, 0, err) && front_save_tape(f, path, err);
}

bool front_save_tape(Front *f, const char *path, CoreError *err)
{
    return write_tape(f, path, err);
}

bool front_eject_tape(Front *f, CoreError *err)
{
    if (!flush_tape(f, err)) {
        return false;
    }
    emu_tape_file_close(&f->tape_file);
    atari_machine_eject_tape(f->m);
    return true;
}

/* ---- The cartridge ---- */

bool front_insert_cart(Front *f, const char *path, const char *entry, CoreError *err)
{
    uint8_t *bytes = NULL;
    size_t size = 0;
    char name[80];
    bool archived = false, ok;
    const struct FileKind *kind = NULL;
    ok = read_kind(path, entry, open_car, "a cartridge (.car, .rom)", &bytes, &size, name,
                   &archived, &kind, err)
         && open_car(f, bytes, size, err);
    if (ok) {
        snprintf(f->name, sizeof f->name, "%s", name);
        power_on(f, BOOT_NONE);
    }
    core_free(bytes);
    return ok;
}

bool front_save_cart(Front *f, const char *path, CoreError *err)
{
    uint8_t *car;
    size_t size;
    bool ok;
    if (f->m->cart.type == NULL) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT, "no cartridge");
        return false;
    }
    atari_cart_image(&f->m->cart, &car, &size);
    ok = plat_file_write_atomic(path, car, size, err) == CORE_STATUS_OK;
    core_free(car);
    return ok;
}

void front_eject_cart(Front *f)
{
    atari_machine_eject_cart(f->m);
    f->name[0] = '\0';
    power_on(f, BOOT_NONE);
}

void front_fini(Front *f)
{
    unsigned d;
    for (d = 0; d < ATARI_DRIVES; d++) {
        emu_tape_file_close(&f->disk_files[d]);
    }
    emu_tape_file_close(&f->tape_file);
    atari_machine_destroy(f->m);
    f->m = NULL;
    emu_input_destroy(f->controllers);
    f->controllers = NULL;
}

void front_describe(const Front *f, CoreStrBuf *out)
{
    if (f->name[0] != '\0') {
        core_strbuf_append_fmt(out, "%s (%s, %s)", f->name, f->m->model->name,
                               f->pal ? "PAL" : "NTSC");
    } else {
        core_strbuf_append_fmt(out, "%s (%s)", f->m->model->name, f->pal ? "PAL" : "NTSC");
    }
}

/* ---- The picture ---------------------------------------------------------------------- */

bool front_picture_due(Front *f)
{
    bool due = f->m->antic.pictures != f->pictures;
    f->pictures = f->m->antic.pictures;
    return due;
}

void front_render(const Front *f, uint32_t *pixels, int stride)
{
    const uint8_t *in = f->m->gtia.picture;
    int x, y;
    for (y = 0; y < (int)ATARI_GTIA_H; y++) {
        for (x = 0; x < (int)ATARI_GTIA_W; x++) {
            pixels[y * stride + x] = f->palette[in[y * (int)ATARI_GTIA_W + x]];
        }
    }
}

/* A picture's pixel (half a color clock) against a square one of its lines: the square
 * pixel's rate over the pixels' (kHz). */
void front_aspect(const Front *f, int *aspect_w, int *aspect_h)
{
    *aspect_w = (int)ATARI_GTIA_W * (f->pal ? 7375 : 6136);
    *aspect_h = (int)ATARI_GTIA_H * (f->pal ? 7094 : 7159);
}

bool front_save_picture(const Front *f, const char *path, CoreError *err)
{
    uint32_t *pixels = (uint32_t *)core_alloc(sizeof(uint32_t) * ATARI_GTIA_W * ATARI_GTIA_H);
    bool ok;
    front_render(f, pixels, (int)ATARI_GTIA_W);
    ok = emu_write_png(path, pixels, (int)ATARI_GTIA_W, (int)ATARI_GTIA_W, (int)ATARI_GTIA_H);
    core_free(pixels);
    if (!ok) {
        core_error_set(err, CORE_STATUS_IO_ERROR, "%s: the picture could not be saved", path);
    }
    return ok;
}

/* ---- Headless --------------------------------------------------------------------- */

/* The text screen (the OS's, at SAVMSC: 24 rows of 40 internal codes), trailing spaces cut;
 * graphics characters as dots. */
static void print_screen(const AtariMachine *m)
{
    uint16_t screen = (uint16_t)(atari_machine_peek(m, 0x58) | atari_machine_peek(m, 0x59) << 8);
    unsigned row, col;
    for (row = 0; row < 24u; row++) {
        char line[41];
        int end = 0;
        for (col = 0; col < 40u; col++) {
            uint8_t code = (uint8_t)(atari_machine_peek(m, (uint16_t)(screen + row * 40u + col))
                                     & 0x7Fu);
            line[col] = code < 0x40u ? (char)(code + 0x20u)
                        : code > 0x60u && code < 0x7Bu ? (char)code : '.';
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
    AtariMachine *m = f->m;
    double seconds = c->screenshot != NULL ? c->screenshot_at : f->o->seconds;
    EmuTime end = atari_machine_now(m) + (EmuTime)(seconds * (double)m->cpu_hz);
    uint64_t start = plat_time_ns();
    while (atari_machine_now(m) < end) {
        front_run(f, atari_machine_now(m) + (EmuTime)m->antic.lines * ATARI_LINE_CYCLES);
        if ((double)(plat_time_ns() - start) / 1e9 > c->timeout) {
            fprintf(stderr, "ride-atari: time limit reached\n");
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
        fprintf(stderr, "ride-atari: %s\n", err.message);
        return EMU_EXIT_FAILED;
    }
    return 0;
}

/* ---- The keyboard ------------------------------------------------------------------ */

/* POKEY's codes of the keys (KBCODE's bits 0-5). */
enum {
    KEY_L = 0x00, KEY_J = 0x01, KEY_SEMICOLON = 0x02, KEY_K = 0x05, KEY_PLUS = 0x06,
    KEY_ASTERISK = 0x07, KEY_O = 0x08, KEY_P = 0x0A, KEY_U = 0x0B, KEY_RETURN = 0x0C,
    KEY_I = 0x0D, KEY_MINUS = 0x0E, KEY_EQUALS = 0x0F,
    KEY_V = 0x10, KEY_HELP = 0x11, KEY_C = 0x12, KEY_B = 0x15, KEY_X = 0x16, KEY_Z = 0x17,
    KEY_4 = 0x18, KEY_3 = 0x1A, KEY_6 = 0x1B, KEY_ESC = 0x1C, KEY_5 = 0x1D, KEY_2 = 0x1E,
    KEY_1 = 0x1F,
    KEY_COMMA = 0x20, KEY_SPACE = 0x21, KEY_PERIOD = 0x22, KEY_N = 0x23, KEY_M = 0x25,
    KEY_SLASH = 0x26, KEY_INVERSE = 0x27, KEY_R = 0x28, KEY_E = 0x2A, KEY_Y = 0x2B,
    KEY_TAB = 0x2C, KEY_T = 0x2D, KEY_W = 0x2E, KEY_Q = 0x2F,
    KEY_9 = 0x30, KEY_0 = 0x32, KEY_7 = 0x33, KEY_BACKSPACE = 0x34, KEY_8 = 0x35,
    KEY_LESS = 0x36, KEY_GREATER = 0x37, KEY_F = 0x38, KEY_H = 0x39, KEY_D = 0x3A,
    KEY_CAPS = 0x3C, KEY_G = 0x3D, KEY_S = 0x3E, KEY_A = 0x3F,
    KEY_SHIFT = ATARI_HOLD_SHIFT, KEY_CONTROL = ATARI_HOLD_CONTROL, KEY_BREAK = ATARI_HOLD_BREAK,
    KEY_START = ATARI_HOLD_START, KEY_SELECT = ATARI_HOLD_SELECT, KEY_OPTION = ATARI_HOLD_OPTION,
    KEY_RESET = ATARI_HOLD_RESET
};

typedef struct HostKey {
    PlatScancode scancode;
    uint8_t      key;            /* ATARI_HOLD_* or POKEY's code */
    uint8_t      with;           /* held with it: 0, KEY_SHIFT or KEY_CONTROL */
} HostKey;

#define K(host, atari) { PLAT_SCANCODE_##host, KEY_##atari, 0 }
#define S(host, atari) { PLAT_SCANCODE_##host, KEY_##atari, KEY_SHIFT }
#define C(host, atari) { PLAT_SCANCODE_##host, KEY_##atari, KEY_CONTROL }

/* By position, as on the XL's keyboard (< > after 0, - = after P, + * after ;); the cursor
 * keys, Insert and Delete Control's (Home: Shift+<, the screen cleared); the console's keys
 * and Break on the function keys, as Altirra has them. */
static const HostKey HOST_KEYS[] = {
    K(A, A), K(B, B), K(C, C), K(D, D), K(E, E), K(F, F), K(G, G), K(H, H), K(I, I),
    K(J, J), K(K, K), K(L, L), K(M, M), K(N, N), K(O, O), K(P, P), K(Q, Q), K(R, R),
    K(S, S), K(T, T), K(U, U), K(V, V), K(W, W), K(X, X), K(Y, Y), K(Z, Z),
    K(1, 1), K(2, 2), K(3, 3), K(4, 4), K(5, 5), K(6, 6), K(7, 7), K(8, 8), K(9, 9),
    K(0, 0), K(MINUS, LESS), K(EQUALS, GREATER), K(LEFTBRACKET, MINUS),
    K(RIGHTBRACKET, EQUALS), K(SEMICOLON, SEMICOLON), K(APOSTROPHE, PLUS),
    K(BACKSLASH, ASTERISK), K(NONUSHASH, ASTERISK), K(COMMA, COMMA), K(PERIOD, PERIOD),
    K(SLASH, SLASH), K(GRAVE, INVERSE), K(ESCAPE, ESC), K(TAB, TAB), K(BACKSPACE, BACKSPACE),
    K(RETURN, RETURN), K(KP_ENTER, RETURN), K(SPACE, SPACE), K(CAPSLOCK, CAPS),
    K(LSHIFT, SHIFT), K(RSHIFT, SHIFT), K(LCTRL, CONTROL),
    C(UP, MINUS), C(DOWN, EQUALS), C(LEFT, PLUS), C(RIGHT, ASTERISK),
    C(INSERT, GREATER), C(DELETE, BACKSPACE), S(HOME, LESS),
    K(F2, START), K(F3, SELECT), K(F4, OPTION), K(F5, RESET), K(F6, HELP), K(F7, BREAK),
    K(PAUSE, BREAK),
};

#undef K
#undef S
#undef C

#define ATARI_JOYSTICK_BUTTONS(gamepad, up, down, left, right, fire)                          \
    {                                                                                          \
        { "up", "Up", { up, EMU_PAD(gamepad, DPAD_UP), EMU_PAD(gamepad, LEFT_UP) } },          \
        { "down", "Down", { down, EMU_PAD(gamepad, DPAD_DOWN), EMU_PAD(gamepad, LEFT_DOWN) } }, \
        { "left", "Left", { left, EMU_PAD(gamepad, DPAD_LEFT), EMU_PAD(gamepad, LEFT_LEFT) } }, \
        { "right", "Right",                                                                    \
          { right, EMU_PAD(gamepad, DPAD_RIGHT), EMU_PAD(gamepad, LEFT_RIGHT) } },             \
        { "fire", "Fire", { fire, EMU_PAD(gamepad, SOUTH), EMU_NONE } },                       \
    }

/* ATARI_STICK_UP... ATARI_STICK_FIRE, in order. */
static const EmuInputButton JOYSTICK_1[] =
    ATARI_JOYSTICK_BUTTONS(0, EMU_KEY(KP_8), EMU_KEY(KP_2), EMU_KEY(KP_4), EMU_KEY(KP_6),
                           EMU_KEY(KP_0));
static const EmuInputButton JOYSTICK_2[] =
    ATARI_JOYSTICK_BUTTONS(1, EMU_NONE, EMU_NONE, EMU_NONE, EMU_NONE, EMU_NONE);

/* A paddle's: the knob turned left and right (an axis), its button. */
enum { PADDLE_LEFT, PADDLE_RIGHT, PADDLE_BUTTON };

#define ATARI_PADDLE_BUTTONS(gamepad)                                                         \
    {                                                                                          \
        { "left", "Left", { EMU_PAD(gamepad, LEFT_LEFT), EMU_NONE, EMU_NONE } },               \
        { "right", "Right", { EMU_PAD(gamepad, LEFT_RIGHT), EMU_NONE, EMU_NONE } },            \
        { "button", "Button", { EMU_PAD(gamepad, SOUTH), EMU_NONE, EMU_NONE } },               \
    }

static const EmuInputButton PADDLE_1[] = ATARI_PADDLE_BUTTONS(0);
static const EmuInputButton PADDLE_2[] = ATARI_PADDLE_BUTTONS(1);
static const EmuInputButton PADDLE_3[] = ATARI_PADDLE_BUTTONS(2);
static const EmuInputButton PADDLE_4[] = ATARI_PADDLE_BUTTONS(3);

const EmuController ATARI_CONTROLLERS[ATARI_CONTROLLER_COUNT] = {
    { "joystick1", "Joystick 1", JOYSTICK_1, (int)CORE_ARRAY_COUNT(JOYSTICK_1) },
    { "joystick2", "Joystick 2", JOYSTICK_2, (int)CORE_ARRAY_COUNT(JOYSTICK_2) },
    { "paddle1", "Paddle 1", PADDLE_1, (int)CORE_ARRAY_COUNT(PADDLE_1) },
    { "paddle2", "Paddle 2", PADDLE_2, (int)CORE_ARRAY_COUNT(PADDLE_2) },
    { "paddle3", "Paddle 3", PADDLE_3, (int)CORE_ARRAY_COUNT(PADDLE_3) },
    { "paddle4", "Paddle 4", PADDLE_4, (int)CORE_ARRAY_COUNT(PADDLE_4) },
};

/* Port `port`'s controllers: its joystick, its pair of paddles. */
static int port_joystick(unsigned port) { return ATARI_JOYSTICK_1 + (int)port; }
static int port_paddle(unsigned port, unsigned which)
{
    return ATARI_PADDLE_1 + (int)(2u * port + which);
}

/* The controllers a port has enabled, the others holding nothing. */
static void enable_port(Front *f, unsigned port)
{
    emu_input_enable(f->controllers, port_joystick(port), !f->paddles[port]);
    emu_input_enable(f->controllers, port_paddle(port, 0), f->paddles[port]);
    emu_input_enable(f->controllers, port_paddle(port, 1), f->paddles[port]);
}

/* A paddle's count from its axis: fully left 228, fully right 1. */
static uint8_t paddle_count(const Front *f, int controller)
{
    long axis = emu_input_axis(f->controllers, controller, PADDLE_LEFT, PADDLE_RIGHT);
    return (uint8_t)(POKEY_POT_NONE - (axis + 32767L) * (POKEY_POT_NONE - 1L) / 65534L);
}

/* What port `port` has, into the machine: a joystick's lines, or its paddles' counts and
 * buttons (no paddle: POKEY's count runs out). */
static void apply_port(Front *f, unsigned port)
{
    uint8_t lines = 0;
    unsigned which;
    if (f->m == NULL) {
        return;
    }
    for (which = 0; which < 2u; which++) {
        int paddle = port_paddle(port, which);
        atari_machine_set_paddle(f->m, 2u * port + which,
                                 f->paddles[port] ? paddle_count(f, paddle) : POKEY_POT_NONE);
        if (f->paddles[port] && (emu_input_held(f->controllers, paddle) >> PADDLE_BUTTON & 1u)) {
            lines |= which == 0 ? ATARI_PADDLE_BUTTON_A : ATARI_PADDLE_BUTTON_B;
        }
    }
    if (!f->paddles[port]) {
        lines = (uint8_t)emu_input_held(f->controllers, port_joystick(port));
    }
    atari_machine_set_stick(f->m, port, lines);
}

/* What a controller holds (EmuInputSetFn), into its port. */
static void controller_set(void *user, int controller, uint32_t held)
{
    Front *f = (Front *)user;
    CORE_UNUSED(held);
    apply_port(f, controller < ATARI_PADDLE_1 ? (unsigned)(controller - ATARI_JOYSTICK_1)
                                              : (unsigned)(controller - ATARI_PADDLE_1) / 2u);
}

/* What each hold goes to once it changes: the key, the modifiers, the console, Reset. */
/* A key held (Space too while a tape boots: the OS's beep answered). */
static void apply_key(Front *f, unsigned key)
{
    atari_machine_set_key(f->m, key, f->held[key] > 0 || (key == KEY_SPACE && f->boot_tape));
}

static void apply_modifiers(Front *f, unsigned key)
{
    CORE_UNUSED(key);
    atari_machine_set_modifiers(f->m, f->held[KEY_SHIFT] > 0, f->held[KEY_CONTROL] > 0,
                                f->held[KEY_BREAK] > 0);
}

/* The console's keys held (Option too while the OS boots without BASIC, Start while a tape
 * boots). */
static void apply_console(Front *f, unsigned key)
{
    CORE_UNUSED(key);
    atari_machine_set_console(f->m,
                              (uint8_t)((f->held[KEY_START] > 0 || f->boot_tape
                                             ? ATARI_CONSOLE_START : 0u)
                                        | (f->held[KEY_SELECT] > 0 ? ATARI_CONSOLE_SELECT : 0u)
                                        | (f->held[KEY_OPTION] > 0 || f->boot_option
                                               ? ATARI_CONSOLE_OPTION : 0u)));
}

static void apply_reset(Front *f, unsigned key)
{
    if (f->held[key] > 0) {
        atari_machine_reset_key(f->m);
    }
}

static void (*const APPLY[ATARI_HOLDS - POKEY_KEYS + 1])(Front *f, unsigned key) = {
    apply_key, apply_modifiers, apply_modifiers, apply_modifiers, apply_console, apply_console,
    apply_console, apply_reset,
};

/* The keys a boot holds, as they are now. */
static void apply_boot(Front *f)
{
    apply_console(f, 0);
    apply_key(f, KEY_SPACE);
}

/* A hold by one more host key, or one less. */
static void hold(Front *f, unsigned key, bool down)
{
    uint8_t was = f->held[key];
    if (down) {
        f->held[key]++;
    } else if (f->held[key] > 0) {
        f->held[key]--;
    }
    if ((was > 0) != (f->held[key] > 0)) {
        APPLY[key < POKEY_KEYS ? 0u : key - POKEY_KEYS + 1u](f, key);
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
            if (HOST_KEYS[i].with != 0) {
                hold(f, HOST_KEYS[i].with, down);
            }
            hold(f, HOST_KEYS[i].key, down);
        }
    }
}

/* ---- Debugging ------------------------------------------------------------------- */

bool debug_start(Front *f)
{
    f->debug = atari_debug_create(f->m);
    f->server = emu_debug_start(atari_debug_target(f->debug), &f->o->common, "ride-atari",
                                f->o->entry, NULL, NULL, f->name[0] != '\0' ? f->name : "Atari",
                                ATARI_SPACE_MEMORY);
    return f->server != NULL;
}

void debug_end(Front *f)
{
    rdp_server_destroy(f->server);
    f->server = NULL;
    atari_debug_destroy(f->debug);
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
    return atari_machine_now(((Front *)user)->m);
}

static EmuTime machine_picture_at(void *user)
{
    return ((Front *)user)->m->antic.picture_at;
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
    pixels = rdp_screen_back(screen, ATARI_GTIA_W, ATARI_GTIA_H);
    if (pixels != NULL) {
        front_render(f, pixels, (int)rdp_screen_stride(screen));
        frame.width = ATARI_GTIA_W;
        frame.height = ATARI_GTIA_H;
        {
            int aw, ah;
            front_aspect(f, &aw, &ah);
            frame.aspect_w = (uint32_t)aw;
            frame.aspect_h = (uint32_t)ah;
        }
    }
    rdp_screen_publish(screen, &frame);
    return true;
}

bool run_integrated(Front *f)
{
    EmuScreen *screen = emu_screen_open(f->o->common.screen, "ride-atari");
    EmuScreenMachine machine;
    EmuPace pace;
    if (screen == NULL) {
        return false;
    }
    machine.user = f;
    machine.now = machine_now;
    machine.draw = machine_draw;
    machine.picture_at = machine_picture_at;   /* its pictures end at GTIA's last line */
    machine.input = f->controllers;
    rdp_server_set_input(f->server, front_input, f);
    emu_pace_init(&pace, f->m->cpu_hz, (uint64_t)f->m->antic.lines * ATARI_LINE_CYCLES,
                  atari_machine_now(f->m));
    emu_screen_run(screen, f->server, &pace, &machine, f->o->common.unlimited);
    emu_screen_close(screen);
    return true;
}
