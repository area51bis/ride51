/*
 * plat/win/win_gl.c - Windows drawn by OpenGL through WGL (D-135 phase 4;
 * gl_present.h): opengl32.dll loaded when the first one is asked for (no
 * link to it), a context per window on the window's own device context
 * (the class's CS_OWNDC), the swap not waiting for the display's refresh
 * (the application paces its frames).
 *
 * OpenGL 2.1 needs the graphics card's driver: Windows' own OpenGL (1.1,
 * "GDI Generic": a virtual machine, a remote desktop) lacks it, and the
 * window is then drawn by GDI as before. wglGetProcAddress gives only
 * what is past OpenGL 1.1, with a context current: the functions are
 * loaded once the first context is made, 1.1's from opengl32.dll itself.
 */
#include "plat/win/win_internal_display.h"

#include "core/alloc.h"
#include "core/log.h"

#include <string.h>

typedef HGLRC(WINAPI *CreateContextFn)(HDC dc);
typedef BOOL(WINAPI *DeleteContextFn)(HGLRC context);
typedef BOOL(WINAPI *MakeCurrentFn)(HDC dc, HGLRC context);
typedef PROC(WINAPI *GetProcAddressFn)(LPCSTR name);
typedef BOOL(WINAPI *SwapIntervalFn)(int interval);

static struct {
    bool             asked, usable;   /* opengl32.dll and WGL there */
    bool             loaded, failed;  /* OpenGL's functions (plat_gl_load), once */
    HMODULE          lib;
    CreateContextFn  CreateContext;
    DeleteContextFn  DeleteContext;
    MakeCurrentFn    MakeCurrent;
    GetProcAddressFn GetProcAddress;
    SwapIntervalFn   SwapInterval;
} wgl;

/* A function past OpenGL 1.1 from the driver (wglGetProcAddress: NULL, or 1, 2, 3 or -1 for
 * none), else opengl32.dll's own. */
static void *gl_proc(const char *name)
{
    PROC     f = wgl.GetProcAddress(name);
    intptr_t v = (intptr_t)f;
    void    *p;
    if (v == 0 || v == 1 || v == 2 || v == 3 || v == -1) {
        f = GetProcAddress(wgl.lib, name);
    }
    memcpy(&p, &f, sizeof p);   /* a function's pointer as a data pointer: PlatGlGetProc's */
    return p;
}

/* A function of opengl32.dll into `slot`. */
static void lib_proc(void *slot, const char *name)
{
    FARPROC f = GetProcAddress(wgl.lib, name);
    memcpy(slot, &f, sizeof f);
}

/* opengl32.dll and WGL, the first time; false if either is missing. */
static bool load(void)
{
    if (wgl.asked) {
        return wgl.usable;
    }
    wgl.asked = true;
    wgl.lib = LoadLibraryW(L"opengl32.dll");
    if (wgl.lib == NULL) {
        core_log_info("win", "no opengl32.dll: windows drawn without the GPU");
        return false;
    }
    lib_proc(&wgl.CreateContext, "wglCreateContext");
    lib_proc(&wgl.DeleteContext, "wglDeleteContext");
    lib_proc(&wgl.MakeCurrent, "wglMakeCurrent");
    lib_proc(&wgl.GetProcAddress, "wglGetProcAddress");
    if (wgl.CreateContext == NULL || wgl.DeleteContext == NULL || wgl.MakeCurrent == NULL ||
        wgl.GetProcAddress == NULL) {
        core_log_info("win", "opengl32.dll without WGL: windows drawn without the GPU");
        return false;
    }
    wgl.usable = true;
    return true;
}

/* OpenGL's functions, with the first context current; false (and from then on) if the
 * driver lacks one (Windows' own OpenGL 1.1). */
