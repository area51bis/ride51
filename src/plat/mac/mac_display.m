/*
 * macOS display backend (D-113): Cocoa (AppKit), Core Animation and
 * IOSurface, in Objective-C with manual reference counting.
 *
 * - No [NSApp run]: plat_display_wait takes the next event from the
 *   application's queue and dispatches it; the views turn what they receive
 *   into PlatEvents. plat_display_wake posts an application-defined event,
 *   which any thread may do.
 * - Framebuffer: each window's pixels are ours (the heap); a present copies
 *   the rectangles given, and those the last present changed, into the one of
 *   two IOSurfaces the view's layer is not showing, then shows it. The layer
 *   keeps showing the last one, so the system repaints without us.
 * - A window asked for the GPU is drawn by OpenGL instead (mac_gl.h): the
 *   framebuffer a texture, the view repainted by us when the system asks.
 * - Keys as IntelliJ has them on macOS: Command is Ctrl for shortcuts and
 *   Control is Super; Option is Alt, and the text it types comes with AltGr
 *   (text, not a shortcut). Text goes through the input system (dead keys).
 */
#import <Cocoa/Cocoa.h>
#import <IOSurface/IOSurface.h>
#import <QuartzCore/QuartzCore.h>

#include "plat/display.h"

#include "core/alloc.h"
#include "core/assert.h"
#include "core/atomic.h"
#include "core/log.h"
#include "core/str.h"
#include "plat/common/event_queue.h"
#include "plat/mac/mac_gl.h"
#include "plat/mac/mac_keymap.h"

#include <math.h>
#include <string.h>

#define MAC_PRESENT_RECTS 64   /* more changed rectangles than this: the whole window */
#define MAC_WAKE_DATA     0x52494445   /* a wake-up's data1: "RIDE" */

struct PlatWindow {
    PlatWindow  *next;
    NSWindow    *ns;
    NSView      *view;
    void        *user;
    uint32_t    *pixels;                      /* the framebuffer, 0x00RRGGBB */
    int          width, height;               /* its size, in pixels */
    int          pending_width, pending_height;   /* the view's size now */
    bool         resize_queued;
    MacGl       *gl;                          /* drawn by OpenGL, or NULL: by surfaces */
    IOSurfaceRef surfaces[2];
    int          back;                        /* the surface not shown */
    PlatRect     stale[MAC_PRESENT_RECTS];    /* shown, not yet in the back surface */
    int          stale_count;                 /* -1: the whole window */
    int          normal_width, normal_height; /* the size when not zoomed, in pixels */
    bool         maximized;
    PlatCursor   cursor;
    bool         captured;
    PlatRect     capture;
    int          pointer_x, pointer_y;
    bool         pointer_known;
};

static struct {
    bool             open;
    PlatWindow      *windows;
    PlatEventQueue   queue;
    PlatClickTracker clicks;
    bool             key_down[PLAT_SCANCODE_COUNT];
    CoreAtomicI32    wake_pending;
    id               delegate;
    NSCursor        *cursors[PLAT_CURSOR_COUNT];
    int              scale;
} g_mac;

/* ---- Helpers ----------------------------------------------------------- */

static PlatWindow *find_window(NSWindow *ns)
{
    PlatWindow *w;
    for (w = g_mac.windows; w; w = w->next) {
        if (w->ns == ns) {
            return w;
        }
    }
    return NULL;
}

static CGFloat backing(const PlatWindow *w)
{
    return w->ns.backingScaleFactor;
}

static void push(PlatEventType type, PlatWindow *w, uint32_t mods, PlatEvent *ev)
{
    ev->type = type;
    ev->window = w;
    ev->modifiers = mods;
    plat_event_queue_push(&g_mac.queue, ev);
}

static uint32_t modifiers_of(NSEventModifierFlags flags)
{
    static const struct { NSEventModifierFlags flag; uint32_t mod; } MAP[] = {
        { NSEventModifierFlagShift, PLAT_MOD_SHIFT },
        { NSEventModifierFlagCommand, PLAT_MOD_CTRL },
        { NSEventModifierFlagControl, PLAT_MOD_SUPER },
        { NSEventModifierFlagOption, PLAT_MOD_ALT },
        { NSEventModifierFlagCapsLock, PLAT_MOD_CAPSLOCK },
    };
    uint32_t mods = 0;
    size_t   i;
    for (i = 0; i < CORE_ARRAY_COUNT(MAP); i++) {
        if (flags & MAP[i].flag) {
            mods |= MAP[i].mod;
        }
    }
    return mods;
}

/* A point of the view (points, from its top left) in the framebuffer's pixels. */
static void pixel_of(const PlatWindow *w, NSPoint p, int *x, int *y)
{
    *x = (int)floor(p.x * backing(w));
    *y = (int)floor(p.y * backing(w));
}

static NSString *string_of(const char *utf8)
{
    NSString *s = [NSString stringWithUTF8String:utf8 ? utf8 : ""];
    return s ? s : @"";
}

/* ---- Size -------------------------------------------------------------- */

static bool is_maximized(const PlatWindow *w)
{
    return w->ns.zoomed || (w->ns.styleMask & NSWindowStyleMaskFullScreen) != 0;
}

