/*
 * X11 clipboard (the CLIPBOARD selection, ICCCM §2).
 *
 * Copy: we keep the text and answer other programs' SelectionRequest events
 * from the main event loop (TARGETS, UTF8_STRING, TEXT, STRING).
 * Paste: we ask the owner to convert the selection into a property of our
 * window and wait for its SelectionNotify, including incremental (INCR)
 * transfers, which GTK and Qt use for large texts.
 *
 * Limitation: when serving, texts larger than the X server's maximum request
 * (typically 16 MiB) are refused rather than sent with INCR.
 */
#define _DEFAULT_SOURCE

#include "core/alloc.h"
#include "core/log.h"
#include "plat/time.h"
#include "plat/x11/x11_internal.h"

#include <X11/Xatom.h>

#include <errno.h>
#include <poll.h>
#include <string.h>

#define CB (g_x11.clipboard)

void x11_clipboard_init(void)
{
    CB.clipboard = XInternAtom(g_x11.dpy, "CLIPBOARD", False);
    CB.targets = XInternAtom(g_x11.dpy, "TARGETS", False);
    CB.text = XInternAtom(g_x11.dpy, "TEXT", False);
    CB.incr = XInternAtom(g_x11.dpy, "INCR", False);
    CB.transfer = XInternAtom(g_x11.dpy, "IDE_CLIPBOARD_TRANSFER", False);
}

static void release_owned_text(void)
{
    core_free(CB.owned_text);
    CB.owned_text = NULL;
    CB.owned_len = 0;
    CB.owner = NULL;
}

void x11_clipboard_fini(void)
{
    release_owned_text();
}

void x11_clipboard_window_destroyed(PlatWindow *window)
{
    if (CB.owner == window) {
        release_owned_text();   /* the server drops the ownership with the window */
    }
}

/* ---- Copy (serving requests) ------------------------------------------- */

void plat_clipboard_set_text(PlatWindow *window, const char *utf8, size_t len)
{
    release_owned_text();
    CB.owned_text = (char *)core_alloc(len + 1);
    memcpy(CB.owned_text, utf8, len);
    CB.owned_text[len] = '\0';
    CB.owned_len = len;
    CB.owner = window;
    XSetSelectionOwner(g_x11.dpy, CB.clipboard, window->xwin, CurrentTime);
    if (XGetSelectionOwner(g_x11.dpy, CB.clipboard) != window->xwin) {
        core_log_warn("x11", "could not take ownership of the clipboard");
        release_owned_text();
    }
}

static size_t max_property_bytes(void)
{
    long units = XExtendedMaxRequestSize(g_x11.dpy);
    if (units == 0) {
        units = XMaxRequestSize(g_x11.dpy);
    }
    return (size_t)units * 4u - 256u;   /* room for the request header */
}

/* Writes the owned text to the requestor's property in the requested form.
 * Returns false if the target is not supported. */
static bool store_target(Window requestor, Atom property, Atom target)
{
    if (target == CB.targets) {
        Atom list[4];
        list[0] = CB.targets;
        list[1] = g_x11.utf8_string;
        list[2] = CB.text;
        list[3] = XA_STRING;
        XChangeProperty(g_x11.dpy, requestor, property, XA_ATOM, 32, PropModeReplace,
                        (unsigned char *)list, 4);
        return true;
    }
    if (CB.owned_len > max_property_bytes()) {
        core_log_warn("x11", "clipboard text too large to transfer (%zu bytes)", CB.owned_len);
        return false;
    }
    if (target == g_x11.utf8_string || target == CB.text) {
        XChangeProperty(g_x11.dpy, requestor, property, g_x11.utf8_string, 8, PropModeReplace,
                        (unsigned char *)CB.owned_text, (int)CB.owned_len);
        return true;
    }
    if (target == XA_STRING) {
        /* STRING is Latin-1: characters outside it become '?'. */
        char *latin1 = (char *)core_alloc(CB.owned_len + 1);
        size_t i = 0, n = 0;
        while (i < CB.owned_len) {
            uint32_t cp;
            i += core_utf8_decode(CB.owned_text + i, CB.owned_len - i, &cp);
            latin1[n++] = cp <= 0xFF ? (char)cp : '?';
        }
        XChangeProperty(g_x11.dpy, requestor, property, XA_STRING, 8, PropModeReplace,
                        (unsigned char *)latin1, (int)n);
        core_free(latin1);
        return true;
    }
    return false;
}

static void answer_request(const XSelectionRequestEvent *req)
{
    XEvent reply;
    /* Obsolete clients send property None: the target name is used then. */
    Atom property = req->property != None ? req->property : req->target;

    memset(&reply, 0, sizeof reply);
    reply.xselection.type = SelectionNotify;
    reply.xselection.requestor = req->requestor;
    reply.xselection.selection = req->selection;
    reply.xselection.target = req->target;
    reply.xselection.time = req->time;
    reply.xselection.property = None;   /* = refused, unless stored below */
    if (req->selection == CB.clipboard && CB.owned_text &&
        store_target(req->requestor, property, req->target)) {
        reply.xselection.property = property;
    }
    XSendEvent(g_x11.dpy, req->requestor, False, NoEventMask, &reply);
    XFlush(g_x11.dpy);
}

bool x11_clipboard_handle_event(XEvent *xe)
{
    switch (xe->type) {
    case SelectionRequest:
        answer_request(&xe->xselectionrequest);
        return true;
    case SelectionClear:
        if (xe->xselectionclear.selection == CB.clipboard) {
            core_log_debug("x11", "clipboard ownership lost");
            release_owned_text();   /* another program took the clipboard */
        }
        return true;
    case SelectionNotify:
        return true;   /* stray answer to a request that already timed out */
    default:
        return false;
    }
}

