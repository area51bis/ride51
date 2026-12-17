/*
 * Windows display backend (D-010): Win32 windows and GDI.
 *
 * - Framebuffer: a top-down 32-bit DIB section per window, whose pixels
 *   (0x00RRGGBB) are the application's; present copies rectangles of it to
 *   the window with BitBlt, and WM_PAINT repaints from it (exposure).
 *   A window asked to be drawn by the GPU (PlatWindowDesc.gpu) is drawn by
 *   OpenGL where the system has it (win_gl.c, D-135 phase 4): the DIB
 *   section its texture, the picture under it; GDI otherwise.
 * - Keys come with their scan code (set 1), mapped to USB HID usages; the
 *   text comes in WM_CHAR, after TranslateMessage applied dead keys. The
 *   left Ctrl Windows sends before AltGr is not reported.
 * - Wake-ups from other threads set an event the message wait includes.
 * - The process is DPI aware (system DPI): windows are not stretched by
 *   the system, and plat_display_scale follows the desktop's scale.
 * - While the user drags a window's border, Windows runs its own message
 *   loop: the application does not draw until the drag ends (the window
 *   shows the last frame, the new area black).
 */
#include "plat/display.h"

#include "core/alloc.h"
#include "core/assert.h"
#include "core/log.h"
#include "plat/win/win_internal_display.h"
#include "plat/win/win_keymap.h"

#include <stdlib.h>
#include <string.h>
#include <windowsx.h>

WinDisplay g_win;

#define WIN_CLASS_NAME L"RIDE51Window"

static LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);

/* ---- Display ----------------------------------------------------------- */

typedef BOOL(WINAPI *SetProcessDpiAwarenessContextFn)(HANDLE);

/* System DPI aware: SetProcessDpiAwarenessContext (Windows 10 1703), else
 * SetProcessDPIAware (Vista). Looked up, as older systems lack the first. */
static void become_dpi_aware(void)
{
    HMODULE user = GetModuleHandleW(L"user32.dll");
    FARPROC proc = user ? GetProcAddress(user, "SetProcessDpiAwarenessContext") : NULL;
    if (proc != NULL) {
        SetProcessDpiAwarenessContextFn set;
        memcpy(&set, &proc, sizeof set);
        if (set((HANDLE)(intptr_t)-2)) {   /* DPI_AWARENESS_CONTEXT_SYSTEM_AWARE */
            return;
        }
    }
    SetProcessDPIAware();
}

static int read_desktop_scale(void)
{
    HDC screen = GetDC(NULL);
    int dpi = screen ? GetDeviceCaps(screen, LOGPIXELSX) : 96;
    int scale = (dpi + 48) / 96;   /* nearest integer multiple of 96 dpi */
    if (screen) {
        ReleaseDC(NULL, screen);
    }
    return scale < 1 ? 1 : scale;
}

/* The system's cursors per PlatCursor (hidden: none). */
static void load_cursors(void)
{
    static const LPCWSTR SHAPES[PLAT_CURSOR_COUNT] = {
        (LPCWSTR)IDC_ARROW,  (LPCWSTR)IDC_IBEAM,  (LPCWSTR)IDC_HAND,   (LPCWSTR)IDC_WAIT,
        (LPCWSTR)IDC_SIZEALL, (LPCWSTR)IDC_SIZEWE, (LPCWSTR)IDC_SIZENS, (LPCWSTR)IDC_SIZENWSE,
        (LPCWSTR)IDC_SIZENESW, NULL,
    };
    int i;
    for (i = 0; i < PLAT_CURSOR_COUNT; i++) {
        g_win.cursors[i] = SHAPES[i] != NULL ? LoadCursorW(NULL, SHAPES[i]) : NULL;
    }
}

CoreStatus plat_display_open(CoreError *err)
{
    WNDCLASSEXW wc;

    CORE_VERIFY(!g_win.open);
    memset(&g_win, 0, sizeof g_win);
    become_dpi_aware();
    g_win.instance = GetModuleHandleW(NULL);
    g_win.wake_event = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (g_win.wake_event == NULL) {
        return win_last_error(err, "cannot create", "the wake event");
    }
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.style = CS_OWNDC;   /* a device context of its own: OpenGL's pixel format (win_gl.c) */
    wc.lpfnWndProc = window_proc;
    wc.hInstance = g_win.instance;
    wc.hIcon = LoadIconW(NULL, (LPCWSTR)IDI_APPLICATION);
    wc.lpszClassName = WIN_CLASS_NAME;
    g_win.window_class = RegisterClassExW(&wc);
    if (g_win.window_class == 0) {
        CoreStatus status = win_last_error(err, "cannot register", "the window class");
        CloseHandle(g_win.wake_event);
        g_win.wake_event = NULL;
        return status;
    }
    load_cursors();
    g_win.scale = read_desktop_scale();
    g_win.open = true;
    core_log_info("win", "display open: scale %d", g_win.scale);
    return CORE_STATUS_OK;
}

