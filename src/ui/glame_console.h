/*
 * glame_console.h - the window for typing Scheme and reading messages
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_CONSOLE_H
#define _GLAME_CONSOLE_H

#include <adwaita.h>

/* While it exists, shown or not, it gets the output and the errors of Scheme
 * code, from all threads. Closing the window only hides it. There can only be
 * one. */
#define GLAME_TYPE_CONSOLE (glame_console_get_type())
G_DECLARE_FINAL_TYPE(GlameConsole, glame_console,
		     GLAME, CONSOLE, AdwWindow)

GlameConsole *glame_console_new(void);

/* Runs Scheme code. Returns FALSE if there was an error, which the console
 * shows. Blocks the main loop meanwhile. */
gboolean glame_console_run(char *code);

/* Asyncs of the main thread are signal handlers of Scheme code and finalizers
 * of SMOBs. Guile may run them in any call, where an error would end GLAME
 * without saving the project. After this they only run during a command of the
 * console and in glame_console_run_asyncs(), which show their errors. Call it
 * once, before the main loop and outside of any dynwind context. */
void glame_console_block_asyncs(void);
void glame_console_run_asyncs(void);

#endif
