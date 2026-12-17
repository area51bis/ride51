/*
 * plat/win/win_internal_display.h - State shared by the Windows display
 * files (win_display.c, win_clipboard.c). Internal to src/plat/win.
 */
#ifndef PLAT_WIN_WIN_INTERNAL_DISPLAY_H
#define PLAT_WIN_WIN_INTERNAL_DISPLAY_H

#include "plat/common/event_queue.h"
#include "plat/common/gl_present.h"
#include "plat/display.h"
#include "plat/win/win_internal.h"

/* A window drawn by OpenGL (win_gl.c): its device context (the class's own, CS_OWNDC) and its
 * WGL context. */
typedef struct WinGl {
    HDC         dc;
    HGLRC       context;
    GlPresent   present;
} WinGl;

struct PlatWindow {
    HWND        hwnd;
    HDC         memory_dc;     /* holds the framebuffer's DIB section */
    HBITMAP     bitmap;
    HGDIOBJ     old_bitmap;
    uint32_t   *pixels;
    int         width, height;               /* current framebuffer size */
    int         pending_width, pending_height;
    bool        resize_queued;               /* a RESIZE event is waiting in the queue */
    int         min_width, min_height;       /* client size */
    PlatCursor  cursor;
    void       *user;
    /* The pointer, for the movement of MOVE events; while captured it is
     * put back in the middle of `capture` (warp: where it was sent). */
    bool        pointer_known, tracking_leave;
    int         pointer_x, pointer_y;
    bool        captured, warping;
    PlatRect    capture;
    int         warp_x, warp_y;
    unsigned    buttons_down;                /* mouse buttons held (SetCapture while any) */
    /* plat_window_placement: the client size last seen while not maximized */
    bool        maximized;
    int         normal_width, normal_height;
    HICON       icons[2];                    /* plat_window_set_icon's: big, small */
    WinGl      *gl;                          /* drawn by OpenGL, or NULL */
    PlatWindow *next;
};

typedef struct WinDisplay {
    bool             open;
    HINSTANCE        instance;
    ATOM             window_class;
    HANDLE           wake_event;
    int              scale;
    HCURSOR          cursors[PLAT_CURSOR_COUNT];
    PlatWindow      *windows;
    PlatEventQueue   queue;
    PlatClickTracker clicks;
    bool             key_down[PLAT_SCANCODE_COUNT];
    HHOOK            keyboard_hook;          /* while a window captures the keyboard */
    PlatWindow      *keyboard_owner;
} WinDisplay;

extern WinDisplay g_win;

/* OpenGL (win_gl.c): a window's context (false: none, the window drawn by GDI as any other);
 * its present, its redraw (WM_PAINT), what it shows, its picture, its shader. */
bool win_gl_create(PlatWindow *w);
void win_gl_destroy(PlatWindow *w);
void win_gl_present(PlatWindow *w, const PlatRect *rects, size_t count);
void win_gl_redraw(PlatWindow *w);
void win_gl_read(PlatWindow *w, uint32_t *out, int stride);
void win_gl_picture(PlatWindow *w, const PlatPicture *picture);
bool win_gl_shader(PlatWindow *w, const char *fragment, CoreError *err);

#endif /* PLAT_WIN_WIN_INTERNAL_DISPLAY_H */