void plat_display_close(void)
{
    if (!g_win.open) {
        return;
    }
    if (g_win.windows) {
        core_log_warn("win", "display closed with windows still open; destroying them");
        while (g_win.windows) {
            plat_window_destroy(g_win.windows);
        }
    }
    UnregisterClassW(WIN_CLASS_NAME, g_win.instance);
    CloseHandle(g_win.wake_event);
    memset(&g_win, 0, sizeof g_win);
}

bool plat_display_is_open(void)
{
    return g_win.open;
}

int plat_display_scale(void)
{
    return g_win.scale;
}

void plat_display_wake(void)
{
    SetEvent(g_win.wake_event);
}

void plat_display_wait(uint64_t timeout_ns)
{
    DWORD ms;
    if (!plat_event_queue_empty(&g_win.queue)) {
        return;
    }
    if (timeout_ns == UINT64_MAX) {
        ms = INFINITE;
    } else {
        ms = (DWORD)CORE_MIN((timeout_ns + 999999u) / 1000000u, (uint64_t)(INFINITE - 1));
    }
    win_fine_timers();
    MsgWaitForMultipleObjectsEx(1, &g_win.wake_event, ms, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
}

/* ---- Framebuffers ------------------------------------------------------ */

static void destroy_bitmap(PlatWindow *w)
{
    if (w->bitmap) {
        SelectObject(w->memory_dc, w->old_bitmap);
        DeleteObject(w->bitmap);
        w->bitmap = NULL;
        w->pixels = NULL;
    }
}

/* (Re)creates the window's framebuffer at the given size, cleared to black. */
static bool create_bitmap(PlatWindow *w, int width, int height)
{
    BITMAPINFO bmi;
    void *bits = NULL;
    HBITMAP bitmap;

    width = CORE_MAX(width, 1);
    height = CORE_MAX(height, 1);
    memset(&bmi, 0, sizeof bmi);
    bmi.bmiHeader.biSize = sizeof bmi.bmiHeader;
    bmi.bmiHeader.biWidth = width;
    bmi.bmiHeader.biHeight = -height;   /* top-down: row 0 first, as ours */
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;      /* B, G, R, 0 in memory: 0x00RRGGBB */
    bmi.bmiHeader.biCompression = BI_RGB;
    bitmap = CreateDIBSection(w->memory_dc, &bmi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (bitmap == NULL) {
        return false;
    }
    destroy_bitmap(w);   /* zeroed by the system: black */
    w->bitmap = bitmap;
    w->old_bitmap = SelectObject(w->memory_dc, bitmap);
    w->pixels = (uint32_t *)bits;
    w->width = width;
    w->height = height;
    return true;
}

/* Copies a rectangle of the framebuffer to `dc`, clipped to both. */
static void blit(PlatWindow *w, HDC dc, int x, int y, int width, int height)
{
    int x0 = CORE_MAX(x, 0), y0 = CORE_MAX(y, 0);
    int x1 = CORE_MIN(x + width, w->width), y1 = CORE_MIN(y + height, w->height);
    if (x1 > x0 && y1 > y0) {
        BitBlt(dc, x0, y0, x1 - x0, y1 - y0, w->memory_dc, x0, y0, SRCCOPY);
    }
}

/* ---- Windows ----------------------------------------------------------- */

static DWORD style_of(bool resizable)
{
    return resizable ? WS_OVERLAPPEDWINDOW
                     : WS_OVERLAPPEDWINDOW & ~(DWORD)(WS_THICKFRAME | WS_MAXIMIZEBOX);
}

/* The outer size of a window whose client area is width x height. */
static SIZE outer_size(HWND hwnd, DWORD style, int width, int height)
{
    RECT r;
    SIZE s;
    r.left = 0;
    r.top = 0;
    r.right = width;
    r.bottom = height;
    AdjustWindowRectEx(&r, hwnd ? (DWORD)GetWindowLongPtrW(hwnd, GWL_STYLE) : style, FALSE, 0);
    s.cx = r.right - r.left;
    s.cy = r.bottom - r.top;
    return s;
}

PlatWindow *plat_window_create(const PlatWindowDesc *desc, CoreError *err)
{
    DWORD style = style_of(desc->resizable);
    SIZE outer = outer_size(NULL, style, CORE_MAX(desc->width, 1), CORE_MAX(desc->height, 1));
    wchar_t *title = win_wide(desc->title ? desc->title : "");
    PlatWindow *w;

    CORE_VERIFY(g_win.open);
    w = CORE_NEW(PlatWindow);
    w->memory_dc = CreateCompatibleDC(NULL);
    if (w->memory_dc == NULL || !create_bitmap(w, desc->width, desc->height)) {
        if (w->memory_dc) {
            DeleteDC(w->memory_dc);
        }
        core_free(w);
        core_free(title);
        core_error_set(err, CORE_STATUS_OUT_OF_MEMORY, "cannot create a %dx%d framebuffer",
                       desc->width, desc->height);
        return NULL;
    }
    w->pending_width = w->normal_width = w->width;
    w->pending_height = w->normal_height = w->height;
    w->min_width = desc->resizable ? CORE_MAX(desc->min_width, 1) : desc->width;
    w->min_height = desc->resizable ? CORE_MAX(desc->min_height, 1) : desc->height;
    w->maximized = desc->maximized;
    w->next = g_win.windows;
    g_win.windows = w;
    w->hwnd = CreateWindowExW(0, WIN_CLASS_NAME, title, style, CW_USEDEFAULT, CW_USEDEFAULT,
                              outer.cx, outer.cy, NULL, NULL, g_win.instance, w);
    core_free(title);
    if (w->hwnd == NULL) {
        win_last_error(err, "cannot create", "a window");
        g_win.windows = w->next;
        destroy_bitmap(w);
        DeleteDC(w->memory_dc);
        core_free(w);
        return NULL;
    }
    if (desc->gpu) {
        win_gl_create(w);   /* else drawn by GDI */
    }
    ShowWindow(w->hwnd, desc->maximized ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL);
    return w;
}

static void destroy_icons(PlatWindow *window)
{
    int i;
    for (i = 0; i < 2; i++) {
        if (window->icons[i]) {
            DestroyIcon(window->icons[i]);
            window->icons[i] = NULL;
        }
    }
}

/* An icon of 0xAARRGGBB pixels: a 32-bit top-down DIB keeps them as they are (BGRA bytes),
 * its alpha their transparency; the mask is all ink. NULL if the system refused. */
static HICON icon_of(const PlatIcon *icon)
{
    BITMAPINFO info;
    ICONINFO   ii;
    void      *bits = NULL;
    HICON      result = NULL;
    HDC        screen = GetDC(NULL);
    memset(&info, 0, sizeof info);
    info.bmiHeader.biSize = sizeof info.bmiHeader;
    info.bmiHeader.biWidth = icon->width;
    info.bmiHeader.biHeight = -icon->height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    memset(&ii, 0, sizeof ii);
    ii.fIcon = TRUE;
    ii.hbmColor = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, NULL, 0);
    ii.hbmMask = CreateBitmap(icon->width, icon->height, 1, 1, NULL);
    ReleaseDC(NULL, screen);
    if (ii.hbmColor && ii.hbmMask && bits) {
        memcpy(bits, icon->pixels, (size_t)icon->width * (size_t)icon->height * 4u);
        result = CreateIconIndirect(&ii);
    }
    if (ii.hbmColor) {
        DeleteObject(ii.hbmColor);
    }
    if (ii.hbmMask) {
        DeleteObject(ii.hbmMask);
    }
    return result;
}

/* The picture to show `side` pixels wide: the smallest at least as large, else the largest. */
static const PlatIcon *icon_for(const PlatIcon *icons, size_t count, int side)
{
    const PlatIcon *best = NULL;
    size_t          i;
    for (i = 0; i < count; i++) {
        const PlatIcon *c = &icons[i];
        if (!best || (best->width < side ? c->width > best->width
                                         : c->width >= side && c->width < best->width)) {
            best = c;
        }
    }
    return best;
}

/* The big icon (Alt+Tab, the task bar) and the small one (the title bar), each the picture
 * nearest the system's size for it. */
void plat_window_set_icon(PlatWindow *window, const PlatIcon *icons, size_t count)
{
    static const struct {
        int    metric;
        WPARAM which;
    } KINDS[2] = { { SM_CXICON, ICON_BIG }, { SM_CXSMICON, ICON_SMALL } };
    HICON old[2];
    int   i;
    for (i = 0; i < 2; i++) {
        const PlatIcon *icon = icon_for(icons, count, GetSystemMetrics(KINDS[i].metric));
        old[i] = window->icons[i];
        window->icons[i] = icon ? icon_of(icon) : NULL;
        SendMessageW(window->hwnd, WM_SETICON, KINDS[i].which, (LPARAM)window->icons[i]);
        if (old[i]) {
            DestroyIcon(old[i]);
        }
    }
}

void plat_window_destroy(PlatWindow *window)
{
    PlatWindow **link;

    if (!window) {
        return;
    }
    plat_window_capture(window, NULL);
    for (link = &g_win.windows; *link; link = &(*link)->next) {
        if (*link == window) {
            *link = window->next;
            break;
        }
    }
    if (g_win.clicks.window == window) {
        g_win.clicks.window = NULL;
        g_win.clicks.clicks = 0;
    }
    win_gl_destroy(window);
    SetWindowLongPtrW(window->hwnd, GWLP_USERDATA, 0);   /* no more messages reach it */
    DestroyWindow(window->hwnd);
    plat_event_queue_forget_window(&g_win.queue, window);
    destroy_bitmap(window);
    DeleteDC(window->memory_dc);
    destroy_icons(window);
    core_free(window);
}

void plat_window_placement(const PlatWindow *window, PlatWindowPlacement *out)
{
    out->width = window->normal_width;
    out->height = window->normal_height;
    out->maximized = window->maximized;
}

void plat_window_set_title(PlatWindow *window, const char *title)
{
    wchar_t *wide = win_wide(title);
    SetWindowTextW(window->hwnd, wide);
    core_free(wide);
}

/* Windows lets a program take the focus only in some cases (focus stealing
 * prevention): otherwise the window's button in the taskbar flashes. */
void plat_window_activate(PlatWindow *window)
{
    if (IsIconic(window->hwnd)) {
        ShowWindow(window->hwnd, SW_RESTORE);
    }
    if (!SetForegroundWindow(window->hwnd)) {
        FlashWindow(window->hwnd, TRUE);
    }
}

PlatFramebuffer plat_window_framebuffer(PlatWindow *window)
{
    PlatFramebuffer fb;

    /* The framebuffer is resized lazily: resizing produces many WM_SIZE
     * messages and only the size actually used matters. */
    if (window->pending_width != window->width || window->pending_height != window->height) {
        if (!create_bitmap(window, window->pending_width, window->pending_height)) {
            core_panic("cannot allocate a %dx%d framebuffer", window->pending_width,
                       window->pending_height);
        }
    }
    fb.pixels = window->pixels;
    fb.width = window->width;
    fb.height = window->height;
    fb.stride = window->width;   /* 32-bit rows need no padding */
    return fb;
}

void plat_window_present(PlatWindow *window, const PlatRect *rects, size_t count)
{
    HDC dc;
    size_t i;

    if (window->gl != NULL) {
        win_gl_present(window, rects, count);
        return;
    }
    dc = GetDC(window->hwnd);
    if (dc == NULL) {
        return;
    }
    if (!rects) {
        blit(window, dc, 0, 0, window->width, window->height);
    } else {
        for (i = 0; i < count; i++) {
            blit(window, dc, rects[i].x, rects[i].y, rects[i].width, rects[i].height);
        }
    }
    ReleaseDC(window->hwnd, dc);
    GdiFlush();   /* GDI has read the pixels before the application draws again */
}

void plat_window_read(PlatWindow *window, uint32_t *out, int stride)
{
    PlatFramebuffer fb = plat_window_framebuffer(window);
    int             y;
    if (window->gl != NULL) {
        win_gl_read(window, out, stride);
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
        win_gl_picture(window, picture);
    }
}

bool plat_window_set_shader(PlatWindow *window, const char *fragment, CoreError *err)
{
    return window->gl == NULL || win_gl_shader(window, fragment, err);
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

void plat_window_set_cursor(PlatWindow *window, PlatCursor cursor)
{
    POINT p;

    CORE_ASSERT((unsigned)cursor < PLAT_CURSOR_COUNT);
    if (window->cursor == cursor) {
        return;
    }
    window->cursor = cursor;
    /* at once when the pointer is over the client area (else at WM_SETCURSOR) */
    if (GetCursorPos(&p) && WindowFromPoint(p) == window->hwnd &&
        SendMessageW(window->hwnd, WM_NCHITTEST, 0, MAKELPARAM(p.x, p.y)) == HTCLIENT) {
        SetCursor(window->captured ? NULL : g_win.cursors[cursor]);
    }
}

/* ---- Capture ------------------------------------------------------------ */

static void push(PlatEventType type, PlatWindow *w, uint32_t mods, PlatEvent *ev)
{
    ev->type = type;
    ev->window = w;
    ev->modifiers = mods;
    plat_event_queue_push(&g_win.queue, ev);
}

static uint32_t current_modifiers(void);
static void push_key(PlatWindow *w, PlatScancode sc, bool down);

/* Whether the system would take this key from a window (task switching, the
 * Start menu, the window menu): the keys a captured window gets anyway. */
static bool system_key(const KBDLLHOOKSTRUCT *k)
{
    bool alt = (k->flags & LLKHF_ALTDOWN) != 0;
    bool ctrl = GetAsyncKeyState(VK_CONTROL) < 0;
    switch (k->vkCode) {
    case VK_LWIN:
    case VK_RWIN:
    case VK_APPS:
        return true;
    case VK_TAB:
    case VK_SPACE:
    case VK_F4:
        return alt;
    case VK_ESCAPE:
        return alt || ctrl;
    default:
        return false;
    }
}

/* While a window captures the keyboard: the system's keys go to it as
 * events (Ctrl+Alt+Del cannot be taken). */
static LRESULT CALLBACK keyboard_hook(int code, WPARAM wparam, LPARAM lparam)
{
    const KBDLLHOOKSTRUCT *k = (const KBDLLHOOKSTRUCT *)lparam;
    PlatWindow *w = g_win.keyboard_owner;
    if (code == HC_ACTION && w != NULL && GetForegroundWindow() == w->hwnd && system_key(k)) {
        bool down = wparam == WM_KEYDOWN || wparam == WM_SYSKEYDOWN;
        push_key(w, win_scancode_from_scan(k->scanCode, (k->flags & LLKHF_EXTENDED) != 0), down);
        return 1;
    }
    return CallNextHookEx(NULL, code, wparam, lparam);
}

/* Keeps the pointer inside the window's client area. */
static void clip_pointer(PlatWindow *w)
{
    RECT r;
    POINT corners[2];
    GetClientRect(w->hwnd, &r);
    corners[0].x = r.left;
    corners[0].y = r.top;
    corners[1].x = r.right;
    corners[1].y = r.bottom;
    MapWindowPoints(w->hwnd, NULL, corners, 2);
    r.left = corners[0].x;
    r.top = corners[0].y;
    r.right = corners[1].x;
    r.bottom = corners[1].y;
    ClipCursor(&r);
}

static void warp_pointer(PlatWindow *w, int x, int y)
{
    POINT p;
    p.x = x;
    p.y = y;
    ClientToScreen(w->hwnd, &p);
    w->warping = true;
    w->warp_x = x;
    w->warp_y = y;
    SetCursorPos(p.x, p.y);
}

bool plat_window_capture(PlatWindow *window, const PlatRect *area)
{
    if (area == NULL) {
        if (window->captured) {
            ClipCursor(NULL);
            if (window->buttons_down == 0) {
                ReleaseCapture();
            }
            if (g_win.keyboard_hook) {
                UnhookWindowsHookEx(g_win.keyboard_hook);
                g_win.keyboard_hook = NULL;
            }
            g_win.keyboard_owner = NULL;
            SetCursor(g_win.cursors[window->cursor]);
        }
        window->captured = false;
        window->warping = false;
        return true;
    }
    if (window->captured) {
        window->capture = *area;
        return true;
    }
    if (g_win.keyboard_owner != NULL) {
        return false;   /* another window of ours holds it */
    }
    g_win.keyboard_hook = SetWindowsHookExW(WH_KEYBOARD_LL, keyboard_hook, g_win.instance, 0);
    if (g_win.keyboard_hook == NULL) {
        return false;
    }
    g_win.keyboard_owner = window;
    window->captured = true;
    window->capture = *area;
    SetCapture(window->hwnd);
    clip_pointer(window);
    SetCursor(NULL);
    warp_pointer(window, area->x + area->width / 2, area->y + area->height / 2);
    return true;
}

/* ---- Event translation ------------------------------------------------- */

/* Whether the layout has an AltGr key (it types characters with Ctrl+Alt):
 * then the right Alt is AltGr, as X11's ISO_Level3_Shift; else it is Alt. */
static bool layout_has_altgr(void)
{
    static HKL known;
    static bool has;
    HKL layout = GetKeyboardLayout(0);
    if (layout != known) {
        wchar_t c;
        known = layout;
        has = false;
        for (c = 0x21; c < 0x100 && !has; c++) {
            SHORT scan = VkKeyScanExW(c, layout);
            has = scan != -1 && ((scan >> 8) & 6) == 6;
        }
    }
    return has;
}

static uint32_t current_modifiers(void)
{
    static const struct { int vk; uint32_t mod; } MAP[] = {
        { VK_SHIFT, PLAT_MOD_SHIFT }, { VK_CONTROL, PLAT_MOD_CTRL }, { VK_MENU, PLAT_MOD_ALT },
        { VK_LWIN, PLAT_MOD_SUPER },  { VK_RWIN, PLAT_MOD_SUPER },
    };
    uint32_t mods = 0;
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(MAP); i++) {
        if (GetKeyState(MAP[i].vk) < 0) {
            mods |= MAP[i].mod;
        }
    }
    if (GetKeyState(VK_RMENU) < 0 && layout_has_altgr()) {
        /* AltGr is Ctrl+Alt to Windows: the left Ctrl it adds is not the user's */
        mods |= PLAT_MOD_ALTGR;
        mods &= ~(uint32_t)PLAT_MOD_ALT;
        if (GetKeyState(VK_RCONTROL) >= 0) {
            mods &= ~(uint32_t)PLAT_MOD_CTRL;
        }
    }
    if (GetKeyState(VK_CAPITAL) & 1) {
        mods |= PLAT_MOD_CAPSLOCK;
    }
    if (GetKeyState(VK_NUMLOCK) & 1) {
        mods |= PLAT_MOD_NUMLOCK;
    }
    return mods;
}

/* The key's character without modifiers under the layout, lower case. */
static uint32_t unshifted_char(UINT vk)
{
    wchar_t c = (wchar_t)(MapVirtualKeyW(vk, MAPVK_VK_TO_CHAR) & 0xFFFF);   /* no dead flag */
    if (c >= 0x80) {
        CharLowerBuffW(&c, 1);
    }
    return c;
}

static void push_key(PlatWindow *w, PlatScancode sc, bool down)
{
    PlatEvent ev;
    memset(&ev, 0, sizeof ev);
    ev.as.key.scancode = sc;
    ev.as.key.key = PLAT_KEY_FROM_SCANCODE(sc);
    ev.as.key.repeat = down && g_win.key_down[sc];
    g_win.key_down[sc] = down;
    push(down ? PLAT_EVENT_KEY_DOWN : PLAT_EVENT_KEY_UP, w, current_modifiers(), &ev);
}

static PlatScancode scancode_of(UINT vk, LPARAM lparam)
{
    unsigned scan = (unsigned)(lparam >> 16) & 0xFFu;
    bool extended = ((lparam >> 24) & 1) != 0;
    if (vk == VK_PAUSE) {
        return PLAT_SCANCODE_PAUSE;   /* sent as E1 1D 45: Windows reports 0x45 */
    }
    if (vk == VK_NUMLOCK) {
        return PLAT_SCANCODE_NUMLOCK;
    }
    if (scan == 0) {   /* a key some program sent: the layout's code for it */
        UINT code = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC_EX);
        scan = code & 0xFFu;
        extended = (code & 0xFF00u) == 0xE000u;
    }
    return win_scancode_from_scan(scan, extended);
}

