/*
 * plat/common/event_queue.h - Backend-independent helpers shared by display
 * backends: the pending-event ring and multi-click detection.
 *
 * Internal to src/plat. Used only on the UI thread.
 */
#ifndef PLAT_COMMON_EVENT_QUEUE_H
#define PLAT_COMMON_EVENT_QUEUE_H

#include "plat/display.h"

/* Power of two. One OS event expands to a few PlatEvents at most, and the
 * queue is drained every loop iteration, so this is generous. */
#define PLAT_EVENT_QUEUE_SIZE 512

typedef struct PlatEventQueue {
    PlatEvent events[PLAT_EVENT_QUEUE_SIZE];
    uint32_t  head;     /* next to read */
    uint32_t  tail;     /* next to write */
    uint32_t  dropped;  /* events lost because the queue was full */
} PlatEventQueue;

void plat_event_queue_push(PlatEventQueue *q, const PlatEvent *ev);
bool plat_event_queue_pop(PlatEventQueue *q, PlatEvent *ev);
bool plat_event_queue_empty(const PlatEventQueue *q);

/* Discards queued events of a window that is being destroyed, so no event
 * with a dangling window pointer is ever delivered. */
void plat_event_queue_forget_window(PlatEventQueue *q, const PlatWindow *window);

/*
 * Multi-click detection: a press of the same button, close in time and
 * position to the previous one, increments the click count (double, triple
 * click…).
 */
typedef struct PlatClickTracker {
    PlatWindow     *window;
    PlatMouseButton button;
    int             x, y;
    uint64_t        time_ns;
    int             clicks;
} PlatClickTracker;

int plat_click_register(PlatClickTracker *t, PlatWindow *window, PlatMouseButton button,
                        int x, int y, uint64_t time_ns);

#endif /* PLAT_COMMON_EVENT_QUEUE_H */
