/*
 * apply.c
 *
 * $Id: apply.c,v 1.27 2005/03/06 21:35:58 richi Exp $
 *
 * Copyright (C) 2001, 2002, 2003 Richard Guenther
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 *
 */

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <string.h>
#include <gnome.h>
#include "swapfile.h"
#include "gpsm.h"
#include "filter.h"
#include "glplugin.h"
#include "util/glame_gui_utils.h"
#include "edit_net.h"



/* Apply filter. Generic with lots of features.
 * A "builtin" gpsm op.
 */

/* Struct holding the whole state so we can be driven
 * by gtk callbacks. */
struct apply_plugin_s {
	gpsm_grp_t *item;
	long start, length;
	filter_t *effect;
	GtkWidget *properties;
	GtkWidget *progress;
	GtkWidget *dialog;
	GtkWidget *checkbox, *loop_checkbox;
	edit_net_t net;
	int previewing;
	int applying;
	guint timeout_id;
	filter_launchcontext_t *context;
};

/* Button numbers. */
#define PREVIEW 0
#define APPLY 1
#define CANCEL 2
#define HELP 3

/* Struct cleanup. */
static void cleanup(struct apply_plugin_s *a)
{
	if (a->timeout_id != -1)
		gtk_timeout_remove(a->timeout_id);
	gtk_widget_hide(a->dialog);
	gtk_widget_destroy(a->dialog);
	edit_net_cleanup(&a->net);
	filter_delete(a->effect);
	gpsm_item_destroy((gpsm_item_t *)a->item);
	free(a);
}


/* The callbacks.
 */

static void preview_stop(struct apply_plugin_s *a);

static gint poll_net_cb(struct apply_plugin_s *a)
{
	if (filter_is_ready(a->context)) {
		gtk_timeout_remove(a->timeout_id);
		a->timeout_id = -1;
		if (a->previewing)
			preview_stop(a);
		else if (a->applying) {
			gboolean lock_size;
			lock_size = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->checkbox));
			if (edit_net_apply_finish(&a->net, lock_size ? APPLY_KEEP_LENGTH : APPLY_CHANGE_LENGTH) == -1)
				glame_error_dialog(_("Error executing"), NULL);
			cleanup(a);
		}
		filter_launchcontext_unref(&a->context);
		return FALSE;
	}

	/* update progressbar */
	gtk_progress_bar_update(GTK_PROGRESS_BAR(a->progress),
				MIN(1.0, (float)(edit_net_position(&a->net) - a->start)/(float)(a->length)));
	return TRUE;
}

static void preview_start(struct apply_plugin_s *a)
{
	const char *errmsg;
	gboolean loop;

	loop = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->loop_checkbox));
	if (edit_net_preview(&a->net, (gpsm_item_t *)a->item, a->start, a->length,
			     a->effect, loop ? EDIT_NET_LOOP : 0) != EDIT_NET_OK) {
		errmsg = _("Cannot construct network");
		goto err;
	}

	if (!(a->context = filter_launch(a->net.net, _GLAME_WBUFSIZE))) {
		errmsg = _("Unable to launch network");
		goto err;
	}
	filter_start(a->context);
	a->timeout_id = gtk_timeout_add(100, (GtkFunction)poll_net_cb, a);

	/* Disable buttons / change function. */
	gnome_dialog_set_sensitive(GNOME_DIALOG(a->dialog), APPLY, FALSE);
	/* FIXME - change "Preview" to "Stop" */
	a->previewing = 1;

	return;

 err:
	gtk_window_set_modal(GTK_WINDOW(a->dialog), FALSE);
	gtk_main_iteration_do(FALSE);
	glame_error_dialog(errmsg, NULL);
	gtk_window_set_modal(GTK_WINDOW(a->dialog), TRUE);
	edit_net_cleanup(&a->net);
}

