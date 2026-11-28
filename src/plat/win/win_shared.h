/*
 * plat/win/win_shared.h - The handle of shared memory, for the process
 * backend (a child inherits the handles it is given).
 */
#ifndef PLAT_WIN_WIN_SHARED_H
#define PLAT_WIN_WIN_SHARED_H

#include "plat/shared.h"
#include "plat/win/win_internal.h"

HANDLE win_shared_handle(const PlatShared *shared);

#endif /* PLAT_WIN_WIN_SHARED_H */
