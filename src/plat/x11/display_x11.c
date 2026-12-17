/*
 * X11 display backend (D-010): Xlib + XKB + MIT-SHM.
 *
 * - Framebuffer: an XImage per window. Its pixels live in a shared-memory
 *   segment when MIT-SHM is usable (local server), else in our heap.
 * - Text input goes through an X input method (XIM), so dead keys and compose
 *   sequences work (e.g_x11. Spanish layout: ´ + a = á). The IM needs the locale's
 *   LC_CTYPE, which plat_display_open sets with setlocale(LC_CTYPE, ""). Only
 *   LC_CTYPE is touched: number formatting (LC_NUMERIC) stays "C".
 * - Wake-ups from other threads use a non-blocking pipe polled together with
 *   the X connection.
 */
#define _DEFAULT_SOURCE

#include "plat/display.h"

#include "core/alloc.h"
#include "core/assert.h"
#include "core/log.h"
#include "core/path.h"
#include "core/str.h"
#include "plat/common/event_queue.h"
#include "plat/fs.h"
#include "plat/x11/x11_internal.h"
#include "plat/x11/x11_keymap.h"

#include <X11/XKBlib.h>
#include <X11/Xlib.h>
#include <X11/Xresource.h>
#include <X11/Xutil.h>
#include <X11/cursorfont.h>
#include <X11/Xatom.h>
#include <X11/extensions/XShm.h>

#include <errno.h>
#include <fcntl.h>
#include <locale.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ipc.h>
#include <sys/shm.h>
#include <unistd.h>

X11State g_x11;


/* ---- X error handling -------------------------------------------------- */

/* Xlib's default handler exits the process. Errors are recorded instead, and
 * the operations that can fail (MIT-SHM attach) check for them. */
static int x_error_handler(Display *dpy, XErrorEvent *e)
{
    char text[128];
    XGetErrorText(dpy, e->error_code, text, sizeof text);
    g_x11.last_x_error = e->error_code;
    core_log_debug("x11", "X error %d (%s), request %d", e->error_code, text, e->request_code);
    return 0;
}

/* ---- Scale ------------------------------------------------------------- */

static int read_desktop_scale(Display *dpy)
{
    char *resources = XResourceManagerString(dpy);
    int scale = 1;

    if (resources) {
        XrmDatabase db = XrmGetStringDatabase(resources);
        char *type = NULL;
        XrmValue value;
        if (db && XrmGetResource(db, "Xft.dpi", "Xft.Dpi", &type, &value) && value.addr) {
            int dpi = atoi(value.addr);
            if (dpi > 0) {
                scale = (dpi + 48) / 96;   /* nearest integer multiple of 96 dpi */
            }
        }
        if (db) {
            XrmDestroyDatabase(db);
        }
    }
    return scale < 1 ? 1 : scale;
}

/* ---- Display ----------------------------------------------------------- */

static bool visual_is_xrgb8888(const Visual *v)
{
    return v->red_mask == 0xFF0000 && v->green_mask == 0x00FF00 && v->blue_mask == 0x0000FF;
}

CoreStatus plat_display_open(CoreError *err)
{
    int major, minor;
    Bool pixmaps;

    CORE_VERIFY(g_x11.dpy == NULL);
    memset(&g_x11, 0, sizeof g_x11);
    g_x11.wake_pipe[0] = g_x11.wake_pipe[1] = -1;

    setlocale(LC_CTYPE, "");
    XSetErrorHandler(x_error_handler);

    g_x11.dpy = XOpenDisplay(NULL);
    if (!g_x11.dpy) {
        return core_error_set(err, CORE_STATUS_PLATFORM_ERROR,
                              "cannot connect to the X server (DISPLAY=%s)",
                              getenv("DISPLAY") ? getenv("DISPLAY") : "unset");
    }
    g_x11.screen = DefaultScreen(g_x11.dpy);
    g_x11.visual = DefaultVisual(g_x11.dpy, g_x11.screen);
    g_x11.depth = DefaultDepth(g_x11.dpy, g_x11.screen);
    if (g_x11.visual->class != TrueColor || g_x11.depth < 24 || !visual_is_xrgb8888(g_x11.visual)) {
        plat_display_close();
        return core_error_set(err, CORE_STATUS_UNSUPPORTED,
                              "the X server's default visual is not 24-bit TrueColor RGB");
    }
    g_x11.gc = DefaultGC(g_x11.dpy, g_x11.screen);

    if (pipe(g_x11.wake_pipe) != 0 ||
        fcntl(g_x11.wake_pipe[0], F_SETFL, O_NONBLOCK) != 0 ||
        fcntl(g_x11.wake_pipe[1], F_SETFL, O_NONBLOCK) != 0 ||
        fcntl(g_x11.wake_pipe[0], F_SETFD, FD_CLOEXEC) != 0 ||
        fcntl(g_x11.wake_pipe[1], F_SETFD, FD_CLOEXEC) != 0) {
        int saved = errno;
        plat_display_close();
        return core_error_set(err, CORE_STATUS_PLATFORM_ERROR, "cannot create wake pipe (errno %d)",
                              saved);
    }

    g_x11.wm_protocols = XInternAtom(g_x11.dpy, "WM_PROTOCOLS", False);
    g_x11.wm_delete_window = XInternAtom(g_x11.dpy, "WM_DELETE_WINDOW", False);
    g_x11.net_wm_name = XInternAtom(g_x11.dpy, "_NET_WM_NAME", False);
    g_x11.net_wm_icon = XInternAtom(g_x11.dpy, "_NET_WM_ICON", False);
    g_x11.utf8_string = XInternAtom(g_x11.dpy, "UTF8_STRING", False);
    g_x11.net_wm_sync_request = XInternAtom(g_x11.dpy, "_NET_WM_SYNC_REQUEST", False);
    g_x11.net_wm_sync_request_counter =
        XInternAtom(g_x11.dpy, "_NET_WM_SYNC_REQUEST_COUNTER", False);
    g_x11.net_active_window = XInternAtom(g_x11.dpy, "_NET_ACTIVE_WINDOW", False);
    g_x11.net_wm_state = XInternAtom(g_x11.dpy, "_NET_WM_STATE", False);
    g_x11.net_wm_state_max_vert = XInternAtom(g_x11.dpy, "_NET_WM_STATE_MAXIMIZED_VERT", False);
    g_x11.net_wm_state_max_horz = XInternAtom(g_x11.dpy, "_NET_WM_STATE_MAXIMIZED_HORZ", False);
    {
        int sync_event, sync_error, sync_major, sync_minor;
        g_x11.sync_usable = XSyncQueryExtension(g_x11.dpy, &sync_event, &sync_error) &&
                            XSyncInitialize(g_x11.dpy, &sync_major, &sync_minor);
    }
    x11_clipboard_init();

    /* Without detectable auto-repeat, X reports held keys as release+press pairs. */
    XkbSetDetectableAutoRepeat(g_x11.dpy, True, NULL);

    g_x11.shm_usable = XShmQueryVersion(g_x11.dpy, &major, &minor, &pixmaps) == True;

    if (XSupportsLocale() && XSetLocaleModifiers("") != NULL) {
        g_x11.im = XOpenIM(g_x11.dpy, NULL, NULL, NULL);
    }
    if (!g_x11.im) {
        core_log_warn("x11", "no X input method: dead keys and compose sequences will not work");
    }

    g_x11.scale = read_desktop_scale(g_x11.dpy);
    core_log_info("x11", "display open: scale %d, MIT-SHM %s, XSync %s, input method %s",
                  g_x11.scale, g_x11.shm_usable ? "yes" : "no", g_x11.sync_usable ? "yes" : "no",
                  g_x11.im ? "yes" : "no");
    return CORE_STATUS_OK;
}

