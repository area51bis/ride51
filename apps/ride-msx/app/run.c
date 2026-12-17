/*
 * apps/ride-msx/app/run.c - The MSX emulator's machine and its running (see
 * ride_msx.h).
 */
#include "ride_msx.h"

#include "app/clock.h"
#include "app/dirs.h"
#include "app/roms.h"
#include "core/alloc.h"
#include "core/path.h"
#include "core/str.h"
#include "emu/msx/msx_text.h"
#include "plat/fs.h"
#include "plat/keys.h"
#include "plat/time.h"

#include <stdio.h>
#include <string.h>

/* ---- The machine ------------------------------------------------------------- */

/* A ROM of the ROMs' folder (`user`): a shipped one by its file, the user's by its SHA-1,
 * whatever its name (16 §8). */
static CoreStatus read_rom(void *user, const MsxPart *part, char **data, size_t *size,
                           CoreError *err)
{
    CoreStrBuf where;
    CoreStatus status;
    if (part->sha1 != NULL) {
        *size = (size_t)part->pages * MSX_PAGE_SIZE;
        return app_rom_find((const char *)user, *size, part->sha1, data, err);
    }
    core_strbuf_init(&where);
    core_strbuf_append_cstr(&where, (const char *)user);
    core_path_append(&where, core_str_from_cstr(part->file));
    status = plat_file_read_all(core_strbuf_cstr(&where), data, size, err);
    core_strbuf_fini(&where);
    return status;
}

/* Where the model's ROMs are: --rom-dir, data/msx (C-BIOS, shipped) or config/ride-msx/roms
 * (a real machine's, the user's: 16 §8). */
static bool rom_dir(const Front *f, bool user, CoreStrBuf *dir, CoreError *err)
{
    if (f->o->rom_dir != NULL) {
        core_strbuf_append_cstr(dir, f->o->rom_dir);
        return true;
    }
    if (app_dir(user ? APP_DIR_CONFIG : APP_DIR_DATA, "ride-msx", dir, err) != CORE_STATUS_OK) {
        return false;
    }
    core_path_append(dir, user ? CORE_STR_LIT("roms") : CORE_STR_LIT("msx"));
    return true;
}

/* The MSX's disk images by name (EmuDiskFiles' format_of). */
static const DiskFormat *image_format_of(const char *name)
{
    static const DiskFormat *const FORMATS[] = { &msx_disk_format };
    return disk_format_of(FORMATS, CORE_ARRAY_COUNT(FORMATS), name);
}

static void controller_set(void *user, int controller, uint32_t held);

/* ---- Settings (D-135) ---- */

const char *const MSX_SETTING_IDS[MSX_SETTING_COUNT] = {
    "machine", "joystick", "mapper", "msx-music", "fast-load", "drive",
};

static const char *model_id(int i)
{
    const MsxModel *model = msx_model_at((unsigned)i);
    return model != NULL ? model->id : NULL;
}

/* auto (guessed), then the mappers */
static const char *mapper_id(int i)
{
    return i == 0 ? "auto" : i <= MSX_MAPPER_COUNT ? msx_mapper_name((MsxMapper)(i - 1)) : NULL;
}

static const EmuValues MSX_VALUES[2] = { { "models", model_id }, { "mappers", mapper_id } };

bool front_load_ui(EmuUi *ui, CoreError *error)
{
    return emu_ui_load(ui, "ride-msx", MSX_VALUES, 2, error) &&
           emu_ui_require(ui, MSX_SETTING_IDS, MSX_SETTING_COUNT, error);
}

int front_setting(const Options *o, int which)
{
    return emu_ui_value(&o->ui, MSX_SETTING_IDS[which]);
}

const char *front_setting_id(const Options *o, int which)
{
    return emu_ui_value_id(&o->ui, MSX_SETTING_IDS[which]);
}

MsxMapper front_mapper_of(const char *value)
{
    int i = 0;
    while (value != NULL && mapper_id(i) != NULL && strcmp(mapper_id(i), value) != 0) {
        i++;
    }
    return value == NULL || i == 0 || mapper_id(i) == NULL ? MSX_MAPPER_GUESS
                                                           : (MsxMapper)(i - 1);
}

const char *front_mapper_id(MsxMapper mapper)
{
    return mapper_id(mapper == MSX_MAPPER_GUESS ? 0 : (int)mapper + 1);
}

void front_init(Front *f, const Options *o)
{
    memset(f, 0, sizeof *f);
    f->o = o;
    f->disks.format_of = image_format_of;
    f->disks.formats = "(.dsk)";
    f->controllers = emu_input_create("ride-msx", MSX_CONTROLLERS, MSX_CONTROLLER_COUNT,
                                      controller_set, f);
    emu_input_enable_keys(f->controllers, MSX_JOYSTICK_1, false);
}

void front_fini(Front *f)
{
    msx_machine_destroy(f->m);
    f->m = NULL;
    emu_input_destroy(f->controllers);
    f->controllers = NULL;
    emu_tape_file_close(&f->tape_file);
    core_free(f->input);
    f->input = NULL;
}

/* The joysticks as they are held, into the machine. */
static void apply_joysticks(Front *f)
{
    int c;
    for (c = 0; c < MSX_CONTROLLER_COUNT; c++) {
        controller_set(f, c, emu_input_held(f->controllers, c));
    }
}

