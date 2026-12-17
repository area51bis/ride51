/*
 * apps/ride-zx/app/run.c - The machine's files, the headless run and debugging.
 */
#include "ride_zx.h"

#include "app/dirs.h"
#include "core/alloc.h"
#include "core/path.h"
#include "emu/zx/zx_disk_image.h"
#include "emu/zx/zx_snapshot.h"
#include "emu/zx/zx_text.h"
#include "plat/fs.h"
#include "plat/keys.h"
#include "plat/time.h"

#include <stdio.h>
#include <string.h>

/* Frames allowed to reach --entry when debugging (a minute). */

/* ---- ROMs ---------------------------------------------------------------------- */

/* A ROM file from the ROMs' directory (zx_machine_load_roms's reader). */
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

/* The ROMs of the model (front_rom_set) from --rom-dir, or the program's data/zx (the
 * user's, as the ZX81's, from config/ride-zx/roms: D-146). */
static bool load_roms(const Front *f, ZxMachine *m, CoreError *err)
{
    const ZxModel *model = m->model;
    const ZxRomSet *set = front_rom_set(f, model);
    CoreStrBuf dir;
    bool ok = true;
    core_strbuf_init(&dir);
    if (f->o->rom_dir != NULL) {
        core_strbuf_append_cstr(&dir, f->o->rom_dir);
    } else if (app_dir(set->users ? APP_DIR_CONFIG : APP_DIR_DATA, "ride-zx", &dir, err) ==
               CORE_STATUS_OK) {
        core_path_append(&dir, set->users ? CORE_STR_LIT("roms") : CORE_STR_LIT("zx"));
    } else {
        ok = false;
    }
    if (ok && zx_machine_load_roms(m, set, read_rom, (void *)core_strbuf_cstr(&dir), err) !=
                  CORE_STATUS_OK) {
        CoreError why = *err;
        core_error_set(err, why.code, "the %s's ROMs: %s%s", model->name, why.message,
                       f->o->rom_dir != NULL ? ""
                       : set->users ? " (put it in config/ride-zx/roms beside ride-zx, or give "
                                      "--rom-dir)"
                                    : " (put it in data/zx beside ride-zx, or give --rom-dir)");
        ok = false;
    }
    core_strbuf_fini(&dir);
    return ok;
}

/* ---- The serial device ------------------------------------------------------- */

static bool serial_wanted(const Front *f)
{
    return f->o->serial_out != NULL || f->o->serial_in != NULL;
}

static void serial_received(void *user, uint8_t byte)
{
    Front *f = (Front *)user;
    CoreError err;
    if (f->serial_out == NULL || f->serial_failed) {
        return;
    }
    if (plat_file_write(f->serial_out, &byte, 1, &err) != CORE_STATUS_OK) {
        fprintf(stderr, "ride-zx: %s: %s\n", f->o->serial_out, err.message);
        f->serial_failed = true;
    }
}

bool front_open_serial(Front *f, CoreError *err)
{
    char *data = NULL;
    if (f->o->serial_in != NULL) {
        if (plat_file_read_all(f->o->serial_in, &data, &f->serial_in_size, err) !=
            CORE_STATUS_OK) {
            return false;
        }
        f->serial_in = (uint8_t *)data;
        f->serial_left = f->serial_in_size;
    }
    return f->o->serial_out == NULL ||
           plat_file_open(f->o->serial_out, PLAT_FILE_WRITE | PLAT_FILE_CREATE |
                                                PLAT_FILE_TRUNCATE, &f->serial_out, err) ==
               CORE_STATUS_OK;
}

void front_close_serial(Front *f)
{
    if (f->serial_out != NULL) {
        plat_file_close(f->serial_out);
        f->serial_out = NULL;
    }
    core_free(f->serial_in);
    f->serial_in = NULL;
    f->serial_in_size = f->serial_left = 0;
}

/* The device on machine `m` (a model with the socket), with the bytes no
 * machine has sent yet. */
static void serial_attach(Front *f, ZxMachine *m)
{
    if (!serial_wanted(f) || !(m->model->devices & ZX_DEVICE_SERIAL)) {
        return;
    }
    zx_machine_attach_serial(m, true, f->o->serial_baud, serial_received, f);
    zx_serial_send(&m->serial, zx_machine_now(m),
                   f->serial_in + (f->serial_in_size - f->serial_left), f->serial_left);
}

/* ---- The machine -------------------------------------------------------------- */

static bool flush_disk(Front *f, unsigned drive, CoreError *err);
static CoreStatus insert_tape(ZxMachine *m, const uint8_t *data, size_t size,
                              const ZxBasic81 *basic, const char *name, CoreError *err);

/* The disk systems: a model's drives are the Beta 128's or the +3's. */
#define DISK_SYSTEMS (ZX_DEVICE_BETA | ZX_DEVICE_FDC765)