void plat_display_close(void)
{
    int i;

    if (!g_x11.dpy) {
        return;
    }
    if (g_x11.windows) {
        core_log_warn("x11", "display closed with windows still open; destroying them");
        while (g_x11.windows) {
            plat_window_destroy(g_x11.windows);
        }
    }
    for (i = 0; i < PLAT_CURSOR_COUNT; i++) {
        if (g_x11.cursors[i]) {
            XFreeCursor(g_x11.dpy, g_x11.cursors[i]);
        }
    }
    if (g_x11.im) {
        XCloseIM(g_x11.im);
    }
    x11_clipboard_fini();
    XCloseDisplay(g_x11.dpy);
    for (i = 0; i < 2; i++) {
        if (g_x11.wake_pipe[i] >= 0) {
            close(g_x11.wake_pipe[i]);
        }
    }
    memset(&g_x11, 0, sizeof g_x11);
}

bool plat_display_is_open(void)
{
    return g_x11.dpy != NULL;
}

int plat_display_scale(void)
{
    return g_x11.scale;
}

void plat_display_wake(void)
{
    /* EAGAIN (pipe full) is fine: a wake-up is already pending. */
    ssize_t n = write(g_x11.wake_pipe[1], "w", 1);
    CORE_UNUSED(n);
}

void plat_display_wait(uint64_t timeout_ns)
{
    struct pollfd fds[2];
    int timeout_ms;

    if (!plat_event_queue_empty(&g_x11.queue) || XPending(g_x11.dpy) > 0) {
        return;   /* XPending also flushed our output */
    }
    if (timeout_ns == UINT64_MAX) {
        timeout_ms = -1;
    } else {
        uint64_t ms = (timeout_ns + 999999u) / 1000000u;
        timeout_ms = ms > 0x7FFFFFFF ? 0x7FFFFFFF : (int)ms;
    }
    fds[0].fd = ConnectionNumber(g_x11.dpy);
    fds[0].events = POLLIN;
    fds[1].fd = g_x11.wake_pipe[0];
    fds[1].events = POLLIN;
    while (poll(fds, 2, timeout_ms) < 0 && errno == EINTR) {
        /* retry after a signal */
    }
}

/* ---- Framebuffer images ------------------------------------------------ */

static void destroy_image(PlatWindow *w)
{
    if (!w->image) {
        return;
    }
    if (w->image_in_shm) {
        XShmDetach(g_x11.dpy, &w->shm);
        XSync(g_x11.dpy, False);
        shmdt(w->shm.shmaddr);
    } else {
        core_free(w->image->data);
    }
    w->image->data = NULL;   /* XDestroyImage must not free() our memory */
    XDestroyImage(w->image);
    w->image = NULL;
}

static bool create_shm_image(PlatWindow *w, int width, int height)
{
    XImage *img = XShmCreateImage(g_x11.dpy, g_x11.visual, (unsigned)g_x11.depth, ZPixmap, NULL,
                                  &w->shm, (unsigned)width, (unsigned)height);
    if (!img) {
        return false;
    }
    w->shm.shmid = shmget(IPC_PRIVATE, (size_t)img->bytes_per_line * (size_t)height,
                          IPC_CREAT | 0600);
    if (w->shm.shmid < 0) {
        XDestroyImage(img);
        return false;
    }
    w->shm.shmaddr = img->data = (char *)shmat(w->shm.shmid, NULL, 0);
    /* Marked for removal now: the segment disappears once both sides detach,
     * even if the process crashes. */
    shmctl(w->shm.shmid, IPC_RMID, NULL);
    if (w->shm.shmaddr == (char *)-1) {
        img->data = NULL;
        XDestroyImage(img);
        return false;
    }
    w->shm.readOnly = False;
    g_x11.last_x_error = 0;
    XShmAttach(g_x11.dpy, &w->shm);
    XSync(g_x11.dpy, False);
    if (g_x11.last_x_error != 0) {
        /* Typically a remote X server: MIT-SHM exists but cannot be used. */
        shmdt(w->shm.shmaddr);
        img->data = NULL;
        XDestroyImage(img);
        g_x11.shm_usable = false;
        core_log_info("x11", "MIT-SHM attach failed; using plain XPutImage");
        return false;
    }
    w->image = img;
    w->image_in_shm = true;
    return true;
}