/* Drive `drive`'s disk, or NULL without the interface. */
static Disk *drive_disk(Front *f, unsigned drive)
{
    return msx_machine_disk(f->m, drive);
}

static bool flush_disk(Front *f, unsigned drive, CoreError *err)
{
    return emu_disk_flush(&f->disks, drive, drive_disk(f, drive), err);
}

bool front_flush_disks(Front *f, CoreError *err)
{
    bool ok = true;
    unsigned i;
    for (i = 0; i < MSX_DISK_DRIVES; i++) {
        CoreError why;
        if (!flush_disk(f, i, &why) && ok) {
            *err = why;
            ok = false;
        }
    }
    return ok;
}

/* The disks' files forgotten, drive A's name too (the interface is gone). */
static void forget_disks(Front *f)
{
    emu_disk_files_close(&f->disks);
    f->disk_name[0] = '\0';
}

/* The old machine's disks moved into `m`: into its own drives, or into the NMS 1200 plugged in
 * again with its ROM. A disk `m` takes not (no MSX-BASIC, no such drive; from a drive built in
 * to a model with none) is written back and left out. */
static bool carry_disks(Front *f, MsxMachine *m, CoreError *err)
{
    unsigned i;
    if (f->m == NULL || f->m->disk == NULL) {
        return true;
    }
    if (m->model->basic && m->model->disk == NULL && msx_machine_disk_in_slot(f->m) &&
        msx_machine_plug_disk(m, f->m->disk->rom, MSX_DISK_ROM_SIZE, err) != CORE_STATUS_OK) {
        return false;
    }
    for (i = 0; i < MSX_DISK_DRIVES; i++) {
        Disk *disk = msx_machine_disk(f->m, i);
        if (!disk_present(disk) || (m->model->basic && msx_machine_insert_disk(m, i, disk))) {
            continue;
        }
        if (!flush_disk(f, i, err)) {
            return false;
        }
        emu_disk_set_file(&f->disks, i, NULL);
        if (i == 0) {
            f->disk_name[0] = '\0';
        }
    }
    return true;
}

/* ---- The clock ------------------------------------------------------------------- */

/* config/ride-msx/<model>.cmos. */
static bool clock_path(const MsxModel *model, CoreStrBuf *out, CoreError *err)
{
    if (app_dir(APP_DIR_CONFIG, "ride-msx", out, err) != CORE_STATUS_OK) {
        return false;
    }
    core_path_append(out, core_str_from_cstr(model->id));
    core_strbuf_append_cstr(out, ".cmos");
    return true;
}

/* The clock's memory from its file (none yet: as it was made) and its time the host's. */
static bool load_clock(MsxMachine *m, CoreError *err)
{
    CoreStrBuf path;
    char *data = NULL;
    size_t size = 0;
    CoreStatus status;
    bool ok;
    if (!m->model->clock) {
        return true;
    }
    core_strbuf_init(&path);
    ok = clock_path(m->model, &path, err);
    status = ok ? plat_file_read_all(core_strbuf_cstr(&path), &data, &size, err)
                : CORE_STATUS_NOT_FOUND;
    if (ok && status == CORE_STATUS_OK && size != RP5C01_MEMORY) {
        core_error_set(err, CORE_STATUS_PARSE_ERROR, "%s: %zu bytes, not %u",
                       core_strbuf_cstr(&path), size, RP5C01_MEMORY);
        ok = false;
    } else if (status == CORE_STATUS_OK) {
        rp5c01_set_memory(&m->rtc, (const uint8_t *)data);
    } else if (status != CORE_STATUS_NOT_FOUND) {
        ok = false;
    }
    msx_machine_set_clock(m, app_local_seconds(NULL));
    core_free(data);
    core_strbuf_fini(&path);
    return ok;
}

bool front_save_clock(Front *f, CoreError *err)
{
    uint8_t memory[RP5C01_MEMORY];
    CoreStrBuf path;
    bool ok;
    if (f->m == NULL || !f->m->model->clock) {
        return true;
    }
    rp5c01_memory(&f->m->rtc, memory);
    core_strbuf_init(&path);
    ok = clock_path(f->m->model, &path, err);
    if (ok) {
        CoreStr dir = core_path_parent(core_strbuf_view(&path));
        CoreStrBuf folder;
        core_strbuf_init(&folder);
        core_strbuf_append_str(&folder, dir);
        ok = plat_dir_create_all(core_strbuf_cstr(&folder), err) == CORE_STATUS_OK &&
             plat_file_write_atomic(core_strbuf_cstr(&path), memory, sizeof memory, err) ==
                 CORE_STATUS_OK;
        core_strbuf_fini(&folder);
    }
    core_strbuf_fini(&path);
    return ok;
}

/* ---- The machine, again ------------------------------------------------------------ */

