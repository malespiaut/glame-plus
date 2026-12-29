/*
 * glame_window.h
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_WINDOW_H
#define _GLAME_WINDOW_H

#include "glame_application.h"

#define GLAME_TYPE_WINDOW (glame_window_get_type())
G_DECLARE_FINAL_TYPE(GlameWindow, glame_window,
		     GLAME, WINDOW, AdwApplicationWindow)

GlameWindow *glame_window_new(GlameApplication *app);

/* Closes the window and its dialogs without asking. While the swapfile opens,
 * it only hides the window, which closes when that is done. */
void glame_window_force_close(GlameWindow *self);

#endif
