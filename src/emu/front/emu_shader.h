/*
 * emu/front/emu_shader.h - A shader's parameters (D-135), as its file declares them.
 *
 * A shader of data/shaders declares what can be adjusted in it, one line each, as RetroArch's
 * shaders do:
 *
 *   #pragma parameter ID "Label" DEFAULT MINIMUM MAXIMUM STEP ["Name" ...]
 *
 * ID is the uniform float the value goes to (letters, digits, '_'); the label may have a
 * mnemonic ('&'). With names (ours, not RetroArch's), the parameter is a choice: a name for
 * each value from the minimum to the maximum by the step. GLSL ignores the pragmas.
 *
 * Thread-safety: plain values and pure functions.
 */
#ifndef EMU_FRONT_EMU_SHADER_H
#define EMU_FRONT_EMU_SHADER_H

#include "core/status.h"

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EMU_SHADER_PARAMS_MAX 12
#define EMU_SHADER_NAMES_MAX  8

typedef struct EmuShaderParam {
    char  id[32];      /* its uniform's name */
    char  label[48];   /* "Scan &lines" */
    float def, min, max, step;
    int   names;       /* a choice's names (name[i]: min + i * step); 0: a number */
    char  name[EMU_SHADER_NAMES_MAX][32];
} EmuShaderParam;

typedef struct EmuShaderParams {
    EmuShaderParam param[EMU_SHADER_PARAMS_MAX];
    int            count;
} EmuShaderParams;

/* The parameters `text` declares (`name` for messages: "shaders/crt.glsl"); false and why
 * (its line) if one is wrong: its fields, a minimum over the maximum, a default outside, a step
 * not over 0, an id twice, too many, or a choice's names not one a value. */
bool emu_shader_params(EmuShaderParams *out, const char *name, const char *text,
                       CoreError *err);
/* `value` within the parameter's range, on its nearest step. */
float emu_shader_param_fit(const EmuShaderParam *p, float value);
/* The steps from its minimum to its maximum (a choice: its names less one). */
int emu_shader_param_steps(const EmuShaderParam *p);
/* The parameter of `params` named `id`, or -1. */
int emu_shader_param_index(const EmuShaderParams *params, const char *id);

#ifdef __cplusplus
}
#endif

#endif /* EMU_FRONT_EMU_SHADER_H */
