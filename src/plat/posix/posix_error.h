/*
 * plat/posix/posix_error.h - errno -> CoreStatus mapping shared by POSIX backends.
 */
#ifndef PLAT_POSIX_ERROR_H
#define PLAT_POSIX_ERROR_H

#include "core/status.h"

/* Maps `errnum` to an CoreStatus and fills `err` with "<what> '<subject>': <reason>". */
CoreStatus posix_error_at(CoreError *err, int errnum, const char *what, const char *subject,
                          const char *file, int line);

#define posix_error(err, errnum, what, subject) \
    posix_error_at((err), (errnum), (what), (subject), __FILE__, __LINE__)

#endif /* PLAT_POSIX_ERROR_H */