/* The view's size changed (or its pixels' scale): the framebuffer follows when next taken. */
static void resized(PlatWindow *w)
{
    PlatEvent ev;
    NSSize    size = w->view.bounds.size;
    int       width = CORE_MAX((int)lround(size.width * backing(w)), 1);
    int       height = CORE_MAX((int)lround(size.height * backing(w)), 1);

    if (width == w->pending_width && height == w->pending_height) {
        return;
    }
    w->pending_width = width;
    w->pending_height = height;
    if (w->gl) {
        mac_gl_resized(w->gl);
    }
    w->maximized = is_maximized(w);
    if (!w->maximized) {
        w->normal_width = width;
        w->normal_height = height;
    }
    if (w->resize_queued) {
        return;   /* the queued event will report the latest size */
    }
    w->resize_queued = true;
    memset(&ev, 0, sizeof ev);
    push(PLAT_EVENT_RESIZE, w, 0, &ev);
}

/* ---- The view ---------------------------------------------------------- */

@interface RideView : NSView <NSTextInputClient> {
@public
    PlatWindow     *plat;
    NSTrackingArea *tracking;
}
@end

static void push_key(PlatWindow *w, NSEvent *e, bool down)
{
    PlatEvent    ev;
    PlatScancode sc = mac_scancode_from_keycode(e.keyCode);

    memset(&ev, 0, sizeof ev);
    ev.as.key.scancode = sc;
    ev.as.key.key = mac_logical_key(e.keyCode, sc);
    ev.as.key.repeat = down && g_mac.key_down[sc];
    g_mac.key_down[sc] = down;
    push(down ? PLAT_EVENT_KEY_DOWN : PLAT_EVENT_KEY_UP, w, modifiers_of(e.modifierFlags), &ev);
}

/* A modifier key's press or release (flagsChanged): its own bit of the device-dependent
 * flags tells left from right. Caps Lock reports each toggle: a press and a release. */
static void push_modifier(PlatWindow *w, NSEvent *e)
{
    static const struct { PlatScancode sc; NSEventModifierFlags bit; } BITS[] = {
        { PLAT_SCANCODE_LCTRL, 0x0001 }, { PLAT_SCANCODE_LSHIFT, 0x0002 },
        { PLAT_SCANCODE_RSHIFT, 0x0004 }, { PLAT_SCANCODE_LGUI, 0x0008 },
        { PLAT_SCANCODE_RGUI, 0x0010 }, { PLAT_SCANCODE_LALT, 0x0020 },
        { PLAT_SCANCODE_RALT, 0x0040 }, { PLAT_SCANCODE_RCTRL, 0x2000 },
    };
    PlatScancode sc = mac_scancode_from_keycode(e.keyCode);
    PlatEvent    ev;
    size_t       i;

    if (sc == PLAT_SCANCODE_CAPSLOCK) {
        memset(&ev, 0, sizeof ev);
        ev.as.key.scancode = sc;
        ev.as.key.key = PLAT_KEY_FROM_SCANCODE(sc);
        push(PLAT_EVENT_KEY_DOWN, w, modifiers_of(e.modifierFlags), &ev);
        push(PLAT_EVENT_KEY_UP, w, modifiers_of(e.modifierFlags), &ev);
        return;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(BITS); i++) {
        if (BITS[i].sc == sc) {
            push_key(w, e, (e.modifierFlags & BITS[i].bit) != 0);
            return;
        }
    }
}

static void push_button(RideView *view, NSEvent *e, PlatMouseButton button, bool down)
{
    PlatWindow *w = view->plat;
    PlatEvent   ev;
    int         x, y;

    pixel_of(w, [view convertPoint:e.locationInWindow fromView:nil], &x, &y);
    memset(&ev, 0, sizeof ev);
    ev.as.mouse.x = x;
    ev.as.mouse.y = y;
    ev.as.mouse.button = button;
    if (down) {
        ev.as.mouse.clicks = plat_click_register(&g_mac.clicks, w, button, x, y,
                                                 (uint64_t)(e.timestamp * 1e9));
    }
    push(down ? PLAT_EVENT_MOUSE_DOWN : PLAT_EVENT_MOUSE_UP, w, modifiers_of(e.modifierFlags), &ev);
}

/* The movement since the last move; while captured the pointer stays where it was put (the
 * system gives the movement alone). */
static void push_motion(RideView *view, NSEvent *e)
{
    PlatWindow *w = view->plat;
    PlatEvent   ev;
    int         x, y;

    memset(&ev, 0, sizeof ev);
    if (w->captured) {
        x = w->capture.x + w->capture.width / 2;
        y = w->capture.y + w->capture.height / 2;
        ev.as.mouse.dx = (int)lround(e.deltaX * backing(w));
        ev.as.mouse.dy = (int)lround(e.deltaY * backing(w));
    } else {
        pixel_of(w, [view convertPoint:e.locationInWindow fromView:nil], &x, &y);
        ev.as.mouse.dx = w->pointer_known ? x - w->pointer_x : 0;
        ev.as.mouse.dy = w->pointer_known ? y - w->pointer_y : 0;
    }
    ev.as.mouse.x = x;
    ev.as.mouse.y = y;
    w->pointer_x = x;
    w->pointer_y = y;
    w->pointer_known = true;
    push(PLAT_EVENT_MOUSE_MOVE, w, modifiers_of(e.modifierFlags), &ev);
}