static bool create_heap_image(PlatWindow *w, int width, int height)
{
    size_t bytes = (size_t)width * (size_t)height * 4u;
    char *data = (char *)core_try_alloc(bytes);
    if (!data) {
        return false;
    }
    w->image = XCreateImage(g_x11.dpy, g_x11.visual, (unsigned)g_x11.depth, ZPixmap, 0, data,
                            (unsigned)width, (unsigned)height, 32, 0);
    if (!w->image) {
        core_free(data);
        return false;
    }
    w->image_in_shm = false;
    return true;
}

/* (Re)creates the window's image at the given size, cleared to black. */
static bool create_image(PlatWindow *w, int width, int height)
{
    width = CORE_MAX(width, 1);
    height = CORE_MAX(height, 1);
    destroy_image(w);
    /* OpenGL reads the pixels itself: shared memory with the server is of no use */
    if (!(g_x11.shm_usable && w->gl == NULL && create_shm_image(w, width, height)) &&
        !create_heap_image(w, width, height)) {
        return false;
    }
    if (w->image->bits_per_pixel != 32) {
        destroy_image(w);
        core_log_error("x11", "unsupported image format (%d bits per pixel)",
                       w->image->bits_per_pixel);
        return false;
    }
    memset(w->image->data, 0, (size_t)w->image->bytes_per_line * (size_t)height);
    w->width = width;
    w->height = height;
    return true;
}

/* ---- Windows ----------------------------------------------------------- */

static PlatWindow *find_window(Window xwin)
{
    PlatWindow *w;
    for (w = g_x11.windows; w; w = w->next) {
        if (w->xwin == xwin) {
            return w;
        }
    }
    return NULL;
}

static void set_size_hints(PlatWindow *w, const PlatWindowDesc *desc)
{
    XSizeHints *hints = XAllocSizeHints();
    if (!hints) {
        return;
    }
    if (desc->resizable) {
        hints->flags = PMinSize;
        hints->min_width = CORE_MAX(desc->min_width, 1);
        hints->min_height = CORE_MAX(desc->min_height, 1);
    } else {
        hints->flags = PMinSize | PMaxSize;
        hints->min_width = hints->max_width = desc->width;
        hints->min_height = hints->max_height = desc->height;
    }
    XSetWMNormalHints(g_x11.dpy, w->xwin, hints);
    XFree(hints);
}

/* Announces WM_DELETE_WINDOW and, when XSync is available, the
 * _NET_WM_SYNC_REQUEST protocol with its counter. */
/* WM_CLASS, which desktops use to group windows and find the program's icon:
 * the executable's name ("ride51", "ride-zx") and the same name capitalized. */
static void set_class_hint(Window xwin)
{
    CoreStrBuf path, name, cls;
    XClassHint hint;

    core_strbuf_init(&path);
    core_strbuf_init(&name);
    core_strbuf_init(&cls);
    if (plat_program_path(&path, NULL) == CORE_STATUS_OK) {
        core_strbuf_append_str(&name, core_path_filename(core_strbuf_view(&path)));
    }
    core_strbuf_append_cstr(&cls, core_strbuf_cstr(&name));
    if (cls.len > 0 && cls.data[0] >= 'a' && cls.data[0] <= 'z') {
        cls.data[0] = (char)(cls.data[0] - 'a' + 'A');
    }
    hint.res_name = (char *)core_strbuf_cstr(&name);
    hint.res_class = (char *)core_strbuf_cstr(&cls);
    XSetClassHint(g_x11.dpy, xwin, &hint);
    core_strbuf_fini(&cls);
    core_strbuf_fini(&name);
    core_strbuf_fini(&path);
}

static void setup_sync_counter(PlatWindow *w)
{
    Atom protocols[2];
    int count = 0;

    protocols[count++] = g_x11.wm_delete_window;
    w->sync_counter = None;
    if (g_x11.sync_usable) {
        XSyncValue zero;
        XSyncIntToValue(&zero, 0);
        w->sync_counter = XSyncCreateCounter(g_x11.dpy, zero);
        if (w->sync_counter != None) {
            unsigned long id = (unsigned long)w->sync_counter;
            XChangeProperty(g_x11.dpy, w->xwin, g_x11.net_wm_sync_request_counter, XA_CARDINAL,
                            32, PropModeReplace, (unsigned char *)&id, 1);
            protocols[count++] = g_x11.net_wm_sync_request;
        }
    }
    XSetWMProtocols(g_x11.dpy, w->xwin, protocols, count);
}

/* Tells the window manager the requested frame is on screen. */
static void complete_sync(PlatWindow *w)
{
    if (w->sync_pending && w->sync_counter != None) {
        XSyncSetCounter(g_x11.dpy, w->sync_counter, w->sync_value);
        XFlush(g_x11.dpy);
    }
    w->sync_pending = false;
}

static void create_input_context(PlatWindow *w, long *event_mask)
{
    long im_mask = 0;

    if (!g_x11.im) {
        return;
    }
    w->ic = XCreateIC(g_x11.im, XNInputStyle, XIMPreeditNothing | XIMStatusNothing,
                      XNClientWindow, w->xwin, XNFocusWindow, w->xwin, (char *)NULL);
    if (!w->ic) {
        core_log_warn("x11", "cannot create an input context; text input without dead keys");
        return;
    }
    if (XGetICValues(w->ic, XNFilterEvents, &im_mask, (char *)NULL) == NULL) {
        *event_mask |= im_mask;
    }
}