/* ---- Paste (requesting) ------------------------------------------------ */

/* Waits for an event of `type` on `w` that satisfies `match` (NULL = any). */
typedef bool (*EventMatchFn)(const XEvent *xe);

static bool wait_for_event(Window w, int type, EventMatchFn match, XEvent *out, uint64_t deadline)
{
    for (;;) {
        struct pollfd pfd;
        uint64_t now;

        while (XCheckTypedWindowEvent(g_x11.dpy, w, type, out)) {
            if (!match || match(out)) {
                return true;
            }
        }
        now = plat_time_ns();
        if (now >= deadline) {
            return false;
        }
        pfd.fd = ConnectionNumber(g_x11.dpy);
        pfd.events = POLLIN;
        if (poll(&pfd, 1, (int)CORE_MIN((deadline - now) / 1000000u + 1u, 1000u)) < 0 &&
            errno != EINTR) {
            return false;
        }
    }
}

static bool is_new_transfer_chunk(const XEvent *xe)
{
    return xe->xproperty.atom == CB.transfer && xe->xproperty.state == PropertyNewValue;
}

/* Reads and deletes our transfer property, appending its bytes (format 8)
 * to `out`. Returns the property type, or None if it is missing. */
static Atom take_property(Window w, CoreStrBuf *out, size_t *chunk_len)
{
    Atom type = None;
    int format = 0;
    unsigned long count = 0, remaining = 0;
    unsigned char *data = NULL;

    *chunk_len = 0;
    if (XGetWindowProperty(g_x11.dpy, w, CB.transfer, 0, 0x1FFFFFFF, True, AnyPropertyType,
                           &type, &format, &count, &remaining, &data) != Success) {
        return None;
    }
    if (data) {
        if (format == 8 && type != CB.incr) {
            core_strbuf_append(out, (const char *)data, count);
            *chunk_len = count;
        }
        XFree(data);
    }
    return type;
}

static void append_latin1_as_utf8(CoreStrBuf *out, const char *latin1, size_t len)
{
    size_t i;
    for (i = 0; i < len; i++) {
        core_strbuf_append_codepoint(out, (unsigned char)latin1[i]);
    }
}

/* Requests the clipboard as `target`. Returns OK, NOT_FOUND (owner refused
 * this target) or TIMEOUT. The raw bytes are appended to `raw`. */
static CoreStatus request_target(PlatWindow *window, Atom target, CoreStrBuf *raw, Atom *type_out,
                                 uint64_t deadline)
{
    XEvent xe;
    size_t chunk;
    Atom type;

    XDeleteProperty(g_x11.dpy, window->xwin, CB.transfer);
    XConvertSelection(g_x11.dpy, CB.clipboard, target, CB.transfer, window->xwin, CurrentTime);
    XFlush(g_x11.dpy);
    if (!wait_for_event(window->xwin, SelectionNotify, NULL, &xe, deadline)) {
        return CORE_STATUS_TIMEOUT;
    }
    if (xe.xselection.property == None) {
        return CORE_STATUS_NOT_FOUND;
    }
    type = take_property(window->xwin, raw, &chunk);
    if (type == CB.incr) {
        /* Deleting the INCR property (done above) asks for the first chunk;
         * each chunk is a new property value, and an empty one ends it. */
        type = None;
        do {
            if (!wait_for_event(window->xwin, PropertyNotify, is_new_transfer_chunk, &xe,
                                deadline)) {
                return CORE_STATUS_TIMEOUT;
            }
            type = take_property(window->xwin, raw, &chunk);
        } while (chunk > 0);
    }
    *type_out = type;
    return CORE_STATUS_OK;
}

CoreStatus plat_clipboard_get_text(PlatWindow *window, CoreStrBuf *out, uint64_t timeout_ns,
                                   CoreError *err)
{
    const Atom targets[2] = { g_x11.utf8_string, XA_STRING };
    uint64_t deadline = plat_time_ns() + timeout_ns;
    size_t i;

    if (CB.owned_text) {
        /* We own it: answering ourselves through the server would deadlock. */
        core_strbuf_append(out, CB.owned_text, CB.owned_len);
        return CORE_STATUS_OK;
    }
    if (XGetSelectionOwner(g_x11.dpy, CB.clipboard) == None) {
        return core_error_set(err, CORE_STATUS_NOT_FOUND, "the clipboard is empty");
    }
    for (i = 0; i < CORE_ARRAY_COUNT(targets); i++) {
        CoreStrBuf raw;
        Atom type = None;
        CoreStatus status;

        core_strbuf_init(&raw);
        status = request_target(window, targets[i], &raw, &type, deadline);
        if (status == CORE_STATUS_OK) {
            if (type == XA_STRING) {
                append_latin1_as_utf8(out, core_strbuf_cstr(&raw), raw.len);
            } else {
                core_strbuf_append(out, core_strbuf_cstr(&raw), raw.len);
            }
        }
        core_strbuf_fini(&raw);
        if (status == CORE_STATUS_OK) {
            return CORE_STATUS_OK;
        }
        if (status == CORE_STATUS_TIMEOUT) {
            return core_error_set(err, CORE_STATUS_TIMEOUT,
                                  "the program that owns the clipboard did not answer");
        }
    }
    return core_error_set(err, CORE_STATUS_NOT_FOUND, "the clipboard holds no text");
}