/* The buttons past the third: Cocoa's numbers 2 (middle), 3 (back) and 4 (forward). */
static bool other_button(NSEvent *e, PlatMouseButton *button)
{
    static const PlatMouseButton OTHER[] = {
        PLAT_MOUSE_MIDDLE, PLAT_MOUSE_BACK, PLAT_MOUSE_FORWARD
    };
    NSInteger n = e.buttonNumber - 2;
    if (n < 0 || n >= (NSInteger)CORE_ARRAY_COUNT(OTHER)) {
        return false;
    }
    *button = OTHER[n];
    return true;
}

static void gl_redraw(PlatWindow *w);

@implementation RideView

- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)isFlipped { return YES; }
/* The layer's picture is the surface given it; drawn by OpenGL, the view is painted again
 * when the system asks (drawRect). */
- (BOOL)wantsUpdateLayer { return !plat || !plat->gl; }

- (void)drawRect:(NSRect)dirty
{
    (void)dirty;
    if (plat && plat->gl) {
        gl_redraw(plat);
    }
}
- (BOOL)acceptsFirstMouse:(NSEvent *)e { (void)e; return YES; }

- (void)setFrameSize:(NSSize)size
{
    [super setFrameSize:size];
    if (plat) {
        resized(plat);
    }
}

- (void)updateTrackingAreas
{
    if (tracking) {
        [self removeTrackingArea:tracking];
        [tracking release];
    }
    tracking = [[NSTrackingArea alloc]
        initWithRect:self.bounds
             options:NSTrackingMouseMoved | NSTrackingMouseEnteredAndExited |
                     NSTrackingActiveAlways | NSTrackingInVisibleRect
               owner:self
            userInfo:nil];
    [self addTrackingArea:tracking];
    [super updateTrackingAreas];
}

- (void)dealloc
{
    [tracking release];
    [super dealloc];
}

- (void)resetCursorRects
{
    if (plat) {
        [self addCursorRect:self.bounds cursor:g_mac.cursors[plat->cursor]];
    }
}

- (void)keyDown:(NSEvent *)e
{
    push_key(plat, e, true);
    /* text, with dead keys; Command and Control combinations are commands, not text */
    if (!(e.modifierFlags & (NSEventModifierFlagCommand | NSEventModifierFlagControl))) {
        [self interpretKeyEvents:@[ e ]];
    }
}

- (void)keyUp:(NSEvent *)e { push_key(plat, e, false); }
- (void)flagsChanged:(NSEvent *)e { push_modifier(plat, e); }

/* AppKit offers some Control combinations (Control+Tab: the next key view) as key
 * equivalents and never sends them to keyDown: without Command they are ours; with it they
 * go to the menu (Quit, Hide), and to keyDown when the menu has none. */
- (BOOL)performKeyEquivalent:(NSEvent *)e
{
    if (e.type != NSEventTypeKeyDown || (e.modifierFlags & NSEventModifierFlagCommand)) {
        return NO;
    }
    [self keyDown:e];
    return YES;
}

- (void)mouseDown:(NSEvent *)e { push_button(self, e, PLAT_MOUSE_LEFT, true); }
- (void)mouseUp:(NSEvent *)e { push_button(self, e, PLAT_MOUSE_LEFT, false); }
- (void)rightMouseDown:(NSEvent *)e { push_button(self, e, PLAT_MOUSE_RIGHT, true); }
- (void)rightMouseUp:(NSEvent *)e { push_button(self, e, PLAT_MOUSE_RIGHT, false); }

- (void)otherMouseDown:(NSEvent *)e
{
    PlatMouseButton b;
    if (other_button(e, &b)) {
        push_button(self, e, b, true);
    }
}

- (void)otherMouseUp:(NSEvent *)e
{
    PlatMouseButton b;
    if (other_button(e, &b)) {
        push_button(self, e, b, false);
    }
}

- (void)mouseMoved:(NSEvent *)e { push_motion(self, e); }
- (void)mouseDragged:(NSEvent *)e { push_motion(self, e); }
- (void)rightMouseDragged:(NSEvent *)e { push_motion(self, e); }
- (void)otherMouseDragged:(NSEvent *)e { push_motion(self, e); }

- (void)mouseExited:(NSEvent *)e
{
    PlatEvent ev;
    (void)e;
    if (!plat->captured) {
        plat->pointer_known = false;
    }
    memset(&ev, 0, sizeof ev);
    push(PLAT_EVENT_MOUSE_LEAVE, plat, 0, &ev);
}

/* A wheel's notch is a line; a trackpad's precise deltas are points, about 16 a line. A
 * positive dy is away from the user, a positive dx to the right. */
- (void)scrollWheel:(NSEvent *)e
{
    PlatEvent ev;
    int       x, y;
    CGFloat   k = e.hasPreciseScrollingDeltas ? 1.0 / 16.0 : 1.0;

    pixel_of(plat, [self convertPoint:e.locationInWindow fromView:nil], &x, &y);
    memset(&ev, 0, sizeof ev);
    ev.as.wheel.x = x;
    ev.as.wheel.y = y;
    ev.as.wheel.dx = (float)(-e.scrollingDeltaX * k);
    ev.as.wheel.dy = (float)(e.scrollingDeltaY * k);
    if (ev.as.wheel.dx != 0 || ev.as.wheel.dy != 0) {
        push(PLAT_EVENT_MOUSE_WHEEL, plat, modifiers_of(e.modifierFlags), &ev);
    }
}

/* ---- NSTextInputClient: only the final text (dead keys resolve here) ---- */

