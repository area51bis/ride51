/*
 * plat/mac/mac_gl.m - Windows drawn by OpenGL through NSOpenGLContext (D-135;
 * mac_gl.h): the functions taken from the system's framework when the first
 * context is asked for, the swap not waiting for the display's refresh (the
 * application paces its frames).
 *
 * Apple marks OpenGL deprecated (10.14); it works, and it is what every macOS
 * RIDE51 runs on has.
 */
#define GL_SILENCE_DEPRECATION 1
#include "plat/mac/mac_gl.h"

#include "core/alloc.h"
#include "core/log.h"

#include <dlfcn.h>
#include <string.h>

/* the parameters' names changed in the 10.14 SDK; the old ones are in every SDK */
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

struct MacGl {
    NSOpenGLContext *context;
    NSView          *view;
    bool             attached;   /* the context draws into the view */
    GlPresent        present;
};

static struct {
    bool  asked, usable;
    void *lib;
} g_gl;

static void *gl_proc(const char *name)
{
    return dlsym(g_gl.lib, name);
}

/* The framework's functions, the first time (they need a current context); false if any is
 * missing. */
static bool load(void)
{
    CoreError err;
    if (g_gl.asked) {
        return g_gl.usable;
    }
    g_gl.asked = true;
    g_gl.lib = dlopen("/System/Library/Frameworks/OpenGL.framework/OpenGL",
                      RTLD_NOW | RTLD_LOCAL);
    if (g_gl.lib == NULL) {
        core_log_info("mac", "no OpenGL framework: windows drawn without the GPU");
        return false;
    }
    if (!plat_gl_load(gl_proc, &err)) {
        core_log_info("mac", "%s: windows drawn without the GPU", err.message);
        return false;
    }
    g_gl.usable = true;
    return true;
}

static NSOpenGLContext *new_context(void)
{
    static const NSOpenGLPixelFormatAttribute ATTRIBUTES[] = {
        NSOpenGLPFADoubleBuffer, NSOpenGLPFAColorSize, 24, 0
    };
    NSOpenGLPixelFormat *format = [[NSOpenGLPixelFormat alloc] initWithAttributes:ATTRIBUTES];
    NSOpenGLContext     *context;
    if (format == nil) {
        return nil;
    }
    context = [[NSOpenGLContext alloc] initWithFormat:format shareContext:nil];
    [format release];
    return context;
}

MacGl *mac_gl_create(NSView *view)
{
    MacGl     *gl;
    CoreError  err;
    GLint      no_wait = 0;
    NSOpenGLContext *context = new_context();

    if (context == nil) {
        core_log_info("mac", "no OpenGL context: the window is drawn without the GPU");
        return NULL;
    }
    [context makeCurrentContext];
    gl = CORE_NEW(MacGl);
    memset(gl, 0, sizeof *gl);
    if (!load() || !gl_present_init(&gl->present, &err)) {
        if (g_gl.usable) {
            core_log_info("mac", "%s: the window is drawn without the GPU", err.message);
        }
        [NSOpenGLContext clearCurrentContext];
        [context release];
        core_free(gl);
        return NULL;
    }
    [context setValues:&no_wait forParameter:NSOpenGLCPSwapInterval];
    view.wantsBestResolutionOpenGLSurface = YES;   /* Retina's own pixels */
    gl->context = context;
    gl->view = view;
    return gl;
}

void mac_gl_destroy(MacGl *gl)
{
    if (gl == NULL) {
        return;
    }
    [gl->context makeCurrentContext];
    gl_present_fini(&gl->present);
    [NSOpenGLContext clearCurrentContext];
    [gl->context clearDrawable];
    [gl->context release];
    core_free(gl);
}

GlPresent *mac_gl_current(MacGl *gl)
{
    /* not before the view is in its window on the screen: it has no surface yet */
    if (!gl->attached && gl->view.window.visible) {
        gl->context.view = gl->view;
        gl->attached = true;
    }
    [gl->context makeCurrentContext];
    return &gl->present;
}

void mac_gl_resized(MacGl *gl)
{
    [gl->context update];
}

void mac_gl_swap(MacGl *gl)
{
    [gl->context flushBuffer];
}