bool front_make_machine(Front *f, const MsxModel *model, CoreError *err)
{
    MsxMachine *m = msx_machine_create(model);
    CoreStrBuf dir;
    bool ok;
    unsigned i;
    core_strbuf_init(&dir);
    ok = rom_dir(f, msx_model_user_roms(model), &dir, err);
    if (ok && msx_machine_load_roms(m, read_rom, (void *)core_strbuf_cstr(&dir), err) !=
                  CORE_STATUS_OK) {
        CoreError why = *err;
        core_error_set(err, why.code, "the %s's ROMs: %s%s", model->name, why.message,
                       f->o->rom_dir != NULL         ? ""
                       : msx_model_user_roms(model) ? " (put it there, any name, or give "
                                                      "--rom-dir)"
                                                    : " (put them in data/msx beside ride-msx, or "
                                                      "give --rom-dir)");
        ok = false;
    }
    core_strbuf_fini(&dir);
    if (!ok || !front_save_clock(f, err) || !load_clock(m, err) || !carry_disks(f, m, err)) {
        msx_machine_destroy(m);
        return false;
    }
    for (i = 0; f->m != NULL && i < MSX_CARTRIDGES; i++) {
        if (i == MSX_DISK_SLOT && msx_machine_disk_in_slot(m)) {
            continue;
        }
        if (msx_machine_cartridge(f->m, i) != NULL) {
            msx_machine_insert_cartridge(m, i, &f->m->cart[i]);
        }
    }
    if (f->m != NULL) {
        msx_machine_move_tape(m, f->m);
    }
    msx_machine_set_tape_traps(m, f->tape_traps);
    msx_machine_power_on(m);
    msx_machine_destroy(f->m);
    f->m = m;
    f->ready = msx_machine_now(m) + (EmuTime)model->boot_frames * msx_machine_frame_tstates(m);
    f->pictures = 0;
    memset(f->held, 0, sizeof f->held);
    apply_joysticks(f);
    return true;
}

/* Switched on again (a cartridge in or out): the BIOS starts afresh. */
static void power_on(Front *f)
{
    msx_machine_power_on(f->m);
    f->ready = msx_machine_now(f->m) +
               (EmuTime)f->m->model->boot_frames * msx_machine_frame_tstates(f->m);
    memset(f->held, 0, sizeof f->held);
    apply_joysticks(f);
}

void front_type_at_boot(Front *f, const char *text)
{
    MsxMachine *m = f->m;
    msx_machine_type(m, text, CORE_MAX(msx_machine_now(m), f->ready), NULL, NULL);
}

/* ---- Files -------------------------------------------------------------------------- */

typedef enum FileKind { FILE_CARTRIDGE, FILE_TAPE, FILE_DISK } FileKind;

static const struct {
    const char *pattern;
    FileKind    kind;
} FILES[] = {
    { "*.rom", FILE_CARTRIDGE }, { "*.mx1", FILE_CARTRIDGE }, { "*.mx2", FILE_CARTRIDGE },
    { "*.cas", FILE_TAPE },      { "*.tsx", FILE_TAPE },      { "*.tzx", FILE_TAPE },
    { "*.dsk", FILE_DISK },
};

/* The kind of a file by its name, or -1. */
static int file_kind(CoreStr name)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(FILES); i++) {
        if (core_path_match(core_str_from_cstr(FILES[i].pattern), core_path_filename(name),
                            true)) {
            return (int)FILES[i].kind;
        }
    }
    return -1;
}

bool front_openable(CoreStr name)
{
    return file_kind(name) >= 0;
}

static bool openable_cartridge(CoreStr name)
{
    return file_kind(name) == FILE_CARTRIDGE;
}

static bool openable_tape(CoreStr name)
{
    return file_kind(name) == FILE_TAPE;
}

static bool openable_disk(CoreStr name)
{
    return file_kind(name) == FILE_DISK;
}

/* A cartridge's ROM into `slot`: the machine switched on again. */
static bool cartridge_bytes(Front *f, unsigned slot, const char *base, const uint8_t *bytes,
                            size_t size, MsxMapper mapper, bool opll, CoreError *err)
{
    MsxCart cart;
    if (slot == MSX_DISK_SLOT && msx_machine_disk_in_slot(f->m)) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT,
                       "slot %u holds the disk interface", MSX_DISK_SLOT + 1u);
        return false;
    }
    if (msx_cart_open(&cart, bytes, size, mapper, err) != CORE_STATUS_OK) {
        return false;
    }
    cart.opll = opll;
    msx_machine_insert_cartridge(f->m, slot, &cart);
    power_on(f);
    if (slot == 0) {
        snprintf(f->name, sizeof f->name, "%s", base);
    }
    return true;
}

/* The machine run until the BIOS has started. */
static void run_to_boot(Front *f)
{
    while (msx_machine_now(f->m) < f->ready) {
        msx_machine_run(f->m, f->ready);
    }
}

/* A tape into the deck; with `auto_load`, its first program to run: a binary at once (once the
 * BIOS has started), else typed by front_poll. */
static bool tape_bytes(Front *f, const char *base, const uint8_t *bytes, size_t size,
                       bool auto_load, CoreError *err)
{
    MsxTapeFile kind;
    if (msx_machine_insert_tape(f->m, bytes, size, err) != CORE_STATUS_OK) {
        return false;
    }
    emu_tape_file_set(&f->tape_file, NULL, base, false);
    f->auto_load = false;
    f->after_load = NULL;
    if (!auto_load) {
        return true;
    }
    kind = msx_machine_tape_file(f->m, NULL);
    if (kind == MSX_TAPE_NONE) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT,
                       "%s: its first block is not a file's header", base);
        return false;
    }
    if (kind != MSX_TAPE_BINARY && !f->m->model->basic) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT,
                       "%s: a BASIC program needs MSX-BASIC, which C-BIOS has not "
                       "(--machine vg8020, with its ROM)", base);
        return false;
    }
    if (kind == MSX_TAPE_BINARY) {   /* started at once, as BLOAD"CAS:",R would */
        run_to_boot(f);
        if (msx_machine_start_tape_program(f->m)) {
            return true;
        }
    }
    f->auto_load = true;
    return true;
}