- (void)insertText:(id)string replacementRange:(NSRange)range
{
    NSString  *s = [string isKindOfClass:[NSAttributedString class]] ? [string string] : string;
    NSUInteger n = s.length, i;
    uint32_t   mods = modifiers_of([NSEvent modifierFlags]);
    (void)range;
    if (mods & PLAT_MOD_ALT) {   /* typed with Option: text, as AltGr's */
        mods = (mods & ~(uint32_t)PLAT_MOD_ALT) | PLAT_MOD_ALTGR;
    }
    for (i = 0; i < n; i++) {
        PlatEvent ev;
        uint32_t  c = [s characterAtIndex:i];
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < n) {
            uint32_t lo = [s characterAtIndex:++i];
            c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
        }
        /* control characters and the private area macOS gives the function keys */
        if (c < 0x20 || c == 0x7F || (c >= 0xF700 && c <= 0xF8FF)) {
            continue;
        }
        memset(&ev, 0, sizeof ev);
        ev.as.text.codepoint = c;
        push(PLAT_EVENT_TEXT, plat, mods, &ev);
    }
}

- (void)doCommandBySelector:(SEL)selector { (void)selector; }
- (void)setMarkedText:(id)s selectedRange:(NSRange)a replacementRange:(NSRange)b
{
    (void)s;
    (void)a;
    (void)b;
}
- (void)unmarkText {}
- (NSRange)selectedRange { return NSMakeRange(NSNotFound, 0); }
- (NSRange)markedRange { return NSMakeRange(NSNotFound, 0); }
- (BOOL)hasMarkedText { return NO; }
- (NSAttributedString *)attributedSubstringForProposedRange:(NSRange)r
                                                actualRange:(NSRangePointer)a
{
    (void)r;
    (void)a;
    return nil;
}
- (NSArray *)validAttributesForMarkedText { return @[]; }
- (NSRect)firstRectForCharacterRange:(NSRange)r actualRange:(NSRangePointer)a
{
    (void)r;
    (void)a;
    return [self.window convertRectToScreen:[self convertRect:NSZeroRect toView:nil]];
}
- (NSUInteger)characterIndexForPoint:(NSPoint)p
{
    (void)p;
    return NSNotFound;
}

@end

/* ---- Window and application delegate ---------------------------------- */

@interface RideDelegate : NSObject <NSApplicationDelegate, NSWindowDelegate>
@end

static void push_window_event(NSNotification *n, PlatEventType type)
{
    PlatWindow *w = find_window(n.object);
    PlatEvent   ev;
    if (w) {
        memset(&ev, 0, sizeof ev);
        push(type, w, 0, &ev);
    }
}

@implementation RideDelegate

- (BOOL)windowShouldClose:(NSWindow *)sender
{
    PlatWindow *w = find_window(sender);
    PlatEvent   ev;
    if (w) {
        memset(&ev, 0, sizeof ev);
        push(PLAT_EVENT_CLOSE, w, 0, &ev);
    }
    return NO;   /* the application decides */
}

- (void)windowDidBecomeKey:(NSNotification *)n { push_window_event(n, PLAT_EVENT_FOCUS_IN); }

- (void)windowDidResignKey:(NSNotification *)n
{
    memset(g_mac.key_down, 0, sizeof g_mac.key_down);   /* releases happen elsewhere */
    push_window_event(n, PLAT_EVENT_FOCUS_OUT);
}

- (void)windowDidChangeBackingProperties:(NSNotification *)n
{
    PlatWindow *w = find_window(n.object);
    if (w) {
        resized(w);
    }
}

/* Quit (Command+Q) asks the key window to close, as its close button does. */
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)app
{
    PlatWindow *w = find_window(app.keyWindow);
    PlatEvent   ev;
    if (!w) {
        w = g_mac.windows;
    }
    if (w) {
        memset(&ev, 0, sizeof ev);
        push(PLAT_EVENT_CLOSE, w, 0, &ev);
    }
    return NSTerminateCancel;
}

@end

/* ---- Display ----------------------------------------------------------- */

/* The application menu every macOS program has: Hide, Hide Others, Show All, Quit. */
static void build_menu(void)
{
    NSString   *name = [NSProcessInfo processInfo].processName;
    NSMenu     *bar = [[NSMenu alloc] init];
    NSMenu     *menu = [[NSMenu alloc] init];
    NSMenuItem *item = [[NSMenuItem alloc] init];
    NSMenuItem *others;

    [menu addItemWithTitle:[@"Hide " stringByAppendingString:name] action:@selector(hide:)
             keyEquivalent:@"h"];
    others = [menu addItemWithTitle:@"Hide Others" action:@selector(hideOtherApplications:)
                      keyEquivalent:@"h"];
    others.keyEquivalentModifierMask = NSEventModifierFlagCommand | NSEventModifierFlagOption;
    [menu addItemWithTitle:@"Show All" action:@selector(unhideAllApplications:) keyEquivalent:@""];
    [menu addItem:[NSMenuItem separatorItem]];
    [menu addItemWithTitle:[@"Quit " stringByAppendingString:name] action:@selector(terminate:)
             keyEquivalent:@"q"];
    item.submenu = menu;
    [bar addItem:item];
    NSApp.mainMenu = bar;
    [item release];
    [menu release];
    [bar release];
}