/* The left Ctrl Windows sends just before the right Alt of an AltGr
 * layout (same time stamp): not a key the user pressed. */
static bool is_altgr_ctrl(UINT vk, LPARAM lparam)
{
    MSG next;
    if (vk != VK_CONTROL || ((lparam >> 24) & 1) != 0) {
        return false;
    }
    return PeekMessageW(&next, NULL, 0, 0, PM_NOREMOVE) &&
           (next.message == WM_KEYDOWN || next.message == WM_SYSKEYDOWN ||
            next.message == WM_KEYUP || next.message == WM_SYSKEYUP) &&
           next.wParam == VK_MENU && ((next.lParam >> 24) & 1) != 0 &&
           next.time == (DWORD)GetMessageTime();
}

static void translate_key(PlatWindow *w, UINT vk, LPARAM lparam, bool down)
{
    PlatEvent ev;
    PlatScancode sc;
    if (is_altgr_ctrl(vk, lparam)) {
        return;
    }
    sc = scancode_of(vk, lparam);
    memset(&ev, 0, sizeof ev);
    ev.as.key.scancode = sc;
    ev.as.key.key = win_logical_key(unshifted_char(vk), sc);
    ev.as.key.repeat = down && g_win.key_down[sc];
    g_win.key_down[sc] = down;
    push(down ? PLAT_EVENT_KEY_DOWN : PLAT_EVENT_KEY_UP, w, current_modifiers(), &ev);
}

