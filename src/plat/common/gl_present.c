#include "plat/common/gl_present.h"

#include "core/log.h"

#include <stddef.h>
#include <string.h>

/* ---- OpenGL 2.1: what is used of it -------------------------------------------- */

#ifdef _WIN32
#define GLAPI_CALL __stdcall
#else
#define GLAPI_CALL
#endif

typedef unsigned int  GLenum;
typedef unsigned int  GLuint;
typedef int           GLint;
typedef int           GLsizei;
typedef float         GLfloat;
typedef char          GLchar;
typedef unsigned char GLboolean;
typedef unsigned int  GLbitfield;
typedef ptrdiff_t     GLsizeiptr;

enum {
    GL_TRIANGLE_STRIP = 0x0005,
    GL_TEXTURE_2D = 0x0DE1,
    GL_UNPACK_ROW_LENGTH = 0x0CF2,
    GL_UNPACK_ALIGNMENT = 0x0CF5,
    GL_PACK_ROW_LENGTH = 0x0D02,
    GL_UNSIGNED_BYTE = 0x1401,
    GL_FLOAT = 0x1406,
    GL_RGBA = 0x1908,
    GL_NEAREST = 0x2600,
    GL_LINEAR = 0x2601,
    GL_TEXTURE_MAG_FILTER = 0x2800,
    GL_TEXTURE_MIN_FILTER = 0x2801,
    GL_TEXTURE_WRAP_S = 0x2802,
    GL_TEXTURE_WRAP_T = 0x2803,
    GL_COLOR_BUFFER_BIT = 0x4000,
    GL_RGBA8 = 0x8058,
    GL_BGRA = 0x80E1,
    GL_CLAMP_TO_EDGE = 0x812F,
    GL_TEXTURE0 = 0x84C0,
    GL_TEXTURE1 = 0x84C1,
    GL_FRAMEBUFFER = 0x8D40,
    GL_COLOR_ATTACHMENT0 = 0x8CE0,
    GL_ARRAY_BUFFER = 0x8892,
    GL_STATIC_DRAW = 0x88E4,
    GL_FRAGMENT_SHADER = 0x8B30,
    GL_VERTEX_SHADER = 0x8B31,
    GL_COMPILE_STATUS = 0x8B81,
    GL_LINK_STATUS = 0x8B82,
    GL_VERSION = 0x1F02,
    GL_RENDERER = 0x1F01,
};

