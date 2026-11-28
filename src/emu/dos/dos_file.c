/*
 * emu/dos/dos_file.c - File handles, files and directories.
 *
 * Handles are DOS's: each process has a Job File Table (in its PSP, or a
 * block of its own after INT 21h/67h) whose entries index the System File
 * Table. The SFT is kept here with the host file of each entry and copied
 * into guest memory (open count, mode, attribute, device information,
 * size, position, name, owner), where programs that look at it find it.
 * Handles 0-4 start as CON, CON, CON, AUX and PRN; children inherit the
 * handles not opened with the no-inherit bit.
 *
 * Limits: sharing modes and record locks are not enforced; attributes
 * other than read-only cannot be set on host files; INT 21h/36h reports
 * 1 GB free of 2 GB on every drive; times set with INT 21h/5701h are
 * written when the file is closed.
 */
#include "emu/dos/dos_internal.h"

#include "core/alloc.h"
#include "core/path.h"

#include <stdio.h>
#include <string.h>

enum {
    SFT_REFS = 0x00, SFT_MODE = 0x02, SFT_ATTR = 0x04, SFT_INFO = 0x05, SFT_DEVICE = 0x07,
    SFT_TIME = 0x0D, SFT_DATE = 0x0F, SFT_SIZE = 0x11, SFT_POSITION = 0x15, SFT_NAME = 0x20,
    SFT_OWNER = 0x31
};

enum { INFO_DEVICE = 0x80, INFO_RAW = 0x20, INFO_NOT_WRITTEN = 0x40 };

typedef struct DeviceInfo {
    const char *name;
    uint16_t    info;      /* device information word */
    uint16_t    header;    /* offset of its driver header in DOS_SEG */
} DeviceInfo;

/* Header offsets: NUL is in the List of Lists; dos_info.c lays out the others. */
static const DeviceInfo DEVICES[DOS_DEV_COUNT] = {
    [DOS_DEV_CON]   = { "CON",    0x80D3, DG_DEVICES + 0 * 18 },
    [DOS_DEV_NUL]   = { "NUL",    0x8084, DG_LOL + 0x22 },
    [DOS_DEV_AUX]   = { "AUX",    0x80C0, DG_DEVICES + 1 * 18 },
    [DOS_DEV_PRN]   = { "PRN",    0xA8C0, DG_DEVICES + 2 * 18 },
    [DOS_DEV_CLOCK] = { "CLOCK$", 0xC0C8, DG_DEVICES + 3 * 18 },
    [DOS_DEV_EMM]   = { "EMMXXXX0", 0xC080, DG_EMM },
};

/* ---- The table in guest memory -------------------------------------------- */

static uint32_t sft_entry(unsigned index)
{
    return dos_linear(DOS_SEG, DG_SFT + 6 + index * DOS_SFT_SIZE);
}

static unsigned index_of(const Dos *d, const DosFile *file)
{
    return (unsigned)(file - d->files);
}

/* Copies an entry to guest memory. */
static void mirror(Dos *d, const DosFile *file)
{
    uint32_t at = sft_entry(index_of(d, file));
    dos_poke16(d, at + SFT_REFS, file->refs);
    dos_poke16(d, at + SFT_MODE, file->mode);
    dos_poke8(d, at + SFT_ATTR, file->attr);
    dos_poke16(d, at + SFT_INFO, file->info);
    dos_poke16(d, at + SFT_DEVICE, file->device != DOS_DEV_NONE
                                        ? DEVICES[file->device].header
                                        : DG_DPB + file->drive * DOS_DPB_SIZE);
    dos_poke16(d, at + SFT_DEVICE + 2, DOS_SEG);
    dos_poke16(d, at + SFT_TIME, file->time);
    dos_poke16(d, at + SFT_DATE, file->date);
    dos_poke32(d, at + SFT_SIZE, file->size);
    dos_poke32(d, at + SFT_POSITION, file->position);
    dos_write_guest(d, at + SFT_NAME, file->name, 11);
    dos_poke16(d, at + SFT_OWNER, file->owner);
}

static void mirror_position(Dos *d, const DosFile *file)
{
    uint32_t at = sft_entry(index_of(d, file));
    dos_poke32(d, at + SFT_SIZE, file->size);
    dos_poke32(d, at + SFT_POSITION, file->position);
    dos_poke16(d, at + SFT_INFO, file->info);
}

void dos_files_init(Dos *d)
{
    uint32_t header = dos_linear(DOS_SEG, DG_SFT);
    unsigned i;
    dos_files_fini(d);
    dos_poke32(d, header, 0xFFFFFFFFu);   /* no next table */
    dos_poke16(d, header + 4, DOS_FILES);
    dos_fill_guest(d, sft_entry(0), 0, DOS_FILES * DOS_SFT_SIZE);
    for (i = 0; i < DOS_FILES; i++) {
        memset(&d->files[i], 0, sizeof(d->files[i]));
    }
    if (d->io == NULL) {
        d->io = (uint8_t *)core_alloc(0x10000);
    }
}