/* The disks of the machine there is go to `m` (a model with the same
 * drives), or are written back and taken out. */
static bool carry_disks(Front *f, ZxMachine *m, CoreError *err)
{
    unsigned i;
    if (zx_machine_drive_count(f->m) == 0) {
        return true;
    }
    if ((m->model->devices & DISK_SYSTEMS) == (f->m->model->devices & DISK_SYSTEMS)) {
        for (i = 0; i < zx_machine_drive_count(m); i++) {
            zx_machine_insert_disk(m, i, zx_machine_disk(f->m, i));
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

const char *const ZX_SETTING_IDS[ZX_SETTING_COUNT] = {
    "machine", "roms", "late-timings", "issue2", "kempston", "fast-load", "ay-stereo", "drive",
};

static const char *model_id(int i)
{
    const ZxModel *model = zx_model_at((unsigned)i);
    return model != NULL ? model->id : NULL;
}

/* default (each model's first), then the ROMs */
static const char *roms_id(int i)
{
    return i == 0 ? "default" : i <= ZX_ROMS_COUNT ? zx_roms_id((ZxRoms)(i - 1)) : NULL;
}

static const EmuValues ZX_VALUES[2] = { { "models", model_id }, { "roms", roms_id } };

bool front_load_ui(EmuUi *ui, CoreError *error)
{
    return emu_ui_load(ui, "ride-zx", ZX_VALUES, 2, error) &&
           emu_ui_require(ui, ZX_SETTING_IDS, ZX_SETTING_COUNT, error);
}

int front_setting(const Options *o, int which)
{
    return emu_ui_value(&o->ui, ZX_SETTING_IDS[which]);
}

const char *front_setting_id(const Options *o, int which)
{
    return emu_ui_value_id(&o->ui, ZX_SETTING_IDS[which]);
}

const ZxModel *front_apply_settings(Front *f, CoreError *err)
{
    const Options *o = f->o;
    const ZxModel *model = zx_model_find(front_setting_id(o, ZX_SET_MACHINE));
    f->issue2 = front_setting(o, ZX_SET_ISSUE2) != 0;
    f->late = front_setting(o, ZX_SET_LATE) != 0;
    f->tape_traps = front_setting(o, ZX_SET_FAST_LOAD) != 0;
    f->kempston = front_setting(o, ZX_SET_KEMPSTON) != 0;
    if (!ay_stereo_of(front_setting_id(o, ZX_SET_STEREO), &f->stereo)) {
        f->stereo = AY_MONO;
    }
    if (!zx_roms_of(front_setting_id(o, ZX_SET_ROMS), &f->roms)) {
        f->roms = ZX_ROMS_COUNT;   /* default */
    } else if (zx_model_rom_set(model, f->roms) == NULL) {
        core_error_set(err, CORE_STATUS_UNSUPPORTED, "the %s runs no %s ROMs", model->name,
                       zx_roms_name(f->roms));
        return NULL;
    }
    return model;
}

void front_init(Front *f, const Options *o)
{
    memset(f, 0, sizeof *f);
    f->o = o;
    f->disks.format_of = zx_disk_format_of;
    f->disks.formats = "(.trd, .scl, .fdi, .udi, .td0, .dsk)";
    f->controllers = emu_input_create("ride-zx", ZX_CONTROLLERS, ZX_CONTROLLER_COUNT,
                                      controller_set, f);
    emu_input_enable(f->controllers, ZX_KEMPSTON, false);
}

void front_fini(Front *f)
{
    zx_machine_destroy(f->m);
    f->m = NULL;
    emu_input_destroy(f->controllers);
    f->controllers = NULL;
    front_close_serial(f);
    core_free(f->tape);
    f->tape = NULL;
    core_free(f->input);
    f->input = NULL;
    front_close_disks(f);
}

bool front_make_machine(Front *f, const ZxModel *model, CoreError *err)
{
    ZxMachine *m = zx_machine_create(model);
    if (!load_roms(f, m, err)) {
        zx_machine_destroy(m);
        return false;
    }
    if (f->m != NULL && !carry_disks(f, m, err)) {
        zx_machine_destroy(m);
        return false;
    }
    if (f->m != NULL && f->m->serial.attached) {
        f->serial_left = zx_serial_pending(&f->m->serial);
    }
    zx_machine_destroy(f->m);
    f->m = m;
    f->picture_frames = 0;   /* its picture, and no key held */
    f->picture_dirty = true;
    memset(f->held, 0, sizeof(f->held));
    memset(f->joystick, 0, sizeof(f->joystick));
    zx_machine_set_tape_traps(m, f->tape_traps);
    zx_machine_set_detect_loaders(m, !f->no_detect_loaders);
    zx_machine_set_late_timings(m, f->late);
    m->kempston = f->kempston;
    m->ula.issue2 = f->issue2;
    zx_machine_set_ay_stereo(m, f->stereo);
    zx_machine_power_on(m);
    front_set_kempston(f, f->kempston);   /* the joysticks as they are held */
    serial_attach(f, m);
    if (f->tape != NULL && insert_tape(m, f->tape, f->tape_size, f->tape_basic, f->tape_name,
                                       err) != CORE_STATUS_OK) {
        front_eject(f);       /* it was read once already: it does not happen */
    }
    return true;
}

const ZxRomSet *front_rom_set(const Front *f, const ZxModel *model)
{
    const ZxRomSet *set = zx_model_rom_set(model, f->roms);
    return set != NULL ? set : &model->rom_sets[0];
}

bool front_set_roms(Front *f, ZxRoms roms, CoreError *err)
{
    ZxRoms before = f->roms;
    if (roms != ZX_ROMS_COUNT && zx_model_rom_set(f->m->model, roms) == NULL) {
        core_error_set(err, CORE_STATUS_UNSUPPORTED, "the %s runs no %s ROMs", f->m->model->name,
                       zx_roms_name(roms));
        return false;
    }
    f->roms = roms;
    if (!front_make_machine(f, f->m->model, err)) {
        f->roms = before;
        return false;
    }
    return true;
}

void front_set_issue2(Front *f, bool on)
{
    f->issue2 = on;
    f->m->ula.issue2 = on;
}

void front_set_late(Front *f, bool on)
{
    f->late = on;
    zx_machine_set_late_timings(f->m, on);
}

void front_set_tape_traps(Front *f, bool on)
{
    f->tape_traps = on;
    zx_machine_set_tape_traps(f->m, on);
}

void front_set_detect_loaders(Front *f, bool on)
{
    f->no_detect_loaders = !on;
    zx_machine_set_detect_loaders(f->m, on);
}

void front_set_kempston(Front *f, bool on)
{
    int c;
    f->kempston = on;
    f->m->kempston = on;
    f->m->kempston_bits = 0;
    emu_input_enable(f->controllers, ZX_KEMPSTON, on);
    for (c = 0; c < ZX_CONTROLLER_COUNT; c++) {
        controller_set(f, c, emu_input_held(f->controllers, c));
    }
}

void front_set_stereo(Front *f, AyStereo stereo)
{
    f->stereo = stereo;
    zx_machine_set_ay_stereo(f->m, stereo);
}

void front_eject(Front *f)
{
    zx_machine_eject_tape(f->m);
    core_free(f->tape);
    f->tape = NULL;
    f->tape_size = 0;
}

/* ---- Files ---------------------------------------------------------------- */

/* What a file is, by its name. */
typedef enum FileKind { FILE_UNKNOWN, FILE_SNAPSHOT, FILE_TAPE, FILE_DISK } FileKind;

/* A tape, or a ZX81's or ZX80's program (D-146): its BASIC's, put in a
 * machine of it (`model` when the machine runs another). */
typedef struct TapeKind {
    const char      *pattern;
    const ZxBasic81 *basic;       /* NULL: a tape */
    const ZxModel   *model;
} TapeKind;

static const TapeKind TAPE_KINDS[] = {
    { "*.tap", NULL, NULL },
    { "*.tzx", NULL, NULL },
    { "*.p", &zx_basic81, &zx_model_zx81 },
    { "*.81", &zx_basic81, &zx_model_zx81 },
    { "*.o", &zx_basic80, &zx_model_zx80 },
    { "*.80", &zx_basic80, &zx_model_zx80 },
};

/* A snapshot (its format), a tape or a program (its kind) or a disk (its format). */
static FileKind kind_of(CoreStr name, ZxSnapshotFormat *format, const DiskFormat **disk,
                        const TapeKind **tape)
{
    char text[256];
    size_t i;
    snprintf(text, sizeof text, "%.*s", (int)name.len, name.ptr);
    if (zx_snapshot_format_of(text, format)) {
        return FILE_SNAPSHOT;
    }
    *disk = zx_disk_format_of(text);
    if (*disk != NULL) {
        return FILE_DISK;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(TAPE_KINDS); i++) {
        if (core_path_match(core_str_from_cstr(TAPE_KINDS[i].pattern), name, true)) {
            *tape = &TAPE_KINDS[i];
            return FILE_TAPE;
        }
    }
    return FILE_UNKNOWN;
}

bool front_openable(CoreStr name)
{
    ZxSnapshotFormat format;
    const DiskFormat *disk;
    const TapeKind *tape;
    return kind_of(name, &format, &disk, &tape) != FILE_UNKNOWN;
}

void front_type_at_boot(Front *f, const char *text)
{
    ZxMachine *m = f->m;
    zx_machine_type(m, text,
                    zx_machine_now(m) + (EmuTime)m->model->boot_frames * m->model->frame_tstates,
                    NULL, NULL);
}

/* A snapshot: in a machine of its model (a 128K SNA in the Pentagon too). */
static CoreStatus open_snapshot(Front *f, ZxSnapshotFormat format, const uint8_t *data,
                                size_t size, CoreError *err)
{
    const ZxModel *model = zx_snapshot_model(format, data, size);
    CoreStatus status;
    if (!zx_snapshot_fits(format, data, size, f->m->model) && !front_make_machine(f, model, err)) {
        return err->code;
    }
    status = zx_snapshot_load(f->m, format, data, size, err);
    f->late = f->m->ula.late;                    /* an SZX says its timings */
    front_set_kempston(f, f->m->kempston);       /* a Z80 file says it has one */
    return status;
}

/* The tape kept into `m`'s player: a file's bytes, or a program of `basic` named `name`,
 * which only a machine of that BASIC loads. */
static CoreStatus insert_tape(ZxMachine *m, const uint8_t *data, size_t size,
                              const ZxBasic81 *basic, const char *name, CoreError *err)
{
    if (basic == NULL) {
        return zx_machine_insert_tape(m, data, size, err);
    }
    if (m->model->basic81 != basic) {
        return core_error_set(err, CORE_STATUS_UNSUPPORTED, "%s: not a program of the %s", name,
                              m->model->name);
    }
    return zx_machine_insert_program(m, data, size, name, err);
}

/* A tape or a program (`kind`; `name` its file's name), kept to be put in another model's
 * player too. A program makes the machine one of its BASIC. */
static CoreStatus open_tape(Front *f, const uint8_t *data, size_t size, const TapeKind *kind,
                            const char *name, CoreError *err)
{
    CoreStatus status;
    if (kind->basic != NULL && f->m->model->basic81 != kind->basic &&
        !front_make_machine(f, kind->model, err)) {
        return err->code;
    }
    status = insert_tape(f->m, data, size, kind->basic, name, err);
    core_free(f->tape);
    f->tape = NULL;
    f->tape_size = 0;
    if (status == CORE_STATUS_OK) {
        f->tape = (uint8_t *)core_alloc(size);
        memcpy(f->tape, data, size);
        f->tape_size = size;
        f->tape_basic = kind->basic;
        snprintf(f->tape_name, sizeof f->tape_name, "%s", name);
    }
    return status;
}

/* ---- Disks ---------------------------------------------------------------- */

static bool has_disks(const Front *f)
{
    return zx_machine_drive_count(f->m) > 0;
}

/* The model a disk image's format is made for: DSK the +3's (+3DOS), the
 * others TR-DOS's, the Pentagon's. */
static const ZxModel *disk_model(const DiskFormat *format)
{
    return format == &disk_format_dsk ? &zx_model_plus3 : &zx_model_pentagon;
}

/* Boots drive A's disk, then `type` typed: TR-DOS runs its "boot"; the
 * +3's Loader (the menu's first item, what loads a tape too) loads its
 * DISK program. */
static void boot_disk(Front *f, const char *type)
{
    CoreStrBuf text;
    core_strbuf_init(&text);
    if (f->m->model->devices & ZX_DEVICE_BETA) {
        zx_machine_boot_dos(f->m);
    } else {
        zx_machine_reset(f->m);
        core_strbuf_append_cstr(&text, zx_machine_tape_keys(f->m));
    }
    core_strbuf_append_cstr(&text, type);
    if (core_strbuf_view(&text).len > 0) {
        front_type_at_boot(f, core_strbuf_cstr(&text));
    }
    core_strbuf_fini(&text);
}

/* Drive `drive`'s disk, or NULL on a model without it. */
static Disk *drive_disk(Front *f, unsigned drive)
{
    return has_disks(f) && drive < zx_machine_drive_count(f->m) ? zx_machine_disk(f->m, drive)
                                                                : NULL;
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
    for (i = 0; i < zx_machine_drive_count(f->m); i++) {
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

/* A disk image's bytes (of `format`) into drive `drive`, written back to
 * `path` (NULL: not written back); a model without the format's disk
 * system becomes the format's model. */
static bool insert_disk(Front *f, unsigned drive, const DiskFormat *format, const uint8_t *data,
                        size_t size, const char *path, CoreError *err)
{
    const ZxModel *model = disk_model(format);
    Disk disk;
    if (disk_open(&disk, format, data, size, err) != CORE_STATUS_OK) {
        return false;
    }
    if ((!(f->m->model->devices & model->devices & DISK_SYSTEMS) &&
         !front_make_machine(f, model, err)) ||
        drive >= zx_machine_drive_count(f->m) || !flush_disk(f, drive, err)) {
        if (drive >= zx_machine_drive_count(f->m)) {
            core_error_set(err, CORE_STATUS_INVALID_ARGUMENT, "the %s has no drive %c",
                           f->m->model->name, 'A' + drive);
        }
        disk_free(&disk);
        return false;
    }
    zx_machine_insert_disk(f->m, drive, &disk);
    emu_disk_set_file(&f->disks, drive, path);
    return true;
}

bool front_eject_disk(Front *f, unsigned drive, CoreError *err)
{
    if (!has_disks(f)) {
        return true;
    }
    if (!flush_disk(f, drive, err)) {
        return false;
    }
    zx_machine_eject_disk(f->m, drive);
    emu_disk_set_file(&f->disks, drive, NULL);
    return true;
}

bool front_save_disk(Front *f, unsigned drive, const char *path, CoreError *err)
{
    return emu_disk_save_as(&f->disks, drive, drive_disk(f, drive), path, err);
}

/* ---- Opening files --------------------------------------------------------- */

/* Opens the bytes of a file named `name`; a disk is written back to
 * `path` (NULL: not, the file came from an archive). */
static bool open_bytes(Front *f, CoreStr name, const uint8_t *data, size_t size,
                       const char *type, bool auto_load, const char *path, CoreError *err)
{
    ZxSnapshotFormat format;
    const DiskFormat *disk;
    const TapeKind *tape = NULL;
    FileKind kind = kind_of(name, &format, &disk, &tape);
    bool typing = type != NULL && type[0] != '\0';
    CoreStatus status;
    if (kind == FILE_UNKNOWN) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT,
                       "%.*s: not a snapshot (.sna, .z80, .szx), a tape (.tap, .tzx), a "
                       "ZX81 or ZX80 program (.p, .81, .o, .80), a disk (.trd, .scl, .fdi, "
                       ".udi, .td0, .dsk) or a ZIP archive of them",
                       (int)name.len, name.ptr);
        return false;
    }
    if (kind == FILE_SNAPSHOT) {
        status = open_snapshot(f, format, data, size, err);
        if (status == CORE_STATUS_OK && typing) {
            zx_machine_type(f->m, type, zx_machine_now(f->m), NULL, NULL);
        }
    } else if (kind == FILE_DISK) {
        status = insert_disk(f, 0, disk, data, size, path, err) ? CORE_STATUS_OK : err->code;
        if (status == CORE_STATUS_OK && auto_load) {
            boot_disk(f, typing ? type : "");
        } else if (status == CORE_STATUS_OK && typing) {
            front_type_at_boot(f, type);
        }
    } else {
        char file_name[sizeof f->tape_name];
        CoreStr file = core_path_filename(name);
        snprintf(file_name, sizeof file_name, "%.*s", (int)file.len, file.ptr);
        status = open_tape(f, data, size, tape, file_name, err);
        if (status == CORE_STATUS_OK) {
            zx_machine_set_auto_run(f->m, auto_load);   /* a ZX80's RUN after its LOAD */
        }
        if (status == CORE_STATUS_OK && (typing || auto_load)) {
            CoreStrBuf text;
            core_strbuf_init(&text);
            core_strbuf_append_cstr(&text, auto_load ? zx_machine_tape_keys(f->m) : "");
            core_strbuf_append_cstr(&text, typing ? type : "");
            front_type_at_boot(f, core_strbuf_cstr(&text));
            core_strbuf_fini(&text);
        }
    }
    if (status == CORE_STATUS_OK) {
        name = core_path_filename(name);
        snprintf(f->name, sizeof f->name, "%.*s", (int)name.len, name.ptr);
    }
    return status == CORE_STATUS_OK;
}

bool front_open(Front *f, const char *path, const char *entry, const char *type,
                bool auto_load, CoreError *err)
{
    uint8_t *bytes = NULL;
    size_t size = 0;
    CoreStrBuf name;
    bool archived = false, ok;
    core_strbuf_init(&name);
    ok = emu_read_file(path, entry, front_openable, &bytes, &size, &name, &archived, err) &&
         open_bytes(f, core_strbuf_view(&name), bytes, size, type, auto_load,
                    archived ? NULL : path, err);
    core_free(bytes);
    core_strbuf_fini(&name);
    return ok;
}

bool front_insert_disk(Front *f, unsigned drive, const char *path, const char *entry,
                       CoreError *err)
{
    uint8_t *bytes = NULL;
    size_t size = 0;
    CoreStrBuf name;
    ZxSnapshotFormat format;
    const DiskFormat *disk = NULL;
    const TapeKind *tape;
    bool archived = false, ok;
    core_strbuf_init(&name);
    ok = emu_read_file(path, entry, front_openable, &bytes, &size, &name, &archived, err);
    if (ok && kind_of(core_strbuf_view(&name), &format, &disk, &tape) != FILE_DISK) {
        ok = false;
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT,
                       "%s: not a disk image (.trd, .scl, .fdi, .udi, .td0, .dsk)",
                       core_strbuf_cstr(&name));
    }
    ok = ok && insert_disk(f, drive % ZX_MAX_DRIVES, disk, bytes, size, archived ? NULL : path,
                           err);
    core_free(bytes);
    core_strbuf_fini(&name);
    return ok;
}

bool front_save(Front *f, const char *path, CoreError *err)
{
    ZxSnapshotFormat format;
    uint8_t *data = NULL;
    size_t size = 0;
    bool ok;
    if (!zx_snapshot_format_of(path, &format)) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT,
                       "%s: a snapshot is a .z80, .sna or .szx file", path);
        return false;
    }
    ok = zx_snapshot_save(f->m, format, &data, &size, err) == CORE_STATUS_OK &&
         plat_file_write_atomic(path, data, size, err) == CORE_STATUS_OK;
    core_free(data);
    return ok;
}