/* The file of `openable` (or its archive's entry), its name's last part in `base`. */
static bool read_file(const char *path, const char *entry, EmuOpenableFn openable,
                      const char *what, uint8_t **bytes, size_t *size, char *base,
                      size_t base_size, CoreError *err)
{
    CoreStrBuf name;
    bool archived = false, ok;
    core_strbuf_init(&name);
    ok = emu_read_file(path, entry, openable, bytes, size, &name, &archived, err);
    if (ok && !openable(core_strbuf_view(&name))) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT, "%s: not %s or a ZIP archive of one",
                       core_strbuf_cstr(&name), what);
        ok = false;
    }
    if (ok) {
        CoreStr file = core_path_filename(core_strbuf_view(&name));
        snprintf(base, base_size, "%.*s", (int)file.len, file.ptr);
    }
    core_strbuf_fini(&name);
    return ok;
}

bool front_open_cartridge(Front *f, unsigned slot, const char *path, const char *entry,
                          MsxMapper mapper, CoreError *err)
{
    uint8_t *bytes = NULL;
    size_t size = 0;
    char base[80];
    bool ok = read_file(path, entry, openable_cartridge, "a cartridge's ROM (.rom, .mx1, .mx2)",
                        &bytes, &size, base, sizeof base, err) &&
              cartridge_bytes(f, slot, base, bytes, size, mapper, false, err);
    core_free(bytes);
    return ok;
}

/* The tape's file: `path` (NULL: none), what is saved written back to it if a CAS file (not
 * an archive's); named `name` (NULL: as the path). */
static void set_tape_path(Front *f, const char *path, const char *name)
{
    size_t size;
    bool cas = path != NULL && msx_machine_tape_cas(f->m, &size) != NULL &&
               core_path_match(core_str_from_cstr("*.cas"),
                               core_path_filename(core_str_from_cstr(path)), true);
    emu_tape_file_set(&f->tape_file, path, name, cas);
}

bool front_flush_tape(Front *f, CoreError *err)
{
    size_t size;
    const uint8_t *cas = msx_machine_tape_cas(f->m, &size);
    return emu_tape_file_flush(&f->tape_file, cas, size,
                               f->tape_file.path != NULL && msx_machine_tape_saved(f->m), err);
}

bool front_open_tape(Front *f, const char *path, const char *entry, bool auto_load,
                     CoreError *err)
{
    uint8_t *bytes = NULL;
    size_t size = 0;
    char base[80];
    bool ok = front_flush_tape(f, err) &&
              read_file(path, entry, openable_tape, "a tape (.cas, .tsx, .tzx)", &bytes, &size,
                        base, sizeof base, err);
    if (ok) {
        emu_tape_file_close(&f->tape_file);
        ok = tape_bytes(f, base, bytes, size, auto_load, err);
        set_tape_path(f, ok && entry == NULL ? path : NULL, f->tape_file.name);
    }
    core_free(bytes);
    return ok;
}

bool front_save_tape(Front *f, const char *path, CoreError *err)
{
    size_t size;
    const uint8_t *cas = msx_machine_tape_cas(f->m, &size);
    if (cas == NULL) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT,
                       "only a CAS tape or a blank one is saved (this one is a TSX or TZX)");
        return false;
    }
    if (!emu_tape_file_save_as(&f->tape_file, path, cas, size, err)) {
        return false;
    }
    msx_machine_tape_saved(f->m);                   /* written: nothing left to write back */
    return true;
}

bool front_new_tape(Front *f, const char *path, CoreError *err)
{
    if (!front_flush_tape(f, err) || !emu_tape_file_save_as(&f->tape_file, path, NULL, 0, err) ||
        msx_machine_insert_tape(f->m, NULL, 0, err) != CORE_STATUS_OK) {
        return false;
    }
    f->auto_load = false;
    f->after_load = NULL;
    return true;
}

bool front_plug_disk(Front *f, bool plugged, CoreError *err)
{
    CoreStrBuf dir;
    char *rom = NULL;
    size_t size = 0;
    bool ok;
    if (f->m->model->disk != NULL) {
        if (!plugged) {
            core_error_set(err, CORE_STATUS_INVALID_ARGUMENT, "the %s's drive is built in",
                           f->m->model->name);
        }
        return plugged;
    }
    if (!plugged) {
        if (f->m->disk == NULL) {
            return true;
        }
        if (!front_flush_disks(f, err)) {
            return false;
        }
        msx_machine_unplug_disk(f->m);
        forget_disks(f);
        power_on(f);
        return true;
    }
    if (f->m->disk != NULL) {
        return true;
    }
    if (!f->m->model->basic) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT,
                       "the disk needs MSX-BASIC, which C-BIOS has not (--machine vg8020 or "
                       "nms8245, with their ROMs)");
        return false;
    }
    core_strbuf_init(&dir);
    ok = rom_dir(f, true, &dir, err) &&
         read_rom((void *)core_strbuf_cstr(&dir), &msx_disk_rom, &rom, &size, err) ==
             CORE_STATUS_OK &&
         msx_rom_check(&msx_disk_rom, "Philips NMS 1200", (const uint8_t *)rom, size, err) &&
         msx_machine_plug_disk(f->m, (const uint8_t *)rom, size, err) == CORE_STATUS_OK;
    if (!ok && f->o->rom_dir == NULL) {
        CoreError why = *err;
        core_error_set(err, why.code, "the disk interface's ROM: %s (put it there, any name, "
                       "or give --rom-dir)", why.message);
    }
    core_free(rom);
    core_strbuf_fini(&dir);
    if (ok) {
        power_on(f);
    }
    return ok;
}

