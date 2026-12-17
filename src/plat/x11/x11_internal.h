/*
 * plat/x11/x11_internal.h - State shared by the X11 backend files
 * (display_x11.c, clipboard_x11.c). Internal to src/plat/x11.
 */
#ifndef PLAT_X11_INTERNAL_H
#define PLAT_X11_INTERNAL_H

#include "plat/common/event_queue.h"
#include "plat/common/gl_present.h"
#include "plat/display.h"

#include <X11/Xlib.h>
#include <X11/extensions/XShm.h>
#include <X11/extensions/sync.h>

/* Clipboard (CLIPBOARD selection) state. */
typedef struct X11Clipboard {
    Atom        clipboard;     /* the CLIPBOARD selection */
    Atom        targets;       /* TARGETS */
    Atom        text;          /* TEXT */
    Atom        incr;          /* INCR (incremental transfers) */
    Atom        transfer;      /* our property for incoming data */
    char       *owned_text;    /* UTF-8 we serve while we own the selection */
    size_t      owned_len;
    PlatWindow *owner;         /* window that owns the selection, or NULL */
} X11Clipboard;

/* A window drawn by OpenGL (gl_x11.c). */
typedef XID GLXDrawable;
typedef struct X11Gl {
    struct __GLXcontextRec *context;
    GlPresent               present;
} X11Gl;

struct PlatWindow {
    Window          xwin;
    XIC             ic;
    XImage         *image;
    XShmSegmentInfo shm;
    bool            image_in_shm;
    int             width, height;             /* current framebuffer size */
    int             pending_width, pending_height;
    bool            resize_queued;             /* a RESIZE event is waiting in the queue */
    PlatCursor      cursor;
    void           *user;
    /* The pointer, for the movement of MOVE events; while captured it is
     * warped back to the middle of `capture` (warp: where it was sent). */
    bool            pointer_known;
    int             pointer_x, pointer_y;
    bool            captured, warping;
    PlatRect        capture;
    int             warp_x, warp_y;
    PlatWindow     *next;
    /* _NET_WM_SYNC_REQUEST: the window manager waits until we have drawn a
     * new size before showing it (no unpainted frames while resizing). */
    XSyncCounter    sync_counter;   /* None if unsupported */
    XSyncValue      sync_value;     /* value requested by the window manager */
    bool            sync_pending;   /* set the counter after the next frame */
    /* The placement (plat_window_placement): _NET_WM_STATE says maximized;
     * `normal` is the size last seen while not, `previous` the one before it
     * (window managers may resize before they set the state). */
    bool            maximized;
    int             normal_width, normal_height;
    int             previous_width, previous_height;
    X11Gl          *gl;             /* drawn by OpenGL, or NULL */
    Colormap        colormap;       /* OpenGL's visual's, or None */
};

typedef struct X11State {
    Display         *dpy;
    int              screen;
    Visual          *visual;
    int              depth;
    GC               gc;
    XIM              im;
    Atom             wm_protocols;
    Atom             wm_delete_window;
    Atom             net_wm_name;
    Atom             net_wm_icon;
    Atom             utf8_string;
    Atom             net_wm_sync_request;
    Atom             net_wm_sync_request_counter;
    Atom             net_active_window;
    Atom             net_wm_state;
    Atom             net_wm_state_max_vert;
    Atom             net_wm_state_max_horz;
    bool             sync_usable;   /* XSync extension present */
    bool             shm_usable;
    int              scale;
    int              wake_pipe[2];
    Cursor           cursors[PLAT_CURSOR_COUNT];
    PlatWindow      *windows;
    PlatEventQueue   queue;
    PlatClickTracker clicks;
    bool             key_down[PLAT_SCANCODE_COUNT];
    int              last_x_error;
    X11Clipboard     clipboard;
} X11State;

extern X11State g_x11;

/* OpenGL (gl_x11.c): the visual of the windows it draws (false: none, the system has no
 * OpenGL); a window's context (false: none, the window drawn as any other); its present,
 * its redraw (an exposure), what it shows, its picture. */
bool x11_gl_visual(Visual **visual, int *depth);
bool x11_gl_create(PlatWindow *w);
void x11_gl_destroy(PlatWindow *w);
void x11_gl_present(PlatWindow *w, const PlatRect *rects, size_t count);
void x11_gl_redraw(PlatWindow *w);
void x11_gl_read(PlatWindow *w, uint32_t *out, int stride);
void x11_gl_picture(PlatWindow *w, const PlatPicture *picture);
bool x11_gl_shader(PlatWindow *w, const char *fragment, CoreError *err);

/* Clipboard hooks called by the display event loop. */
void x11_clipboard_init(void);
void x11_clipboard_fini(void);
void x11_clipboard_window_destroyed(PlatWindow *window);
/* Returns true if the event was a clipboard event and was handled. */
bool x11_clipboard_handle_event(XEvent *xe);

#endif /* PLAT_X11_INTERNAL_H */