/* ---- Headless ----------------------------------------------------------- */

/* The screen's text in UTF-8 (the ROM's 127 is ©), rows without their
 * trailing blanks, the blank rows at the end left out. */
static void print_screen(const ZxMachine *m)
{
    char rows[ZX_TEXT_ROWS][ZX_TEXT_COLUMNS + 1];
    unsigned last = 0, r;
    for (r = 0; r < ZX_TEXT_ROWS; r++) {
        size_t n;
        zx_text_row(m, r, rows[r]);
        for (n = ZX_TEXT_COLUMNS; n > 0 && rows[r][n - 1] == ' '; n--) {
        }
        rows[r][n] = '\0';
        if (n > 0) {
            last = r + 1;
        }
    }
    for (r = 0; r < last; r++) {
        const char *c;
        for (c = rows[r]; *c != '\0'; c++) {
            if (*c == 127) {
                fputs("\xC2\xA9", stdout);
            } else {
                putchar(*c);
            }
        }
        putchar('\n');
    }
}

int run_headless(Front *f)
{
    const EmuOptions *c = &f->o->common;
    ZxMachine *m = f->m;
    double seconds = c->screenshot != NULL ? c->screenshot_at : f->o->seconds;
    EmuTime end = zx_machine_now(m) + (EmuTime)(seconds * (double)m->model->cpu_hz);
    uint64_t start = plat_time_ns();
    while (zx_machine_now(m) < end) {
        zx_machine_run_frame(m);
        if ((double)(plat_time_ns() - start) / 1e9 > c->timeout) {
            fprintf(stderr, "ride-zx: time limit reached\n");
            return EMU_EXIT_LIMIT;
        }
    }
    print_screen(m);
    fflush(stdout);
    if (c->screenshot != NULL && !save_picture(m, c->screenshot)) {
        fprintf(stderr, "ride-zx: %s: the picture could not be saved\n", c->screenshot);
        return EMU_EXIT_FAILED;
    }
    return 0;
}

