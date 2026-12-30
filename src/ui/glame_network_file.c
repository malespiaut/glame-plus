/*
 * glame_network_file.c - files with networks and plugins
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <stdlib.h>
#include <adwaita.h>
#include <glib/gi18n.h>
#include "glame_network_dialogs.h"
#include "glame_network_file.h"
#include "glame_network_window.h"
#include "glmid.h"

static char *get_folder(void)
{
	return g_build_filename(g_get_user_data_dir(), "glame", "networks",
				NULL);
}

GFile *glame_network_file_get_folder(void)
{
	char *path = get_folder();
	GFile *folder = g_file_new_for_path(path);

	/* Without it, the file dialog starts somewhere else. */
	g_mkdir_with_parents(path, 0777);
	g_free(path);

	return folder;
}

gboolean glame_network_file_write(const char *filename, const char *text,
				  GError **error)
{
	/* Replace the target of a symbolic link, not the link. */
	char *target = realpath(filename, NULL);
	gboolean success;

	success = g_file_set_contents_full(target ? target : filename, text,
		-1, G_FILE_SET_CONTENTS_CONSISTENT
		| G_FILE_SET_CONTENTS_DURABLE, 0666, error);
	free(target);

	return success;
}

/* A link in the folder can lead out of it. */
static gboolean is_trusted(const char *filename)
{
	char *path = get_folder();
	char *folder = realpath(path, NULL);
	char *target = realpath(filename, NULL);
	gboolean trusted = folder && target
		&& g_str_has_prefix(target, folder)
		&& target[strlen(folder)] == G_DIR_SEPARATOR;

	g_free(path);
	free(folder);
	free(target);

	return trusted;
}

static void load(GtkWidget *parent, const char *filename, glame_load_t what)
{
	filter_t *net;

	if (what == GLAME_LOAD_PLUGIN) {
		if (glame_load_plugin(filename) == -1) {
			glame_show_error(parent,
				_("The plugin cannot be loaded. Maybe there is "
				  "already one with its name. The console can "
				  "show the reason."));
		}
		return;
	}
	net = glame_load_instance(filename);
	if (net) {
		glame_network_window_edit(parent, net, filename, NULL);
	} else {
		glame_show_error(parent,
			_("The network cannot be loaded. The console can show "
			  "the reason."));
	}
}

static void load_untrusted(GObject *dialog, const char *response,
			   GtkWidget *parent)
{
	load(parent, g_object_get_data(dialog, "filename"),
	     GPOINTER_TO_INT(g_object_get_data(dialog, "what")));
}

static void ask_to_load(GtkWidget *parent, const char *filename,
			glame_load_t what)
{
	AdwAlertDialog *dialog = ADW_ALERT_DIALOG(adw_alert_dialog_new(
		_("Do You Trust This File?"), NULL));
	char *name = g_filename_display_name(filename);

	adw_alert_dialog_format_body(dialog,
		_("%s\n\nThis file is a program, and it is not in your folder "
		  "for networks. It can do everything that you can do, such as "
		  "delete your files. Open it only if you know who has made "
		  "it."), name);
	g_free(name);
	adw_alert_dialog_add_responses(dialog, "cancel", _("_Cancel"),
				       "open", _("_Open"), NULL);
	adw_alert_dialog_set_response_appearance(dialog, "open",
						 ADW_RESPONSE_DESTRUCTIVE);
	adw_alert_dialog_set_default_response(dialog, "cancel");
	adw_alert_dialog_set_close_response(dialog, "cancel");
	/* In a low window, libadwaita would focus "Open" instead. */
	adw_dialog_set_focus(ADW_DIALOG(dialog),
			     adw_dialog_get_default_widget(ADW_DIALOG(dialog)));
	g_object_set_data_full(G_OBJECT(dialog), "filename",
			       g_strdup(filename), g_free);
	g_object_set_data(G_OBJECT(dialog), "what", GINT_TO_POINTER(what));
	g_signal_connect_object(dialog, "response::open",
				G_CALLBACK(load_untrusted), parent, 0);
	adw_dialog_present(ADW_DIALOG(dialog), parent);
}

static void file_chosen(GObject *dialog, GAsyncResult *result, gpointer data)
{
	GtkWidget *parent = data;
	GFile *file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(dialog),
						  result, NULL);
	glame_load_t what = GPOINTER_TO_INT(g_object_get_data(dialog, "what"));
	char *filename = file ? g_file_get_path(file) : NULL;

	/* The window may have been closed meanwhile. */
	if (file && gtk_widget_get_mapped(parent)) {
		if (!filename) {
			glame_show_error(parent,
					 _("This is not a local file."));
		} else if (is_trusted(filename)) {
			load(parent, filename, what);
		} else {
			ask_to_load(parent, filename, what);
		}
	}
	g_free(filename);
	g_clear_object(&file);
	g_object_unref(parent);
}

void glame_network_file_choose(GtkWindow *parent, glame_load_t what)
{
	GtkFileDialog *dialog = gtk_file_dialog_new();
	GFile *folder = glame_network_file_get_folder();

	gtk_file_dialog_set_title(dialog, what == GLAME_OPEN_NETWORK
				  ? _("Open Network") : _("Load Plugin"));
	gtk_file_dialog_set_initial_folder(dialog, folder);
	g_object_unref(folder);
	g_object_set_data(G_OBJECT(dialog), "what", GINT_TO_POINTER(what));
	gtk_file_dialog_open(dialog, parent, NULL, file_chosen,
			     g_object_ref(parent));
	g_object_unref(dialog);
}