/* The table: each function's type, name and member (X-macro). */
#define GL_FUNCTIONS(X)                                                                         \
    X(void, glGenTextures, (GLsizei n, GLuint *textures))                                      \
    X(void, glDeleteTextures, (GLsizei n, const GLuint *textures))                             \
    X(void, glBindTexture, (GLenum target, GLuint texture))                                    \
    X(void, glTexParameteri, (GLenum target, GLenum name, GLint value))                        \
    X(void, glTexImage2D, (GLenum target, GLint level, GLint internal, GLsizei w, GLsizei h,   \
                           GLint border, GLenum format, GLenum type, const void *pixels))      \
    X(void, glTexSubImage2D, (GLenum target, GLint level, GLint x, GLint y, GLsizei w,         \
                              GLsizei h, GLenum format, GLenum type, const void *pixels))      \
    X(void, glPixelStorei, (GLenum name, GLint value))                                         \
    X(void, glViewport, (GLint x, GLint y, GLsizei w, GLsizei h))                              \
    X(void, glClearColor, (GLfloat r, GLfloat g, GLfloat b, GLfloat a))                        \
    X(void, glClear, (GLbitfield mask))                                                        \
    X(const unsigned char *, glGetString, (GLenum name))                                       \
    X(void, glActiveTexture, (GLenum texture))                                                 \
    X(GLuint, glCreateShader, (GLenum type))                                                   \
    X(void, glDeleteShader, (GLuint shader))                                                   \
    X(void, glShaderSource, (GLuint shader, GLsizei count, const GLchar *const *text,          \
                             const GLint *length))                                             \
    X(void, glCompileShader, (GLuint shader))                                                  \
    X(void, glGetShaderiv, (GLuint shader, GLenum name, GLint *value))                         \
    X(void, glGetShaderInfoLog, (GLuint shader, GLsizei size, GLsizei *length, GLchar *log))   \
    X(GLuint, glCreateProgram, (void))                                                         \
    X(void, glDeleteProgram, (GLuint program))                                                 \
    X(void, glAttachShader, (GLuint program, GLuint shader))                                   \
    X(void, glBindAttribLocation, (GLuint program, GLuint index, const GLchar *name))          \
    X(void, glLinkProgram, (GLuint program))                                                   \
    X(void, glGetProgramiv, (GLuint program, GLenum name, GLint *value))                       \
    X(void, glGetProgramInfoLog, (GLuint program, GLsizei size, GLsizei *length, GLchar *log)) \
    X(void, glUseProgram, (GLuint program))                                                    \
    X(GLint, glGetUniformLocation, (GLuint program, const GLchar *name))                       \
    X(void, glUniform1i, (GLint location, GLint value))                                        \
    X(void, glUniform1f, (GLint location, GLfloat value))                                      \
    X(void, glUniform2f, (GLint location, GLfloat x, GLfloat y))                               \
    X(void, glUniform3f, (GLint location, GLfloat x, GLfloat y, GLfloat z))                    \
    X(void, glUniform4f, (GLint location, GLfloat x, GLfloat y, GLfloat z, GLfloat w))         \
    X(void, glGenBuffers, (GLsizei n, GLuint *buffers))                                        \
    X(void, glDeleteBuffers, (GLsizei n, const GLuint *buffers))                               \
    X(void, glBindBuffer, (GLenum target, GLuint buffer))                                      \
    X(void, glBufferData, (GLenum target, GLsizeiptr size, const void *data, GLenum usage))    \
    X(void, glVertexAttribPointer, (GLuint index, GLint size, GLenum type, GLboolean normal,   \
                                    GLsizei stride, const void *pointer))                      \
    X(void, glEnableVertexAttribArray, (GLuint index))                                         \
    X(void, glDrawArrays, (GLenum mode, GLint first, GLsizei count))                           \
    X(void, glReadPixels, (GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type,   \
                           void *pixels))

/* The tube's (OpenGL 3.0, ARB_framebuffer_object): none, no tube. */
#define GL_TUBE_FUNCTIONS(X)                                                                    \
    X(void, glGenFramebuffers, (GLsizei n, GLuint *framebuffers))                              \
    X(void, glDeleteFramebuffers, (GLsizei n, const GLuint *framebuffers))                     \
    X(void, glBindFramebuffer, (GLenum target, GLuint framebuffer))                            \
    X(void, glFramebufferTexture2D, (GLenum target, GLenum attachment, GLenum textarget,      \
                                     GLuint texture, GLint level))

#define GL_MEMBER(ret, name, args) ret(GLAPI_CALL *name) args;
static struct {
    GL_FUNCTIONS(GL_MEMBER)
    GL_TUBE_FUNCTIONS(GL_MEMBER)
} gl;
#undef GL_MEMBER

static bool g_loaded, g_load_ok, g_tube_ok;   /* asked once, the answers kept */

