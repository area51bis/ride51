/*
 * plat/x11/gl_x11.c - Windows drawn by OpenGL through GLX (D-135 phase 2;
 * gl_present.h): libGL loaded when the first one is asked for (no link to
 * it), a context per window, the swap not waiting for the display's
 * refresh (the application paces its frames).
 */
#include "plat/x11/x11_internal.h"

#include "core/alloc.h"
#include "core/log.h"

#include <X11/Xutil.h>
#include <dlfcn.h>
#include <string.h>

typedef struct __GLXcontextRec *GLXContext;

enum { GLX_RGBA = 4, GLX_DOUBLEBUFFER = 5, GLX_RED_SIZE = 8, GLX_GREEN_SIZE = 9,
       GLX_BLUE_SIZE = 10 };

static struct {
    bool  asked, usable;
    void *lib;
    XVisualInfo *visual;   /* the windows' (TrueColor RGB, as the default visual) */
    XVisualInfo *(*ChooseVisual)(Display *dpy, int screen, int *attributes);
    GLXContext (*CreateContext)(Display *dpy, XVisualInfo *vis, GLXContext share, Bool direct);
    void (*DestroyContext)(Display *dpy, GLXContext ctx);
    Bool (*MakeCurrent)(Display *dpy, GLXDrawable drawable, GLXContext ctx);
    void (*SwapBuffers)(Display *dpy, GLXDrawable drawable);
    void *(*GetProcAddress)(const char *name);
    void (*SwapIntervalEXT)(Display *dpy, GLXDrawable drawable, int interval);
    int (*SwapIntervalMESA)(unsigned interval);
} glx;

static void *gl_proc(const char *name)
{
    void *f = glx.GetProcAddress(name);
    return f != NULL ? f : dlsym(glx.lib, name);
}

/* libGL, GLX and a visual, the first time; false if any is missing. */
static bool load(void)
{
    static int ATTRIBUTES[] = { GLX_RGBA, GLX_DOUBLEBUFFER, GLX_RED_SIZE, 8, GLX_GREEN_SIZE, 8,
                                GLX_BLUE_SIZE, 8, None };
    CoreError err;
    if (glx.asked) {
        return glx.usable;
    }
    glx.asked = true;
    glx.lib = dlopen("libGL.so.1", RTLD_NOW | RTLD_LOCAL);
    if (glx.lib == NULL) {
        core_log_info("x11", "no libGL: windows drawn without the GPU");
        return false;
    }
    *(void **)&glx.ChooseVisual = dlsym(glx.lib, "glXChooseVisual");
    *(void **)&glx.CreateContext = dlsym(glx.lib, "glXCreateContext");
    *(void **)&glx.DestroyContext = dlsym(glx.lib, "glXDestroyContext");
    *(void **)&glx.MakeCurrent = dlsym(glx.lib, "glXMakeCurrent");
    *(void **)&glx.SwapBuffers = dlsym(glx.lib, "glXSwapBuffers");
    *(void **)&glx.GetProcAddress = dlsym(glx.lib, "glXGetProcAddressARB");
    if (glx.ChooseVisual == NULL || glx.CreateContext == NULL || glx.DestroyContext == NULL ||
        glx.MakeCurrent == NULL || glx.SwapBuffers == NULL || glx.GetProcAddress == NULL) {
        core_log_info("x11", "libGL without GLX: windows drawn without the GPU");
        return false;
    }
    *(void **)&glx.SwapIntervalEXT = glx.GetProcAddress("glXSwapIntervalEXT");
    *(void **)&glx.SwapIntervalMESA = glx.GetProcAddress("glXSwapIntervalMESA");
    glx.visual = glx.ChooseVisual(g_x11.dpy, g_x11.screen, ATTRIBUTES);
    if (glx.visual == NULL || glx.visual->class != TrueColor ||
        glx.visual->depth != g_x11.depth || glx.visual->red_mask != 0xFF0000 ||
        glx.visual->green_mask != 0x00FF00 || glx.visual->blue_mask != 0x0000FF) {
        core_log_info("x11", "no OpenGL visual of 24-bit RGB: windows drawn without the GPU");
        return false;
    }
    if (!plat_gl_load(gl_proc, &err)) {
        core_log_info("x11", "%s: windows drawn without the GPU", err.message);
        return false;
    }
    glx.usable = true;
    return true;
}