/* ---- Debugging ------------------------------------------------------------- */

bool debug_start(Front *f)
{
    f->debug = zx_debug_create(f->m);
    f->server = emu_debug_start(zx_debug_target(f->debug), &f->o->common, "ride-zx", f->o->entry,
                                NULL, NULL,
                                f->name[0] != '\0' ? f->name : "BASIC", ZX_SPACE_MEMORY);
    return f->server != NULL;
}

void debug_end(Front *f)
{
    rdp_server_destroy(f->server);
    f->server = NULL;
    zx_debug_destroy(f->debug);
    f->debug = NULL;
}

/* ---- The screen's keyboard and picture ---------------------------------------------- */

/* A host key and the Spectrum keys it presses. */
typedef struct HostKey {
    PlatScancode scancode;
    ZxKey        first, second;
} HostKey;

#define K(sc, key) { PLAT_SCANCODE_##sc, ZX_KEY_##key, ZX_KEY_COUNT }
#define CAPS(sc, key) { PLAT_SCANCODE_##sc, ZX_KEY_##key, ZX_KEY_CAPS_SHIFT }

static const HostKey HOST_KEYS[] = {
    K(A, A), K(B, B), K(C, C), K(D, D), K(E, E), K(F, F), K(G, G), K(H, H), K(I, I),
    K(J, J), K(K, K), K(L, L), K(M, M), K(N, N), K(O, O), K(P, P), K(Q, Q), K(R, R),
    K(S, S), K(T, T), K(U, U), K(V, V), K(W, W), K(X, X), K(Y, Y), K(Z, Z),
    K(1, 1), K(2, 2), K(3, 3), K(4, 4), K(5, 5), K(6, 6), K(7, 7), K(8, 8), K(9, 9),
    K(0, 0), K(RETURN, ENTER), K(KP_ENTER, ENTER), K(SPACE, SPACE),
    K(LSHIFT, CAPS_SHIFT), K(RSHIFT, SYMBOL_SHIFT), K(LCTRL, SYMBOL_SHIFT),
    CAPS(BACKSPACE, 0), CAPS(LEFT, 5), CAPS(DOWN, 6), CAPS(UP, 7), CAPS(RIGHT, 8),
};