/* Whether the window manager has the window maximized both ways (EWMH _NET_WM_STATE). */
static bool query_maximized(const PlatWindow *w)
{
    Atom           type;
    int            format;
    unsigned long  count, after, i;
    unsigned char *data = NULL;
    bool           vert = false, horz = false;

    if (XGetWindowProperty(g_x11.dpy, w->xwin, g_x11.net_wm_state, 0, 64, False, XA_ATOM,
                           &type, &format, &count, &after, &data) != Success) {
        return false;
    }
    if (data && type == XA_ATOM && format == 32) {
        const Atom *atoms = (const Atom *)(void *)data;   /* format 32: longs */
        for (i = 0; i < count; i++) {
            vert = vert || atoms[i] == g_x11.net_wm_state_max_vert;
            horz = horz || atoms[i] == g_x11.net_wm_state_max_horz;
        }
    }
    if (data) {
        XFree(data);
    }
    return vert && horz;
}

/* The state as the window manager has it now; a size taken while it was
 * maximizing is not the normal one. */
static void update_maximized(PlatWindow *w)
{
    bool maximized = query_maximized(w);
    if (maximized && !w->maximized && w->normal_width == w->pending_width &&
        w->normal_height == w->pending_height) {
        w->normal_width = w->previous_width;
        w->normal_height = w->previous_height;
    }
    w->maximized = maximized;
}

/* Before mapping, the window asks to start maximized (EWMH). */
static void set_initial_maximized(PlatWindow *w)
{
    Atom state[2];
    state[0] = g_x11.net_wm_state_max_vert;
    state[1] = g_x11.net_wm_state_max_horz;
    XChangeProperty(g_x11.dpy, w->xwin, g_x11.net_wm_state, XA_ATOM, 32, PropModeReplace,
                    (const unsigned char *)state, 2);
}

void plat_window_placement(const PlatWindow *window, PlatWindowPlacement *out)
{
    out->width = window->normal_width;
    out->height = window->normal_height;
    out->maximized = window->maximized;
}

PlatWindow *plat_window_create(const PlatWindowDesc *desc, CoreError *err)
{
    XSetWindowAttributes attrs;
    Visual *visual = g_x11.visual;
    int depth = g_x11.depth;
    bool gpu = desc->gpu && x11_gl_visual(&visual, &depth);
    long event_mask = ExposureMask | StructureNotifyMask | FocusChangeMask | KeyPressMask |
                      KeyReleaseMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask |
                      LeaveWindowMask | PropertyChangeMask;   /* property: clipboard INCR */
    PlatWindow *w;

    CORE_VERIFY(g_x11.dpy != NULL);
    w = CORE_NEW(PlatWindow);
    memset(&attrs, 0, sizeof attrs);
    attrs.background_pixmap = None;   /* we paint everything; avoids flicker */
    attrs.bit_gravity = NorthWestGravity;   /* keep contents on resize; only new areas change */
    attrs.event_mask = event_mask;
    attrs.colormap = gpu ? XCreateColormap(g_x11.dpy, RootWindow(g_x11.dpy, g_x11.screen),
                                           visual, AllocNone)
                         : None;
    w->colormap = attrs.colormap;
    w->xwin = XCreateWindow(g_x11.dpy, RootWindow(g_x11.dpy, g_x11.screen), 0, 0,
                            (unsigned)CORE_MAX(desc->width, 1),
                            (unsigned)CORE_MAX(desc->height, 1), 0,
                            depth, InputOutput, visual,
                            CWBackPixmap | CWBitGravity | CWEventMask | (gpu ? CWColormap : 0),
                            &attrs);
    if (!w->xwin) {
        if (w->colormap != None) {
            XFreeColormap(g_x11.dpy, w->colormap);
        }
        core_free(w);
        core_error_set(err, CORE_STATUS_PLATFORM_ERROR, "cannot create X window");
        return NULL;
    }
    if (gpu) {
        x11_gl_create(w);   /* else drawn as any other (the visual is the same kind) */
    }
    if (!create_image(w, desc->width, desc->height)) {
        XDestroyWindow(g_x11.dpy, w->xwin);
        core_free(w);
        core_error_set(err, CORE_STATUS_OUT_OF_MEMORY, "cannot create a %dx%d framebuffer",
                       desc->width, desc->height);
        return NULL;
    }
    w->pending_width = w->width;
    w->pending_height = w->height;
    w->normal_width = w->previous_width = w->width;
    w->normal_height = w->previous_height = w->height;
    w->maximized = desc->maximized;

    create_input_context(w, &event_mask);
    XSelectInput(g_x11.dpy, w->xwin, event_mask);
    setup_sync_counter(w);
    set_class_hint(w->xwin);
    set_size_hints(w, desc);
    plat_window_set_title(w, desc->title ? desc->title : "");
    if (desc->maximized) {
        set_initial_maximized(w);
    }

    w->next = g_x11.windows;
    g_x11.windows = w;
    XMapWindow(g_x11.dpy, w->xwin);
    XFlush(g_x11.dpy);
    return w;
}

void plat_window_destroy(PlatWindow *window)
{
    PlatWindow **link;

    if (!window) {
        return;
    }
    for (link = &g_x11.windows; *link; link = &(*link)->next) {
        if (*link == window) {
            *link = window->next;
            break;
        }
    }
    if (g_x11.clicks.window == window) {
        g_x11.clicks.window = NULL;
        g_x11.clicks.clicks = 0;
    }
    plat_window_capture(window, NULL);
    plat_event_queue_forget_window(&g_x11.queue, window);
    x11_clipboard_window_destroyed(window);
    x11_gl_destroy(window);
    destroy_image(window);
    if (window->ic) {
        XDestroyIC(window->ic);
    }
    if (window->sync_counter != None) {
        XSyncDestroyCounter(g_x11.dpy, window->sync_counter);
    }
    XDestroyWindow(g_x11.dpy, window->xwin);
    if (window->colormap != None) {
        XFreeColormap(g_x11.dpy, window->colormap);
    }
    XFlush(g_x11.dpy);
    core_free(window);
}