/* The cursors by PlatCursor. macOS has no public wait or diagonal resize cursor: the
 * arrow and the cross stand for them. */
static void make_cursors(void)
{
    static const char *const NAMES[PLAT_CURSOR_COUNT] = {
        "arrowCursor", "IBeamCursor", "pointingHandCursor", "arrowCursor", "openHandCursor",
        "resizeLeftRightCursor", "resizeUpDownCursor", "crosshairCursor", "crosshairCursor", NULL
    };
    NSImage *empty = [[NSImage alloc] initWithSize:NSMakeSize(1, 1)];
    int      i;
    for (i = 0; i < PLAT_CURSOR_COUNT; i++) {
        g_mac.cursors[i] = NAMES[i]
            ? [[NSCursor performSelector:NSSelectorFromString(@(NAMES[i]))] retain]
            : [[NSCursor alloc] initWithImage:empty hotSpot:NSZeroPoint];
    }
    [empty release];
}

CoreStatus plat_display_open(CoreError *err)
{
    CORE_VERIFY(!g_mac.open);
    CORE_UNUSED(err);
    @autoreleasepool {
        NSScreen *screen;
        CGFloat   scale = 1;

        memset(&g_mac, 0, sizeof g_mac);
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        g_mac.delegate = [[RideDelegate alloc] init];
        NSApp.delegate = g_mac.delegate;
        build_menu();
        [NSApp finishLaunching];
        mac_keymap_init();
        make_cursors();
        for (screen in [NSScreen screens]) {
            scale = CORE_MAX(scale, screen.backingScaleFactor);
        }
        g_mac.scale = CORE_MAX((int)lround(scale), 1);
    }
    g_mac.open = true;
    core_log_info("mac", "display open: scale %d", g_mac.scale);
    return CORE_STATUS_OK;
}

void plat_display_close(void)
{
    int i;
    if (!g_mac.open) {
        return;
    }
    if (g_mac.windows) {
        core_log_warn("mac", "display closed with windows still open; destroying them");
        while (g_mac.windows) {
            plat_window_destroy(g_mac.windows);
        }
    }
    @autoreleasepool {
        NSApp.delegate = nil;
        [g_mac.delegate release];
        for (i = 0; i < PLAT_CURSOR_COUNT; i++) {
            [g_mac.cursors[i] release];
        }
    }
    memset(&g_mac, 0, sizeof g_mac);
}

bool plat_display_is_open(void)
{
    return g_mac.open;
}

int plat_display_scale(void)
{
    return g_mac.scale;
}

void plat_display_wake(void)
{
    /* one pending wake-up is enough: the loop drains every event when it comes */
    if (!core_atomic_cas_i32(&g_mac.wake_pending, 0, 1)) {
        return;
    }
    @autoreleasepool {
        NSEvent *e = [NSEvent otherEventWithType:NSEventTypeApplicationDefined
                                        location:NSZeroPoint
                                   modifierFlags:0
                                       timestamp:0
                                    windowNumber:0
                                         context:nil
                                         subtype:0
                                           data1:MAC_WAKE_DATA
                                           data2:0];
        [NSApp postEvent:e atStart:NO];
    }
}

/* One event from the system: ours (a wake-up), or AppKit's to deliver. A key's release goes
 * to its window directly: NSApplication drops those made while Command is held. */
static void dispatch(NSEvent *e)
{
    if (e.type == NSEventTypeApplicationDefined && e.data1 == MAC_WAKE_DATA) {
        PlatEvent ev;
        core_atomic_store_i32(&g_mac.wake_pending, 0);
        memset(&ev, 0, sizeof ev);
        push(PLAT_EVENT_WAKE, NULL, 0, &ev);
    } else if (e.type == NSEventTypeKeyUp && e.window) {
        [e.window sendEvent:e];
    } else {
        [NSApp sendEvent:e];
    }
}

void plat_display_wait(uint64_t timeout_ns)
{
    if (!plat_event_queue_empty(&g_mac.queue)) {
        return;
    }
    @autoreleasepool {
        NSDate *until = timeout_ns == 0 ? [NSDate distantPast]
                        : timeout_ns == CORE_UINT64_MAX
                            ? [NSDate distantFuture]
                            : [NSDate dateWithTimeIntervalSinceNow:(double)timeout_ns / 1e9];
        NSEvent *e = [NSApp nextEventMatchingMask:NSEventMaskAny
                                        untilDate:until
                                           inMode:NSDefaultRunLoopMode
                                          dequeue:YES];
        if (e) {
            dispatch(e);
        }
    }
}

bool plat_display_poll(PlatEvent *event)
{
    if (plat_event_queue_empty(&g_mac.queue)) {
        @autoreleasepool {
            NSEvent *e;
            while ((e = [NSApp nextEventMatchingMask:NSEventMaskAny
                                           untilDate:[NSDate distantPast]
                                              inMode:NSDefaultRunLoopMode
                                             dequeue:YES]) != nil) {
                dispatch(e);
            }
        }
    }
    if (!plat_event_queue_pop(&g_mac.queue, event)) {
        return false;
    }
    if (event->type == PLAT_EVENT_RESIZE) {
        /* the latest size; the framebuffer follows on next access */
        event->window->resize_queued = false;
        event->as.resize.width = event->window->pending_width;
        event->as.resize.height = event->window->pending_height;
    }
    return true;
}

/* ---- Windows ----------------------------------------------------------- */

