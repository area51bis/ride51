/*
 * app/loop.h - Main loop of an interactive executable (02 §7).
 *
 * One loop runs on the UI thread. Each iteration:
 *   1. waits for a platform event, a posted task, or the next timer;
 *   2. dispatches platform events to `on_event`;
 *   3. runs the tasks posted from other threads (in posting order), then the
 *      signals raised (each once, however many times it was raised);
 *   4. runs the timers that are due;
 *   5. calls `on_frame` once (the place to render what changed).
 * When no display is open (headless runs and tests), the loop still runs
 * timers and posted tasks.
 *
 * Nested runs (modal dialogs): app_loop_run_nested runs further iterations
 * from inside a callback, with the callbacks of the run in progress, until a
 * flag says it is done. Timers and posted tasks keep running in a nested
 * run, so a callback may be called again while an earlier call of it is
 * still on the stack, and tasks posted during a nested run may run before
 * the rest of the batch that started it.
 *
 * Ownership: the loop does not own the `user`/`data` pointers it carries.
 * Thread-safety: app_loop_post and app_loop_quit may be called from any
 * thread. Everything else, and every callback, runs on the loop's thread.
 */
#ifndef APP_LOOP_H
#define APP_LOOP_H

#include "plat/display.h"

CORE_EXTERN_C_BEGIN

typedef struct AppLoop AppLoop;

typedef void (*AppEventFn)(const PlatEvent *event, void *user);
typedef void (*AppFrameFn)(void *user);
typedef void (*AppTimerFn)(void *user);
typedef void (*AppTaskFn)(void *data);

typedef uint32_t AppTimerId;   /* 0 is never a valid id */

AppLoop *app_loop_create(void);
void     app_loop_destroy(AppLoop *loop);   /* pending tasks are discarded, not run */

/* Runs until app_loop_quit. Either callback may be NULL. Not reentrant: use
 * app_loop_run_nested from inside a callback. */
void app_loop_run(AppLoop *loop, AppEventFn on_event, AppFrameFn on_frame, void *user);
/* Asks every run, nested ones included, to return: the application quits. */
void app_loop_quit(AppLoop *loop);

/* Runs iterations on the loop's thread until `*done` is true (checked after
 * each iteration, and once before the first) or app_loop_quit is called.
 * Uses the callbacks of the app_loop_run in progress, and calls `on_frame`
 * first, before waiting, so what the caller just changed is shown at once;
 * outside a run (tests, headless tools) only timers and posted tasks run.
 * Returns false when it returned because the application is quitting (then
 * it returns at once). */
bool app_loop_run_nested(AppLoop *loop, const bool *done);

/* Calls fn(user) after `delay_ns`, then every `delay_ns` if `repeat`. */
AppTimerId app_loop_add_timer(AppLoop *loop, uint64_t delay_ns, bool repeat, AppTimerFn fn,
                              void *user);
/* Cancels a timer. Safe to call with an expired or already cancelled id, and
 * from inside the timer's own callback. */
void       app_loop_cancel_timer(AppLoop *loop, AppTimerId id);

/* Queues fn(data) to run on the loop's thread and wakes the loop. */
void app_loop_post(AppLoop *loop, AppTaskFn fn, void *data);

/* A signal: fn(user) runs on the loop's thread after another thread raises it, once for
 * every raise before it runs. Unlike a posted task nothing waits after it is removed: a
 * raise of a removed signal is ignored, so `user` may go away with it. */
typedef uint32_t AppSignalId;   /* 0 is never a valid id */
AppSignalId app_loop_add_signal(AppLoop *loop, AppTimerFn fn, void *user);
void        app_loop_remove_signal(AppLoop *loop, AppSignalId id);
/* Any thread. */
void        app_loop_raise(AppLoop *loop, AppSignalId id);

CORE_EXTERN_C_END

#endif /* APP_LOOP_H */