void dos_files_fini(Dos *d)
{
    unsigned i;
    for (i = 0; i < DOS_FILES; i++) {
        plat_file_close(d->files[i].host);
        d->files[i].host = NULL;
        d->files[i].refs = 0;
    }
    core_free(d->io);
    d->io = NULL;
}

/* A free SFT entry among the first FILES= ones. */
static DosFile *free_entry(Dos *d)
{
    unsigned i;
    for (i = 0; i < d->sys.files && i < DOS_FILES; i++) {
        if (d->files[i].refs == 0) {
            memset(&d->files[i], 0, sizeof(d->files[i]));
            return &d->files[i];
        }
    }
    return NULL;
}

int dos_file_open_device(Dos *d, DosDevice device)
{
    DosFile *file = free_entry(d);
    if (file == NULL) {
        return -1;
    }
    file->refs = 1;
    file->device = device;
    file->mode = 0x02;
    file->info = DEVICES[device].info;
    file->owner = d->psp;
    dos_name_to_fcb(device == DOS_DEV_EMM && !d->emm.ems ? "EMMQXXX0" : DEVICES[device].name,
                    file->name);
    mirror(d, file);
    return (int)index_of(d, file);
}

/* ---- Job File Tables ------------------------------------------------------ */

uint32_t dos_jft(const Dos *d, uint16_t psp, unsigned *size)
{
    uint32_t at = dos_linear(psp, 0);
    *size = dos_peek16(d, at + 0x32);
    return dos_linear(dos_peek16(d, at + 0x36), dos_peek16(d, at + 0x34));
}

DosFile *dos_file_of_handle(Dos *d, unsigned handle)
{
    unsigned size;
    uint32_t jft = dos_jft(d, d->psp, &size);
    unsigned index;
    if (handle >= size) {
        return NULL;
    }
    index = dos_peek8(d, jft + handle);
    return index < DOS_FILES && d->files[index].refs > 0 ? &d->files[index] : NULL;
}

/* A free handle of the current process, or -1. */
static int free_handle(Dos *d)
{
    unsigned size, i;
    uint32_t jft = dos_jft(d, d->psp, &size);
    for (i = 0; i < size; i++) {
        if (dos_peek8(d, jft + i) == 0xFF) {
            return (int)i;
        }
    }
    return -1;
}

static void set_handle(Dos *d, unsigned handle, unsigned index)
{
    unsigned size;
    uint32_t jft = dos_jft(d, d->psp, &size);
    dos_poke8(d, jft + handle, index);
}

static void release(Dos *d, DosFile *file)
{
    if (file->refs == 0) {
        return;
    }
    if (--file->refs == 0 && file->host != NULL) {
        if (file->time_set) {
            plat_file_touch(file->host, dos_host_mtime(d, file->date, file->time), NULL);
        }
        plat_file_close(file->host);
        file->host = NULL;
    }
    mirror(d, file);
}

void dos_files_inherit(Dos *d, uint16_t parent, uint16_t child)
{
    unsigned size, i;
    uint32_t from = dos_jft(d, parent, &size);
    uint32_t to = dos_linear(child, 0x18);
    for (i = 0; i < DOS_PSP_JFT; i++) {
        unsigned index = i < size ? dos_peek8(d, from + i) : 0xFF;
        if (index < DOS_FILES && d->files[index].refs > 0 && !(d->files[index].mode & 0x80)) {
            d->files[index].refs++;
            mirror(d, &d->files[index]);
        } else {
            index = 0xFF;
        }
        dos_poke8(d, to + i, index);
    }
    dos_poke16(d, dos_linear(child, 0x32), DOS_PSP_JFT);
    dos_poke32(d, dos_linear(child, 0x34), (uint32_t)child << 16 | 0x18);
}

void dos_files_close_all(Dos *d, uint16_t psp)
{
    unsigned size, i;
    uint32_t jft = dos_jft(d, psp, &size);
    for (i = 0; i < size; i++) {
        unsigned index = dos_peek8(d, jft + i);
        if (index < DOS_FILES) {
            release(d, &d->files[index]);
        }
        dos_poke8(d, jft + i, 0xFF);
    }
}

/* ---- Reading and writing --------------------------------------------------- */

static unsigned host_seek(DosFile *file)
{
    if (file->host_position != file->position) {
        if (plat_file_seek(file->host, file->position, PLAT_SEEK_SET, NULL, NULL) !=
            CORE_STATUS_OK) {
            return DE_SEEK;
        }
        file->host_position = file->position;
    }
    return 0;
}

