#include "plat/common/event_queue.h"

#include "core/log.h"

#define QUEUE_MASK (PLAT_EVENT_QUEUE_SIZE - 1)
CORE_STATIC_ASSERT(CORE_IS_POW2(PLAT_EVENT_QUEUE_SIZE), event_queue_pow2);

/* Thresholds of a multi-click (common desktop defaults). */
#define CLICK_INTERVAL_NS  (400u * 1000000u)
#define CLICK_DISTANCE_PX  4

void plat_event_queue_push(PlatEventQueue *q, const PlatEvent *ev)
{
    if (q->tail - q->head == PLAT_EVENT_QUEUE_SIZE) {
        if (q->dropped++ == 0) {
            core_log_warn("plat", "event queue full; dropping events");
        }
        return;
    }
    q->events[q->tail++ & QUEUE_MASK] = *ev;
}

bool plat_event_queue_pop(PlatEventQueue *q, PlatEvent *ev)
{
    while (q->head != q->tail) {
        *ev = q->events[q->head++ & QUEUE_MASK];
        if (ev->type != PLAT_EVENT_NONE) {   /* NONE marks forgotten events */
            return true;
        }
    }
    return false;
}

void plat_event_queue_forget_window(PlatEventQueue *q, const PlatWindow *window)
{
    uint32_t i;
    for (i = q->head; i != q->tail; i++) {
        PlatEvent *ev = &q->events[i & QUEUE_MASK];
        if (ev->window == window) {
            ev->type = PLAT_EVENT_NONE;
            ev->window = NULL;
        }
    }
}

bool plat_event_queue_empty(const PlatEventQueue *q)
{
    return q->head == q->tail;
}

int plat_click_register(PlatClickTracker *t, PlatWindow *window, PlatMouseButton button,
                        int x, int y, uint64_t time_ns)
{
    int dx = x - t->x, dy = y - t->y;
    bool continues = t->clicks > 0 && t->window == window && t->button == button &&
                     time_ns - t->time_ns <= CLICK_INTERVAL_NS &&
                     dx * dx + dy * dy <= CLICK_DISTANCE_PX * CLICK_DISTANCE_PX;

    t->clicks = continues ? t->clicks + 1 : 1;
    t->window = window;
    t->button = button;
    t->x = x;
    t->y = y;
    t->time_ns = time_ns;
    return t->clicks;
}