/* A disk image's bytes into drive `drive`; `path` its file (NULL: from an archive, not
 * written back). */
static bool disk_bytes(Front *f, unsigned drive, const char *base, const uint8_t *bytes,
                       size_t size, const char *path, CoreError *err)
{
    Disk disk;
    drive %= MSX_DISK_DRIVES;
    if (msx_disk_open(&disk, bytes, size, err) != CORE_STATUS_OK) {
        return false;
    }
    if (!front_plug_disk(f, true, err) || !flush_disk(f, drive, err)) {
        disk_free(&disk);
        return false;
    }
    if (drive >= msx_machine_drives(f->m)) {
        disk_free(&disk);
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT, "the %s has one drive",
                       f->m->model->name);
        return false;
    }
    msx_machine_insert_disk(f->m, drive, &disk);
    emu_disk_set_file(&f->disks, drive, path);
    if (drive == 0) {
        snprintf(f->disk_name, sizeof f->disk_name, "%s", base);
    }
    return true;
}

bool front_insert_disk(Front *f, unsigned drive, const char *path, const char *entry,
                       CoreError *err)
{
    uint8_t *bytes = NULL;
    size_t size = 0;
    char base[80];
    CoreStrBuf name;
    bool archived = false, ok;
    core_strbuf_init(&name);
    ok = emu_read_file(path, entry, openable_disk, &bytes, &size, &name, &archived, err);
    if (ok) {
        CoreStr file = core_path_filename(core_strbuf_view(&name));
        snprintf(base, sizeof base, "%.*s", (int)file.len, file.ptr);
        ok = disk_bytes(f, drive, base, bytes, size, archived ? NULL : path, err);
    }
    core_free(bytes);
    core_strbuf_fini(&name);
    return ok;
}

bool front_eject_disk(Front *f, unsigned drive, CoreError *err)
{
    drive %= MSX_DISK_DRIVES;
    if (!flush_disk(f, drive, err)) {
        return false;
    }
    msx_machine_eject_disk(f->m, drive);
    emu_disk_set_file(&f->disks, drive, NULL);
    if (drive == 0) {
        f->disk_name[0] = '\0';
    }
    return true;
}

bool front_save_disk(Front *f, unsigned drive, const char *path, CoreError *err)
{
    drive %= MSX_DISK_DRIVES;
    return emu_disk_save_as(&f->disks, drive, drive_disk(f, drive), path, err);
}

bool front_open(Front *f, const char *path, const char *entry, MsxMapper mapper,
                bool auto_load, CoreError *err)
{
    uint8_t *bytes = NULL;
    size_t size = 0;
    char base[80];
    CoreStrBuf name;
    bool archived = false, ok;
    core_strbuf_init(&name);
    ok = emu_read_file(path, entry, front_openable, &bytes, &size, &name, &archived, err);
    if (ok && !front_openable(core_strbuf_view(&name))) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT,
                       "%s: not a cartridge's ROM (.rom, .mx1, .mx2), a tape (.cas, .tsx, "
                       ".tzx), a disk (.dsk) or a ZIP archive of one", core_strbuf_cstr(&name));
        ok = false;
    }
    if (ok) {
        CoreStr file = core_path_filename(core_strbuf_view(&name));
        snprintf(base, sizeof base, "%.*s", (int)file.len, file.ptr);
        switch ((FileKind)file_kind(file)) {
        case FILE_TAPE:
            ok = tape_bytes(f, base, bytes, size, auto_load, err);
            break;
        case FILE_DISK:
            ok = disk_bytes(f, 0, base, bytes, size, archived ? NULL : path, err);
            break;
        default:
            ok = cartridge_bytes(f, 0, base, bytes, size, mapper, false, err);
            break;
        }
    }
    core_strbuf_fini(&name);
    core_free(bytes);
    return ok;
}

bool front_eject_tape(Front *f, CoreError *err)
{
    if (!front_flush_tape(f, err)) {
        return false;
    }
    emu_tape_file_close(&f->tape_file);
    msx_machine_eject_tape(f->m);
    f->auto_load = false;
    f->after_load = NULL;
    return true;
}

/* What loads a file of each kind with MSX-BASIC, and what runs it once loaded. */
static const struct {
    MsxTapeFile kind;
    const char *load, *after;
} LOADERS[] = {
    { MSX_TAPE_BASIC, "CLOAD\r", "RUN\r" },
    { MSX_TAPE_ASCII, "RUN\"CAS:\"\r", NULL },
    { MSX_TAPE_BINARY, "BLOAD\"CAS:\",R\r", NULL },
};