void plat_window_set_title(PlatWindow *window, const char *title)
{
    /* _NET_WM_NAME carries UTF-8; WM_NAME is the legacy fallback. */
    XChangeProperty(g_x11.dpy, window->xwin, g_x11.net_wm_name, g_x11.utf8_string, 8,
                    PropModeReplace, (const unsigned char *)title, (int)strlen(title));
    XStoreName(g_x11.dpy, window->xwin, title);
}

/* _NET_WM_ICON (EWMH): each picture's width, height and ARGB pixels, one after another, as
 * CARDINALs (which Xlib passes as longs). */
void plat_window_set_icon(PlatWindow *window, const PlatIcon *icons, size_t count)
{
    size_t         n = 0, i, k, at = 0;
    unsigned long *data;
    for (i = 0; i < count; i++) {
        n += 2 + (size_t)icons[i].width * (size_t)icons[i].height;
    }
    if (n == 0) {
        XDeleteProperty(g_x11.dpy, window->xwin, g_x11.net_wm_icon);
        return;
    }
    data = (unsigned long *)core_alloc(n * sizeof(unsigned long));
    for (i = 0; i < count; i++) {
        size_t pixels = (size_t)icons[i].width * (size_t)icons[i].height;
        data[at++] = (unsigned long)icons[i].width;
        data[at++] = (unsigned long)icons[i].height;
        for (k = 0; k < pixels; k++) {
            data[at++] = icons[i].pixels[k];
        }
    }
    XChangeProperty(g_x11.dpy, window->xwin, g_x11.net_wm_icon, XA_CARDINAL, 32,
                    PropModeReplace, (const unsigned char *)data, (int)n);
    core_free(data);
}

/* Asks the window manager (EWMH) to activate it, which raises it and
 * gives it the keyboard focus; window managers may refuse (focus stealing
 * prevention), so it is raised too. */
void plat_window_activate(PlatWindow *window)
{
    XEvent e;
    memset(&e, 0, sizeof e);
    e.xclient.type = ClientMessage;
    e.xclient.window = window->xwin;
    e.xclient.message_type = g_x11.net_active_window;
    e.xclient.format = 32;
    e.xclient.data.l[0] = 1;   /* source: an application */
    e.xclient.data.l[1] = CurrentTime;
    XSendEvent(g_x11.dpy, RootWindow(g_x11.dpy, g_x11.screen), False,
               SubstructureRedirectMask | SubstructureNotifyMask, &e);
    XRaiseWindow(g_x11.dpy, window->xwin);
    XFlush(g_x11.dpy);
}

PlatFramebuffer plat_window_framebuffer(PlatWindow *window)
{
    PlatFramebuffer fb;

    /* The image is resized lazily: interactive resizing produces many
     * ConfigureNotify events and only the size actually used matters. */
    if (window->pending_width != window->width || window->pending_height != window->height) {
        if (!create_image(window, window->pending_width, window->pending_height)) {
            core_panic("cannot allocate a %dx%d framebuffer", window->pending_width,
                       window->pending_height);
        }
    }
    fb.pixels = (uint32_t *)window->image->data;
    fb.width = window->width;
    fb.height = window->height;
    fb.stride = window->image->bytes_per_line / 4;
    return fb;
}

static void put_rect(PlatWindow *w, int x, int y, int width, int height)
{
    int x0 = CORE_MAX(x, 0), y0 = CORE_MAX(y, 0);
    int x1 = CORE_MIN(x + width, w->width), y1 = CORE_MIN(y + height, w->height);

    if (x1 <= x0 || y1 <= y0) {
        return;
    }
    if (w->image_in_shm) {
        XShmPutImage(g_x11.dpy, w->xwin, g_x11.gc, w->image, x0, y0, x0, y0,
                     (unsigned)(x1 - x0), (unsigned)(y1 - y0), False);
    } else {
        XPutImage(g_x11.dpy, w->xwin, g_x11.gc, w->image, x0, y0, x0, y0,
                  (unsigned)(x1 - x0), (unsigned)(y1 - y0));
    }
}

void plat_window_present(PlatWindow *window, const PlatRect *rects, size_t count)
{
    size_t i;

    if (window->gl != NULL) {
        x11_gl_present(window, rects, count);
        if (window->pending_width == window->width && window->pending_height == window->height) {
            complete_sync(window);
        }
        return;
    }
    if (!rects) {
        put_rect(window, 0, 0, window->width, window->height);
    } else {
        for (i = 0; i < count; i++) {
            put_rect(window, rects[i].x, rects[i].y, rects[i].width, rects[i].height);
        }
    }
    /* With shared memory the server reads our pixels asynchronously, so we
     * wait until it is done before the application draws again. */
    if (window->image_in_shm) {
        XSync(g_x11.dpy, False);
    } else {
        XFlush(g_x11.dpy);
    }
    if (window->pending_width == window->width && window->pending_height == window->height) {
        complete_sync(window);
    }
}

void plat_window_read(PlatWindow *window, uint32_t *out, int stride)
{
    PlatFramebuffer fb = plat_window_framebuffer(window);
    int             y;
    if (window->gl != NULL) {
        x11_gl_read(window, out, stride);
        return;
    }
    for (y = 0; y < fb.height; y++) {
        memcpy(out + (size_t)y * (size_t)stride, fb.pixels + (size_t)y * (size_t)fb.stride,
               (size_t)fb.width * sizeof *out);
    }
}