unsigned dos_file_read(Dos *d, DosFile *file, void *data, uint32_t count, uint32_t *got)
{
    size_t n = 0;
    *got = 0;
    if (file->device != DOS_DEV_NONE) {
        return 0;   /* NUL, AUX, PRN, CLOCK$: at their end */
    }
    if ((file->mode & 0x03) == 0x01) {
        return DE_ACCESS;
    }
    if (file->image != NULL) {   /* one of the DOS's own files */
        n = file->position < file->size ? CORE_MIN(count, file->size - file->position) : 0;
        memcpy(data, file->image + file->position, n);
        file->position += (uint32_t)n;
        *got = (uint32_t)n;
        mirror_position(d, file);
        return 0;
    }
    if (host_seek(file) != 0 ||
        plat_file_read(file->host, data, count, &n, NULL) != CORE_STATUS_OK) {
        return DE_ACCESS;
    }
    file->position += (uint32_t)n;
    file->host_position += n;
    *got = (uint32_t)n;
    mirror_position(d, file);
    return 0;
}

unsigned dos_file_write(Dos *d, DosFile *file, const void *data, uint32_t count)
{
    if (file->device != DOS_DEV_NONE) {
        return 0;   /* goes nowhere */
    }
    if ((file->mode & 0x03) == 0x00 || file->image != NULL) {
        return DE_ACCESS;
    }
    if (host_seek(file) != 0) {
        return DE_ACCESS;
    }
    if (count == 0) {
        /* DOS cuts the file at the position */
        if (plat_file_truncate(file->host, file->position, NULL) != CORE_STATUS_OK) {
            return DE_ACCESS;
        }
        file->size = file->position;
    } else {
        if (plat_file_write(file->host, data, count, NULL) != CORE_STATUS_OK) {
            return DE_ACCESS;
        }
        file->position += count;
        file->host_position += count;
        if (file->position > file->size) {
            file->size = file->position;
        }
    }
    file->info &= (uint16_t)~INFO_NOT_WRITTEN;
    mirror_position(d, file);
    return 0;
}

DosStatus dos_int21_read(Dos *d, DosFrame *f)
{
    DosFile *file = dos_file_of_handle(d, dos_r16(f, X86_EBX));
    uint32_t got;
    unsigned e;
    if (file == NULL) {
        return dos_error(d, f, DE_HANDLE);
    }
    if (file->device == DOS_DEV_CON) {
        f->fn = dos_int21_read_con;
        return DOS_AGAIN;
    }
    e = dos_file_read(d, file, d->io, dos_r16(f, X86_ECX), &got);
    if (e != 0) {
        return dos_error(d, f, e);
    }
    dos_write_guest(d, dos_linear(f->r.ds, dos_r16(f, X86_EDX)), d->io, got);
    dos_set_r16(f, X86_EAX, got);
    return dos_ok(f);
}

DosStatus dos_int21_write(Dos *d, DosFrame *f)
{
    DosFile *file = dos_file_of_handle(d, dos_r16(f, X86_EBX));
    uint32_t count = dos_r16(f, X86_ECX);
    unsigned e;
    if (file == NULL) {
        return dos_error(d, f, DE_HANDLE);
    }
    if (file->device == DOS_DEV_CON) {
        f->fn = dos_int21_write_con;
        return DOS_AGAIN;
    }
    dos_read_guest(d, dos_linear(f->r.ds, dos_r16(f, X86_EDX)), d->io, count);
    e = dos_file_write(d, file, d->io, count);
    if (e != 0) {
        return dos_error(d, f, e);
    }
    dos_set_r16(f, X86_EAX, count);
    return dos_ok(f);
}

DosStatus dos_int21_seek(Dos *d, DosFrame *f)
{
    DosFile *file = dos_file_of_handle(d, dos_r16(f, X86_EBX));
    int64_t offset = (int32_t)(dos_r16(f, X86_ECX) << 16 | dos_r16(f, X86_EDX));
    int64_t base;
    if (file == NULL) {
        return dos_error(d, f, DE_HANDLE);
    }
    if (file->device != DOS_DEV_NONE) {
        dos_set_r16(f, X86_EAX, 0);
        dos_set_r16(f, X86_EDX, 0);
        return dos_ok(f);
    }
    switch (dos_r8(f, X86_AL)) {
    case 0: base = 0; break;
    case 1: base = file->position; break;
    case 2: {
        PlatFileInfo info;
        if (file->host != NULL && plat_file_stat(file->host, &info, NULL) == CORE_STATUS_OK) {
            file->size = info.size > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)info.size;
        }
        base = file->size;
        break;
    }
    default: return dos_error(d, f, DE_FUNCTION);
    }
    if (base + offset < 0 || base + offset > 0xFFFFFFFF) {
        return dos_error(d, f, DE_SEEK);
    }
    file->position = (uint32_t)(base + offset);
    mirror_position(d, file);
    dos_set_r16(f, X86_EAX, file->position & 0xFFFF);
    dos_set_r16(f, X86_EDX, file->position >> 16);
    return dos_ok(f);
}

/* ---- Opening ------------------------------------------------------------------ */