/* The ZX81's in place of those (D-146): '.' its own key (where SYMBOL SHIFT
 * is), ',' SHIFT and '.', both shifts its SHIFT, Ctrl nothing. */
#define NONE(sc) { PLAT_SCANCODE_##sc, ZX_KEY_COUNT, ZX_KEY_COUNT }
static const HostKey HOST_KEYS81[] = {
    K(PERIOD, SYMBOL_SHIFT), CAPS(COMMA, SYMBOL_SHIFT), K(RSHIFT, CAPS_SHIFT), NONE(LCTRL),
};
#undef NONE

#undef K
#undef CAPS

static void press(Front *f, ZxKey key, bool down)
{
    if (down) {
        f->held[key]++;
    } else if (f->held[key] > 0) {
        f->held[key]--;
    }
    zx_machine_set_key(f->m, key, f->held[key] > 0);
}

/* A joystick's buttons, as each controller has them: up, down, left, right, fire. */
#define ZX_JOYSTICK(gamepad, up, down, left, right, fire)                                       \
    {                                                                                          \
        { "up", "Up", { up, EMU_PAD(gamepad, DPAD_UP), EMU_PAD(gamepad, LEFT_UP) } },          \
        { "down", "Down", { down, EMU_PAD(gamepad, DPAD_DOWN), EMU_PAD(gamepad, LEFT_DOWN) } }, \
        { "left", "Left", { left, EMU_PAD(gamepad, DPAD_LEFT), EMU_PAD(gamepad, LEFT_LEFT) } }, \
        { "right", "Right",                                                                    \
          { right, EMU_PAD(gamepad, DPAD_RIGHT), EMU_PAD(gamepad, LEFT_RIGHT) } },             \
        { "fire", "Fire", { fire, EMU_PAD(gamepad, SOUTH), EMU_NONE } },                       \
    }
