/*
 * core/template.h - Text with ${name} variables (05 §7): the argument and
 * environment templates of toolchain profiles ("-fe=${dir}/${stem}.exe").
 *
 * Syntax: "${name}" is replaced with the variable's value, which the
 * caller's lookup gives; "$$" is one '$'; any other '$' is itself. Names
 * are any characters but '}' ("env:PATH" is a name).
 *
 * Thread-safety: none needed (pure function over caller data).
 */
#ifndef CORE_TEMPLATE_H
#define CORE_TEMPLATE_H

#include "core/status.h"
#include "core/str.h"

CORE_EXTERN_C_BEGIN

/* Appends the value of variable `name` to `out`; false if there is none. */
typedef bool (*CoreTemplateLookupFn)(CoreStr name, CoreStrBuf *out, void *user);

/* Appends `text` with its variables replaced to `out`. An unknown variable
 * gives CORE_STATUS_NOT_FOUND, a "${" without its '}' CORE_STATUS_PARSE_ERROR;
 * `out` then holds what was expanded before. */
CoreStatus core_template_expand(CoreStr text, CoreTemplateLookupFn lookup, void *user,
                                CoreStrBuf *out, CoreError *err);

CORE_EXTERN_C_END

#endif /* CORE_TEMPLATE_H */