/* Gives a new handle for an SFT entry; the handle or -1 (error in *e). */
static int give_handle(Dos *d, DosFile *file, unsigned *e)
{
    int handle = free_handle(d);
    if (handle < 0) {
        *e = DE_TOO_MANY_FILES;
        return -1;
    }
    set_handle(d, (unsigned)handle, index_of(d, file));
    mirror(d, file);
    return handle;
}

static unsigned open_device(Dos *d, const DosPath *path, uint8_t mode, int *handle)
{
    unsigned e = 0;
    DosFile *file;
    int index;
    if (strchr(path->path + 1, '\\') != NULL && (e = dos_host_device_dir(d, path)) != 0) {
        return e;
    }
    index = dos_file_open_device(d, path->device);
    if (index < 0) {
        return DE_TOO_MANY_FILES;
    }
    file = &d->files[index];
    file->mode = mode;
    *handle = give_handle(d, file, &e);
    if (*handle < 0) {
        release(d, file);
    }
    return e;
}

/* Opens the host file at `host` (or one of the DOS's own files: the
 * entry's image) as a new handle. */
static unsigned open_host(Dos *d, const DosPath *path, const char *host, unsigned flags,
                          uint8_t mode, const DosEntry *entry, int *handle)
{
    DosFile *file = free_entry(d);
    PlatFileInfo info;
    unsigned e = 0;
    const char *last = strrchr(path->path, '\\') + 1;
    if (file == NULL) {
        return DE_TOO_MANY_FILES;
    }
    if (entry != NULL && entry->image != NULL) {
        file->image = entry->image;
        file->size = entry->size;
        file->date = entry->date;
        file->time = entry->time;
    } else if (plat_file_open(host, flags, &file->host, NULL) != CORE_STATUS_OK) {
        return DE_ACCESS;
    }
    file->refs = 1;
    file->device = DOS_DEV_NONE;
    file->mode = mode;
    file->drive = (uint8_t)path->drive;
    file->info = (uint16_t)(path->drive | INFO_NOT_WRITTEN);
    file->attr = entry != NULL ? entry->attr : DA_ARCHIVE;
    file->owner = d->psp;
    if (file->host != NULL && plat_file_stat(file->host, &info, NULL) == CORE_STATUS_OK) {
        file->size = info.size > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)info.size;
        dos_host_time(d, info.mtime_ns, &file->date, &file->time);
    }
    dos_name_to_fcb(last, file->name);
    *handle = give_handle(d, file, &e);
    if (*handle < 0) {
        release(d, file);
    }
    return e;
}

static unsigned access_flags(uint8_t mode, unsigned *flags)
{
    static const unsigned FLAGS[3] = { PLAT_FILE_READ, PLAT_FILE_WRITE,
                                       PLAT_FILE_READ | PLAT_FILE_WRITE };
    if ((mode & 0x07) > 2) {
        return DE_ACCESS_CODE;
    }
    *flags = FLAGS[mode & 0x07];
    return 0;
}

/* Opens an existing file. */
static unsigned open_existing(Dos *d, const DosPath *path, uint8_t mode, int *handle)
{
    CoreStrBuf host;
    DosEntry entry;
    unsigned flags = 0;
    unsigned e = access_flags(mode, &flags);
    if (e != 0) {
        return e;
    }
    if (path->device != DOS_DEV_NONE) {
        return open_device(d, path, mode, handle);
    }
    if (path->wild) {
        return DE_FILE_NOT_FOUND;
    }
    core_strbuf_init(&host);
    e = dos_host_find(d, path, &host, &entry);
    if (e == 0 && (entry.attr & DA_DIRECTORY)) {
        e = DE_ACCESS;
    }
    if (e == 0 && (flags & PLAT_FILE_WRITE) && (entry.fixed || (entry.attr & DA_READ_ONLY))) {
        e = DE_ACCESS;
    }
    if (e == 0) {
        e = open_host(d, path, host.data, flags, mode, &entry, handle);
    }
    core_strbuf_fini(&host);
    return e;
}

/* Creates (or empties) a file; with `fresh`, it must not exist. */
static unsigned create(Dos *d, const DosPath *path, unsigned attr, bool fresh, int *handle,
                       bool *existed)
{
    CoreStrBuf host;
    DosEntry entry;
    bool exists = false;
    unsigned e;
    if (path->device != DOS_DEV_NONE) {
        return open_device(d, path, 0x02, handle);
    }
    core_strbuf_init(&host);
    e = dos_host_target(d, path, &host, &exists, &entry);
    if (e == 0 && exists) {
        e = fresh ? DE_EXISTS
                  : (entry.attr & (DA_DIRECTORY | DA_READ_ONLY)) ? DE_ACCESS : 0;
    }
    if (e == 0 && (attr & (DA_DIRECTORY | DA_LABEL))) {
        e = DE_ACCESS;
    }
    if (e == 0) {
        unsigned flags = PLAT_FILE_READ | PLAT_FILE_WRITE | PLAT_FILE_CREATE | PLAT_FILE_TRUNCATE |
                         (fresh ? PLAT_FILE_EXCLUSIVE : 0);
        e = open_host(d, path, host.data, flags, 0x02, NULL, handle);
    }
    if (e == 0) {
        if (!exists) {
            dos_host_added(d, host.data, strrchr(path->path, '\\') + 1, false);
        }
        if (attr & DA_READ_ONLY) {
            plat_file_set_read_only(host.data, true, NULL);
        }
        DosFile *file = dos_file_of_handle(d, (unsigned)*handle);
        file->attr = (uint8_t)((attr & 0x27) | DA_ARCHIVE);
        mirror(d, file);
    }
    if (existed != NULL) {
        *existed = exists;
    }
    core_strbuf_fini(&host);
    return e;
}