/* WM_CHAR's UTF-16 units: surrogate pairs become one code point. */
static void translate_char(PlatWindow *w, wchar_t unit)
{
    static wchar_t high;
    PlatEvent ev;
    uint32_t cp = unit;
    if (unit >= 0xD800 && unit < 0xDC00) {
        high = unit;
        return;
    }
    if (unit >= 0xDC00 && unit < 0xE000) {
        if (high == 0) {
            return;
        }
        cp = 0x10000u + (((uint32_t)high - 0xD800u) << 10) + ((uint32_t)unit - 0xDC00u);
    }
    high = 0;
    if (cp < 0x20 || cp == 0x7F) {
        return;   /* control characters (e.g. from Ctrl+key) are not text */
    }
    memset(&ev, 0, sizeof ev);
    ev.as.text.codepoint = cp;
    push(PLAT_EVENT_TEXT, w, current_modifiers(), &ev);
}

static void translate_button(PlatWindow *w, PlatMouseButton button, LPARAM lparam, bool press)
{
    PlatEvent ev;
    unsigned bit = 1u << button;
    memset(&ev, 0, sizeof ev);
    ev.as.mouse.x = GET_X_LPARAM(lparam);
    ev.as.mouse.y = GET_Y_LPARAM(lparam);
    ev.as.mouse.button = button;
    if (press) {
        if (w->buttons_down == 0 && !w->captured) {
            SetCapture(w->hwnd);   /* a drag goes on outside the window, as X11's */
        }
        w->buttons_down |= bit;
        ev.as.mouse.clicks = plat_click_register(&g_win.clicks, w, button, ev.as.mouse.x,
                                                 ev.as.mouse.y,
                                                 (uint64_t)(DWORD)GetMessageTime() * 1000000u);
    } else {
        w->buttons_down &= ~bit;
        if (w->buttons_down == 0 && !w->captured) {
            ReleaseCapture();
        }
    }
    push(press ? PLAT_EVENT_MOUSE_DOWN : PLAT_EVENT_MOUSE_UP, w, current_modifiers(), &ev);
}

