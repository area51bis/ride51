/*
 * plat/common/gl_present.h - A window drawn by OpenGL (D-135 phase 2), the
 * same on every system: the window's framebuffer one texture, the
 * picture (plat_window_set_picture) another, drawn under it where the
 * framebuffer holds PLAT_PICTURE_HOLE.
 *
 * OpenGL is the system's, loaded when first asked (no link to it): its
 * functions come from the backend's get_proc (glXGetProcAddress,
 * wglGetProcAddress, macOS's framework), and a system without it keeps the
 * software path.
 * The calls are OpenGL 2.1's with GLSL 1.10 (a 10-year-old PC's, virtual
 * machines' Mesa, macOS's legacy profile). The tube
 * (plat_window_set_tube) also needs framebuffer objects (OpenGL 3.0,
 * ARB_framebuffer_object): each new picture drawn through it into one of
 * two textures of its size, the other the one before; without them the
 * picture goes to the shader as it is.
 *
 * Use: the backend makes the window's context current, then calls these;
 * it swaps the buffers after gl_present_draw.
 *
 * Global state: the function table, loaded once (documented exception).
 * Thread-safety: the UI thread only.
 */
#ifndef PLAT_COMMON_GL_PRESENT_H
#define PLAT_COMMON_GL_PRESENT_H

#include "plat/display.h"

CORE_EXTERN_C_BEGIN

typedef void *(*PlatGlGetProc)(const char *name);

/* Loads the functions (once; later calls give the first answer). False and why in `err` if
 * one is missing. */
bool plat_gl_load(PlatGlGetProc get_proc, CoreError *err);

#define GL_PRESENT_VALUES 32

typedef struct GlPresent {
    unsigned ui_texture, picture_texture, ui_program, picture_program, corners;
    unsigned shader;                        /* the picture's own program, or 0: the built-in */
    struct {
        char  name[32];
        float value;
    } values[GL_PRESENT_VALUES];            /* its uniforms (plat_window_set_shader_value) */
    int      value_count;
    int      ui_width, ui_height;           /* the framebuffer texture's size (0: none) */
    int      picture_width, picture_height; /* the picture texture's (0: none) */
    PlatRect place;                         /* where the picture goes (empty: none) */
    /* the tube: its program, framebuffer, its two textures (the one drawn last: tube_now),
     * whether that one holds a picture of this size yet; the tube's color and persistence */
    unsigned tube_program, tube_framebuffer, tube_texture[2];
    int      tube_now;
    bool     tube_held;
    float    tint[3];
    bool     mono;
    float    persistence;
} GlPresent;

/* Its textures and programs, in the current context; false and why if the shaders do not
 * compile (the window then stays software). */
bool gl_present_init(GlPresent *p, CoreError *err);
void gl_present_fini(GlPresent *p);
/* The framebuffer's rectangles (NULL: the whole of it) into its texture; a new size uploads
 * the whole. */
void gl_present_update(GlPresent *p, const PlatFramebuffer *fb, const PlatRect *rects,
                       size_t count);
/* The picture into its texture (NULL: none). */
void gl_present_picture(GlPresent *p, const PlatPicture *picture);
/* The picture's fragment shader (NULL: the built-in); false and why if it does not compile. */
bool gl_present_shader(GlPresent *p, const char *fragment, CoreError *err);
void gl_present_value(GlPresent *p, const char *name, float value);
/* The tube (plat_window_set_tube), from the next picture; another tint starts afresh. */
void gl_present_tube(GlPresent *p, uint32_t tint, float persistence);
/* The whole window (width x height pixels): black, the picture, the framebuffer over it. */
void gl_present_draw(GlPresent *p, int width, int height);
/* What gl_present_draw drew (before the swap), width x height pixels into `out`
 * (0x00RRGGBB, a row every `stride` pixels, from the top). */
void gl_present_read(int width, int height, uint32_t *out, int stride);

CORE_EXTERN_C_END

#endif /* PLAT_COMMON_GL_PRESENT_H */
