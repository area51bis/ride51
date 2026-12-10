/*
 * ui/UIEvent.h - Events delivered to widgets (03 §8).
 *
 * Positions are in units, local to the receiving widget.
 */
#ifndef UI_EVENT_H
#define UI_EVENT_H

#include "plat/display.h"

struct UIKeyEvent {
    PlatScancode scancode;
    PlatKey      key;
    uint32_t     modifiers;   /* PlatModifier bits */
    bool         repeat;
};

enum UIMouseKind {
    UI_MOUSE_MOVE,
    UI_MOUSE_DOWN,
    UI_MOUSE_UP,
    UI_MOUSE_WHEEL,
    UI_MOUSE_ENTER,   /* the pointer entered the widget (hover starts) */
    UI_MOUSE_LEAVE    /* the pointer left the widget (hover ends) */
};

struct UIMouseEvent {
    UIMouseKind     kind;
    int             x, y;        /* local units */
    PlatMouseButton button;      /* DOWN / UP */
    int             clicks;      /* DOWN: 1, 2, 3… */
    float           wheelDx;    /* WHEEL: > 0 right */
    float           wheelDy;    /* > 0 away from the user */
    uint32_t        modifiers;
    /* The pointer in physical pixels of the window (finer than units,
     * for pictures, UIPictureView); 0 for ENTER and LEAVE. */
    int             pixelX, pixelY;
    /* MOVE: the pointer's movement in physical pixels since the last move
     * (the only meaningful part while the input is captured). */
    int             moveX, moveY;
};

#endif /* UI_EVENT_H */
