/*
 * apps/zx51/app/run.c - The machine's files, the headless run and debugging.
 */
#include "zx51.h"

#include "app/dirs.h"
#include "core/alloc.h"
#include "core/path.h"
#include "core/zip.h"
#include "emu/zx/zx_disk_image.h"
#include "emu/zx/zx_snapshot.h"
#include "emu/zx/zx_text.h"
#include "plat/fs.h"
#include "plat/keys.h"
#include "plat/time.h"

#include <stdio.h>
#include <string.h>

/* Frames allowed to reach --entry when debugging (a minute). */
#define ENTRY_FRAMES 3000u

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

/* The ROMs of the model (front_rom_set) from --rom-dir, or the program's data/zx. */
static bool load_roms(const Front *f, ZxMachine *m, CoreError *err)
{
    const ZxModel *model = m->model;
    CoreStrBuf dir;
    bool ok = true;
    core_strbuf_init(&dir);
    if (f->o->rom_dir != NULL) {
        core_strbuf_append_cstr(&dir, f->o->rom_dir);
    } else if (app_dir(APP_DIR_DATA, "zx51", &dir, err) == CORE_STATUS_OK) {
        core_path_append(&dir, CORE_STR_LIT("zx"));
    } else {
        ok = false;
    }
    if (ok && zx_machine_load_roms(m, front_rom_set(f, model), read_rom,
                                   (void *)core_strbuf_cstr(&dir), err) != CORE_STATUS_OK) {
        CoreError why = *err;
        core_error_set(err, why.code, "the %s's ROMs: %s%s", model->name, why.message,
                       f->o->rom_dir == NULL ? " (put it in data/zx beside zx51, or give "
                                               "--rom-dir)" : "");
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
        fprintf(stderr, "zx51: %s: %s\n", f->o->serial_out, err.message);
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
static void set_disk_path(Front *f, unsigned drive, const char *path);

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
    zx_machine_set_tape_traps(m, f->tape_traps);
    zx_machine_set_detect_loaders(m, !f->no_detect_loaders);
    zx_machine_set_late_timings(m, f->late);
    m->kempston = f->kempston;
    m->ula.issue2 = f->issue2;
    zx_machine_set_ay_stereo(m, f->stereo);
    zx_machine_power_on(m);
    serial_attach(f, m);
    if (f->tape != NULL && zx_machine_insert_tape(m, f->tape, f->tape_size, err) !=
                               CORE_STATUS_OK) {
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
    if (zx_model_rom_set(f->m->model, roms) == NULL) {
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
    f->kempston = on;
    f->m->kempston = on;
    f->m->kempston_bits = 0;
}

void front_set_stereo(Front *f, ZxAyStereo stereo)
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

static const struct {
    const char *pattern;
    FileKind    kind;
} KINDS[] = {
    { "*.tap", FILE_TAPE }, { "*.tzx", FILE_TAPE },
};

/* A snapshot (its format), a tape or a disk (its format). */
static FileKind kind_of(CoreStr name, ZxSnapshotFormat *format, ZxDiskFormat *disk)
{
    char text[256];
    size_t i;
    snprintf(text, sizeof text, "%.*s", (int)name.len, name.ptr);
    if (zx_snapshot_format_of(text, format)) {
        return FILE_SNAPSHOT;
    }
    if (zx_disk_format_of(text, disk)) {
        return FILE_DISK;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(KINDS); i++) {
        if (core_path_match(core_str_from_cstr(KINDS[i].pattern), name, true)) {
            return KINDS[i].kind;
        }
    }
    return FILE_UNKNOWN;
}

/* A file zx51 opens, among those of an archive (not the folders some
 * archivers add, "__MACOSX/"). */
static bool openable(const CoreZipEntry *e)
{
    ZxSnapshotFormat format;
    ZxDiskFormat disk;
    return !e->is_dir && !core_str_starts_with(e->name, CORE_STR_LIT("__MACOSX/")) &&
           kind_of(core_path_filename(e->name), &format, &disk) != FILE_UNKNOWN;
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
    f->kempston = f->m->kempston;                /* a Z80 file says it has one */
    return status;
}

/* A tape, kept to be put in another model's player too. */
static CoreStatus open_tape(Front *f, const uint8_t *data, size_t size, CoreError *err)
{
    CoreStatus status = zx_machine_insert_tape(f->m, data, size, err);
    core_free(f->tape);
    f->tape = NULL;
    f->tape_size = 0;
    if (status == CORE_STATUS_OK) {
        f->tape = (uint8_t *)core_alloc(size);
        memcpy(f->tape, data, size);
        f->tape_size = size;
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
static const ZxModel *disk_model(ZxDiskFormat format)
{
    return format == ZX_DISK_DSK ? &zx_model_plus3 : &zx_model_pentagon;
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

static void set_disk_path(Front *f, unsigned drive, const char *path)
{
    core_free(f->disk_path[drive]);
    f->disk_path[drive] = path != NULL ? core_str_dup(path) : NULL;
}

/* Drive `drive`'s disk as an image at `path`, of the format its extension
 * gives. */
static bool write_disk(Front *f, unsigned drive, const char *path, CoreError *err)
{
    ZxDisk *disk = zx_machine_disk(f->m, drive);
    ZxDiskFormat format;
    uint8_t *image = NULL;
    size_t size = 0;
    bool ok;
    if (!zx_disk_format_of(path, &format)) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT,
                       "not a disk image (.trd, .scl, .fdi, .udi, .td0, .dsk)");
        format = ZX_DISK_TRD;
        ok = false;
    } else {
        ok = zx_disk_save(disk, format, &image, &size, err) == CORE_STATUS_OK &&
             plat_file_write_atomic(path, image, size, err) == CORE_STATUS_OK;
    }
    core_free(image);
    if (ok) {
        disk->modified = false;
    } else {
        CoreError why = *err;
        core_error_set(err, why.code, "drive %c's disk, %s: %s", 'A' + drive, path,
                       why.message);
    }
    return ok;
}

/* Drive `drive`'s disk written back to its file if it changed. */
static bool flush_disk(Front *f, unsigned drive, CoreError *err)
{
    const ZxDisk *disk;
    if (!has_disks(f)) {
        return true;
    }
    disk = zx_machine_disk(f->m, drive);
    if (!zx_disk_present(disk) || !disk->modified || f->disk_path[drive] == NULL) {
        return true;
    }
    return write_disk(f, drive, f->disk_path[drive], err);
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
    unsigned i;
    for (i = 0; i < ZX_MAX_DRIVES; i++) {
        set_disk_path(f, i, NULL);
    }
}

/* A disk image's bytes (of `format`) into drive `drive`, written back to
 * `path` (NULL: not written back); a model without the format's disk
 * system becomes the format's model. */
static bool insert_disk(Front *f, unsigned drive, ZxDiskFormat format, const uint8_t *data,
                        size_t size, const char *path, CoreError *err)
{
    const ZxModel *model = disk_model(format);
    ZxDisk disk;
    if (zx_disk_open(&disk, format, data, size, err) != CORE_STATUS_OK) {
        return false;
    }
    if ((!(f->m->model->devices & model->devices & DISK_SYSTEMS) &&
         !front_make_machine(f, model, err)) ||
        drive >= zx_machine_drive_count(f->m) || !flush_disk(f, drive, err)) {
        if (drive >= zx_machine_drive_count(f->m)) {
            core_error_set(err, CORE_STATUS_INVALID_ARGUMENT, "the %s has no drive %c",
                           f->m->model->name, 'A' + drive);
        }
        zx_disk_free(&disk);
        return false;
    }
    zx_machine_insert_disk(f->m, drive, &disk);
    set_disk_path(f, drive, path);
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
    set_disk_path(f, drive, NULL);
    return true;
}

bool front_save_disk(Front *f, unsigned drive, const char *path, CoreError *err)
{
    if (!has_disks(f) || !zx_disk_present(zx_machine_disk(f->m, drive))) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT, "drive %c has no disk", 'A' + drive);
        return false;
    }
    if (!write_disk(f, drive, path, err)) {
        return false;
    }
    set_disk_path(f, drive, path);
    return true;
}

/* ---- Opening files --------------------------------------------------------- */

/* Opens the bytes of a file named `name`; a disk is written back to
 * `path` (NULL: not, the file came from an archive). */
static bool open_bytes(Front *f, CoreStr name, const uint8_t *data, size_t size,
                       const char *type, bool auto_load, const char *path, CoreError *err)
{
    ZxSnapshotFormat format;
    ZxDiskFormat disk;
    FileKind kind = kind_of(name, &format, &disk);
    bool typing = type != NULL && type[0] != '\0';
    CoreStatus status;
    if (kind == FILE_UNKNOWN) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT,
                       "%.*s: not a snapshot (.sna, .z80, .szx), a tape (.tap, .tzx), a disk "
                       "(.trd, .scl, .fdi, .udi, .td0, .dsk) or a ZIP archive of them",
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
        status = open_tape(f, data, size, err);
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

/* The file of the archive named `entry` (NULL: the first zx51 opens). */
static bool find_entry(const CoreZip *zip, const char *entry, CoreZipEntry *out, CoreError *err)
{
    size_t i;
    for (i = 0; i < zip->count; i++) {
        if (core_zip_entry(zip, i, out, err) != CORE_STATUS_OK) {
            return false;
        }
        if (entry != NULL ? core_str_eq_cstr(out->name, entry) : openable(out)) {
            return true;
        }
    }
    if (entry != NULL) {
        core_error_set(err, CORE_STATUS_NOT_FOUND, "%s: not in the archive", entry);
    } else {
        core_error_set(err, CORE_STATUS_NOT_FOUND, "no snapshot, tape or disk in the archive");
    }
    return false;
}

bool front_zip_files(const char *path, FrontFileFn fn, void *user, CoreError *err)
{
    char *data = NULL;
    size_t size = 0, i, found = 0;
    CoreZip zip;
    bool ok = plat_file_read_all(path, &data, &size, err) == CORE_STATUS_OK &&
              core_zip_open(&zip, (const uint8_t *)data, size, err) == CORE_STATUS_OK;
    for (i = 0; ok && i < zip.count; i++) {
        CoreZipEntry e;
        ok = core_zip_entry(&zip, i, &e, err) == CORE_STATUS_OK;
        if (ok && openable(&e)) {
            char name[256];
            snprintf(name, sizeof name, "%.*s", (int)e.name.len, e.name.ptr);
            fn(user, name);
            found++;
        }
    }
    if (ok && found == 0) {
        ok = false;
        core_error_set(err, CORE_STATUS_NOT_FOUND,
                       "%s: no snapshot, tape or disk in the archive", path);
    }
    core_free(data);
    return ok;
}

/* The bytes of the file at `path`, or of the ZIP archive's file `entry`
 * there (NULL: the first one zx51 opens); its name in `name`, whether it
 * came from an archive in `archived`. */
static bool read_file(const char *path, const char *entry, uint8_t **bytes, size_t *size,
                      CoreStrBuf *name, bool *archived, CoreError *err)
{
    char *data = NULL;
    size_t length = 0;
    bool ok = plat_file_read_all(path, &data, &length, err) == CORE_STATUS_OK;
    *archived = ok && core_zip_is_zip((const uint8_t *)data, length);
    if (*archived) {
        CoreZip zip;
        CoreZipEntry e;
        ok = core_zip_open(&zip, (const uint8_t *)data, length, err) == CORE_STATUS_OK &&
             find_entry(&zip, entry, &e, err) &&
             core_zip_extract(&zip, &e, bytes, size, err) == CORE_STATUS_OK;
        if (ok) {
            core_strbuf_append_str(name, e.name);
        }
        core_free(data);
    } else if (ok) {
        *bytes = (uint8_t *)data;
        *size = length;
        core_strbuf_append_cstr(name, path);
    }
    return ok;
}

bool front_open(Front *f, const char *path, const char *entry, const char *type,
                bool auto_load, CoreError *err)
{
    uint8_t *bytes = NULL;
    size_t size = 0;
    CoreStrBuf name;
    bool archived = false, ok;
    core_strbuf_init(&name);
    ok = read_file(path, entry, &bytes, &size, &name, &archived, err) &&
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
    ZxDiskFormat disk = ZX_DISK_TRD;
    bool archived = false, ok;
    core_strbuf_init(&name);
    ok = read_file(path, entry, &bytes, &size, &name, &archived, err);
    if (ok && kind_of(core_strbuf_view(&name), &format, &disk) != FILE_DISK) {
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
            fprintf(stderr, "zx51: time limit reached\n");
            return EMU_EXIT_LIMIT;
        }
    }
    print_screen(m);
    fflush(stdout);
    if (c->screenshot != NULL && !save_picture(m, c->screenshot)) {
        fprintf(stderr, "zx51: %s: the picture could not be saved\n", c->screenshot);
        return EMU_EXIT_FAILED;
    }
    return 0;
}

/* ---- Debugging ------------------------------------------------------------- */

/* Runs to --entry (a breakpoint there), where the debugger finds it. */
static bool run_to_entry(Front *f)
{
    ZxMachine *m = f->m;
    uint16_t entry = (uint16_t)f->o->entry;
    bool was = zx_machine_breakpoint(m, entry);
    unsigned frames = 0;
    ZxStop stop = ZX_STOP_TIME;
    zx_machine_set_breakpoint(m, entry, true);
    while (stop != ZX_STOP_BREAK && frames++ < ENTRY_FRAMES) {
        stop = zx_machine_run_frame(m);
    }
    zx_machine_set_breakpoint(m, entry, was);
    if (stop != ZX_STOP_BREAK) {
        fprintf(stderr, "zx51: the program did not reach %04Xh\n", (unsigned)entry);
    }
    return stop == ZX_STOP_BREAK;
}

bool debug_start(Front *f)
{
    RdpAddress base;
    f->debug = zx_debug_create(f->m);
    f->server = emu_debug_listen(zx_debug_target(f->debug), f->o->common.debug_port, "zx51",
                                 f->o->common.debug_token);
    if (f->server == NULL || (f->o->entry >= 0 && !run_to_entry(f))) {
        return false;
    }
    base.space = ZX_SPACE_MEMORY;   /* programs are at their own addresses */
    base.segment = 0;
    base.offset = 0;
    rdp_server_module(f->server, f->name[0] != '\0' ? f->name : "BASIC", &base);
    return true;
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

/* With a Kempston joystick: the arrows move it, Left Alt fires. */
static const struct JoystickKey {
    PlatScancode scancode;
    uint8_t      bit;
} JOYSTICK_KEYS[] = {
    { PLAT_SCANCODE_RIGHT, ZX_KEMPSTON_RIGHT }, { PLAT_SCANCODE_LEFT, ZX_KEMPSTON_LEFT },
    { PLAT_SCANCODE_DOWN, ZX_KEMPSTON_DOWN },   { PLAT_SCANCODE_UP, ZX_KEMPSTON_UP },
    { PLAT_SCANCODE_LALT, ZX_KEMPSTON_FIRE },
};

static bool joystick_key(Front *f, unsigned scancode, bool down)
{
    size_t i;
    if (!f->m->kempston) {
        return false;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(JOYSTICK_KEYS); i++) {
        if ((unsigned)JOYSTICK_KEYS[i].scancode == scancode) {
            if (down) {
                f->m->kempston_bits |= JOYSTICK_KEYS[i].bit;
            } else {
                f->m->kempston_bits &= (uint8_t)~JOYSTICK_KEYS[i].bit;
            }
            return true;
        }
    }
    return false;
}

void front_key(Front *f, unsigned scancode, bool down)
{
    size_t i;
    if (joystick_key(f, scancode, down)) {
        return;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(HOST_KEYS); i++) {
        if ((unsigned)HOST_KEYS[i].scancode == scancode) {
            press(f, HOST_KEYS[i].first, down);
            if (HOST_KEYS[i].second != ZX_KEY_COUNT) {
                press(f, HOST_KEYS[i].second, down);
            }
            return;
        }
    }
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
    EmuScreen *screen = emu_screen_open(f->o->common.screen, "zx51");
    EmuScreenMachine machine;
    EmuPace pace;
    if (screen == NULL) {
        return false;
    }
    machine.user = f;
    machine.now = machine_now;
    machine.draw = machine_draw;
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
