#include "app/loop.h"

#include "core/alloc.h"
#include "core/array.h"
#include "core/assert.h"
#include "core/atomic.h"
#include "plat/thread.h"
#include "plat/time.h"

typedef struct LoopTimer {
    AppTimerId id;
    uint64_t   deadline_ns;
    uint64_t   interval_ns;
    bool       repeat;
    AppTimerFn fn;
    void      *user;
} LoopTimer;

typedef struct LoopSignal {
    AppSignalId id;
    AppTimerFn  fn;
    void       *user;
    bool        raised;
} LoopSignal;

typedef struct LoopTask {
    AppTaskFn fn;
    void     *data;
} LoopTask;

struct AppLoop {
    CoreAtomicI32 quit;
    AppTimerId    next_timer_id;
    CoreArray     timers;          /* LoopTimer; few entries, scanned linearly */

    /* Tasks posted from any thread. Each batch is taken out under the lock
     * and run without it, so a task may post further tasks or run a nested
     * loop (which takes its own batch). */
    PlatMutex *task_lock;
    PlatCond  *task_cond;       /* headless waiting (no display open) */
    CoreArray  tasks;           /* LoopTask, guarded by task_lock */
    CoreArray  spare_tasks;     /* LoopTask, empty; a drained buffer kept for reuse */
    bool       wake_pending;    /* guarded by task_lock (headless mode) */
    CoreArray  signals;         /* LoopSignal, guarded by task_lock */
    AppSignalId next_signal_id;

    /* The app_loop_run in progress, used by nested runs. */
    bool       running;
    AppEventFn on_event;
    AppFrameFn on_frame;
    void      *user;
};

AppLoop *app_loop_create(void)
{
    AppLoop *loop = CORE_NEW(AppLoop);
    loop->next_timer_id = 1;
    core_array_init(&loop->timers, sizeof(LoopTimer));
    loop->task_lock = plat_mutex_create();
    loop->task_cond = plat_cond_create();
    core_array_init(&loop->tasks, sizeof(LoopTask));
    core_array_init(&loop->spare_tasks, sizeof(LoopTask));
    core_array_init(&loop->signals, sizeof(LoopSignal));
    loop->next_signal_id = 1;
    return loop;
}

void app_loop_destroy(AppLoop *loop)
{
    if (!loop) {
        return;
    }
    core_array_fini(&loop->timers);
    core_array_fini(&loop->tasks);
    core_array_fini(&loop->spare_tasks);
    core_array_fini(&loop->signals);
    plat_cond_destroy(loop->task_cond);
    plat_mutex_destroy(loop->task_lock);
    core_free(loop);
}

/* Wakes the loop's wait, whichever mechanism it uses. */
static void wake(AppLoop *loop)
{
    if (plat_display_is_open()) {
        plat_display_wake();
    } else {
        plat_mutex_lock(loop->task_lock);
        loop->wake_pending = true;
        plat_cond_signal(loop->task_cond);
        plat_mutex_unlock(loop->task_lock);
    }
}

void app_loop_quit(AppLoop *loop)
{
    core_atomic_store_i32(&loop->quit, 1);
    wake(loop);
}

void app_loop_post(AppLoop *loop, AppTaskFn fn, void *data)
{
    LoopTask task;
    task.fn = fn;
    task.data = data;
    plat_mutex_lock(loop->task_lock);
    core_array_append(&loop->tasks, &task);
    plat_mutex_unlock(loop->task_lock);
    wake(loop);
}

AppSignalId app_loop_add_signal(AppLoop *loop, AppTimerFn fn, void *user)
{
    LoopSignal s;
    plat_mutex_lock(loop->task_lock);
    s.id = loop->next_signal_id++;
    if (loop->next_signal_id == 0) {
        loop->next_signal_id = 1;
    }
    s.fn = fn;
    s.user = user;
    s.raised = false;
    core_array_append(&loop->signals, &s);
    plat_mutex_unlock(loop->task_lock);
    return s.id;
}