bool plat_window_gpu(const PlatWindow *window)
{
    return window->gl != NULL;
}

void plat_window_set_picture(PlatWindow *window, const PlatPicture *picture)
{
    if (window->gl != NULL) {
        x11_gl_picture(window, picture);
    }
}

bool plat_window_set_shader(PlatWindow *window, const char *fragment, CoreError *err)
{
    return window->gl == NULL || x11_gl_shader(window, fragment, err);
}

void plat_window_set_shader_value(PlatWindow *window, const char *name, float value)
{
    if (window->gl != NULL) {
        gl_present_value(&window->gl->present, name, value);   /* no call to OpenGL */
    }
}

void plat_window_set_tube(PlatWindow *window, uint32_t tint, float persistence)
{
    if (window->gl != NULL) {
        gl_present_tube(&window->gl->present, tint, persistence);   /* no call to OpenGL */
    }
}

void plat_window_set_user(PlatWindow *window, void *user) { window->user = user; }
void *plat_window_user(const PlatWindow *window) { return window->user; }

static Cursor make_hidden_cursor(void)
{
    static char empty[8];
    XColor black;
    Pixmap pixmap = XCreateBitmapFromData(g_x11.dpy, RootWindow(g_x11.dpy, g_x11.screen), empty,
                                          8, 8);
    Cursor cursor;

    memset(&black, 0, sizeof black);
    cursor = XCreatePixmapCursor(g_x11.dpy, pixmap, pixmap, &black, &black, 0, 0);
    XFreePixmap(g_x11.dpy, pixmap);
    return cursor;
}

static Cursor hidden_cursor(void)
{
    if (!g_x11.cursors[PLAT_CURSOR_HIDDEN]) {
        g_x11.cursors[PLAT_CURSOR_HIDDEN] = make_hidden_cursor();
    }
    return g_x11.cursors[PLAT_CURSOR_HIDDEN];
}

bool plat_window_capture(PlatWindow *window, const PlatRect *area)
{
    const unsigned mask = ButtonPressMask | ButtonReleaseMask | PointerMotionMask;
    if (area == NULL) {
        if (window->captured) {
            XUngrabPointer(g_x11.dpy, CurrentTime);
            XUngrabKeyboard(g_x11.dpy, CurrentTime);
            XFlush(g_x11.dpy);
        }
        window->captured = false;
        window->warping = false;
        return true;
    }
    if (window->captured) {
        window->capture = *area;
        return true;
    }
    if (XGrabKeyboard(g_x11.dpy, window->xwin, True, GrabModeAsync, GrabModeAsync,
                      CurrentTime) != GrabSuccess) {
        return false;
    }
    if (XGrabPointer(g_x11.dpy, window->xwin, True, mask, GrabModeAsync, GrabModeAsync,
                     window->xwin, hidden_cursor(), CurrentTime) != GrabSuccess) {
        XUngrabKeyboard(g_x11.dpy, CurrentTime);
        XFlush(g_x11.dpy);
        return false;
    }
    window->captured = true;
    window->capture = *area;
    window->warp_x = area->x + area->width / 2;
    window->warp_y = area->y + area->height / 2;
    window->warping = true;
    XWarpPointer(g_x11.dpy, None, window->xwin, 0, 0, 0, 0, window->warp_x, window->warp_y);
    XFlush(g_x11.dpy);
    return true;
}

void plat_window_set_cursor(PlatWindow *window, PlatCursor cursor)
{
    /* X core cursor font shapes per PlatCursor (themed by Xlib when libXcursor
     * is available at runtime). */
    static const unsigned int shapes[PLAT_CURSOR_COUNT] = {
        XC_left_ptr, XC_xterm, XC_hand2, XC_watch, XC_fleur, XC_sb_h_double_arrow,
        XC_sb_v_double_arrow, XC_bottom_right_corner, XC_bottom_left_corner, 0
    };

    CORE_ASSERT((unsigned)cursor < PLAT_CURSOR_COUNT);
    if (window->cursor == cursor) {
        return;
    }
    if (!g_x11.cursors[cursor]) {
        g_x11.cursors[cursor] = cursor == PLAT_CURSOR_HIDDEN
                                    ? hidden_cursor()
                                    : XCreateFontCursor(g_x11.dpy, shapes[cursor]);
    }
    XDefineCursor(g_x11.dpy, window->xwin, g_x11.cursors[cursor]);
    window->cursor = cursor;
    XFlush(g_x11.dpy);
}

/* ---- Event translation ------------------------------------------------- */

static uint32_t modifiers_from_state(unsigned int state)
{
    /* Conventional X modifier mapping: Mod1 = Alt, Mod2 = NumLock,
     * Mod4 = Super, Mod5 = AltGr (ISO_Level3_Shift). */
    static const struct { unsigned int mask; uint32_t mod; } map[] = {
        { ShiftMask, PLAT_MOD_SHIFT },   { ControlMask, PLAT_MOD_CTRL },
        { Mod1Mask, PLAT_MOD_ALT },      { Mod4Mask, PLAT_MOD_SUPER },
        { Mod5Mask, PLAT_MOD_ALTGR },    { LockMask, PLAT_MOD_CAPSLOCK },
        { Mod2Mask, PLAT_MOD_NUMLOCK },
    };
    uint32_t mods = 0;
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(map); i++) {
        if (state & map[i].mask) {
            mods |= map[i].mod;
        }
    }
    return mods;
}

static void push(PlatEventType type, PlatWindow *w, uint32_t mods, PlatEvent *ev)
{
    ev->type = type;
    ev->window = w;
    ev->modifiers = mods;
    plat_event_queue_push(&g_x11.queue, ev);
}

