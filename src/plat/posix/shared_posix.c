/*
 * plat/posix/shared_posix.c - Shared memory as an anonymous file (memfd on
 * Linux; elsewhere a POSIX shared memory object unlinked at once), mapped
 * and inherited by its descriptor (see plat/shared.h).
 */
#if defined(__linux__)
#  define _GNU_SOURCE
#else
#  define _POSIX_C_SOURCE 200809L
#endif

#include "plat/shared.h"

#include "core/alloc.h"
#include "plat/posix/posix_error.h"
#include "plat/posix/shared_posix.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

struct PlatShared {
    int    fd;
    void  *data;
    size_t size;
};

/* An anonymous file, closed on exec (only the child it is given to keeps it). */
static int anonymous_file(void)
{
#if defined(__linux__)
    return memfd_create("ride51", MFD_CLOEXEC);
#else
    char name[64];
    int  fd;
    snprintf(name, sizeof(name), "/ride51-%ld-%p", (long)getpid(), (void *)&name);
    fd = shm_open(name, O_RDWR | O_CREAT | O_EXCL, 0600);
    if (fd >= 0) {
        shm_unlink(name);   /* nothing left with a name */
        fcntl(fd, F_SETFD, FD_CLOEXEC);
    }
    return fd;
#endif
}

static CoreStatus map(int fd, size_t size, PlatShared **out, CoreError *err)
{
    void *data = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    PlatShared *s;
    if (data == MAP_FAILED) {
        CoreStatus status = posix_error(err, errno, "cannot map", "shared memory");
        close(fd);
        return status;
    }
    s = CORE_NEW(PlatShared);
    s->fd = fd;
    s->data = data;
    s->size = size;
    *out = s;
    return CORE_STATUS_OK;
}

CoreStatus plat_shared_create(size_t size, PlatShared **out, CoreError *err)
{
    int fd = anonymous_file();
    *out = NULL;
    if (fd < 0) {
        return posix_error(err, errno, "cannot create", "shared memory");
    }
    if (ftruncate(fd, (off_t)size) != 0) {
        CoreStatus status = posix_error(err, errno, "cannot size", "shared memory");
        close(fd);
        return status;
    }
    return map(fd, size, out, err);
}

CoreStatus plat_shared_open(const char *handle, PlatShared **out, CoreError *err)
{
    char       *end = NULL;
    long        fd = strtol(handle, &end, 10);
    struct stat st;   /* its size: macOS's shared memory has no lseek */
    off_t       size = end != handle && *end == '\0' && fd >= 0 && fstat((int)fd, &st) == 0
                           ? st.st_size : -1;
    *out = NULL;
    if (size <= 0) {
        core_error_set(err, CORE_STATUS_NOT_FOUND, "no shared memory '%s'", handle);
        return CORE_STATUS_NOT_FOUND;
    }
    fcntl((int)fd, F_SETFD, FD_CLOEXEC);   /* not for the programs it starts */
    return map((int)fd, (size_t)size, out, err);
}

void plat_shared_destroy(PlatShared *s)
{
    if (s != NULL) {
        munmap(s->data, s->size);
        close(s->fd);
        core_free(s);
    }
}

void *plat_shared_data(const PlatShared *s) { return s->data; }
size_t plat_shared_size(const PlatShared *s) { return s->size; }

void plat_shared_handle(const PlatShared *s, char out[32])
{
    snprintf(out, 32, "%d", s->fd);
}

int plat_shared_fd(const PlatShared *s) { return s->fd; }