bool x11_gl_visual(Visual **visual, int *depth)
{
    if (!load()) {
        return false;
    }
    *visual = glx.visual->visual;
    *depth = glx.visual->depth;
    return true;
}

bool x11_gl_create(PlatWindow *w)
{
    CoreError err;
    X11Gl *gl = CORE_NEW(X11Gl);
    memset(gl, 0, sizeof *gl);
    gl->context = glx.CreateContext(g_x11.dpy, glx.visual, NULL, True);
    if (gl->context == NULL || !glx.MakeCurrent(g_x11.dpy, w->xwin, gl->context)) {
        core_log_info("x11", "no OpenGL context: the window is drawn without the GPU");
        if (gl->context != NULL) {
            glx.DestroyContext(g_x11.dpy, gl->context);
        }
        core_free(gl);
        return false;
    }
    if (!gl_present_init(&gl->present, &err)) {
        core_log_info("x11", "%s: the window is drawn without the GPU", err.message);
        glx.MakeCurrent(g_x11.dpy, None, NULL);
        glx.DestroyContext(g_x11.dpy, gl->context);
        core_free(gl);
        return false;
    }
    if (glx.SwapIntervalEXT != NULL) {
        glx.SwapIntervalEXT(g_x11.dpy, w->xwin, 0);
    } else if (glx.SwapIntervalMESA != NULL) {
        glx.SwapIntervalMESA(0);
    }
    w->gl = gl;
    return true;
}

void x11_gl_destroy(PlatWindow *w)
{
    if (w->gl == NULL) {
        return;
    }
    glx.MakeCurrent(g_x11.dpy, w->xwin, w->gl->context);
    gl_present_fini(&w->gl->present);
    glx.MakeCurrent(g_x11.dpy, None, NULL);
    glx.DestroyContext(g_x11.dpy, w->gl->context);
    core_free(w->gl);
    w->gl = NULL;
}

static void draw(PlatWindow *w)
{
    gl_present_draw(&w->gl->present, w->width, w->height);
    glx.SwapBuffers(g_x11.dpy, w->xwin);
}

void x11_gl_present(PlatWindow *w, const PlatRect *rects, size_t count)
{
    PlatFramebuffer fb;
    glx.MakeCurrent(g_x11.dpy, w->xwin, w->gl->context);
    fb.pixels = (uint32_t *)w->image->data;
    fb.width = w->width;
    fb.height = w->height;
    fb.stride = w->image->bytes_per_line / 4;
    if (rects == NULL || count > 0) {
        gl_present_update(&w->gl->present, &fb, rects, count);
    }
    draw(w);
}

void x11_gl_read(PlatWindow *w, uint32_t *out, int stride)
{
    glx.MakeCurrent(g_x11.dpy, w->xwin, w->gl->context);
    gl_present_draw(&w->gl->present, w->width, w->height);
    gl_present_read(w->width, w->height, out, stride);
    glx.SwapBuffers(g_x11.dpy, w->xwin);
}

void x11_gl_redraw(PlatWindow *w)
{
    glx.MakeCurrent(g_x11.dpy, w->xwin, w->gl->context);
    draw(w);
}

void x11_gl_picture(PlatWindow *w, const PlatPicture *picture)
{
    glx.MakeCurrent(g_x11.dpy, w->xwin, w->gl->context);
    gl_present_picture(&w->gl->present, picture);
}

bool x11_gl_shader(PlatWindow *w, const char *fragment, CoreError *err)
{
    glx.MakeCurrent(g_x11.dpy, w->xwin, w->gl->context);
    return gl_present_shader(&w->gl->present, fragment, err);
}
