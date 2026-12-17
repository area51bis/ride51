/*
 * plat/display.h - Windows, software framebuffer, input events, cursors.
 *
 * Model (D-009): every window owns a 32-bit framebuffer (0x00RRGGBB per pixel)
 * that the application draws into directly. plat_window_present copies the
 * dirty rectangles to the screen, with zero-copy shared memory where the OS
 * allows it. Repaints the OS requests (exposure) are handled internally from
 * the last presented contents, so the application only draws when something
 * actually changes.
 *
 * Drawn by the GPU (D-135; PlatWindowDesc.gpu, where the system has OpenGL):
 * the framebuffer is shown the same, and a picture (plat_window_set_picture:
 * a machine's screen) is drawn by the GPU, scaled, where the framebuffer
 * holds PLAT_PICTURE_HOLE, so what the application paints over it (a menu)
 * stays on top. Without OpenGL the window is as any other
 * (plat_window_gpu false) and the application draws the picture itself.
 *
 * Event loop (02 §7): plat_display_wait blocks until an OS event arrives,
 * another thread calls plat_display_wake, or the timeout expires. Then
 * plat_display_poll drains the queued events.
 *
 * Global state: the display connection is a process-wide singleton (11 §2,
 * documented exception). Thread-safety: everything runs on the UI thread,
 * except plat_display_wake, which any thread may call.
 */
#ifndef PLAT_DISPLAY_H
#define PLAT_DISPLAY_H

#include "core/status.h"
#include "core/str.h"
#include "plat/keys.h"

CORE_EXTERN_C_BEGIN

typedef struct PlatWindow PlatWindow;

typedef struct PlatRect {
    int x, y, width, height;
} PlatRect;

typedef struct PlatFramebuffer {
    uint32_t *pixels;   /* 0x00RRGGBB */
    int       width;
    int       height;
    int       stride;   /* in pixels */
} PlatFramebuffer;

/* ---- Display ----------------------------------------------------------- */

CoreStatus plat_display_open(CoreError *err);
void       plat_display_close(void);
bool       plat_display_is_open(void);

/* Integer UI scale derived from the desktop DPI (96 dpi = 1). Always >= 1. */
int plat_display_scale(void);

/* Blocks until an event is available, plat_display_wake is called, or
 * `timeout_ns` elapses (0 = do not block; UINT64_MAX = no timeout). */
void plat_display_wait(uint64_t timeout_ns);

/* Wakes plat_display_wait from any thread; delivers PLAT_EVENT_WAKE. */
void plat_display_wake(void);

/* ---- Windows ----------------------------------------------------------- */

typedef struct PlatWindowDesc {
    const char *title;          /* UTF-8 */
    int         width;          /* client size in pixels */
    int         height;
    int         min_width;      /* 0 = no minimum */
    int         min_height;
    bool        resizable;
    bool        maximized;      /* opens maximized; width x height when restored */
    bool        gpu;            /* drawn by the GPU if the system can (plat_window_gpu) */
} PlatWindowDesc;

PlatWindow *plat_window_create(const PlatWindowDesc *desc, CoreError *err);
void        plat_window_destroy(PlatWindow *window);

/* How the user left the window, to open it alike next time: whether it is
 * maximized, and its client size when not (the size it had last while not
 * maximized; the size it was created with if it never was). */
typedef struct PlatWindowPlacement {
    int  width;
    int  height;
    bool maximized;
} PlatWindowPlacement;

void plat_window_placement(const PlatWindow *window, PlatWindowPlacement *out);

void plat_window_set_title(PlatWindow *window, const char *title);

/* A picture of the window's icon: 0xAARRGGBB pixels, a row after another. */
typedef struct PlatIcon {
    const uint32_t *pixels;
    int             width, height;
} PlatIcon;

/* The window's icon (title bar, task bar, Alt+Tab), in the sizes given: the system takes the
 * ones it shows (copied; none: the system's default). */
void plat_window_set_icon(PlatWindow *window, const PlatIcon *icons, size_t count);

/* Brings the window to the front with the keyboard focus (the window
 * manager may only raise it, or mark it as wanting attention). */
void plat_window_activate(PlatWindow *window);

/* The window's framebuffer. Valid until the next PLAT_EVENT_RESIZE for this
 * window (the size then changes and the pixels move). */
PlatFramebuffer plat_window_framebuffer(PlatWindow *window);

/* Shows the given rectangles of the framebuffer (clipped to it). A NULL
 * `rects` presents the whole framebuffer; none (count 0) only the picture
 * set since (a window drawn by the GPU). */
void plat_window_present(PlatWindow *window, const PlatRect *rects, size_t count);

/* A framebuffer pixel the window's picture shows through (its top byte set: the pixels
 * painted are 0x00RRGGBB). */
#define PLAT_PICTURE_HOLE 0xFF000000u

/* A picture the GPU draws: its pixels (0x00RRGGBB, copied when set) and where in the
 * window (pixels), scaled to fill it. */
typedef struct PlatPicture {
    const uint32_t *pixels;
    int             width, height;
    int             stride;   /* in pixels */
    PlatRect        place;
} PlatPicture;

/* The window as it shows, the framebuffer's size (plat_window_framebuffer), into `out`
 * (0x00RRGGBB, a row every `stride` pixels): drawn by the GPU, what the GPU draws (the
 * picture in its holes); else the framebuffer's pixels. */
void plat_window_read(PlatWindow *window, uint32_t *out, int stride);

/* Whether the GPU draws the window (asked with PlatWindowDesc.gpu, and the system can). */
bool plat_window_gpu(const PlatWindow *window);
/* The window's picture, shown from the next present (NULL: none); nothing unless
 * plat_window_gpu. */
void plat_window_set_picture(PlatWindow *window, const PlatPicture *picture);

