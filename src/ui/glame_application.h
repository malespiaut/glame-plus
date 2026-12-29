/*
 * glame_application.h
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_APPLICATION_H
#define _GLAME_APPLICATION_H

#include <adwaita.h>

#define GLAME_APPLICATION_ID "io.github.malespiaut.Glame"

#define GLAME_TYPE_APPLICATION (glame_application_get_type())
G_DECLARE_FINAL_TYPE(GlameApplication, glame_application,
		     GLAME, APPLICATION, AdwApplication)

GlameApplication *glame_application_new(void);

void glame_app_show_console(GlameApplication *self);

/* Sets the locale, then calls glame_init(), which runs main_func once Guile
 * and the engine are ready. Like glame_init(), does not return. */
int glame_ui_init(void (*main_func)(void), int argc, char **argv);

#endif