static void release_surfaces(PlatWindow *w)
{
    int i;
    for (i = 0; i < 2; i++) {
        if (w->surfaces[i]) {
            CFRelease(w->surfaces[i]);
            w->surfaces[i] = NULL;
        }
    }
}

/* (Re)creates the framebuffer at the view's size, black; the surfaces follow at the next
 * present. */
static bool create_framebuffer(PlatWindow *w)
{
    size_t    bytes = (size_t)w->pending_width * (size_t)w->pending_height * 4u;
    uint32_t *pixels = (uint32_t *)core_try_alloc(bytes);
    if (!pixels) {
        return false;
    }
    memset(pixels, 0, bytes);
    core_free(w->pixels);
    w->pixels = pixels;
    w->width = w->pending_width;
    w->height = w->pending_height;
    release_surfaces(w);
    return true;
}

void plat_window_placement(const PlatWindow *window, PlatWindowPlacement *out)
{
    out->width = window->normal_width;
    out->height = window->normal_height;
    out->maximized = window->maximized;
}

/* The view's layer, which shows the framebuffer's surfaces. */
static void show_surfaces_in(NSView *view)
{
    view.wantsLayer = YES;
    view.layerContentsRedrawPolicy = NSViewLayerContentsRedrawNever;
    view.layer.contentsGravity = kCAGravityTopLeft;
    view.layer.magnificationFilter = kCAFilterNearest;
    view.layer.opaque = YES;
    view.layer.backgroundColor = CGColorGetConstantColor(kCGColorBlack);
}

PlatWindow *plat_window_create(const PlatWindowDesc *desc, CoreError *err)
{
    PlatWindow *w;

    CORE_VERIFY(g_mac.open);
    w = CORE_NEW(PlatWindow);
    memset(w, 0, sizeof *w);
    @autoreleasepool {
        CGFloat           scale = [NSScreen mainScreen].backingScaleFactor;
        NSRect            frame = NSMakeRect(0, 0, CORE_MAX(desc->width, 1) / scale,
                                             CORE_MAX(desc->height, 1) / scale);
        NSWindowStyleMask style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                                  NSWindowStyleMaskMiniaturizable;
        RideView         *view;

        if (desc->resizable) {
            style |= NSWindowStyleMaskResizable;
        }
        w->ns = [[NSWindow alloc] initWithContentRect:frame
                                            styleMask:style
                                              backing:NSBackingStoreBuffered
                                                defer:NO];
        w->ns.releasedWhenClosed = NO;
        w->ns.delegate = g_mac.delegate;
        w->ns.acceptsMouseMovedEvents = YES;
        if (desc->resizable) {
            w->ns.contentMinSize = NSMakeSize(CORE_MAX(desc->min_width, 1) / scale,
                                              CORE_MAX(desc->min_height, 1) / scale);
        } else {
            w->ns.contentMinSize = frame.size;
            w->ns.contentMaxSize = frame.size;
        }
        view = [[RideView alloc] initWithFrame:frame];
        w->gl = desc->gpu ? mac_gl_create(view) : NULL;
        if (!w->gl) {
            show_surfaces_in(view);
        }
        w->view = view;
        w->ns.contentView = view;
        [w->ns makeFirstResponder:view];
        w->ns.title = string_of(desc->title);
        view->plat = w;

        w->pending_width = CORE_MAX((int)lround(view.bounds.size.width * backing(w)), 1);
        w->pending_height = CORE_MAX((int)lround(view.bounds.size.height * backing(w)), 1);
        w->normal_width = w->pending_width;
        w->normal_height = w->pending_height;
        if (!create_framebuffer(w)) {
            mac_gl_destroy(w->gl);
            view->plat = NULL;
            [w->ns close];
            [w->ns release];
            [view release];
            core_free(w);
            core_error_set(err, CORE_STATUS_OUT_OF_MEMORY, "cannot create a %dx%d framebuffer",
                           desc->width, desc->height);
            return NULL;
        }
        w->next = g_mac.windows;
        g_mac.windows = w;
        [w->ns center];
        [w->ns makeKeyAndOrderFront:nil];
        [NSApp activateIgnoringOtherApps:YES];
        if (desc->maximized) {
            [w->ns zoom:nil];
        }
    }
    return w;
}

void plat_window_destroy(PlatWindow *window)
{
    PlatWindow **link;

    if (!window) {
        return;
    }
    for (link = &g_mac.windows; *link; link = &(*link)->next) {
        if (*link == window) {
            *link = window->next;
            break;
        }
    }
    if (g_mac.clicks.window == window) {
        g_mac.clicks.window = NULL;
        g_mac.clicks.clicks = 0;
    }
    plat_window_capture(window, NULL);
    plat_event_queue_forget_window(&g_mac.queue, window);
    @autoreleasepool {
        ((RideView *)window->view)->plat = NULL;
        window->ns.delegate = nil;
        mac_gl_destroy(window->gl);
        [window->ns orderOut:nil];
        [window->ns close];
        [window->ns release];
        [window->view release];
    }
    release_surfaces(window);
    core_free(window->pixels);
    core_free(window);
}

void plat_window_set_title(PlatWindow *window, const char *title)
{
    @autoreleasepool {
        window->ns.title = string_of(title);
    }
}

/* macOS shows a program's icon, not a window's: the Dock's (and Command+Tab's) takes the
 * largest picture given. */