static void translate_wheel(PlatWindow *w, WPARAM wparam, LPARAM lparam, bool horizontal)
{
    PlatEvent ev;
    POINT p;
    float steps = (float)GET_WHEEL_DELTA_WPARAM(wparam) / WHEEL_DELTA;
    p.x = GET_X_LPARAM(lparam);   /* screen coordinates */
    p.y = GET_Y_LPARAM(lparam);
    ScreenToClient(w->hwnd, &p);
    memset(&ev, 0, sizeof ev);
    ev.as.wheel.x = p.x;
    ev.as.wheel.y = p.y;
    ev.as.wheel.dx = horizontal ? steps : 0.0f;
    ev.as.wheel.dy = horizontal ? 0.0f : steps;
    push(PLAT_EVENT_MOUSE_WHEEL, w, current_modifiers(), &ev);
}

/* The movement since the last move; while captured, the pointer goes back
 * to the middle of the captured area when it strays a quarter of it away
 * (the motion the warp itself causes is not an event). */
static void translate_motion(PlatWindow *w, LPARAM lparam)
{
    PlatEvent ev;
    int x = GET_X_LPARAM(lparam), y = GET_Y_LPARAM(lparam);
    int cx = w->capture.x + w->capture.width / 2, cy = w->capture.y + w->capture.height / 2;
    if (!w->tracking_leave) {
        TRACKMOUSEEVENT track;
        track.cbSize = sizeof track;
        track.dwFlags = TME_LEAVE;
        track.hwndTrack = w->hwnd;
        track.dwHoverTime = 0;
        w->tracking_leave = TrackMouseEvent(&track) != FALSE;
    }
    if (w->warping && x == w->warp_x && y == w->warp_y) {
        w->warping = false;
        w->pointer_x = x;
        w->pointer_y = y;
        w->pointer_known = true;
        return;
    }
    if (w->pointer_known && x == w->pointer_x && y == w->pointer_y) {
        return;   /* Windows repeats a move when nothing moved */
    }
    memset(&ev, 0, sizeof ev);
    ev.as.mouse.x = x;
    ev.as.mouse.y = y;
    ev.as.mouse.dx = w->pointer_known ? x - w->pointer_x : 0;
    ev.as.mouse.dy = w->pointer_known ? y - w->pointer_y : 0;
    w->pointer_x = x;
    w->pointer_y = y;
    w->pointer_known = true;
    push(PLAT_EVENT_MOUSE_MOVE, w, current_modifiers(), &ev);
    if (w->captured &&
        (abs(x - cx) > w->capture.width / 4 || abs(y - cy) > w->capture.height / 4)) {
        warp_pointer(w, cx, cy);
    }
}

