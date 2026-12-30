/*
 * glame_help.c - opens the manual
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <glib/gi18n.h>
#include "glame_help.h"

/* Names the page like makeinfo, see "HTML Xref Node Name Expansion" in the
 * manual of Texinfo. */
static GFile *get_page(const char *node)
{
	const char *directory = g_getenv("GLAME_HELP_PATH");
	GString *name = g_string_new(NULL);
	GFile *page;

	for (; *node; node++) {
		if (g_ascii_isalnum(*node)) {
			g_string_append_c(name, *node);
		} else if (*node == ' ') {
			g_string_append_c(name, '-');
		} else {
			g_string_append_printf(name, "_%04x", (guchar)*node);
		}
	}
	g_string_append(name, ".html");
	page = g_file_new_build_filename(directory ? directory : PKGHELPDIR,
					 name->str, NULL);
	g_string_free(name, TRUE);

	return page;
}

static void help_opened(GObject *launcher, GAsyncResult *result, gpointer data)
{
	GtkWidget *widget = data;
	GError *error = NULL;
	AdwDialog *dialog;

	if (!gtk_file_launcher_launch_finish(GTK_FILE_LAUNCHER(launcher),
					     result, &error)) {
		/* The window can be closed by now. */
		if (gtk_widget_get_root(widget)) {
			dialog = adw_alert_dialog_new(
				_("Cannot Open the Manual"), error->message);
			adw_alert_dialog_add_response(ADW_ALERT_DIALOG(dialog),
						      "close", _("_Close"));
			adw_dialog_present(dialog, widget);
		}
		g_error_free(error);
	}
	g_object_unref(widget);
}

void glame_help_open(GtkWidget *widget, const char *node)
{
	GFile *page = get_page(node);
	GtkFileLauncher *launcher = gtk_file_launcher_new(page);

	gtk_file_launcher_launch(launcher,
				 GTK_WINDOW(gtk_widget_get_root(widget)), NULL,
				 help_opened, g_object_ref(widget));
	g_object_unref(launcher);
	g_object_unref(page);
}

static void help_action(GtkWidget *widget, const char *name, GVariant *node)
{
	glame_help_open(widget, g_variant_get_string(node, NULL));
}

void glame_help_install(GtkWidgetClass *widget_class)
{
	gtk_widget_class_install_action(widget_class, "help.open", "s",
					help_action);
}

void glame_help_bind(GtkWidgetClass *widget_class, const char *node)
{
	glame_help_install(widget_class);
	gtk_widget_class_add_binding_action(widget_class, GDK_KEY_F1, 0,
					    "help.open", "s", node);
}