static unsigned parse_dx(Dos *d, DosFrame *f, DosPath *path)
{
    return dos_path_parse(d, dos_linear(f->r.ds, dos_r16(f, X86_EDX)), path);
}

static DosStatus handle_result(Dos *d, DosFrame *f, unsigned e, int handle)
{
    if (e != 0) {
        return dos_error(d, f, e);
    }
    dos_set_r16(f, X86_EAX, (unsigned)handle);
    return dos_ok(f);
}

DosStatus dos_int21_open(Dos *d, DosFrame *f)
{
    DosPath path;
    int handle = -1;
    unsigned e = parse_dx(d, f, &path);
    if (e == 0) {
        e = open_existing(d, &path, (uint8_t)dos_r8(f, X86_AL), &handle);
    }
    return handle_result(d, f, e, handle);
}

DosStatus dos_int21_create(Dos *d, DosFrame *f)
{
    DosPath path;
    int handle = -1;
    unsigned e = parse_dx(d, f, &path);
    if (e == 0) {
        e = create(d, &path, dos_r16(f, X86_ECX), false, &handle, NULL);
    }
    return handle_result(d, f, e, handle);
}

DosStatus dos_int21_create_new(Dos *d, DosFrame *f)
{
    DosPath path;
    int handle = -1;
    unsigned e = parse_dx(d, f, &path);
    if (e == 0) {
        e = create(d, &path, dos_r16(f, X86_ECX), true, &handle, NULL);
    }
    return handle_result(d, f, e, handle);
}

DosStatus dos_int21_create_temp(Dos *d, DosFrame *f)
{
    uint32_t at = dos_linear(f->r.ds, dos_r16(f, X86_EDX));
    char text[128];
    size_t len;
    unsigned tries;
    if (!dos_read_string(d, at, text, sizeof(text) - 9)) {
        return dos_error(d, f, DE_PATH_NOT_FOUND);
    }
    len = strlen(text);
    if (len > 0 && text[len - 1] != '\\' && text[len - 1] != '/' && text[len - 1] != ':') {
        text[len++] = '\\';
    }
    for (tries = 0; tries < 1000; tries++) {
        DosPath path;
        int handle = -1;
        unsigned e;
        sprintf(text + len, "%08X", (unsigned)(0x51000000u + ++d->temp_counter));
        e = dos_path_parse_text(d, text, &path);
        if (e == 0) {
            e = create(d, &path, dos_r16(f, X86_ECX), true, &handle, NULL);
        }
        if (e != DE_EXISTS) {
            if (e == 0) {
                dos_write_guest(d, at, text, (uint32_t)strlen(text) + 1);
            }
            return handle_result(d, f, e, handle);
        }
    }
    return dos_error(d, f, DE_ACCESS);
}

DosStatus dos_int21_open_ext(Dos *d, DosFrame *f)
{
    DosPath path;
    int handle = -1;
    unsigned action = dos_r16(f, X86_EDX);
    unsigned mode = dos_r8(f, X86_BL);
    unsigned e = dos_path_parse(d, dos_linear(f->r.ds, dos_r16(f, X86_ESI)), &path);
    unsigned taken = 1;
    bool existed = false;
    if (e == 0) {
        e = open_existing(d, &path, (uint8_t)mode, &handle);
        if (e == 0 && (action & 0x0F) == 0x00) {
            dos_int21_close_handle(d, (unsigned)handle);
            e = DE_EXISTS;
        } else if (e == 0 && (action & 0x0F) == 0x02) {
            dos_int21_close_handle(d, (unsigned)handle);
            e = create(d, &path, dos_r16(f, X86_ECX), false, &handle, &existed);
            taken = 3;
        } else if (e == DE_FILE_NOT_FOUND && (action & 0xF0) == 0x10) {
            e = create(d, &path, dos_r16(f, X86_ECX), true, &handle, &existed);
            taken = 2;
        }
    }
    if (e == 0) {
        DosFile *file = dos_file_of_handle(d, (unsigned)handle);
        file->mode = (uint8_t)mode;
        mirror(d, file);
        dos_set_r16(f, X86_ECX, taken);
    }
    return handle_result(d, f, e, handle);
}