void front_poll(Front *f)
{
    MsxMachine *m = f->m;
    if (f->auto_load && msx_machine_now(m) >= f->ready) {
        MsxTapeFile kind = msx_machine_tape_file(m, NULL);
        size_t i;
        f->auto_load = false;
        for (i = 0; i < CORE_ARRAY_COUNT(LOADERS) && m->model->basic; i++) {
            if (LOADERS[i].kind == kind) {
                msx_machine_type(m, LOADERS[i].load, msx_machine_now(m), NULL, NULL);
                f->after_load = LOADERS[i].after;
                f->loaded = false;
            }
        }
    }
    if (f->after_load != NULL) {
        f->loaded = f->loaded || msx_machine_loading(m);
        if (f->loaded && !msx_machine_loading(m) && !msx_machine_typing(m)) {
            msx_machine_type(m, f->after_load, msx_machine_now(m), NULL, NULL);
            f->after_load = NULL;
        }
    }
}

bool front_msx_music(Front *f, bool in, CoreError *err)
{
    CoreStrBuf dir;
    char *rom = NULL;
    size_t size = 0;
    bool ok;
    if (in == front_has_msx_music(f)) {
        return true;
    }
    if (!in) {
        front_eject(f, MSX_MUSIC_SLOT);
        return true;
    }
    core_strbuf_init(&dir);
    ok = rom_dir(f, false, &dir, err) &&
         read_rom((void *)core_strbuf_cstr(&dir), &msx_music_rom, &rom, &size, err) ==
             CORE_STATUS_OK &&
         msx_rom_check(&msx_music_rom, "MSX-MUSIC", (const uint8_t *)rom, size, err) &&
         cartridge_bytes(f, MSX_MUSIC_SLOT, "", (const uint8_t *)rom, size, MSX_MAPPER_PLAIN,
                         true, err);
    if (!ok && f->o->rom_dir == NULL) {
        CoreError why = *err;
        core_error_set(err, why.code, "MSX-MUSIC: %s", why.message);
    }
    core_free(rom);
    core_strbuf_fini(&dir);
    return ok;
}

void front_eject(Front *f, unsigned slot)
{
    msx_machine_eject_cartridge(f->m, slot);
    if (slot == 0) {
        f->name[0] = '\0';
    }
    power_on(f);
}

bool front_set_mapper(Front *f, unsigned slot, MsxMapper mapper, CoreError *err)
{
    const MsxCart *old = msx_machine_cartridge(f->m, slot);
    MsxCart cart;
    if (old == NULL) {
        return true;
    }
    if (msx_cart_open(&cart, old->rom, old->size, mapper, err) != CORE_STATUS_OK) {
        return false;
    }
    msx_machine_insert_cartridge(f->m, slot, &cart);
    power_on(f);
    return true;
}

/* Mapper names as the title shows them. */
static const char *const MAPPER_LABELS[MSX_MAPPER_COUNT] = { "plain", "ASCII8", "ASCII16",
                                                             "Konami" };

void front_describe(const Front *f, CoreStrBuf *out)
{
    const MsxCart *cart = msx_machine_cartridge(f->m, 0);
    if (cart != NULL) {
        core_strbuf_append_fmt(out, "%s (%s%s)", f->name, MAPPER_LABELS[cart->mapper],
                               cart->guessed ? ", guessed" : "");
    } else if (f->tape_file.name[0] == '\0') {
        core_strbuf_append_cstr(out, f->m->model->name);
    }
    if (f->tape_file.name[0] != '\0') {
        core_strbuf_append_fmt(out, "%s%s", cart != NULL ? ", " : "", f->tape_file.name);
    }
    if (f->disk_name[0] != '\0') {
        core_strbuf_append_fmt(out, "%s%s",
                               cart != NULL || f->tape_file.name[0] != '\0' ? ", " : "",
                               f->disk_name);
    }
}

/* ---- Headless ----------------------------------------------------------------- */

/* The screen's text, its blank rows at the end and spaces at the ends of
 * rows left out. */
static void print_screen(const MsxMachine *m)
{
    unsigned rows = msx_text_rows(m), last = 0, r;
    char line[MSX_TEXT_MAX_COLUMNS + 1];
    for (r = 0; r < rows; r++) {
        msx_text_row(m, r, line);
        if (strspn(line, " ") != strlen(line)) {
            last = r + 1;
        }
    }
    for (r = 0; r < last; r++) {
        size_t n;
        msx_text_row(m, r, line);
        for (n = strlen(line); n > 0 && line[n - 1] == ' '; n--) {
        }
        line[n] = '\0';
        puts(line);
    }
}