bool plat_gl_load(PlatGlGetProc get_proc, CoreError *err)
{
    static const char *missing;
    if (!g_loaded) {
        g_loaded = true;
        g_load_ok = true;
#define GL_LOAD(ret, name, args)                                                                \
    if (g_load_ok) {                                                                            \
        *(void **)&gl.name = get_proc(#name);                                                   \
        if (gl.name == NULL) {                                                                  \
            g_load_ok = false;                                                                  \
            missing = #name;                                                                    \
        }                                                                                       \
    }
        GL_FUNCTIONS(GL_LOAD)
#undef GL_LOAD
        g_tube_ok = true;
#define GL_LOAD_TUBE(ret, name, args)                                                           \
    *(void **)&gl.name = get_proc(#name);                                                       \
    g_tube_ok = g_tube_ok && gl.name != NULL;
        GL_TUBE_FUNCTIONS(GL_LOAD_TUBE)
#undef GL_LOAD_TUBE
    }
    if (!g_load_ok) {
        core_error_set(err, CORE_STATUS_UNSUPPORTED, "OpenGL has no %s", missing);
    }
    return g_load_ok;
}

/* ---- The programs -------------------------------------------------------------- */

/* A rectangle of the window (u_rect: x, y, width, height in pixels, from the top left) and
 * its texture from corner to corner. */
static const char VERTEX[] =
    "#version 110\n"
    "attribute vec2 a_corner;\n"
    "uniform vec4 u_rect;\n"
    "uniform vec2 u_window;\n"
    "varying vec2 v_uv;\n"
    "void main() {\n"
    "    vec2 p = u_rect.xy + a_corner * u_rect.zw;\n"
    "    gl_Position = vec4(p.x / u_window.x * 2.0 - 1.0, 1.0 - p.y / u_window.y * 2.0,\n"
    "                       0.0, 1.0);\n"
    "    v_uv = a_corner;\n"
    "}\n";

/* The framebuffer: its holes (alpha 1: PLAT_PICTURE_HOLE) show what is under them. */
static const char UI_FRAGMENT[] =
    "#version 110\n"
    "uniform sampler2D u_texture;\n"
    "varying vec2 v_uv;\n"
    "void main() {\n"
    "    vec4 c = texture2D(u_texture, v_uv);\n"
    "    if (c.a > 0.5) discard;\n"
    "    gl_FragColor = vec4(c.rgb, 1.0);\n"
    "}\n";

/* The picture as it is, each pixel the nearest of the machine's (its texture is filtered:
 * the middle of each pixel taken). */
static const char PICTURE_FRAGMENT[] =
    "#version 110\n"
    "uniform sampler2D u_texture;\n"
    "uniform vec2 u_source_size;\n"
    "varying vec2 v_uv;\n"
    "void main() {\n"
    "    vec2 p = (floor(v_uv * u_source_size) + 0.5) / u_source_size;\n"
    "    gl_FragColor = vec4(texture2D(u_texture, p).rgb, 1.0);\n"
    "}\n";

/* The tube: each pixel the picture's (as a monochrome tube shows it: its luminance in the
 * tint), with as much of the tube's picture before as persists. Drawn upside down into its
 * texture (so its rows are the picture's); rounding never keeps a pixel one step short. */
static const char TUBE_FRAGMENT[] =
    "#version 110\n"
    "uniform sampler2D u_texture;\n"
    "uniform sampler2D u_previous;\n"
    "uniform vec3 u_tint;\n"
    "uniform float u_mono;\n"
    "uniform float u_persistence;\n"
    "varying vec2 v_uv;\n"
    "void main() {\n"
    "    vec2 t = vec2(v_uv.x, 1.0 - v_uv.y);\n"
    "    vec3 c = texture2D(u_texture, t).rgb;\n"
    "    if (u_mono > 0.5) c = dot(c, vec3(0.299, 0.587, 0.114)) * u_tint;\n"
    "    vec3 p = texture2D(u_previous, t).rgb;\n"
    "    vec3 m = mix(c, p, u_persistence);\n"
    "    m += sign(c - p) * step(0.001, abs(c - p)) * (0.6 / 255.0);\n"
    "    gl_FragColor = vec4(clamp(m, min(c, p), max(c, p)), 1.0);\n"
    "}\n";

static GLuint compile(GLenum type, const char *text, CoreError *err)
{
    GLuint shader = gl.glCreateShader(type);
    GLint  ok = 0;
    gl.glShaderSource(shader, 1, &text, NULL);
    gl.glCompileShader(shader);
    gl.glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        log[0] = '\0';
        gl.glGetShaderInfoLog(shader, (GLsizei)sizeof log, NULL, log);
        core_error_set(err, CORE_STATUS_UNSUPPORTED, "a shader does not compile: %s", log);
        gl.glDeleteShader(shader);
        return 0;
    }
    return shader;
}

static GLuint link(const char *fragment, CoreError *err)
{
    GLuint vs = compile(GL_VERTEX_SHADER, VERTEX, err), fs, program;
    GLint  ok = 0;
    if (vs == 0) {
        return 0;
    }
    fs = compile(GL_FRAGMENT_SHADER, fragment, err);
    if (fs == 0) {
        gl.glDeleteShader(vs);
        return 0;
    }
    program = gl.glCreateProgram();
    gl.glAttachShader(program, vs);
    gl.glAttachShader(program, fs);
    gl.glBindAttribLocation(program, 0, "a_corner");
    gl.glLinkProgram(program);
    gl.glDeleteShader(vs);   /* kept while the program has them */
    gl.glDeleteShader(fs);
    gl.glGetProgramiv(program, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[512];
        log[0] = '\0';
        gl.glGetProgramInfoLog(program, (GLsizei)sizeof log, NULL, log);
        core_error_set(err, CORE_STATUS_UNSUPPORTED, "the shaders do not link: %s", log);
        gl.glDeleteProgram(program);
        return 0;
    }
    gl.glUseProgram(program);
    gl.glUniform1i(gl.glGetUniformLocation(program, "u_texture"), 0);
    return program;
}

static GLuint new_texture(GLint filter)
{
    GLuint t = 0;
    gl.glGenTextures(1, &t);
    gl.glBindTexture(GL_TEXTURE_2D, t);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return t;
}

bool gl_present_init(GlPresent *p, CoreError *err)
{
    static const GLfloat CORNERS[] = { 0, 0, 1, 0, 0, 1, 1, 1 };
    static bool told;
    memset(p, 0, sizeof *p);
    p->ui_program = link(UI_FRAGMENT, err);
    p->picture_program = p->ui_program != 0 ? link(PICTURE_FRAGMENT, err) : 0;
    if (p->picture_program == 0) {
        gl_present_fini(p);
        return false;
    }
    p->ui_texture = new_texture(GL_NEAREST);
    p->picture_texture = new_texture(GL_LINEAR);
    if (g_tube_ok) {
        CoreError tube_err;
        p->tube_program = link(TUBE_FRAGMENT, &tube_err);
        if (p->tube_program != 0) {
            gl.glUniform1i(gl.glGetUniformLocation(p->tube_program, "u_previous"), 1);
            p->tube_texture[0] = new_texture(GL_LINEAR);
            p->tube_texture[1] = new_texture(GL_LINEAR);
            gl.glGenFramebuffers(1, &p->tube_framebuffer);
        } else {
            core_log_info("gl", "no tube: %s", tube_err.message);
        }
    }
    gl.glGenBuffers(1, &p->corners);
    gl.glBindBuffer(GL_ARRAY_BUFFER, p->corners);
    gl.glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)sizeof CORNERS, CORNERS, GL_STATIC_DRAW);
    gl.glVertexAttribPointer(0, 2, GL_FLOAT, 0, 0, NULL);
    gl.glEnableVertexAttribArray(0);
    gl.glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    if (!told) {
        told = true;
        core_log_info("gl", "OpenGL %s (%s)", (const char *)gl.glGetString(GL_VERSION),
                      (const char *)gl.glGetString(GL_RENDERER));
    }
    return true;
}

