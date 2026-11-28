/*
 * Windows shared memory: a file mapping backed by the paging file, without
 * a name (nothing reaches it but its handles), given to a child by handle
 * inheritance (see plat/shared.h). The handle's text is "<handle>:<size>":
 * a mapping does not say its exact size.
 */
#include "plat/shared.h"

#include "core/alloc.h"
#include "plat/win/win_shared.h"

#include <stdio.h>
#include <stdlib.h>

struct PlatShared {
    HANDLE mapping;
    void  *data;
    size_t size;
};

static CoreStatus map(HANDLE mapping, size_t size, PlatShared **out, CoreError *err)
{
    void *data = MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, size);
    PlatShared *s;
    if (data == NULL) {
        CoreStatus status = win_last_error(err, "cannot map", "shared memory");
        CloseHandle(mapping);
        return status;
    }
    s = CORE_NEW(PlatShared);
    s->mapping = mapping;
    s->data = data;
    s->size = size;
    *out = s;
    return CORE_STATUS_OK;
}

CoreStatus plat_shared_create(size_t size, PlatShared **out, CoreError *err)
{
    /* zeroed by the system; not inherited until a child is started with it */
    HANDLE mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE,
                                        (DWORD)((uint64_t)size >> 32), (DWORD)size, NULL);
    *out = NULL;
    if (mapping == NULL) {
        return win_last_error(err, "cannot create", "shared memory");
    }
    return map(mapping, size, out, err);
}

CoreStatus plat_shared_open(const char *handle, PlatShared **out, CoreError *err)
{
    char *end = NULL;
    unsigned long long value = strtoull(handle, &end, 10);
    unsigned long long size = end != handle && *end == ':' ? strtoull(end + 1, &end, 10) : 0;
    HANDLE mapping = (HANDLE)(uintptr_t)value;
    *out = NULL;
    if (size == 0 || *end != '\0' || value == 0) {
        return core_error_set(err, CORE_STATUS_NOT_FOUND, "no shared memory '%s'", handle);
    }
    SetHandleInformation(mapping, HANDLE_FLAG_INHERIT, 0);   /* not for the programs it starts */
    return map(mapping, (size_t)size, out, err);
}

void plat_shared_destroy(PlatShared *s)
{
    if (s != NULL) {
        UnmapViewOfFile(s->data);
        CloseHandle(s->mapping);
        core_free(s);
    }
}

void *plat_shared_data(const PlatShared *s) { return s->data; }
size_t plat_shared_size(const PlatShared *s) { return s->size; }

void plat_shared_handle(const PlatShared *s, char out[32])
{
    snprintf(out, 32, "%llu:%llu", (unsigned long long)(uintptr_t)s->mapping,
             (unsigned long long)s->size);
}

HANDLE win_shared_handle(const PlatShared *s) { return s->mapping; }