static void push_text(PlatWindow *w, uint32_t mods, const char *utf8, size_t len)
{
    size_t i = 0;
    while (i < len) {
        PlatEvent ev;
        uint32_t cp;
        i += core_utf8_decode(utf8 + i, len - i, &cp);
        if (cp < 0x20 || cp == 0x7F) {
            continue;   /* control characters (e.g_x11. from Ctrl+key) are not text */
        }
        memset(&ev, 0, sizeof ev);
        ev.as.text.codepoint = cp;
        push(PLAT_EVENT_TEXT, w, mods, &ev);
    }
}

static void translate_key_press(PlatWindow *w, XKeyEvent *xk)
{
    PlatEvent ev;
    PlatScancode sc = x11_scancode_from_keycode(xk->keycode);
    unsigned group = (xk->state >> 13) & 3u;   /* XKB group bits of the core state */
    KeySym unshifted = XkbKeycodeToKeysym(g_x11.dpy, (KeyCode)xk->keycode, (int)group, 0);
    uint32_t mods = modifiers_from_state(xk->state);
    char text[64];
    KeySym keysym = NoSymbol;
    int len;

    memset(&ev, 0, sizeof ev);
    ev.as.key.scancode = sc;
    ev.as.key.key = x11_logical_key(unshifted, sc);
    ev.as.key.repeat = g_x11.key_down[sc];
    g_x11.key_down[sc] = true;
    push(PLAT_EVENT_KEY_DOWN, w, mods, &ev);

    if (w->ic) {
        Status status = 0;
        len = Xutf8LookupString(w->ic, xk, text, (int)sizeof text, &keysym, &status);
        if (status == XLookupChars || status == XLookupBoth) {
            push_text(w, mods, text, (size_t)len);
        }
    } else {
        char latin1[8];
        len = XLookupString(xk, latin1, (int)sizeof latin1, &keysym, NULL);
        if (len > 0) {
            char utf8[4];
            size_t n = core_utf8_encode(x11_keysym_to_unicode(keysym), utf8);
            push_text(w, mods, utf8, n);
        }
    }
}

static void translate_key_release(PlatWindow *w, XKeyEvent *xk)
{
    PlatEvent ev;
    PlatScancode sc = x11_scancode_from_keycode(xk->keycode);
    unsigned group = (xk->state >> 13) & 3u;
    KeySym unshifted = XkbKeycodeToKeysym(g_x11.dpy, (KeyCode)xk->keycode, (int)group, 0);

    memset(&ev, 0, sizeof ev);
    ev.as.key.scancode = sc;
    ev.as.key.key = x11_logical_key(unshifted, sc);
    g_x11.key_down[sc] = false;
    push(PLAT_EVENT_KEY_UP, w, modifiers_from_state(xk->state), &ev);
}

static void translate_button(PlatWindow *w, XButtonEvent *xb, bool press)
{
    /* X button numbers: 1-3 left/middle/right, 4-7 wheel, 8-9 back/forward. */
    static const struct { bool is_wheel; PlatMouseButton button; float dx, dy; } buttons[10] = {
        { false, PLAT_MOUSE_LEFT, 0, 0 },       /* 0: unused */
        { false, PLAT_MOUSE_LEFT, 0, 0 },       { false, PLAT_MOUSE_MIDDLE, 0, 0 },
        { false, PLAT_MOUSE_RIGHT, 0, 0 },      { true, PLAT_MOUSE_LEFT, 0, 1 },
        { true, PLAT_MOUSE_LEFT, 0, -1 },       { true, PLAT_MOUSE_LEFT, -1, 0 },
        { true, PLAT_MOUSE_LEFT, 1, 0 },        { false, PLAT_MOUSE_BACK, 0, 0 },
        { false, PLAT_MOUSE_FORWARD, 0, 0 },
    };
    uint32_t mods = modifiers_from_state(xb->state);
    PlatEvent ev;

    if (xb->button == 0 || xb->button >= CORE_ARRAY_COUNT(buttons)) {
        return;
    }
    memset(&ev, 0, sizeof ev);
    if (buttons[xb->button].is_wheel) {
        if (press) {
            ev.as.wheel.x = xb->x;
            ev.as.wheel.y = xb->y;
            ev.as.wheel.dx = buttons[xb->button].dx;
            ev.as.wheel.dy = buttons[xb->button].dy;
            push(PLAT_EVENT_MOUSE_WHEEL, w, mods, &ev);
        }
        return;
    }
    ev.as.mouse.x = xb->x;
    ev.as.mouse.y = xb->y;
    ev.as.mouse.button = buttons[xb->button].button;
    if (press) {
        ev.as.mouse.clicks = plat_click_register(&g_x11.clicks, w, ev.as.mouse.button, xb->x, xb->y,
                                                 (uint64_t)xb->time * 1000000u);
    }
    push(press ? PLAT_EVENT_MOUSE_DOWN : PLAT_EVENT_MOUSE_UP, w, mods, &ev);
}

/* The movement since the last move; while captured, the pointer goes back
 * to the middle of the captured area when it strays a quarter of it away
 * (the motion the warp itself causes is not an event). */
static void translate_motion(PlatWindow *w, XMotionEvent *xm)
{
    PlatEvent ev;
    int cx = w->capture.x + w->capture.width / 2, cy = w->capture.y + w->capture.height / 2;
    if (w->warping && xm->x == w->warp_x && xm->y == w->warp_y) {
        w->warping = false;
        w->pointer_x = xm->x;
        w->pointer_y = xm->y;
        w->pointer_known = true;
        return;
    }
    memset(&ev, 0, sizeof ev);
    ev.as.mouse.x = xm->x;
    ev.as.mouse.y = xm->y;
    ev.as.mouse.dx = w->pointer_known ? xm->x - w->pointer_x : 0;
    ev.as.mouse.dy = w->pointer_known ? xm->y - w->pointer_y : 0;
    w->pointer_x = xm->x;
    w->pointer_y = xm->y;
    w->pointer_known = true;
    push(PLAT_EVENT_MOUSE_MOVE, w, modifiers_from_state(xm->state), &ev);
    if (w->captured && (abs(xm->x - cx) > w->capture.width / 4 ||
                        abs(xm->y - cy) > w->capture.height / 4)) {
        XWarpPointer(g_x11.dpy, None, w->xwin, 0, 0, 0, 0, cx, cy);
        w->warping = true;
        w->warp_x = cx;
        w->warp_y = cy;
    }
}

