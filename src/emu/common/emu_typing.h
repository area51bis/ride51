/*
 * emu/common/emu_typing.h - Text typed into a machine as a person would
 * (--input, a front end's boot command, tests).
 *
 * Each character's keys (up to EMU_TYPING_KEYS: a key and its shifts) are held for
 * `hold` of master time, then released for `release` (`repeat` before a
 * character that presses one of them again): the least a ROM's keyboard
 * scan takes as one keystroke, and `enter` after a line's end (the ROM
 * deals with the line before it reads keys again); a character no key
 * gives is skipped. It
 * runs in the machine's time, whoever runs the machine (a window,
 * headless, a debugger): an event of its scheduler.
 *
 * The machine says which keys give a character and presses them; keys are
 * its own numbers (EMU_TYPING_NO_KEY: none).
 *
 * Ownership: the text is copied. Thread-safety: none; on the machine's
 * thread.
 */
#ifndef EMU_COMMON_EMU_TYPING_H
#define EMU_COMMON_EMU_TYPING_H

#include "emu/common/emu_sched.h"

CORE_EXTERN_C_BEGIN

#define EMU_TYPING_NO_KEY (-1)
#define EMU_TYPING_KEYS   3

/* The keys `machine` gives `c` with (those not needed EMU_TYPING_NO_KEY); false if none. */
typedef bool (*EmuKeysOfFn)(void *machine, char c, int keys[EMU_TYPING_KEYS]);
/* A key pressed or released. */
typedef void (*EmuPressFn)(void *machine, int key, bool down);
/* Typing has ended. */
typedef void (*EmuTypedFn)(void *user);

/* How long a character's keys are down, and up after them (EmuTyping). */
typedef struct EmuTypingTimes {
    EmuTime hold;
    EmuTime release;
    EmuTime repeat;            /* up, when the next character presses one of the same keys */
    EmuTime enter;             /* up, after '\r' */
} EmuTypingTimes;

typedef struct EmuTyping {
    EmuSched   *sched;
    unsigned    event;
    EmuTypingTimes times;
    EmuKeysOfFn keys_of;
    EmuPressFn  press;
    void       *machine;
    char       *text;              /* NULL: nothing to type */
    size_t      next;
    int         keys[EMU_TYPING_KEYS];   /* held now */
    EmuTypedFn  done;
    void       *user;
} EmuTyping;

void emu_typing_init(EmuTyping *typing, EmuSched *sched, const EmuTypingTimes *times,
                     EmuKeysOfFn keys_of, EmuPressFn press, void *machine);
/* Stops (its keys released) and frees the text. */
void emu_typing_fini(EmuTyping *typing);

/* Types `text` from master time `start` (not before now), replacing what
 * was being typed; `done` (may be NULL) after the last key is released. */
void emu_typing_start(EmuTyping *typing, const char *text, EmuTime start, EmuTypedFn done,
                      void *user);

CORE_INLINE bool emu_typing_active(const EmuTyping *typing)
{
    return typing->text != NULL;
}

CORE_EXTERN_C_END

#endif /* EMU_COMMON_EMU_TYPING_H */