void dos_int21_close_handle(Dos *d, unsigned handle)
{
    DosFile *file = dos_file_of_handle(d, handle);
    if (file != NULL) {
        release(d, file);
        set_handle(d, handle, 0xFF);
    }
}

DosStatus dos_int21_close(Dos *d, DosFrame *f)
{
    unsigned handle = dos_r16(f, X86_EBX);
    if (dos_file_of_handle(d, handle) == NULL) {
        return dos_error(d, f, DE_HANDLE);
    }
    dos_int21_close_handle(d, handle);
    return dos_ok(f);
}

DosStatus dos_int21_dup(Dos *d, DosFrame *f)
{
    DosFile *file = dos_file_of_handle(d, dos_r16(f, X86_EBX));
    int handle;
    unsigned e = 0;
    if (file == NULL) {
        return dos_error(d, f, DE_HANDLE);
    }
    handle = give_handle(d, file, &e);
    if (handle >= 0) {
        file->refs++;
        mirror(d, file);
    }
    return handle_result(d, f, e, handle);
}

DosStatus dos_int21_dup2(Dos *d, DosFrame *f)
{
    DosFile *file = dos_file_of_handle(d, dos_r16(f, X86_EBX));
    unsigned to = dos_r16(f, X86_ECX), size;
    dos_jft(d, d->psp, &size);
    if (file == NULL || to >= size) {
        return dos_error(d, f, DE_HANDLE);
    }
    if (dos_file_of_handle(d, to) != file) {
        file->refs++;   /* before closing `to`: it may be the same entry */
        dos_int21_close_handle(d, to);
        set_handle(d, to, index_of(d, file));
        mirror(d, file);
    }
    return dos_ok(f);
}

DosStatus dos_int21_handle_count(Dos *d, DosFrame *f)
{
    unsigned wanted = dos_r16(f, X86_EBX), size, i;
    uint32_t old = dos_jft(d, d->psp, &size);
    uint16_t seg, largest;
    unsigned e;
    if (wanted <= size) {
        return dos_ok(f);
    }
    e = dos_mem_alloc(d, (uint16_t)((wanted + 15) / 16), d->psp, &seg, &largest);
    if (e != 0) {
        return dos_error(d, f, e);
    }
    for (i = 0; i < wanted; i++) {
        dos_poke8(d, dos_linear(seg, i), i < size ? dos_peek8(d, old + i) : 0xFF);
    }
    dos_poke16(d, dos_linear(d->psp, 0x32), wanted);
    dos_poke32(d, dos_linear(d->psp, 0x34), (uint32_t)seg << 16);
    return dos_ok(f);
}

DosStatus dos_int21_commit(Dos *d, DosFrame *f)
{
    return dos_file_of_handle(d, dos_r16(f, X86_EBX)) != NULL ? dos_ok(f)
                                                               : dos_error(d, f, DE_HANDLE);
}

DosStatus dos_int21_file_time(Dos *d, DosFrame *f)
{
    DosFile *file = dos_file_of_handle(d, dos_r16(f, X86_EBX));
    if (file == NULL) {
        return dos_error(d, f, DE_HANDLE);
    }
    switch (dos_r8(f, X86_AL)) {
    case 0:
        dos_set_r16(f, X86_ECX, file->time);
        dos_set_r16(f, X86_EDX, file->date);
        return dos_ok(f);
    case 1:
        if (file->device == DOS_DEV_NONE) {
            file->time = (uint16_t)dos_r16(f, X86_ECX);
            file->date = (uint16_t)dos_r16(f, X86_EDX);
            file->time_set = true;
            mirror(d, file);
        }
        return dos_ok(f);
    default:
        return dos_error(d, f, DE_FUNCTION);
    }
}

/* ---- Directory entries ------------------------------------------------------ */

/* Finds an existing entry for a change: not one that cannot change (a
 * read-only mount, a mount point, the DOS's own). */
static unsigned find_for_change(Dos *d, const DosPath *path, CoreStrBuf *host, DosEntry *entry)
{
    unsigned e;
    if (path->wild || path->device != DOS_DEV_NONE) {
        return DE_FILE_NOT_FOUND;
    }
    e = dos_host_find(d, path, host, entry);
    return e == 0 && entry->fixed ? DE_ACCESS : e;
}

DosStatus dos_int21_delete(Dos *d, DosFrame *f)
{
    DosPath path;
    DosEntry entry;
    CoreStrBuf host;
    unsigned e = parse_dx(d, f, &path);
    core_strbuf_init(&host);
    if (e == 0) {
        e = find_for_change(d, &path, &host, &entry);
    }
    if (e == 0 && (entry.attr & (DA_DIRECTORY | DA_READ_ONLY))) {
        e = DE_ACCESS;
    }
    if (e == 0 && plat_file_remove(host.data, NULL) != CORE_STATUS_OK) {
        e = DE_ACCESS;
    }
    if (e == 0) {
        dos_host_removed(d, host.data);
    }
    core_strbuf_fini(&host);
    return e != 0 ? dos_error(d, f, e) : dos_ok(f);
}

