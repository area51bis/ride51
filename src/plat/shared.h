/*
 * plat/shared.h - Memory shared with a program this one starts (the IDE
 * and its emulators' screens, D-050, D-051).
 *
 * Anonymous: nothing is named in the file system, nothing is written to
 * disk (D-029), and it goes away with the last program that maps it. The
 * creator gives it to a child it starts (PlatProcessDesc.shared), and
 * tells the child its handle as text (an argument), which the child opens.
 * No other program can reach it.
 *
 * Thread-safety: the mapping is plain memory; what is in it says how it is
 * shared (core/atomic.h between the two programs).
 */
#ifndef PLAT_SHARED_H
#define PLAT_SHARED_H

#include "core/status.h"

CORE_EXTERN_C_BEGIN

typedef struct PlatShared PlatShared;

/* `size` bytes, zeroed, mapped here. */
CoreStatus plat_shared_create(size_t size, PlatShared **out, CoreError *err);
/* In the child: the memory `handle` (plat_shared_handle's text) names, all of it. */
CoreStatus plat_shared_open(const char *handle, PlatShared **out, CoreError *err);
/* Unmaps it (the other program keeps its mapping). NULL is ignored. */
void       plat_shared_destroy(PlatShared *shared);

void  *plat_shared_data(const PlatShared *shared);
size_t plat_shared_size(const PlatShared *shared);
/* The text a child opens it by (valid in a child started with it). */
void   plat_shared_handle(const PlatShared *shared, char out[32]);

CORE_EXTERN_C_END

#endif /* PLAT_SHARED_H */
