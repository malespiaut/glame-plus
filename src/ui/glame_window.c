/*
 * glame_window.c
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "glame_window.h"

struct _GlameWindow {
	AdwApplicationWindow parent_instance;
};

G_DEFINE_FINAL_TYPE(GlameWindow, glame_window, ADW_TYPE_APPLICATION_WINDOW)

static void glame_window_class_init(GlameWindowClass *class)
{
	gtk_widget_class_set_template_from_resource(GTK_WIDGET_CLASS(class),
		"/io/github/malespiaut/Glame/glame_window.ui");
}

static void glame_window_init(GlameWindow *self)
{
	gtk_widget_init_template(GTK_WIDGET(self));
}

GlameWindow *glame_window_new(GlameApplication *app)
{
	return g_object_new(GLAME_TYPE_WINDOW, "application", app, NULL);
}