DosStatus dos_int21_attributes(Dos *d, DosFrame *f)
{
    DosPath path;
    DosEntry entry;
    CoreStrBuf host;
    unsigned op = dos_r8(f, X86_AL);
    unsigned attr = dos_r16(f, X86_ECX);
    unsigned e = parse_dx(d, f, &path);
    if (op > 1) {
        return dos_error(d, f, DE_FUNCTION);
    }
    core_strbuf_init(&host);
    if (e == 0 && path.device != DOS_DEV_NONE) {
        e = dos_host_device_dir(d, &path);
        entry.attr = 0;
    } else if (e == 0) {
        e = path.wild ? DE_FILE_NOT_FOUND
            : op == 1 ? find_for_change(d, &path, &host, &entry)
                      : dos_host_find(d, &path, &host, &entry);
    }
    if (e == 0 && op == 1) {
        if ((attr & (DA_DIRECTORY | DA_LABEL)) || path.device != DOS_DEV_NONE) {
            e = DE_ACCESS;
        } else if (!(entry.attr & DA_DIRECTORY) &&
                   plat_file_set_read_only(host.data, (attr & DA_READ_ONLY) != 0, NULL) !=
                       CORE_STATUS_OK) {
            e = DE_ACCESS;
        }
    }
    core_strbuf_fini(&host);
    if (e != 0) {
        return dos_error(d, f, e);
    }
    if (op == 0) {
        dos_set_r16(f, X86_ECX, entry.attr);
        dos_set_r16(f, X86_EAX, entry.attr);
    }
    return dos_ok(f);
}

DosStatus dos_int21_mkdir(Dos *d, DosFrame *f)
{
    DosPath path;
    DosEntry entry;
    CoreStrBuf host;
    bool exists = false;
    unsigned e = parse_dx(d, f, &path);
    core_strbuf_init(&host);
    if (e == 0 && path.device != DOS_DEV_NONE) {
        e = DE_ACCESS;
    }
    if (e == 0) {
        e = dos_host_target(d, &path, &host, &exists, &entry);
    }
    if (e == 0 && (exists || plat_dir_create(host.data, NULL) != CORE_STATUS_OK)) {
        e = DE_ACCESS;
    }
    if (e == 0) {
        dos_host_added(d, host.data, strrchr(path.path, '\\') + 1, true);
    }
    core_strbuf_fini(&host);
    return e != 0 ? dos_error(d, f, e) : dos_ok(f);
}

DosStatus dos_int21_rmdir(Dos *d, DosFrame *f)
{
    DosPath path;
    DosEntry entry;
    CoreStrBuf host;
    unsigned e = parse_dx(d, f, &path);
    core_strbuf_init(&host);
    if (e == 0 && strcmp(path.path, "\\") == 0) {
        e = DE_ACCESS;
    }
    if (e == 0 && strcmp(path.path, d->drives[path.drive].cwd) == 0) {
        e = DE_CURRENT_DIR;
    }
    if (e == 0) {
        e = find_for_change(d, &path, &host, &entry);
        if (e == DE_FILE_NOT_FOUND || (e == 0 && !(entry.attr & DA_DIRECTORY))) {
            e = DE_PATH_NOT_FOUND;
        }
    }
    if (e == 0 && plat_dir_remove(host.data, NULL) != CORE_STATUS_OK) {
        e = DE_ACCESS;
    }
    if (e == 0) {
        dos_host_removed(d, host.data);
    }
    core_strbuf_fini(&host);
    return e != 0 ? dos_error(d, f, e) : dos_ok(f);
}

DosStatus dos_int21_rename(Dos *d, DosFrame *f)
{
    DosPath from, to;
    DosEntry entry, target;
    CoreStrBuf old_host, new_host;
    bool exists = false;
    unsigned e = parse_dx(d, f, &from);
    if (e == 0) {
        e = dos_path_parse(d, dos_linear(f->r.es, dos_r16(f, X86_EDI)), &to);
    }
    if (e == 0 && from.drive != to.drive) {
        e = DE_DEVICE;
    }
    core_strbuf_init(&old_host);
    core_strbuf_init(&new_host);
    if (e == 0) {
        e = find_for_change(d, &from, &old_host, &entry);
    }
    if (e == 0 && to.device != DOS_DEV_NONE) {
        e = DE_ACCESS;
    }
    if (e == 0) {
        e = dos_host_target(d, &to, &new_host, &exists, &target);
    }
    if (e == 0 && (exists || plat_file_rename(old_host.data, new_host.data, NULL) !=
                                 CORE_STATUS_OK)) {
        e = DE_ACCESS;
    }
    if (e == 0) {
        dos_host_removed(d, old_host.data);
        dos_host_added(d, new_host.data, strrchr(to.path, '\\') + 1,
                       (entry.attr & DA_DIRECTORY) != 0);
    }
    core_strbuf_fini(&old_host);
    core_strbuf_fini(&new_host);
    return e != 0 ? dos_error(d, f, e) : dos_ok(f);
}

