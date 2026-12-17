/*
 * plat/mac/mac_gl.h - A view drawn by OpenGL (D-135): the context and its presenter
 * (plat/common/gl_present.h). OpenGL 2.1, the legacy profile macOS still has, so the
 * presenter and the shaders are the other systems'.
 *
 * Global state: whether OpenGL can be had, asked once (documented exception).
 * Thread-safety: the UI thread only.
 */
#ifndef PLAT_MAC_MAC_GL_H
#define PLAT_MAC_MAC_GL_H

#import <Cocoa/Cocoa.h>

#include "plat/common/gl_present.h"

typedef struct MacGl MacGl;

/* A context that draws into `view` (in a window or about to be); NULL if the system has no
 * OpenGL to give it, the view then left as it was. */
MacGl *mac_gl_create(NSView *view);
void   mac_gl_destroy(MacGl *gl);
/* Its context made current (drawing into the view); the presenter, to call. */
GlPresent *mac_gl_current(MacGl *gl);
/* The view's size or its pixels' scale changed. */
void mac_gl_resized(MacGl *gl);
/* What was drawn, shown. */
void mac_gl_swap(MacGl *gl);

#endif /* PLAT_MAC_MAC_GL_H */
