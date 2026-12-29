/*
 * glame_help.c - opens the manual
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <glib/gi18n.h>
#include "glame_help.h"

typedef struct {
	GtkWidget *widget;
	void (*failed)(GtkWidget *widget, const char *error);
} request_t;

static void help_opened(GObject *launcher, GAsyncResult *result, gpointer data)
{
	request_t *request = data;
	GError *error = NULL;
	char *text;

	if (!gtk_uri_launcher_launch_finish(GTK_URI_LAUNCHER(launcher), result,
					    &error)) {
		/* For example "info:glame#Echo" */
		text = g_strdup_printf(
			_("Cannot open %s: %s"),
			gtk_uri_launcher_get_uri(GTK_URI_LAUNCHER(launcher)),
			error->message);
		request->failed(request->widget, text);
		g_free(text);
		g_error_free(error);
	}
	g_object_unref(request->widget);
	g_free(request);
}

void glame_help_open(GtkWidget *widget, const char *node,
		     void (*failed)(GtkWidget *widget, const char *error))
{
	char *uri = g_strconcat("info:glame#", node, NULL);
	GtkUriLauncher *launcher = gtk_uri_launcher_new(uri);
	request_t *request = g_new(request_t, 1);

	request->widget = g_object_ref(widget);
	request->failed = failed;
	gtk_uri_launcher_launch(launcher,
				GTK_WINDOW(gtk_widget_get_root(widget)), NULL,
				help_opened, request);
	g_object_unref(launcher);
	g_free(uri);
}