static bool load_functions(void)
{
    CoreError err;
    if (!wgl.loaded && !wgl.failed) {
        if (plat_gl_load(gl_proc, &err)) {
            wgl.loaded = true;
            PROC f = wgl.GetProcAddress("wglSwapIntervalEXT");
            memcpy(&wgl.SwapInterval, &f, sizeof f);
        } else {
            wgl.failed = true;
            core_log_info("win", "%s: windows drawn without the GPU", err.message);
        }
    }
    return wgl.loaded;
}

/* The window's pixel format: 24-bit RGB, double-buffered, OpenGL's; false if none. */
static bool set_pixel_format(HDC dc)
{
    PIXELFORMATDESCRIPTOR pfd;
    int                   format;
    memset(&pfd, 0, sizeof pfd);
    pfd.nSize = sizeof pfd;
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 24;
    pfd.iLayerType = PFD_MAIN_PLANE;
    format = ChoosePixelFormat(dc, &pfd);
    return format != 0 && SetPixelFormat(dc, format, &pfd);
}

bool win_gl_create(PlatWindow *w)
{
    CoreError err;
    WinGl    *gl;
    if (!load()) {
        return false;
    }
    gl = CORE_NEW(WinGl);
    gl->dc = GetDC(w->hwnd);
    if (gl->dc == NULL || !set_pixel_format(gl->dc) ||
        (gl->context = wgl.CreateContext(gl->dc)) == NULL ||
        !wgl.MakeCurrent(gl->dc, gl->context)) {
        core_log_info("win", "no OpenGL context: the window is drawn without the GPU");
        if (gl->context != NULL) {
            wgl.DeleteContext(gl->context);
        }
        if (gl->dc != NULL) {
            ReleaseDC(w->hwnd, gl->dc);
        }
        core_free(gl);
        return false;
    }
    if (!load_functions() || !gl_present_init(&gl->present, &err)) {
        if (wgl.loaded) {
            core_log_info("win", "%s: the window is drawn without the GPU", err.message);
        }
        wgl.MakeCurrent(NULL, NULL);
        wgl.DeleteContext(gl->context);
        ReleaseDC(w->hwnd, gl->dc);
        core_free(gl);
        return false;
    }
    if (wgl.SwapInterval != NULL) {
        wgl.SwapInterval(0);
    }
    w->gl = gl;
    return true;
}

void win_gl_destroy(PlatWindow *w)
{
    if (w->gl == NULL) {
        return;
    }
    wgl.MakeCurrent(w->gl->dc, w->gl->context);
    gl_present_fini(&w->gl->present);
    wgl.MakeCurrent(NULL, NULL);
    wgl.DeleteContext(w->gl->context);
    ReleaseDC(w->hwnd, w->gl->dc);
    core_free(w->gl);
    w->gl = NULL;
}

static void make_current(PlatWindow *w)
{
    wgl.MakeCurrent(w->gl->dc, w->gl->context);
}

static void draw(PlatWindow *w)
{
    gl_present_draw(&w->gl->present, w->width, w->height);
    SwapBuffers(w->gl->dc);
}

void win_gl_present(PlatWindow *w, const PlatRect *rects, size_t count)
{
    PlatFramebuffer fb;
    make_current(w);
    fb.pixels = w->pixels;
    fb.width = w->width;
    fb.height = w->height;
    fb.stride = w->width;
    if (rects == NULL || count > 0) {
        gl_present_update(&w->gl->present, &fb, rects, count);
    }
    draw(w);
}

void win_gl_read(PlatWindow *w, uint32_t *out, int stride)
{
    make_current(w);
    gl_present_draw(&w->gl->present, w->width, w->height);
    gl_present_read(w->width, w->height, out, stride);
    SwapBuffers(w->gl->dc);
}

void win_gl_redraw(PlatWindow *w)
{
    make_current(w);
    draw(w);
}

void win_gl_picture(PlatWindow *w, const PlatPicture *picture)
{
    make_current(w);
    gl_present_picture(&w->gl->present, picture);
}

bool win_gl_shader(PlatWindow *w, const char *fragment, CoreError *err)
{
    make_current(w);
    return gl_present_shader(&w->gl->present, fragment, err);
}