static void translate_size(PlatWindow *w, WPARAM kind, LPARAM lparam)
{
    PlatEvent ev;
    int width = LOWORD(lparam), height = HIWORD(lparam);
    if (kind == SIZE_MINIMIZED) {
        return;   /* the framebuffer keeps its size */
    }
    w->maximized = kind == SIZE_MAXIMIZED;
    if (kind == SIZE_RESTORED) {
        w->normal_width = width;
        w->normal_height = height;
    }
    if (w->captured) {
        clip_pointer(w);
    }
    if (width == w->pending_width && height == w->pending_height) {
        return;
    }
    w->pending_width = width;
    w->pending_height = height;
    if (w->resize_queued) {
        return;   /* the queued event will report the latest size */
    }
    w->resize_queued = true;
    memset(&ev, 0, sizeof ev);
    push(PLAT_EVENT_RESIZE, w, 0, &ev);
}

/* Repaints from the framebuffer; what it does not cover (a size the
 * application has not drawn yet) is black. OpenGL draws the whole (the back
 * buffer is undefined). */
static void paint(PlatWindow *w)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(w->hwnd, &ps);
    RECT r = ps.rcPaint;
    RECT outside;
    if (w->gl != NULL) {
        EndPaint(w->hwnd, &ps);
        win_gl_redraw(w);
        return;
    }
    blit(w, dc, r.left, r.top, r.right - r.left, r.bottom - r.top);
    if (r.right > w->width) {
        outside = r;
        outside.left = CORE_MAX(r.left, w->width);
        FillRect(dc, &outside, (HBRUSH)GetStockObject(BLACK_BRUSH));
    }
    if (r.bottom > w->height) {
        outside = r;
        outside.top = CORE_MAX(r.top, w->height);
        FillRect(dc, &outside, (HBRUSH)GetStockObject(BLACK_BRUSH));
    }
    EndPaint(w->hwnd, &ps);
}