void gl_present_fini(GlPresent *p)
{
    if (p->ui_texture != 0) {
        gl.glDeleteTextures(1, &p->ui_texture);
    }
    if (p->picture_texture != 0) {
        gl.glDeleteTextures(1, &p->picture_texture);
    }
    if (p->corners != 0) {
        gl.glDeleteBuffers(1, &p->corners);
    }
    if (p->ui_program != 0) {
        gl.glDeleteProgram(p->ui_program);
    }
    if (p->picture_program != 0) {
        gl.glDeleteProgram(p->picture_program);
    }
    if (p->shader != 0) {
        gl.glDeleteProgram(p->shader);
    }
    if (p->tube_program != 0) {
        gl.glDeleteProgram(p->tube_program);
        gl.glDeleteTextures(2, p->tube_texture);
        gl.glDeleteFramebuffers(1, &p->tube_framebuffer);
    }
    memset(p, 0, sizeof *p);
}

void gl_present_tube(GlPresent *p, uint32_t tint, float persistence)
{
    bool was_mono = p->mono;
    float was[3];
    memcpy(was, p->tint, sizeof was);
    p->mono = tint != 0;
    p->tint[0] = (float)((tint >> 16) & 0xFFu) / 255.0f;
    p->tint[1] = (float)((tint >> 8) & 0xFFu) / 255.0f;
    p->tint[2] = (float)(tint & 0xFFu) / 255.0f;
    p->persistence = persistence < 0.0f ? 0.0f : persistence > 0.99f ? 0.99f : persistence;
    if (p->mono != was_mono || memcmp(was, p->tint, sizeof was) != 0) {
        p->tube_held = false;   /* another tube: nothing of the other's stays */
    }
}

/* Whether the picture goes through the tube. */
static bool tube_on(const GlPresent *p)
{
    return p->tube_program != 0 && (p->mono || p->persistence > 0.0f);
}

