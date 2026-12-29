/*
 * glame_window.c
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "glame_window.h"
#include "glame_swapfile_page.h"

struct _GlameWindow {
	AdwApplicationWindow parent_instance;

	GtkStack *stack;
	GlameSwapfilePage *swapfile_page;
	GtkWidget *project;	/* empty until there is a project tree */
};

G_DEFINE_FINAL_TYPE(GlameWindow, glame_window, ADW_TYPE_APPLICATION_WINDOW)

static gboolean is_opening(GlameWindow *self)
{
	return glame_swapfile_page_state(self->swapfile_page)
		== GLAME_SWAPFILE_OPENING;
}

static void swapfile_state_changed(GlameWindow *self)
{
	if (is_opening(self)) {
		return;
	}
	/* The user closed it meanwhile, see below. */
	if (!gtk_widget_get_visible(GTK_WIDGET(self))) {
		gtk_window_destroy(GTK_WINDOW(self));
		return;
	}
	if (glame_swapfile_page_state(self->swapfile_page)
	    == GLAME_SWAPFILE_OPEN) {
		gtk_stack_set_visible_child(self->stack, self->project);
	}
}

/* The job that opens the swapfile keeps the application running. So only hide
 * the window until it is done. If GLAME is started again before, it shows this
 * window. A new one would open the swapfile twice. */
static gboolean glame_window_close_request(GtkWindow *window)
{
	if (is_opening(GLAME_WINDOW(window))) {
		gtk_widget_set_visible(GTK_WIDGET(window), FALSE);
		return GDK_EVENT_STOP;
	}

	return GTK_WINDOW_CLASS(glame_window_parent_class)
		->close_request(window);
}

static void glame_window_class_init(GlameWindowClass *class)
{
	GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(class);

	GTK_WINDOW_CLASS(class)->close_request = glame_window_close_request;

	g_type_ensure(GLAME_TYPE_SWAPFILE_PAGE);
	gtk_widget_class_set_template_from_resource(widget_class,
		"/io/github/malespiaut/Glame/glame_window.ui");
	gtk_widget_class_bind_template_child(widget_class, GlameWindow, stack);
	gtk_widget_class_bind_template_child(widget_class, GlameWindow,
					     swapfile_page);
	gtk_widget_class_bind_template_child(widget_class, GlameWindow,
					     project);
	gtk_widget_class_bind_template_callback(widget_class,
						swapfile_state_changed);
}

static void glame_window_init(GlameWindow *self)
{
	gtk_widget_init_template(GTK_WIDGET(self));
}

GlameWindow *glame_window_new(GlameApplication *app)
{
	return g_object_new(GLAME_TYPE_WINDOW, "application", app, NULL);
}
