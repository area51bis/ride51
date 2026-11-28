#define _POSIX_C_SOURCE 200809L

#include "plat/posix/posix_error.h"

#include <errno.h>
#include <string.h>

static CoreStatus status_from_errno(int errnum)
{
    switch (errnum) {
    case ENOENT:
    case ENOTDIR:
        return CORE_STATUS_NOT_FOUND;
    case EACCES:
    case EPERM:
    case EROFS:
        return CORE_STATUS_ACCESS_DENIED;
    case EEXIST:
    case ENOTEMPTY:
        return CORE_STATUS_ALREADY_EXISTS;
    case ENOMEM:
        return CORE_STATUS_OUT_OF_MEMORY;
    case EINVAL:
    case ENAMETOOLONG:
        return CORE_STATUS_INVALID_ARGUMENT;
    case EFBIG:
    case EMFILE:
    case ENFILE:
    case ENOSPC:
        return CORE_STATUS_LIMIT_EXCEEDED;
    case ETIMEDOUT:
        return CORE_STATUS_TIMEOUT;
    default:
        return CORE_STATUS_IO_ERROR;
    }
}

CoreStatus posix_error_at(CoreError *err, int errnum, const char *what, const char *subject,
                          const char *file, int line)
{
    char reason[128];

    /* POSIX strerror_r (XSI variant with _POSIX_C_SOURCE) is thread-safe. */
    if (strerror_r(errnum, reason, sizeof reason) != 0) {
        reason[0] = '\0';
    }
    return core_error_set_at(err, status_from_errno(errnum), file, line, "%s '%s': %s (errno %d)",
                             what, subject ? subject : "", reason, errnum);
}
