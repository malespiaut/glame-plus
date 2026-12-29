/*
 * glame_application.c
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <locale.h>
#include "glame_application.h"
#include "glame_window.h"
#include "glmid.h"

struct _GlameApplication {
	AdwApplication parent_instance;
};

G_DEFINE_FINAL_TYPE(GlameApplication, glame_application, ADW_TYPE_APPLICATION)

/* Also runs when a second GLAME starts: show the window that is there. */
static void glame_application_activate(GApplication *app)
{
	GtkWindow *window;

	window = gtk_application_get_active_window(GTK_APPLICATION(app));
	if (!window) {
		window = GTK_WINDOW(glame_window_new(GLAME_APPLICATION(app)));
	}
	gtk_window_present(window);
}

static void glame_application_class_init(GlameApplicationClass *class)
{
	G_APPLICATION_CLASS(class)->activate = glame_application_activate;
}

static void glame_application_init(GlameApplication *self)
{
}

GlameApplication *glame_application_new(void)
{
	return g_object_new(GLAME_TYPE_APPLICATION,
			    "application-id", GLAME_APPLICATION_ID, NULL);
}

int glame_ui_init(void (*main_func)(void), int argc, char **argv)
{
	/* gtk_init() would set LC_NUMERIC to the user's locale. Networks and
	 * ~/.glamerc need the "C" that glame_init() sets. */
	gtk_disable_setlocale();
	setlocale(LC_ALL, "");

	return glame_init(main_func, argc, argv);
}
