/*
 * glame_window.c
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "glame_window.h"
#include "glame_export.h"
#include "glame_preferences.h"
#include "glame_swapfile_page.h"
#include "glame_tree.h"

struct _GlameWindow {
	AdwApplicationWindow parent_instance;

	GtkStack *stack;
	GlameSwapfilePage *swapfile_page;
	GlameTree *tree;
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
		glame_tree_set_root(self->tree, gpsm_root());
		gtk_stack_set_visible_child(self->stack,
					    GTK_WIDGET(self->tree));
		gtk_widget_action_set_enabled(GTK_WIDGET(self),
					      "win.preferences", TRUE);
		gtk_widget_action_set_enabled(GTK_WIDGET(self),
					      "win.console", TRUE);
		gtk_widget_action_set_enabled(GTK_WIDGET(self),
					      "win.rename", TRUE);
		gtk_widget_action_set_enabled(GTK_WIDGET(self),
					      "win.export", TRUE);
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

static void preferences_action(GtkWidget *widget, const char *name,
			       GVariant *parameter)
{
	AdwApplicationWindow *window = ADW_APPLICATION_WINDOW(widget);

	/* The keyboard shortcut also works while a dialog is open. */
	if (adw_application_window_get_visible_dialog(window)) {
		return;
	}
	adw_dialog_present(ADW_DIALOG(glame_preferences_new()), widget);
}

static void console_action(GtkWidget *widget, const char *name,
			   GVariant *parameter)
{
	GtkApplication *app = gtk_window_get_application(GTK_WINDOW(widget));

	glame_app_show_console(GLAME_APPLICATION(app));
}

static void rename_action(GtkWidget *widget, const char *name,
			  GVariant *parameter)
{
	/* The keyboard shortcut also works while a dialog is open. */
	if (adw_application_window_get_visible_dialog(
		    ADW_APPLICATION_WINDOW(widget))) {
		return;
	}
	glame_tree_rename(GLAME_WINDOW(widget)->tree);
}

static void export_action(GtkWidget *widget, const char *name,
			  GVariant *parameter)
{
	GlameItem *item;

	/* The keyboard shortcut also works while a dialog is open. */
	if (adw_application_window_get_visible_dialog(
		    ADW_APPLICATION_WINDOW(widget))) {
		return;
	}
	item = glame_tree_get_selected(GLAME_WINDOW(widget)->tree);
	if (!item) {
		gtk_widget_error_bell(widget);
		return;
	}
	adw_dialog_present(ADW_DIALOG(glame_export_new(item, 0, 0)), widget);
	g_object_unref(item);
}

static void glame_window_class_init(GlameWindowClass *class)
{
	GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(class);

	GTK_WINDOW_CLASS(class)->close_request = glame_window_close_request;

	g_type_ensure(GLAME_TYPE_SWAPFILE_PAGE);
	g_type_ensure(GLAME_TYPE_TREE);
	gtk_widget_class_set_template_from_resource(widget_class,
		"/io/github/malespiaut/Glame/glame_window.ui");
	gtk_widget_class_bind_template_child(widget_class, GlameWindow, stack);
	gtk_widget_class_bind_template_child(widget_class, GlameWindow,
					     swapfile_page);
	gtk_widget_class_bind_template_child(widget_class, GlameWindow, tree);
	gtk_widget_class_bind_template_callback(widget_class,
						swapfile_state_changed);
	gtk_widget_class_install_action(widget_class, "win.preferences", NULL,
					preferences_action);
	gtk_widget_class_install_action(widget_class, "win.console", NULL,
					console_action);
	gtk_widget_class_install_action(widget_class, "win.rename", NULL,
					rename_action);
	gtk_widget_class_install_action(widget_class, "win.export", NULL,
					export_action);
}

static void glame_window_init(GlameWindow *self)
{
	gtk_widget_init_template(GTK_WIDGET(self));

	/* Applying preferences and Scheme code would disturb the thread that
	 * opens the swapfile. */
	gtk_widget_action_set_enabled(GTK_WIDGET(self), "win.preferences",
				      FALSE);
	gtk_widget_action_set_enabled(GTK_WIDGET(self), "win.console", FALSE);
	gtk_widget_action_set_enabled(GTK_WIDGET(self), "win.rename", FALSE);
	gtk_widget_action_set_enabled(GTK_WIDGET(self), "win.export", FALSE);
}

GlameWindow *glame_window_new(GlameApplication *app)
{
	return g_object_new(GLAME_TYPE_WINDOW, "application", app, NULL);
}