static void translate_configure(PlatWindow *w, XConfigureEvent *xc)
{
    PlatEvent ev;

    if (xc->width == w->pending_width && xc->height == w->pending_height) {
        complete_sync(w);   /* moved, not resized: nothing to redraw */
        return;
    }
    w->pending_width = xc->width;
    w->pending_height = xc->height;
    update_maximized(w);
    if (!w->maximized) {
        w->previous_width = w->normal_width;
        w->previous_height = w->normal_height;
        w->normal_width = xc->width;
        w->normal_height = xc->height;
    }
    if (w->resize_queued) {
        return;   /* the queued event will report the latest size */
    }
    w->resize_queued = true;
    memset(&ev, 0, sizeof ev);
    push(PLAT_EVENT_RESIZE, w, 0, &ev);
}

static void translate_event(XEvent *xe)
{
    PlatWindow *w;
    PlatEvent ev;

    if (XFilterEvent(xe, None)) {
        return;   /* consumed by the input method (dead keys, compose) */
    }
    if (x11_clipboard_handle_event(xe)) {
        return;
    }
    if (xe->type == MappingNotify) {
        XRefreshKeyboardMapping(&xe->xmapping);
        return;
    }
    w = find_window(xe->xany.window);
    if (!w) {
        return;
    }
    memset(&ev, 0, sizeof ev);
    switch (xe->type) {
    case ClientMessage:
        if (xe->xclient.message_type != g_x11.wm_protocols) {
            break;
        }
        if ((Atom)xe->xclient.data.l[0] == g_x11.wm_delete_window) {
            push(PLAT_EVENT_CLOSE, w, 0, &ev);
        } else if ((Atom)xe->xclient.data.l[0] == g_x11.net_wm_sync_request) {
            /* The value to report comes as low and high 32-bit halves. */
            static bool reported = false;
            XSyncIntsToValue(&w->sync_value, (unsigned int)xe->xclient.data.l[2],
                             (int)xe->xclient.data.l[3]);
            w->sync_pending = true;
            if (!reported) {
                reported = true;
                core_log_info("x11", "window manager synchronizes resizes (_NET_WM_SYNC_REQUEST)");
            }
        }
        break;
    case ConfigureNotify:
        translate_configure(w, &xe->xconfigure);
        break;
    case PropertyNotify:
        if (xe->xproperty.atom == g_x11.net_wm_state) {
            update_maximized(w);
        }
        break;
    case Expose:
        /* Repaint from the last presented pixels; the app is not involved. */
        if (w->gl != NULL) {
            if (xe->xexpose.count == 0) {
                x11_gl_redraw(w);   /* the whole: the back buffer is undefined */
            }
        } else if (w->pending_width == w->width && w->pending_height == w->height) {
            put_rect(w, xe->xexpose.x, xe->xexpose.y, xe->xexpose.width, xe->xexpose.height);
            if (xe->xexpose.count == 0) {
                XFlush(g_x11.dpy);
            }
        }
        break;
    case FocusIn:
        if (w->ic) {
            XSetICFocus(w->ic);
        }
        push(PLAT_EVENT_FOCUS_IN, w, 0, &ev);
        break;
    case FocusOut:
        if (w->ic) {
            XUnsetICFocus(w->ic);
        }
        memset(g_x11.key_down, 0, sizeof g_x11.key_down);   /* releases happen elsewhere */
        push(PLAT_EVENT_FOCUS_OUT, w, 0, &ev);
        break;
    case KeyPress:
        translate_key_press(w, &xe->xkey);
        break;
    case KeyRelease:
        translate_key_release(w, &xe->xkey);
        break;
    case ButtonPress:
    case ButtonRelease:
        translate_button(w, &xe->xbutton, xe->type == ButtonPress);
        break;
    case MotionNotify:
        translate_motion(w, &xe->xmotion);
        break;
    case LeaveNotify:
        if (!w->captured) {
            w->pointer_known = false;
        }
        push(PLAT_EVENT_MOUSE_LEAVE, w, 0, &ev);
        break;
    default:
        break;
    }
}

static void drain_wake_pipe(void)
{
    char buf[64];
    bool woken = false;
    while (read(g_x11.wake_pipe[0], buf, sizeof buf) > 0) {
        woken = true;
    }
    if (woken) {
        PlatEvent ev;
        memset(&ev, 0, sizeof ev);
        push(PLAT_EVENT_WAKE, NULL, 0, &ev);
    }
}

bool plat_display_poll(PlatEvent *event)
{
    if (plat_event_queue_empty(&g_x11.queue)) {
        drain_wake_pipe();
        while (XPending(g_x11.dpy) > 0) {
            XEvent xe;
            XNextEvent(g_x11.dpy, &xe);
            translate_event(&xe);
        }
    }
    if (!plat_event_queue_pop(&g_x11.queue, event)) {
        return false;
    }
    if (event->type == PLAT_EVENT_RESIZE) {
        /* Report the latest size; the framebuffer follows on next access. */
        event->window->resize_queued = false;
        event->as.resize.width = event->window->pending_width;
        event->as.resize.height = event->window->pending_height;
    }
    return true;
}