void plat_window_set_icon(PlatWindow *window, const PlatIcon *icons, size_t count)
{
    const PlatIcon *best = NULL;
    size_t          i;

    CORE_UNUSED(window);
    for (i = 0; i < count; i++) {
        if (!best || icons[i].width * icons[i].height > best->width * best->height) {
            best = &icons[i];
        }
    }
    @autoreleasepool {
        NSBitmapImageRep *rep;
        NSImage          *image;
        unsigned char    *d;
        int               k;

        if (!best) {
            NSApp.applicationIconImage = nil;
            return;
        }
        rep = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL
                                                      pixelsWide:best->width
                                                      pixelsHigh:best->height
                                                   bitsPerSample:8
                                                 samplesPerPixel:4
                                                        hasAlpha:YES
                                                        isPlanar:NO
                                                  colorSpaceName:NSDeviceRGBColorSpace
                                                    bitmapFormat:NSBitmapFormatAlphaNonpremultiplied
                                                     bytesPerRow:best->width * 4
                                                    bitsPerPixel:32];
        d = rep.bitmapData;
        for (k = 0; k < best->width * best->height; k++) {
            uint32_t c = best->pixels[k];
            d[k * 4] = (unsigned char)(c >> 16);
            d[k * 4 + 1] = (unsigned char)(c >> 8);
            d[k * 4 + 2] = (unsigned char)c;
            d[k * 4 + 3] = (unsigned char)(c >> 24);
        }
        image = [[NSImage alloc] initWithSize:NSMakeSize(best->width, best->height)];
        [image addRepresentation:rep];
        NSApp.applicationIconImage = image;
        [image release];
        [rep release];
    }
}

void plat_window_activate(PlatWindow *window)
{
    @autoreleasepool {
        [NSApp activateIgnoringOtherApps:YES];
        [window->ns makeKeyAndOrderFront:nil];
    }
}

PlatFramebuffer plat_window_framebuffer(PlatWindow *window)
{
    PlatFramebuffer fb;
    /* resized lazily: a live resize sends many sizes and only the one used matters */
    if ((window->pending_width != window->width || window->pending_height != window->height) &&
        !create_framebuffer(window)) {
        core_panic("cannot allocate a %dx%d framebuffer", window->pending_width,
                   window->pending_height);
    }
    fb.pixels = window->pixels;
    fb.width = window->width;
    fb.height = window->height;
    fb.stride = window->width;
    return fb;
}

/* Two surfaces of the framebuffer's size ('BGRA': 0xAARRGGBB in memory), new: black. */
static bool create_surfaces(PlatWindow *w)
{
    NSDictionary *props = @{
        (id)kIOSurfaceWidth : @(w->width),
        (id)kIOSurfaceHeight : @(w->height),
        (id)kIOSurfaceBytesPerElement : @4,
        (id)kIOSurfacePixelFormat : @(0x42475241u)
    };
    int i;
    for (i = 0; i < 2; i++) {
        w->surfaces[i] = IOSurfaceCreate((CFDictionaryRef)props);
        if (!w->surfaces[i]) {
            release_surfaces(w);
            return false;
        }
    }
    w->back = 0;
    w->stale_count = -1;
    return true;
}

/* Copies a rectangle (clipped) of the framebuffer into `to`, opaque. */
static void copy_rect(const PlatWindow *w, uint32_t *to, size_t to_stride, PlatRect r)
{
    int x0 = CORE_MAX(r.x, 0), y0 = CORE_MAX(r.y, 0);
    int x1 = CORE_MIN(r.x + r.width, w->width), y1 = CORE_MIN(r.y + r.height, w->height);
    int x, y;
    for (y = y0; y < y1; y++) {
        const uint32_t *from = w->pixels + (size_t)y * (size_t)w->width;
        uint32_t       *row = to + (size_t)y * to_stride;
        for (x = x0; x < x1; x++) {
            row[x] = from[x] | 0xFF000000u;
        }
    }
}

static void copy_rects(const PlatWindow *w, uint32_t *to, size_t to_stride, const PlatRect *rects,
                       int count)
{
    PlatRect all;
    int      i;
    if (count < 0) {
        all.x = all.y = 0;
        all.width = w->width;
        all.height = w->height;
        rects = &all;
        count = 1;
    }
    for (i = 0; i < count; i++) {
        copy_rect(w, to, to_stride, rects[i]);
    }
}

/* The whole window drawn again by OpenGL (the back buffer is undefined), and shown. */
static void gl_redraw(PlatWindow *w)
{
    gl_present_draw(mac_gl_current(w->gl), w->width, w->height);
    mac_gl_swap(w->gl);
}

static void gl_show(PlatWindow *w, const PlatRect *rects, size_t count)
{
    PlatFramebuffer fb = plat_window_framebuffer(w);
    if (rects == NULL || count > 0) {
        gl_present_update(mac_gl_current(w->gl), &fb, rects, count);
    }
    gl_redraw(w);
}