bool front_save_picture(const Front *f, const char *path, CoreError *err)
{
    unsigned height = tms_picture_rows(&f->m->vdp), width = tms_picture_width(&f->m->vdp);
    unsigned scale = height > msx_machine_picture_height(f->m) ? 1u   /* interlaced */
                                                               : width / TMS_PICTURE_WIDTH;
    unsigned y, k;                                        /* else the V9938's lines twice */
    uint32_t *pixels = (uint32_t *)core_alloc(sizeof(uint32_t) * width * height * scale);
    bool ok;
    front_render(f, pixels, (int)(width * scale));
    for (y = 0; y < height; y++) {
        for (k = 1; k < scale; k++) {
            memcpy(pixels + (size_t)(y * scale + k) * width, pixels + (size_t)y * scale * width,
                   sizeof(uint32_t) * width);
        }
    }
    ok = emu_write_png(path, pixels, (int)width, (int)width, (int)(height * scale));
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
    MsxMachine *m = f->m;
    double seconds = c->screenshot != NULL ? c->screenshot_at : f->o->seconds;
    EmuTime end = msx_machine_now(m) + (EmuTime)(seconds * (double)MSX_CPU_HZ);
    uint64_t start = plat_time_ns();
    while (msx_machine_now(m) < end) {
        msx_machine_run_frame(m);
        front_poll(f);
        if ((double)(plat_time_ns() - start) / 1e9 > c->timeout) {
            fprintf(stderr, "ride-msx: time limit reached\n");
            return EMU_EXIT_LIMIT;
        }
    }
    print_screen(m);
    fflush(stdout);
    if (c->screenshot != NULL && !front_save_picture(f, c->screenshot, &err)) {
        fprintf(stderr, "ride-msx: %s\n", err.message);
        return EMU_EXIT_FAILED;
    }
    return 0;
}

/* ---- The keyboard ------------------------------------------------------------------ */

typedef struct HostKey {
    PlatScancode scancode;
    MsxKey       key;
} HostKey;

#define K(host, msx) { PLAT_SCANCODE_##host, MSX_KEY_##msx }

static const HostKey HOST_KEYS[] = {
    K(A, A), K(B, B), K(C, C), K(D, D), K(E, E), K(F, F), K(G, G), K(H, H), K(I, I),
    K(J, J), K(K, K), K(L, L), K(M, M), K(N, N), K(O, O), K(P, P), K(Q, Q), K(R, R),
    K(S, S), K(T, T), K(U, U), K(V, V), K(W, W), K(X, X), K(Y, Y), K(Z, Z),
    K(1, 1), K(2, 2), K(3, 3), K(4, 4), K(5, 5), K(6, 6), K(7, 7), K(8, 8), K(9, 9),
    K(0, 0), K(MINUS, MINUS), K(EQUALS, EQUALS), K(LEFTBRACKET, LEFT_BRACKET),
    K(RIGHTBRACKET, RIGHT_BRACKET), K(BACKSLASH, BACKSLASH), K(NONUSHASH, BACKSLASH),
    K(SEMICOLON, SEMICOLON), K(APOSTROPHE, QUOTE), K(GRAVE, BACKQUOTE), K(COMMA, COMMA),
    K(PERIOD, DOT), K(SLASH, SLASH), K(NONUSBACKSLASH, DEAD),
    K(RETURN, RETURN), K(KP_ENTER, RETURN), K(SPACE, SPACE), K(LSHIFT, SHIFT),
    K(RSHIFT, SHIFT), K(LCTRL, CTRL), K(LALT, GRAPH), K(RALT, CODE), K(CAPSLOCK, CAPS),
    K(F1, F1), K(F2, F2), K(F3, F3), K(F4, F4), K(F5, F5), K(ESCAPE, ESC), K(TAB, TAB),
    K(BACKSPACE, BS), K(DELETE, DEL), K(INSERT, INS), K(HOME, HOME), K(END, SELECT),
    K(F6, STOP), K(PAUSE, STOP), K(UP, UP), K(DOWN, DOWN), K(LEFT, LEFT), K(RIGHT, RIGHT),
    K(KP_0, NUM_0), K(KP_1, NUM_1), K(KP_2, NUM_2), K(KP_3, NUM_3), K(KP_4, NUM_4),
    K(KP_5, NUM_5), K(KP_6, NUM_6), K(KP_7, NUM_7), K(KP_8, NUM_8), K(KP_9, NUM_9),
    K(KP_PERIOD, NUM_DOT), K(KP_PLUS, NUM_PLUS), K(KP_MINUS, NUM_MINUS),
    K(KP_MULTIPLY, NUM_MULTIPLY), K(KP_DIVIDE, NUM_DIVIDE),
};

#undef K

#define MSX_JOYSTICK_BUTTONS(gamepad, up, down, left, right, a, b)                            \
    {                                                                                          \
        { "up", "Up", { up, EMU_PAD(gamepad, DPAD_UP), EMU_PAD(gamepad, LEFT_UP) } },          \
        { "down", "Down", { down, EMU_PAD(gamepad, DPAD_DOWN), EMU_PAD(gamepad, LEFT_DOWN) } }, \
        { "left", "Left", { left, EMU_PAD(gamepad, DPAD_LEFT), EMU_PAD(gamepad, LEFT_LEFT) } }, \
        { "right", "Right",                                                                    \
          { right, EMU_PAD(gamepad, DPAD_RIGHT), EMU_PAD(gamepad, LEFT_RIGHT) } },             \
        { "a", "Button A", { a, EMU_PAD(gamepad, SOUTH), EMU_NONE } },                         \
        { "b", "Button B", { b, EMU_PAD(gamepad, EAST), EMU_NONE } },                          \
    }

/* Their bits are MSX_JOY_UP... MSX_JOY_B, in order. */
static const EmuInputButton JOYSTICK_1[] =
    MSX_JOYSTICK_BUTTONS(0, EMU_KEY(UP), EMU_KEY(DOWN), EMU_KEY(LEFT), EMU_KEY(RIGHT),
                         EMU_KEY(LALT), EMU_KEY(RALT));