static void preview_stop(struct apply_plugin_s *a)
{
	/* Cleanup after the network. */
	filter_terminate(a->context);
	edit_net_cleanup(&a->net);

	/* Enable buttons / change function. */
	gnome_dialog_set_sensitive(GNOME_DIALOG(a->dialog), APPLY, TRUE);
	/* FIXME - change "Stop" to "Preview" */
	a->previewing = 0;
}

static void preview_cb(GtkWidget *widget, struct apply_plugin_s *a)
{
	/* Two functions
	 * 1. start previewing
	 * 2. stop previewing
	 */
	if (a->previewing)
		preview_stop(a);
	else
		preview_start(a);
}

static void apply_cb(GtkWidget *widget, struct apply_plugin_s *a)
{
	const char *errmsg;

	if (edit_net_apply(&a->net, (gpsm_item_t *)a->item, a->start, a->length,
			   a->effect) != EDIT_NET_OK) {
		errmsg = _("Cannot construct network");
		goto err;
	}

	if (!(a->context = filter_launch(a->net.net, _GLAME_WBUFSIZE))) {
		errmsg = _("Unable to launch network");
		goto err;
	}
	filter_start(a->context);
	a->timeout_id = gtk_timeout_add(100, (GtkFunction)poll_net_cb, a);

	/* Disable buttons. */
	gnome_dialog_set_sensitive(GNOME_DIALOG(a->dialog), PREVIEW, FALSE);
	gnome_dialog_set_sensitive(GNOME_DIALOG(a->dialog), APPLY, FALSE);
	a->applying = 1;

	return;

 err:
	gtk_window_set_modal(GTK_WINDOW(a->dialog), FALSE);
	gtk_main_iteration_do(FALSE);
	glame_error_dialog(errmsg, NULL);
	gtk_window_set_modal(GTK_WINDOW(a->dialog), TRUE);
	edit_net_cleanup(&a->net);
}

static void cancel_cb(GtkWidget *widget, struct apply_plugin_s *a)
{
	if (a->net.net)
		filter_terminate(a->context);
	cleanup(a);
}

static gint delete_cb(GtkWidget *w, GdkEventAny *event,
		      struct apply_plugin_s *a)
{
	cancel_cb(w, a);
	return TRUE;
}

static gint key_cb(GtkWidget *w, GdkEventKey *event, struct apply_plugin_s *a)
{
	/* Catch ESCAPE - prevent default handler from running. */
	if (event->keyval == GDK_Escape) {
		gtk_signal_emit_stop_by_name(GTK_OBJECT(a->dialog),
					     "key_press_event");
		return TRUE;
	}
	return FALSE;
}