void plat_window_present(PlatWindow *window, const PlatRect *rects, size_t count)
{
    IOSurfaceRef surface;
    int          given = rects == NULL || count > MAC_PRESENT_RECTS ? -1 : (int)count;
    uint32_t    *to;
    size_t       stride;

    if (window->width != window->pending_width || window->height != window->pending_height) {
        return;   /* drawn at the old size: the application draws again after the resize */
    }
    if (window->gl) {
        gl_show(window, rects, count);
        return;
    }
    if (!window->surfaces[0] && !create_surfaces(window)) {
        core_log_error("mac", "cannot create a %dx%d surface", window->width, window->height);
        return;
    }
    surface = window->surfaces[window->back];
    IOSurfaceLock(surface, 0, NULL);
    to = (uint32_t *)IOSurfaceGetBaseAddress(surface);
    stride = IOSurfaceGetBytesPerRow(surface) / 4u;
    copy_rects(window, to, stride, window->stale, window->stale_count);
    copy_rects(window, to, stride, rects, given);
    IOSurfaceUnlock(surface, 0, NULL);
    @autoreleasepool {
        [CATransaction begin];
        [CATransaction setDisableActions:YES];
        window->view.layer.contentsScale = backing(window);
        window->view.layer.contents = (id)surface;
        [CATransaction commit];
    }
    /* the other surface, drawn into next, lacks what this present changed */
    window->stale_count = given;
    if (given > 0) {
        memcpy(window->stale, rects, sizeof *rects * (size_t)given);
    }
    window->back ^= 1;
}

void plat_window_read(PlatWindow *window, uint32_t *out, int stride)
{
    PlatFramebuffer fb = plat_window_framebuffer(window);
    int             y;
    if (window->gl) {
        gl_present_draw(mac_gl_current(window->gl), window->width, window->height);
        gl_present_read(window->width, window->height, out, stride);
        mac_gl_swap(window->gl);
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
    if (window->gl) {
        gl_present_picture(mac_gl_current(window->gl), picture);
    }
}

bool plat_window_set_shader(PlatWindow *window, const char *fragment, CoreError *err)
{
    return window->gl == NULL || gl_present_shader(mac_gl_current(window->gl), fragment, err);
}

void plat_window_set_shader_value(PlatWindow *window, const char *name, float value)
{
    if (window->gl) {
        gl_present_value(mac_gl_current(window->gl), name, value);
    }
}

void plat_window_set_tube(PlatWindow *window, uint32_t tint, float persistence)
{
    if (window->gl) {
        gl_present_tube(mac_gl_current(window->gl), tint, persistence);
    }
}

void plat_window_set_user(PlatWindow *window, void *user) { window->user = user; }
void *plat_window_user(const PlatWindow *window) { return window->user; }

void plat_window_set_cursor(PlatWindow *window, PlatCursor cursor)
{
    CORE_ASSERT((unsigned)cursor < PLAT_CURSOR_COUNT);
    if (window->cursor == cursor) {
        return;
    }
    window->cursor = cursor;
    @autoreleasepool {
        [window->ns invalidateCursorRectsForView:window->view];
    }
}

/* The pointer at `p` (window pixels), in the global display coordinates that
 * CGWarpMouseCursorPosition takes (from the main display's top left). */
static CGPoint global_point(const PlatWindow *w, int x, int y)
{
    NSPoint in_window = [w->view convertPoint:NSMakePoint(x / backing(w), y / backing(w))
                                       toView:nil];
    NSRect  on_screen = [w->ns convertRectToScreen:NSMakeRect(in_window.x, in_window.y, 0, 0)];
    CGFloat top = NSMaxY([NSScreen screens][0].frame);
    return CGPointMake(on_screen.origin.x, top - on_screen.origin.y);
}

/* The pointer, hidden, stays in the middle of the area and the system gives its movement
 * alone. The desktop's own keys (Command+Tab, Mission Control) stay the system's: a program
 * takes them only with the user's leave in Accessibility. */
bool plat_window_capture(PlatWindow *window, const PlatRect *area)
{
    if (area == NULL) {
        if (window->captured) {
            CGAssociateMouseAndMouseCursorPosition(true);
            [NSCursor unhide];
        }
        window->captured = false;
        return true;
    }
    window->capture = *area;
    if (window->captured) {
        return true;
    }
    @autoreleasepool {
        CGWarpMouseCursorPosition(global_point(window, area->x + area->width / 2,
                                               area->y + area->height / 2));
    }
    CGAssociateMouseAndMouseCursorPosition(false);
    [NSCursor hide];
    window->captured = true;
    return true;
}

/* ---- Clipboard --------------------------------------------------------- */

void plat_clipboard_set_text(PlatWindow *window, const char *utf8, size_t len)
{
    CORE_UNUSED(window);
    @autoreleasepool {
        NSString *s = [[NSString alloc] initWithBytes:utf8 length:len
                                             encoding:NSUTF8StringEncoding];
        NSPasteboard *pb = [NSPasteboard generalPasteboard];
        [pb clearContents];
        [pb setString:s ? s : @"" forType:NSPasteboardTypeString];
        [s release];
    }
}

CoreStatus plat_clipboard_get_text(PlatWindow *window, CoreStrBuf *out, uint64_t timeout_ns,
                                   CoreError *err)
{
    CoreStatus status = CORE_STATUS_OK;
    CORE_UNUSED(window);
    CORE_UNUSED(timeout_ns);   /* the pasteboard answers at once */
    @autoreleasepool {
        NSString *s = [[NSPasteboard generalPasteboard] stringForType:NSPasteboardTypeString];
        if (s) {
            core_strbuf_append_cstr(out, s.UTF8String);
        } else {
            status = core_error_set(err, CORE_STATUS_NOT_FOUND, "the clipboard holds no text");
        }
    }
    return status;
}