static const EmuInputButton JOYSTICK_2[] =
    MSX_JOYSTICK_BUTTONS(1, EMU_NONE, EMU_NONE, EMU_NONE, EMU_NONE, EMU_NONE, EMU_NONE);

const EmuController MSX_CONTROLLERS[MSX_CONTROLLER_COUNT] = {
    { "joystick1", "Joystick 1", JOYSTICK_1, (int)CORE_ARRAY_COUNT(JOYSTICK_1) },
    { "joystick2", "Joystick 2", JOYSTICK_2, (int)CORE_ARRAY_COUNT(JOYSTICK_2) },
};

/* What a joystick holds (EmuInputSetFn), into its port. */
static void controller_set(void *user, int controller, uint32_t held)
{
    Front *f = (Front *)user;
    if (f->m != NULL) {
        msx_machine_set_joystick(f->m, (unsigned)controller, (uint8_t)held);
    }
}

void front_set_joystick(Front *f, bool on)
{
    f->joystick = on;
    emu_input_enable_keys(f->controllers, MSX_JOYSTICK_1, on);
}

void front_key(Front *f, unsigned scancode, bool down)
{
    size_t i;
    if (emu_input_key(f->controllers, scancode, down)) {
        return;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(HOST_KEYS); i++) {
        if ((unsigned)HOST_KEYS[i].scancode == scancode) {
            MsxKey key = HOST_KEYS[i].key;
            if (down) {
                f->held[key]++;
            } else if (f->held[key] > 0) {
                f->held[key]--;
            }
            msx_machine_set_key(f->m, key, f->held[key] > 0);
        }
    }
}

/* ---- The picture ---------------------------------------------------------------------- */

bool front_picture_due(Front *f)
{
    uint64_t pictures = msx_machine_pictures(f->m);
    bool due = pictures != f->pictures;
    f->pictures = pictures;
    return due;
}

void front_render(const Front *f, uint32_t *pixels, int stride)
{
    tms_picture_rgb(&f->m->vdp, pixels, stride);
}

/* ---- Debugging ------------------------------------------------------------------- */

/* The first cartridge's code runs at the PC (EmuEntryCheck). */
static bool in_cartridge(void *user)
{
    const MsxMachine *m = (const MsxMachine *)user;
    return msx_machine_sees_cartridge(m, 0, m->z.r.pc.w);
}

/* A cartridge's program is taken at its INIT, run from its slot: the BIOS has started, and its
 * code at the program's addresses (C-BIOS's logo at 8000h) is behind. */
bool debug_start(Front *f)
{
    const char *module = f->name[0] != '\0' ? f->name : "BASIC";
    const MsxCart *cart = msx_machine_cartridge(f->m, 0);
    long entry = f->o->entry;
    EmuEntryCheck check = NULL;
    if (entry < 0 && cart != NULL && msx_cart_init(cart) != 0) {
        entry = msx_cart_init(cart);
        check = in_cartridge;
    }
    f->debug = msx_debug_create(f->m);
    f->server = emu_debug_start(msx_debug_target(f->debug), &f->o->common, "ride-msx", entry,
                                check, f->m, module, MSX_SPACE_MEMORY);
    return f->server != NULL;
}

void debug_end(Front *f)
{
    rdp_server_destroy(f->server);
    f->server = NULL;
    msx_debug_destroy(f->debug);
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
    return msx_machine_now(((Front *)user)->m);
}

static EmuTime machine_picture_at(void *user)
{
    return msx_machine_picture_at(((Front *)user)->m);
}

static bool machine_draw(void *user, RdpScreenWriter *screen, bool now)
{
    Front *f = (Front *)user;
    unsigned height = tms_picture_rows(&f->m->vdp), width = tms_picture_width(&f->m->vdp);
    RdpScreenFrame frame;
    uint32_t *pixels;
    if (!front_picture_due(f) && !now) {
        return false;
    }
    memset(&frame, 0, sizeof(frame));
    pixels = rdp_screen_back(screen, width, height);
    if (pixels != NULL) {
        front_render(f, pixels, (int)rdp_screen_stride(screen));
        frame.width = width;
        frame.height = height;
        frame.aspect_w = TMS_PICTURE_WIDTH;        /* the V9938's half pixels as wide */
        frame.aspect_h = msx_machine_picture_height(f->m);   /* interlaced: rows twice it */
    }
    rdp_screen_publish(screen, &frame);
    return true;
}

bool run_integrated(Front *f)
{
    EmuScreen *screen = emu_screen_open(f->o->common.screen, "ride-msx");
    EmuScreenMachine machine;
    EmuPace pace;
    if (screen == NULL) {
        return false;
    }
    machine.user = f;
    machine.now = machine_now;
    machine.draw = machine_draw;
    machine.picture_at = machine_picture_at;   /* its pictures end at the VDP's frame */
    machine.input = f->controllers;
    rdp_server_set_input(f->server, front_input, f);
    emu_pace_init(&pace, MSX_CPU_HZ, msx_machine_frame_tstates(f->m), msx_machine_now(f->m));
    emu_screen_run(screen, f->server, &pace, &machine, f->o->common.unlimited);
    emu_screen_close(screen);
    return true;
}