static LoopSignal *find_signal(AppLoop *loop, AppSignalId id, size_t *index)
{
    size_t i;
    for (i = 0; i < loop->signals.count; i++) {
        LoopSignal *s = CORE_ARRAY_AT(&loop->signals, LoopSignal, i);
        if (s->id == id) {
            *index = i;
            return s;
        }
    }
    return NULL;
}

void app_loop_remove_signal(AppLoop *loop, AppSignalId id)
{
    size_t i;
    plat_mutex_lock(loop->task_lock);
    if (find_signal(loop, id, &i) != NULL) {
        core_array_remove_swap(&loop->signals, i);
    }
    plat_mutex_unlock(loop->task_lock);
}

void app_loop_raise(AppLoop *loop, AppSignalId id)
{
    size_t i;
    LoopSignal *s;
    plat_mutex_lock(loop->task_lock);
    s = find_signal(loop, id, &i);
    if (s != NULL) {
        s->raised = true;
    }
    plat_mutex_unlock(loop->task_lock);
    if (s != NULL) {
        wake(loop);
    }
}

/* Runs the signals raised, each once; a callback may add or remove signals. */
static void run_raised_signals(AppLoop *loop)
{
    for (;;) {
        LoopSignal run;
        size_t i;
        bool found = false;
        plat_mutex_lock(loop->task_lock);
        for (i = 0; i < loop->signals.count && !found; i++) {
            LoopSignal *s = CORE_ARRAY_AT(&loop->signals, LoopSignal, i);
            if (s->raised) {
                s->raised = false;
                run = *s;
                found = true;
            }
        }
        plat_mutex_unlock(loop->task_lock);
        if (!found) {
            return;
        }
        run.fn(run.user);
    }
}

AppTimerId app_loop_add_timer(AppLoop *loop, uint64_t delay_ns, bool repeat, AppTimerFn fn,
                              void *user)
{
    LoopTimer timer;

    CORE_ASSERT(!repeat || delay_ns > 0);   /* a zero-interval repeat would spin */
    timer.id = loop->next_timer_id++;
    if (loop->next_timer_id == 0) {
        loop->next_timer_id = 1;          /* skip 0 after wrap-around */
    }
    timer.deadline_ns = plat_time_ns() + delay_ns;
    timer.interval_ns = delay_ns;
    timer.repeat = repeat;
    timer.fn = fn;
    timer.user = user;
    core_array_append(&loop->timers, &timer);
    return timer.id;
}

void app_loop_cancel_timer(AppLoop *loop, AppTimerId id)
{
    size_t i;
    for (i = 0; i < loop->timers.count; i++) {
        if (CORE_ARRAY_AT(&loop->timers, LoopTimer, i)->id == id) {
            core_array_remove_swap(&loop->timers, i);
            return;
        }
    }
}

static uint64_t next_deadline(const AppLoop *loop)
{
    uint64_t next = UINT64_MAX;
    size_t i;
    for (i = 0; i < loop->timers.count; i++) {
        next = CORE_MIN(next, CORE_ARRAY_AT(&loop->timers, LoopTimer, i)->deadline_ns);
    }
    return next;
}

static void wait_for_work(AppLoop *loop)
{
    uint64_t deadline = next_deadline(loop);
    uint64_t now = plat_time_ns();
    uint64_t timeout = deadline == UINT64_MAX ? UINT64_MAX : (deadline > now ? deadline - now : 0);

    if (plat_display_is_open()) {
        plat_display_wait(timeout);
        return;
    }
    plat_mutex_lock(loop->task_lock);
    if (!loop->wake_pending && loop->tasks.count == 0 && timeout > 0) {
        if (timeout == UINT64_MAX) {
            plat_cond_wait(loop->task_cond, loop->task_lock);
        } else {
            plat_cond_wait_timeout(loop->task_cond, loop->task_lock, timeout);
        }
    }
    loop->wake_pending = false;
    plat_mutex_unlock(loop->task_lock);
}