/* The fragment shader the picture is drawn with (GLSL 1.10; NULL: the built-in one, each
 * pixel the nearest of the picture's), from the next present. It is given
 *   uniform sampler2D u_texture;    the picture (filtered linearly)
 *   uniform vec2 u_source_size;     its pixels
 *   uniform vec2 u_output_size;     the pixels of its place in the window
 *   varying vec2 v_uv;              where in the picture (0 to 1, from the top left)
 * and the values set (plat_window_set_shader_value). False and why if it does not compile
 * (the shader before stays); true and nothing unless plat_window_gpu. */
bool plat_window_set_shader(PlatWindow *window, const char *fragment, CoreError *err);
/* A float uniform of the shader (`name`; kept across shaders: at most 16). */
void plat_window_set_shader_value(PlatWindow *window, const char *name, float value);
/* The tube the picture's pixels go through before the shader, from the next picture: `tint` a
 * monochrome tube's color (0x00RRGGBB: each pixel its luminance, Rec. 601, in it; 0: the
 * pixels' own colors), `persistence` how much of what it showed stays at each new picture (0
 * none, below 1: a phosphor's afterglow, a slow LCD's trail). Nothing unless plat_window_gpu
 * and the GPU has framebuffer objects. */
void plat_window_set_tube(PlatWindow *window, uint32_t tint, float persistence);

/* User data attached to the window (e.g. the owning UI object). */
void  plat_window_set_user(PlatWindow *window, void *user);
void *plat_window_user(const PlatWindow *window);

typedef enum PlatCursor {
    PLAT_CURSOR_ARROW,
    PLAT_CURSOR_IBEAM,
    PLAT_CURSOR_HAND,
    PLAT_CURSOR_WAIT,
    PLAT_CURSOR_MOVE,
    PLAT_CURSOR_RESIZE_H,       /* left-right */
    PLAT_CURSOR_RESIZE_V,       /* up-down */
    PLAT_CURSOR_RESIZE_NWSE,
    PLAT_CURSOR_RESIZE_NESW,
    PLAT_CURSOR_HIDDEN,
    PLAT_CURSOR_COUNT
} PlatCursor;

void plat_window_set_cursor(PlatWindow *window, PlatCursor cursor);

/* Captures the keyboard and the mouse for `window` (an emulator's screen,
 * D-051): every key comes to it, also those the desktop keeps (Alt+Tab),
 * and the pointer stays inside, hidden; while captured it is put back in
 * the middle of `area` (window pixels) whenever it strays from it, so
 * movement never stops at an edge: use the events' dx and dy. NULL `area`
 * releases. False if the system refused (another program holds a
 * capture); nothing is captured then. */
bool plat_window_capture(PlatWindow *window, const PlatRect *area);

/* ---- Events ------------------------------------------------------------ */

typedef enum PlatEventType {
    PLAT_EVENT_NONE,
    PLAT_EVENT_CLOSE,           /* the user asked to close the window */
    PLAT_EVENT_RESIZE,          /* new framebuffer size in resize.* */
    PLAT_EVENT_FOCUS_IN,
    PLAT_EVENT_FOCUS_OUT,
    PLAT_EVENT_KEY_DOWN,
    PLAT_EVENT_KEY_UP,
    PLAT_EVENT_TEXT,            /* one Unicode code point of typed text */
    PLAT_EVENT_MOUSE_MOVE,
    PLAT_EVENT_MOUSE_DOWN,
    PLAT_EVENT_MOUSE_UP,
    PLAT_EVENT_MOUSE_WHEEL,
    PLAT_EVENT_MOUSE_LEAVE,
    PLAT_EVENT_WAKE             /* plat_display_wake was called */
} PlatEventType;

typedef enum PlatMouseButton {
    PLAT_MOUSE_LEFT,
    PLAT_MOUSE_MIDDLE,
    PLAT_MOUSE_RIGHT,
    PLAT_MOUSE_BACK,
    PLAT_MOUSE_FORWARD
} PlatMouseButton;

typedef struct PlatEvent {
    PlatEventType type;
    PlatWindow   *window;       /* NULL for PLAT_EVENT_WAKE */
    uint32_t      modifiers;    /* PlatModifier bits at the time of the event */
    union {
        struct { int width, height; } resize;
        struct { PlatScancode scancode; PlatKey key; bool repeat; } key;
        struct { uint32_t codepoint; } text;
        /* clicks: 1, 2, 3…; MOVE: dx, dy since the last move in this
         * window (0 on the first after the pointer came in) */
        struct { int x, y; PlatMouseButton button; int clicks; int dx, dy; } mouse;
        struct { int x, y; float dx, dy; } wheel;   /* dy > 0: away from the user; dx > 0: right */
    } as;
} PlatEvent;

/* Returns true and fills `event` if an event is pending. Never blocks. */
bool plat_display_poll(PlatEvent *event);

/* ---- Clipboard --------------------------------------------------------- */

/* Puts UTF-8 text on the system clipboard. On X11 the clipboard contents
 * are served by `window`, so the text stays available while that window
 * exists (or until another program takes the clipboard). */
void plat_clipboard_set_text(PlatWindow *window, const char *utf8, size_t len);

/* Appends the clipboard text (UTF-8) to `out`. Waits up to `timeout_ns` for
 * the program that owns the clipboard to answer. Returns CORE_STATUS_NOT_FOUND
 * if the clipboard is empty or holds no text, and CORE_STATUS_TIMEOUT if the
 * owner does not answer in time. */
CoreStatus plat_clipboard_get_text(PlatWindow *window, CoreStrBuf *out, uint64_t timeout_ns,
                                   CoreError *err);

CORE_EXTERN_C_END

#endif /* PLAT_DISPLAY_H */