#define ZX_UNMAPPED                                                                            \
    {                                                                                          \
        { "up", "Up", { EMU_NONE, EMU_NONE, EMU_NONE } },                                      \
        { "down", "Down", { EMU_NONE, EMU_NONE, EMU_NONE } },                                  \
        { "left", "Left", { EMU_NONE, EMU_NONE, EMU_NONE } },                                  \
        { "right", "Right", { EMU_NONE, EMU_NONE, EMU_NONE } },                                \
        { "fire", "Fire", { EMU_NONE, EMU_NONE, EMU_NONE } },                                  \
    }

static const EmuInputButton KEMPSTON[] = ZX_JOYSTICK(0, EMU_KEY(UP), EMU_KEY(DOWN),
                                                     EMU_KEY(LEFT), EMU_KEY(RIGHT),
                                                     EMU_KEY(LALT));
static const EmuInputButton SINCLAIR_1[] = ZX_JOYSTICK(1, EMU_NONE, EMU_NONE, EMU_NONE,
                                                       EMU_NONE, EMU_NONE);
static const EmuInputButton SINCLAIR_2[] = ZX_UNMAPPED;
static const EmuInputButton CURSOR[] = ZX_UNMAPPED;

const EmuController ZX_CONTROLLERS[ZX_CONTROLLER_COUNT] = {
    { "kempston", "Kempston", KEMPSTON, (int)CORE_ARRAY_COUNT(KEMPSTON) },
    { "sinclair1", "Sinclair 1", SINCLAIR_1, (int)CORE_ARRAY_COUNT(SINCLAIR_1) },
    { "sinclair2", "Sinclair 2", SINCLAIR_2, (int)CORE_ARRAY_COUNT(SINCLAIR_2) },
    { "cursor", "Cursor", CURSOR, (int)CORE_ARRAY_COUNT(CURSOR) },
};