static void run_posted_tasks(AppLoop *loop)
{
    CoreArray batch;
    size_t i;

    plat_mutex_lock(loop->task_lock);
    batch = loop->tasks;
    loop->tasks = loop->spare_tasks;   /* reuse a drained buffer */
    core_array_init(&loop->spare_tasks, sizeof(LoopTask));
    plat_mutex_unlock(loop->task_lock);

    /* A task may run a nested loop, which runs later batches meanwhile. */
    for (i = 0; i < batch.count; i++) {
        LoopTask *task = CORE_ARRAY_AT(&batch, LoopTask, i);
        task->fn(task->data);
    }
    core_array_clear(&batch);
    if (loop->spare_tasks.capacity == 0) {
        loop->spare_tasks = batch;
    } else {
        core_array_fini(&batch);
    }
}

/* Runs the timers due at entry. A callback may add or cancel timers, so the
 * scan restarts after every callback. `now` is fixed at entry: a repeating
 * timer whose callback outlasts its interval runs once per iteration
 * instead of looping forever. */
static void run_due_timers(AppLoop *loop)
{
    const uint64_t now = plat_time_ns();
    size_t i = 0;

    while (i < loop->timers.count) {
        LoopTimer timer = *CORE_ARRAY_AT(&loop->timers, LoopTimer, i);
        if (timer.deadline_ns > now) {
            i++;
            continue;
        }
        if (timer.repeat) {
            /* Skip missed periods instead of firing them all in a burst. */
            uint64_t next = timer.deadline_ns + timer.interval_ns;
            if (next <= now) {
                next = now + timer.interval_ns;
            }
            CORE_ARRAY_AT(&loop->timers, LoopTimer, i)->deadline_ns = next;
        } else {
            core_array_remove_swap(&loop->timers, i);
        }
        timer.fn(timer.user);
        i = 0;   /* the array may have changed: rescan (timers are few) */
        if (core_atomic_load_i32(&loop->quit)) {
            return;
        }
    }
}

static bool quitting(const AppLoop *loop)
{
    return core_atomic_load_i32(&loop->quit) != 0;
}

/* One iteration: wait, events, tasks, timers, frame. */
static void run_iteration(AppLoop *loop)
{
    PlatEvent ev;

    wait_for_work(loop);
    if (plat_display_is_open()) {
        while (plat_display_poll(&ev)) {
            if (loop->on_event && ev.type != PLAT_EVENT_WAKE) {
                loop->on_event(&ev, loop->user);
            }
        }
    }
    run_posted_tasks(loop);
    run_raised_signals(loop);
    run_due_timers(loop);
    if (loop->on_frame && !quitting(loop)) {
        loop->on_frame(loop->user);
    }
}

void app_loop_run(AppLoop *loop, AppEventFn on_event, AppFrameFn on_frame, void *user)
{
    CORE_VERIFY(!loop->running);
    core_atomic_store_i32(&loop->quit, 0);
    loop->running = true;
    loop->on_event = on_event;
    loop->on_frame = on_frame;
    loop->user = user;
    while (!quitting(loop)) {
        run_iteration(loop);
    }
    loop->running = false;
    loop->on_event = NULL;
    loop->on_frame = NULL;
    loop->user = NULL;
}

bool app_loop_run_nested(AppLoop *loop, const bool *done)
{
    /* The callback that started this run has not returned, so the outer
     * iteration has not drawn what it changed (e.g. the dialog just shown):
     * draw it now instead of after the next event. */
    if (loop->on_frame && !*done && !quitting(loop)) {
        loop->on_frame(loop->user);
    }
    while (!*done && !quitting(loop)) {
        run_iteration(loop);
    }
    return !quitting(loop);
}
