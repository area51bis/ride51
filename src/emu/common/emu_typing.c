/*
 * emu/common/emu_typing.c - Typing (see emu_typing.h).
 */
#include "emu/common/emu_typing.h"

#include "core/alloc.h"
#include "core/str.h"

static void no_keys(EmuTyping *t)
{
    unsigned i;
    for (i = 0; i < EMU_TYPING_KEYS; i++) {
        t->keys[i] = EMU_TYPING_NO_KEY;
    }
}

static void release(EmuTyping *t)
{
    unsigned i;
    for (i = 0; i < EMU_TYPING_KEYS; i++) {
        if (t->keys[i] != EMU_TYPING_NO_KEY) {
            t->press(t->machine, t->keys[i], false);
            t->keys[i] = EMU_TYPING_NO_KEY;
        }
    }
}

static void stop(EmuTyping *t)
{
    release(t);
    emu_sched_cancel(t->sched, t->event);
    core_free(t->text);
    t->text = NULL;
}

/* Whether the next character that has keys presses one of those held now. */
static bool repeats(const EmuTyping *t)
{
    const char *text = t->text;
    size_t next = t->next;
    int keys[EMU_TYPING_KEYS];
    unsigned i, j;
    while (text[next] != '\0' && !t->keys_of(t->machine, text[next], keys)) {
        next++;
    }
    for (i = 0; text[next] != '\0' && i < EMU_TYPING_KEYS; i++) {
        for (j = 0; j < EMU_TYPING_KEYS; j++) {
            if (keys[i] != EMU_TYPING_NO_KEY && keys[i] == t->keys[j]) {
                return true;
            }
        }
    }
    return false;
}

/* Presses the next character's keys, or releases them. */
static void step(void *user, EmuTime when)
{
    EmuTyping *t = (EmuTyping *)user;
    const char *text = t->text;
    unsigned i;
    if (t->keys[0] != EMU_TYPING_NO_KEY) {
        EmuTime up = t->text[t->next - 1] == '\r' ? t->times.enter
                     : repeats(t)                    ? t->times.repeat
                                                     : t->times.release;
        release(t);
        emu_sched_at(t->sched, t->event, when + up);
        return;
    }
    while (text[t->next] != '\0' && !t->keys_of(t->machine, text[t->next], t->keys)) {
        t->next++;
    }
    if (text[t->next] == '\0') {
        EmuTypedFn done = t->done;
        no_keys(t);
        stop(t);
        if (done != NULL) {
            done(t->user);
        }
        return;
    }
    t->next++;
    for (i = 0; i < EMU_TYPING_KEYS; i++) {
        if (t->keys[i] != EMU_TYPING_NO_KEY) {
            t->press(t->machine, t->keys[i], true);
        }
    }
    emu_sched_at(t->sched, t->event, when + t->times.hold);
}

void emu_typing_init(EmuTyping *t, EmuSched *sched, const EmuTypingTimes *times,
                     EmuKeysOfFn keys_of, EmuPressFn press, void *machine)
{
    t->sched = sched;
    t->event = emu_sched_add(sched, "typing", step, t);
    t->times = *times;
    t->keys_of = keys_of;
    t->press = press;
    t->machine = machine;
    t->text = NULL;
    t->next = 0;
    no_keys(t);
    t->done = NULL;
    t->user = NULL;
}

void emu_typing_fini(EmuTyping *t)
{
    stop(t);
}

void emu_typing_start(EmuTyping *t, const char *text, EmuTime start, EmuTypedFn done,
                      void *user)
{
    EmuTime now = emu_sched_now(t->sched);
    stop(t);
    t->text = core_str_dup(text);
    t->next = 0;
    t->done = done;
    t->user = user;
    emu_sched_at(t->sched, t->event, start > now ? start : now);
}