/* `pixels` (a row every `stride` pixels) at (x, y) of the bound texture. */
static void upload(const uint32_t *pixels, int stride, int x, int y, int w, int h)
{
    gl.glPixelStorei(GL_UNPACK_ROW_LENGTH, stride);
    gl.glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, w, h, GL_BGRA, GL_UNSIGNED_BYTE, pixels);
}

void gl_present_update(GlPresent *p, const PlatFramebuffer *fb, const PlatRect *rects,
                       size_t count)
{
    size_t i;
    gl.glBindTexture(GL_TEXTURE_2D, p->ui_texture);
    if (fb->width != p->ui_width || fb->height != p->ui_height) {
        p->ui_width = fb->width;
        p->ui_height = fb->height;
        gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, fb->width, fb->height, 0, GL_BGRA,
                        GL_UNSIGNED_BYTE, NULL);
        rects = NULL;
    }
    if (rects == NULL) {
        upload(fb->pixels, fb->stride, 0, 0, fb->width, fb->height);
        return;
    }
    for (i = 0; i < count; i++) {
        int x0 = CORE_MAX(rects[i].x, 0), y0 = CORE_MAX(rects[i].y, 0);
        int x1 = CORE_MIN(rects[i].x + rects[i].width, fb->width);
        int y1 = CORE_MIN(rects[i].y + rects[i].height, fb->height);
        if (x1 > x0 && y1 > y0) {
            upload(fb->pixels + (size_t)y0 * (size_t)fb->stride + (size_t)x0, fb->stride, x0, y0,
                   x1 - x0, y1 - y0);
        }
    }
}

static void tube_draw(GlPresent *p);

void gl_present_picture(GlPresent *p, const PlatPicture *picture)
{
    if (picture == NULL || picture->pixels == NULL || picture->width <= 0 ||
        picture->height <= 0) {
        memset(&p->place, 0, sizeof p->place);
        return;
    }
    p->place = picture->place;
    gl.glBindTexture(GL_TEXTURE_2D, p->picture_texture);
    if (picture->width != p->picture_width || picture->height != p->picture_height) {
        p->picture_width = picture->width;
        p->picture_height = picture->height;
        gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, picture->width, picture->height, 0,
                        GL_BGRA, GL_UNSIGNED_BYTE, NULL);
        for (int i = 0; i < 2 && p->tube_program != 0; i++) {
            gl.glBindTexture(GL_TEXTURE_2D, p->tube_texture[i]);
            gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, picture->width, picture->height, 0,
                            GL_BGRA, GL_UNSIGNED_BYTE, NULL);
        }
        p->tube_held = false;
        gl.glBindTexture(GL_TEXTURE_2D, p->picture_texture);
    }
    upload(picture->pixels, picture->stride, 0, 0, picture->width, picture->height);
    if (!tube_on(p)) {
        p->tube_held = false;   /* nothing persists once off */
        return;
    }
    tube_draw(p);
}

bool gl_present_shader(GlPresent *p, const char *fragment, CoreError *err)
{
    GLuint program = fragment != NULL ? link(fragment, err) : 0;
    if (fragment != NULL && program == 0) {
        return false;
    }
    if (p->shader != 0) {
        gl.glDeleteProgram(p->shader);
    }
    p->shader = program;
    return true;
}

void gl_present_value(GlPresent *p, const char *name, float value)
{
    int i;
    for (i = 0; i < p->value_count && strcmp(p->values[i].name, name) != 0; i++) {
    }
    if (i == p->value_count) {
        if (i == GL_PRESENT_VALUES || strlen(name) >= sizeof p->values[i].name) {
            return;
        }
        strcpy(p->values[i].name, name);
        p->value_count++;
    }
    p->values[i].value = value;
}

static void draw_rect(GLuint program, GLuint texture, const PlatRect *r, int width, int height);