int gpsmop_apply_plugin(gpsm_item_t *item, plugin_t *plugin,
			long start, long length)
{
	struct apply_plugin_s *a;
	GtkWidget *label, *hbox;
	char s[256], *help;
	const char *name;

	if (!item || !plugin)
		return -1;

	/* Basic init. */
	a = (struct apply_plugin_s *)malloc(sizeof(struct apply_plugin_s));
	a->item = gpsm_collect_swfiles(item);
	a->start = start;
	a->length = length;
	a->effect = filter_instantiate(plugin);
	if (!a->effect)
		goto err;
	memset(&a->net, 0, sizeof(a->net));
	a->previewing = 0;
	a->applying = 0;
	a->timeout_id = -1;
	help = (char *)plugin_query(plugin, PLUGIN_GUI_HELP_PATH);
	name = (char *)plugin_query(plugin, PLUGIN_LABEL);
	if (!name)
		name = plugin_name(plugin);

	/* Build the dialog. */
	a->dialog = GTK_WIDGET(gtk_type_new(gnome_dialog_get_type()));
	gnome_dialog_close_hides(GNOME_DIALOG(a->dialog), FALSE);
	gnome_dialog_set_close(GNOME_DIALOG(a->dialog), FALSE);

	gnome_dialog_append_button_with_pixmap(
		GNOME_DIALOG(a->dialog), _("Preview"), GNOME_STOCK_PIXMAP_VOLUME);
	gnome_dialog_append_button_with_pixmap(
		GNOME_DIALOG(a->dialog), _("Apply"), GNOME_STOCK_PIXMAP_FORWARD);
	gnome_dialog_append_button(
		GNOME_DIALOG(a->dialog), GNOME_STOCK_BUTTON_CANCEL);
	if (help)
		gnome_dialog_append_button(
			GNOME_DIALOG(a->dialog), GNOME_STOCK_BUTTON_HELP);

	gnome_dialog_set_default(GNOME_DIALOG(a->dialog), APPLY);
	gnome_dialog_set_sensitive(GNOME_DIALOG(a->dialog), PREVIEW, TRUE);
	gnome_dialog_set_sensitive(GNOME_DIALOG(a->dialog), APPLY, TRUE);
	gnome_dialog_set_sensitive(GNOME_DIALOG(a->dialog), CANCEL, TRUE);
	gnome_dialog_set_sensitive(GNOME_DIALOG(a->dialog), HELP, TRUE);

	snprintf(s, 255, _("Parameters of %s"), name);
	label = gtk_label_new(s);
	gtk_box_pack_start(GTK_BOX(GNOME_DIALOG(a->dialog)->vbox), label,
			   TRUE, TRUE, 3);
	gtk_widget_show(label);

	a->properties = glame_gui_from_paramdb(filter_paramdb(a->effect));
	gtk_box_pack_start(GTK_BOX(GNOME_DIALOG(a->dialog)->vbox), a->properties,
			   TRUE, TRUE, 3);
	gtk_widget_show(a->properties);

	hbox = gtk_hbox_new(FALSE, 0);
	gtk_box_pack_start(GTK_BOX(GNOME_DIALOG(a->dialog)->vbox), hbox,
			   TRUE, TRUE, 3);
	a->checkbox = gtk_check_button_new_with_label(_("Lock size"));
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->checkbox), TRUE);
	gtk_box_pack_start(GTK_BOX(hbox), a->checkbox, TRUE, TRUE, 3);
	gtk_widget_show(a->checkbox);
	a->loop_checkbox = gtk_check_button_new_with_label(_("Loop previewing"));
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->loop_checkbox), FALSE);
	gtk_box_pack_start(GTK_BOX(hbox), a->loop_checkbox, TRUE, TRUE, 3);
	gtk_widget_show(a->loop_checkbox);
	gtk_widget_show(hbox);

	a->progress = gtk_progress_bar_new();
	gtk_progress_bar_set_orientation(GTK_PROGRESS_BAR(a->progress), GTK_PROGRESS_LEFT_TO_RIGHT);
	gtk_box_pack_start(GTK_BOX(GNOME_DIALOG(a->dialog)->vbox), a->progress,
			   TRUE, TRUE, 3);
	gtk_widget_show(a->progress);

	/* The signals. */
	gtk_signal_connect(GTK_OBJECT(a->dialog), "delete_event",
			   (GtkSignalFunc)delete_cb, a);
	gtk_signal_connect(GTK_OBJECT(a->dialog), "key_press_event",
			   (GtkSignalFunc)key_cb, a);
	gnome_dialog_button_connect(GNOME_DIALOG(a->dialog), PREVIEW,
				    GTK_SIGNAL_FUNC(preview_cb), a);
	gnome_dialog_button_connect(GNOME_DIALOG(a->dialog), APPLY,
				    GTK_SIGNAL_FUNC(apply_cb), a);
	gnome_dialog_button_connect(GNOME_DIALOG(a->dialog), CANCEL,
				    GTK_SIGNAL_FUNC(cancel_cb), a);
	if (help)
		gnome_dialog_button_connect(GNOME_DIALOG(a->dialog), HELP,
				    	    GTK_SIGNAL_FUNC(glame_help_cb), help);

	/* Just show the dialog. Modal for now. */
	gtk_window_set_modal(GTK_WINDOW(a->dialog), TRUE);
	gtk_widget_show(a->dialog);

	return 0;

 err:
	free(a);
	return -1;
}