/* Each joystick's buttons (up, down, left, right, fire) as the Kempston's bits or the
 * Spectrum's keys. */
static const uint8_t KEMPSTON_BITS[] = { ZX_KEMPSTON_UP, ZX_KEMPSTON_DOWN, ZX_KEMPSTON_LEFT,
                                         ZX_KEMPSTON_RIGHT, ZX_KEMPSTON_FIRE };
static const ZxKey JOYSTICK_KEYS[ZX_CONTROLLER_COUNT][5] = {
    { ZX_KEY_COUNT, ZX_KEY_COUNT, ZX_KEY_COUNT, ZX_KEY_COUNT, ZX_KEY_COUNT },   /* Kempston */
    { ZX_KEY_9, ZX_KEY_8, ZX_KEY_6, ZX_KEY_7, ZX_KEY_0 },
    { ZX_KEY_4, ZX_KEY_3, ZX_KEY_1, ZX_KEY_2, ZX_KEY_5 },
    { ZX_KEY_7, ZX_KEY_6, ZX_KEY_5, ZX_KEY_8, ZX_KEY_0 },
};

/* What a joystick holds (EmuInputSetFn): the Kempston's port, or the keys of those that
 * are keys, pressed and released as its buttons change. */
static void controller_set(void *user, int controller, uint32_t held)
{
    Front *f = (Front *)user;
    uint32_t was = f->joystick[controller];
    unsigned i;
    if (f->m == NULL) {
        return;   /* applied when the machine is made */
    }
    f->joystick[controller] = held;
    for (i = 0; i < CORE_ARRAY_COUNT(KEMPSTON_BITS); i++) {
        bool down = (held >> i) & 1u;
        if (controller == ZX_KEMPSTON) {
            if (down) {
                f->m->kempston_bits |= KEMPSTON_BITS[i];
            } else {
                f->m->kempston_bits &= (uint8_t)~KEMPSTON_BITS[i];
            }
        } else if (down != (((was >> i) & 1u) != 0)) {
            press(f, JOYSTICK_KEYS[controller][i], down);
        }
    }
}