/* The new picture through the tube into its other texture, which becomes the one drawn. */
static void tube_draw(GlPresent *p)
{
    PlatRect all = { 0, 0, 0, 0 };
    int      next = 1 - p->tube_now;
    all.width = p->picture_width;
    all.height = p->picture_height;
    gl.glBindFramebuffer(GL_FRAMEBUFFER, p->tube_framebuffer);
    gl.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                              p->tube_texture[next], 0);
    gl.glViewport(0, 0, all.width, all.height);
    gl.glUseProgram(p->tube_program);
    gl.glUniform3f(gl.glGetUniformLocation(p->tube_program, "u_tint"), p->tint[0], p->tint[1],
                   p->tint[2]);
    gl.glUniform1f(gl.glGetUniformLocation(p->tube_program, "u_mono"), p->mono ? 1.0f : 0.0f);
    gl.glUniform1f(gl.glGetUniformLocation(p->tube_program, "u_persistence"),
                   p->tube_held ? p->persistence : 0.0f);
    gl.glActiveTexture(GL_TEXTURE1);
    gl.glBindTexture(GL_TEXTURE_2D, p->tube_texture[p->tube_now]);
    gl.glActiveTexture(GL_TEXTURE0);
    gl.glBindBuffer(GL_ARRAY_BUFFER, p->corners);
    gl.glVertexAttribPointer(0, 2, GL_FLOAT, 0, 0, NULL);
    draw_rect(p->tube_program, p->picture_texture, &all, all.width, all.height);
    gl.glBindFramebuffer(GL_FRAMEBUFFER, 0);
    p->tube_now = next;
    p->tube_held = true;
}

static void draw_rect(GLuint program, GLuint texture, const PlatRect *r, int width, int height)
{
    gl.glUseProgram(program);
    gl.glBindTexture(GL_TEXTURE_2D, texture);
    gl.glUniform4f(gl.glGetUniformLocation(program, "u_rect"), (GLfloat)r->x, (GLfloat)r->y,
                   (GLfloat)r->width, (GLfloat)r->height);
    gl.glUniform2f(gl.glGetUniformLocation(program, "u_window"), (GLfloat)width,
                   (GLfloat)height);
    gl.glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

void gl_present_draw(GlPresent *p, int width, int height)
{
    PlatRect all;
    gl.glViewport(0, 0, width, height);
    gl.glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    gl.glClear(GL_COLOR_BUFFER_BIT);
    gl.glActiveTexture(GL_TEXTURE0);
    gl.glBindBuffer(GL_ARRAY_BUFFER, p->corners);
    gl.glVertexAttribPointer(0, 2, GL_FLOAT, 0, 0, NULL);
    if (p->place.width > 0 && p->place.height > 0 && p->picture_width > 0) {
        GLuint program = p->shader != 0 ? p->shader : p->picture_program;
        int    i;
        gl.glUseProgram(program);
        gl.glUniform2f(gl.glGetUniformLocation(program, "u_source_size"),
                       (GLfloat)p->picture_width, (GLfloat)p->picture_height);
        gl.glUniform2f(gl.glGetUniformLocation(program, "u_output_size"),
                       (GLfloat)p->place.width, (GLfloat)p->place.height);
        for (i = 0; i < p->value_count; i++) {
            gl.glUniform1f(gl.glGetUniformLocation(program, p->values[i].name),
                           p->values[i].value);
        }
        draw_rect(program, tube_on(p) && p->tube_held ? p->tube_texture[p->tube_now]
                                                      : p->picture_texture,
                  &p->place, width, height);
    }
    if (p->ui_width > 0) {
        all.x = all.y = 0;
        all.width = p->ui_width;
        all.height = p->ui_height;
        draw_rect(p->ui_program, p->ui_texture, &all, width, height);
    }
}

void gl_present_read(int width, int height, uint32_t *out, int stride)
{
    int x, y;
    gl.glPixelStorei(GL_PACK_ROW_LENGTH, stride);
    gl.glReadPixels(0, 0, width, height, GL_BGRA, GL_UNSIGNED_BYTE, out);
    for (y = 0; y < height / 2; y++) {   /* OpenGL's rows are from the bottom */
        uint32_t *a = out + (size_t)y * (size_t)stride;
        uint32_t *b = out + (size_t)(height - 1 - y) * (size_t)stride;
        for (x = 0; x < width; x++) {
            uint32_t t = a[x];
            a[x] = b[x];
            b[x] = t;
        }
    }
    for (y = 0; y < height; y++) {
        uint32_t *row = out + (size_t)y * (size_t)stride;
        for (x = 0; x < width; x++) {
            row[x] &= 0x00FFFFFFu;
        }
    }
}