static void min_track_size(PlatWindow *w, MINMAXINFO *info)
{
    SIZE outer = outer_size(w->hwnd, 0, w->min_width, w->min_height);
    info->ptMinTrackSize.x = outer.cx;
    info->ptMinTrackSize.y = outer.cy;
}

/* The mouse buttons of the messages, and the button of an X button message. */
static PlatMouseButton x_button(WPARAM wparam)
{
    return GET_XBUTTON_WPARAM(wparam) == XBUTTON1 ? PLAT_MOUSE_BACK : PLAT_MOUSE_FORWARD;
}

static LRESULT handle_message(PlatWindow *w, UINT msg, WPARAM wparam, LPARAM lparam)
{
    PlatEvent ev;
    memset(&ev, 0, sizeof ev);
    switch (msg) {
    case WM_CLOSE:
        push(PLAT_EVENT_CLOSE, w, 0, &ev);
        return 0;
    case WM_SIZE:
        translate_size(w, wparam, lparam);
        return 0;
    case WM_GETMINMAXINFO:
        min_track_size(w, (MINMAXINFO *)lparam);
        return 0;
    case WM_PAINT:
        paint(w);
        return 0;
    case WM_ERASEBKGND:
        return 1;   /* we paint everything: no flicker */
    case WM_SETFOCUS:
        push(PLAT_EVENT_FOCUS_IN, w, 0, &ev);
        return 0;
    case WM_KILLFOCUS:
        memset(g_win.key_down, 0, sizeof g_win.key_down);   /* releases happen elsewhere */
        push(PLAT_EVENT_FOCUS_OUT, w, 0, &ev);
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wparam) != WA_INACTIVE && w->captured) {
            clip_pointer(w);   /* the system frees the pointer when focus moves */
        }
        break;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        translate_key(w, (UINT)wparam, lparam, true);
        if (msg == WM_SYSKEYDOWN && wparam == VK_F4) {
            break;   /* Alt+F4 closes the window, as everywhere on Windows */
        }
        return 0;   /* not to DefWindowProc: Alt and F10 would open the window menu */
    case WM_KEYUP:
    case WM_SYSKEYUP:
        translate_key(w, (UINT)wparam, lparam, false);
        return 0;
    case WM_CHAR:
        translate_char(w, (wchar_t)wparam);
        return 0;
    case WM_SYSCHAR:
        return 0;   /* Alt+key is a shortcut, not text (and no beep) */
    case WM_SYSCOMMAND:
        if ((wparam & 0xFFF0) == SC_KEYMENU) {
            return 0;
        }
        break;
    case WM_SETCURSOR:
        if (LOWORD(lparam) == HTCLIENT) {
            SetCursor(w->captured ? NULL : g_win.cursors[w->cursor]);
            return TRUE;
        }
        break;
    case WM_MOUSEMOVE:
        translate_motion(w, lparam);
        return 0;
    case WM_MOUSELEAVE:
        w->tracking_leave = false;
        if (!w->captured) {
            w->pointer_known = false;
        }
        push(PLAT_EVENT_MOUSE_LEAVE, w, 0, &ev);
        return 0;
    case WM_LBUTTONDOWN: translate_button(w, PLAT_MOUSE_LEFT, lparam, true); return 0;
    case WM_LBUTTONUP:   translate_button(w, PLAT_MOUSE_LEFT, lparam, false); return 0;
    case WM_MBUTTONDOWN: translate_button(w, PLAT_MOUSE_MIDDLE, lparam, true); return 0;
    case WM_MBUTTONUP:   translate_button(w, PLAT_MOUSE_MIDDLE, lparam, false); return 0;
    case WM_RBUTTONDOWN: translate_button(w, PLAT_MOUSE_RIGHT, lparam, true); return 0;
    case WM_RBUTTONUP:   translate_button(w, PLAT_MOUSE_RIGHT, lparam, false); return 0;
    case WM_XBUTTONDOWN: translate_button(w, x_button(wparam), lparam, true); return TRUE;
    case WM_XBUTTONUP:   translate_button(w, x_button(wparam), lparam, false); return TRUE;
    case WM_MOUSEWHEEL:
        translate_wheel(w, wparam, lparam, false);
        return 0;
    case WM_MOUSEHWHEEL:
        translate_wheel(w, wparam, lparam, true);
        return 0;
    case WM_CAPTURECHANGED:
        if ((HWND)lparam != w->hwnd) {
            w->buttons_down = 0;   /* the system took the mouse: no button is held for us */
        }
        return 0;
    default:
        break;
    }
    return DefWindowProcW(w->hwnd, msg, wparam, lparam);
}

static LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    PlatWindow *w;
    if (msg == WM_NCCREATE) {
        w = (PlatWindow *)((CREATESTRUCTW *)lparam)->lpCreateParams;
        w->hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)w);
    }
    w = (PlatWindow *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    return w != NULL ? handle_message(w, msg, wparam, lparam)
                     : DefWindowProcW(hwnd, msg, wparam, lparam);
}

bool plat_display_poll(PlatEvent *event)
{
    if (plat_event_queue_empty(&g_win.queue)) {
        MSG msg;
        if (WaitForSingleObject(g_win.wake_event, 0) == WAIT_OBJECT_0) {
            PlatEvent ev;
            ResetEvent(g_win.wake_event);
            memset(&ev, 0, sizeof ev);
            push(PLAT_EVENT_WAKE, NULL, 0, &ev);
        }
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (!plat_event_queue_pop(&g_win.queue, event)) {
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