/* The keys a host key presses in `table` (false if it has none there). */
static bool press_host(Front *f, const HostKey *table, size_t count, unsigned scancode, bool down)
{
    size_t i;
    for (i = 0; i < count; i++) {
        if ((unsigned)table[i].scancode == scancode) {
            if (table[i].first != ZX_KEY_COUNT) {
                press(f, table[i].first, down);
            }
            if (table[i].second != ZX_KEY_COUNT) {
                press(f, table[i].second, down);
            }
            return true;
        }
    }
    return false;
}

void front_key(Front *f, unsigned scancode, bool down)
{
    if (emu_input_key(f->controllers, scancode, down)) {
        return;
    }
    if ((f->m->model->devices & ZX_DEVICE_ULA81) &&
        press_host(f, HOST_KEYS81, CORE_ARRAY_COUNT(HOST_KEYS81), scancode, down)) {
        return;
    }
    press_host(f, HOST_KEYS, CORE_ARRAY_COUNT(HOST_KEYS), scancode, down);
}

void front_input(void *user, const RdpInput *in)
{
    if (in->kind == RDP_INPUT_KEY_DOWN || in->kind == RDP_INPUT_KEY_UP) {
        front_key((Front *)user, in->scancode, in->kind == RDP_INPUT_KEY_DOWN);
    }
}

bool front_picture_due(Front *f)
{
    const ZxUla *ula = &f->m->ula;
    unsigned flash = (ula->frames >> 4) & 1u;
    bool changed, due;
    if (ula->frames == f->picture_frames && !f->picture_dirty) {
        return false;
    }
    f->picture_frames = ula->frames;
    changed = ula->changes != f->picture_changes || flash != f->picture_flash;
    f->picture_changes = ula->changes;
    f->picture_flash = flash;
    due = changed || f->picture_dirty;
    f->picture_dirty = changed;
    return due;
}

/* ---- In the IDE's screen ------------------------------------------------------------ */

static EmuTime machine_now(void *user)
{
    return zx_machine_now(((Front *)user)->m);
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
    pixels = rdp_screen_back(screen, ZX_PICTURE_WIDTH, ZX_PICTURE_HEIGHT);
    if (pixels != NULL) {
        zx_ula_render(&f->m->ula, pixels, (int)rdp_screen_stride(screen));
        frame.width = ZX_PICTURE_WIDTH;   /* square pixels */
        frame.height = ZX_PICTURE_HEIGHT;
    }
    rdp_screen_publish(screen, &frame);
    return true;
}

bool run_integrated(Front *f)
{
    EmuScreen *screen = emu_screen_open(f->o->common.screen, "ride-zx");
    EmuScreenMachine machine;
    EmuPace pace;
    if (screen == NULL) {
        return false;
    }
    machine.user = f;
    machine.now = machine_now;
    machine.draw = machine_draw;
    machine.picture_at = NULL;   /* its pictures end on its frames */
    machine.input = f->controllers;
    rdp_server_set_input(f->server, front_input, f);
    emu_pace_init(&pace, f->m->model->cpu_hz, f->m->model->frame_tstates, zx_machine_now(f->m));
    emu_screen_run(screen, f->server, &pace, &machine, f->o->common.unlimited);
    emu_screen_close(screen);
    return true;
}

/* ---- Pictures ---------------------------------------------------------------- */

bool save_picture(ZxMachine *m, const char *path)
{
    uint32_t *pixels = (uint32_t *)core_alloc((size_t)ZX_PICTURE_WIDTH * ZX_PICTURE_HEIGHT * 4u);
    bool ok;
    zx_ula_render(&m->ula, pixels, ZX_PICTURE_WIDTH);
    ok = emu_write_png(path, pixels, ZX_PICTURE_WIDTH, ZX_PICTURE_WIDTH, ZX_PICTURE_HEIGHT);
    core_free(pixels);
    return ok;
}