DosStatus dos_int21_free_space(Dos *d, DosFrame *f)
{
    unsigned drive = dos_r8(f, X86_DL);
    drive = drive == 0 ? d->drive : drive - 1;
    if (!dos_drive_valid(d, drive)) {
        dos_set_r16(f, X86_EAX, 0xFFFF);
        return DOS_DONE;
    }
    dos_set_r16(f, X86_EAX, 64);       /* sectors per cluster: 32 KB clusters */
    dos_set_r16(f, X86_EBX, 32768);    /* free clusters: 1 GB */
    dos_set_r16(f, X86_ECX, 512);
    dos_set_r16(f, X86_EDX, 65535);    /* clusters: 2 GB */
    return DOS_DONE;
}

/* ---- IOCTL ------------------------------------------------------------------- */

DosStatus dos_int21_ioctl(Dos *d, DosFrame *f)
{
    unsigned op = dos_r8(f, X86_AL);
    DosFile *file = op <= 0x07 || op == 0x0A ? dos_file_of_handle(d, dos_r16(f, X86_EBX)) : NULL;
    unsigned drive = dos_r8(f, X86_BL);
    drive = drive == 0 ? d->drive : drive - 1;
    if ((op <= 0x07 || op == 0x0A) && file == NULL) {
        return dos_error(d, f, DE_HANDLE);
    }
    switch (op) {
    case 0x00:
        dos_set_r16(f, X86_EDX, file->info);
        return dos_ok(f);
    case 0x01:
        if (!(file->info & INFO_DEVICE) || dos_r8(f, X86_DH) != 0) {
            return dos_error(d, f, DE_FUNCTION);
        }
        file->info = (uint16_t)((file->info & ~INFO_RAW) | (dos_r8(f, X86_DL) & INFO_RAW));
        mirror(d, file);
        return dos_ok(f);
    case 0x06:
        if (file->device == DOS_DEV_CON) {
            dos_set_r8(f, X86_AL, d->con_scan != 0 || d->con_line_at < d->con_line_len ||
                                          dos_peek16(d, 0x41A) != dos_peek16(d, 0x41C)
                                      ? 0xFF : 0x00);
        } else {
            dos_set_r8(f, X86_AL, file->device == DOS_DEV_NONE && file->position < file->size
                                      ? 0xFF : 0x00);
        }
        return dos_ok(f);
    case 0x07:
        dos_set_r8(f, X86_AL, 0xFF);
        return dos_ok(f);
    case 0x08:
        if (!dos_drive_valid(d, drive)) {
            return dos_error(d, f, DE_DRIVE);
        }
        dos_set_r16(f, X86_EAX, 1);   /* fixed */
        return dos_ok(f);
    case 0x09:
        if (!dos_drive_valid(d, drive)) {
            return dos_error(d, f, DE_DRIVE);
        }
        dos_set_r16(f, X86_EDX, 0);   /* local */
        return dos_ok(f);
    case 0x0A:
        dos_set_r16(f, X86_EDX, file->info & INFO_DEVICE ? file->info : 0);
        return dos_ok(f);
    case 0x0B:
        return dos_ok(f);
    case 0x0E:
    case 0x0F:
        if (!dos_drive_valid(d, drive)) {
            return dos_error(d, f, DE_DRIVE);
        }
        dos_set_r8(f, X86_AL, 0);   /* one letter per drive */
        return dos_ok(f);
    default:
        return dos_error(d, f, DE_FUNCTION);
    }
}

/* ---- Programs --------------------------------------------------------------- */

unsigned dos_file_load(Dos *d, const DosPath *path, uint8_t **data, size_t *size)
{
    CoreStrBuf host;
    DosEntry entry;
    unsigned e;
    *data = NULL;
    *size = 0;
    if (path->wild || path->device != DOS_DEV_NONE) {
        return DE_FILE_NOT_FOUND;
    }
    core_strbuf_init(&host);
    e = dos_host_find(d, path, &host, &entry);
    if (e == 0 && (entry.attr & DA_DIRECTORY)) {
        e = DE_ACCESS;
    }
    if (e == 0 && entry.image != NULL) {
        *data = (uint8_t *)core_alloc(entry.size > 0 ? entry.size : 1);
        memcpy(*data, entry.image, entry.size);
        *size = entry.size;
    } else if (e == 0 &&
               plat_file_read_all(host.data, (char **)data, size, NULL) != CORE_STATUS_OK) {
        e = DE_ACCESS;
    }
    core_strbuf_fini(&host);
    return e;
}
