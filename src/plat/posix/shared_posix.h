/*
 * plat/posix/shared_posix.h - The descriptor of shared memory, for the
 * process backend (a child keeps the descriptors it is given).
 */
#ifndef PLAT_POSIX_SHARED_POSIX_H
#define PLAT_POSIX_SHARED_POSIX_H

#include "plat/shared.h"

int plat_shared_fd(const PlatShared *shared);

#endif /* PLAT_POSIX_SHARED_POSIX_H */
