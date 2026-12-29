/*
 * waveeditgui.c
 *
 * $Id: waveeditgui.c,v 1.159 2007/01/25 18:54:26 richi Exp $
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

#include <sys/param.h>
#include <stdio.h>
#include <math.h>
#include <errno.h>
#include <gtk/gtk.h>
#include <gnome.h>
#include <glame_guile_compat.h>
#include "libgtkwaveform/gtkwaveview.h"
#include "libgtkwaveform/gtkswapfilebuffer.h"
#include "glame_types.h"
#include "glscript.h"
#include "glplugin.h"
#include "glconfig.h"
#include "swapfile.h"
#include "glmid.h"
#include "util/glame_gui_utils.h"
#include "waveeditgui.h"
#include "edit_filter/filtereditgui.h"
#include "clipboard.h"
#include "network_utils.h"
#include "glame_accelerator.h"



/* The GUI is single-threaded, so this should actually work for
 * callbacks that cant take the waveview. */
static WaveeditGui *active_waveedit = NULL;



/*
 * Complex stuff like apply, etc.
 */

/* Menu event - Apply operation. */
static void applyop_cb(GtkWidget *bla, plugin_t *plugin)
{
	GtkWaveView *waveview = GTK_WAVE_VIEW(active_waveedit->waveview);
	GtkWaveBuffer *wavebuffer = gtk_wave_view_get_buffer(waveview);
	GtkSwapfileBuffer *swapfile = GTK_SWAPFILE_BUFFER(wavebuffer);
	gint32 start, length;
	gpsm_grp_t *grp;
	gpsmop_func_t operation;

	gtk_wave_view_get_selection (waveview, &start, &length);
	grp = gtk_swapfile_buffer_get_item(swapfile);

	if (!(operation = (gpsmop_func_t)plugin_query(plugin, PLUGIN_GPSMOP))) {
		DPRINTF("No such operation %s\n", plugin_name(plugin));
		return;
	}
	DPRINTF("Executing operation %s on %s [%li, %li[\n",
		plugin_name(plugin), gpsm_item_label(grp),
		(long)start, (long)start+length);

	if (operation((gpsm_item_t *)grp, start, length) == -1)
		glame_error_dialog(_("Error executing"), NULL);

	DPRINTF("%s finished.\n", plugin_name(plugin));
}

static void apply_custom_cb(GtkWidget * foo, GtkWaveView *waveview)
{
	GtkWaveBuffer *wavebuffer = gtk_wave_view_get_buffer(waveview);
	GtkSwapfileBuffer *swapfile = GTK_SWAPFILE_BUFFER(wavebuffer);
	GtkWidget *canvas;
	gint32 start, length, marker, wavesize;
	gpsm_grp_t *files;
	gpsm_item_t *item, *it;
	filter_t *net;
	int rate;
	float y_position = 20.0;
	char position_buffer[20];

	wavesize = gtk_wave_buffer_get_length(wavebuffer);
	marker = gtk_wave_view_get_marker(waveview);
	gtk_wave_view_get_selection (waveview, &start, &length);
	if (length <= 0 && marker < 0)
		return;

	item = (gpsm_item_t *)gtk_swapfile_buffer_get_active(swapfile,
			gtk_wave_view_get_select_channels(waveview));
	files = gpsm_collect_swfiles(item);
	rate = gtk_wave_buffer_get_rate(wavebuffer);
	DPRINTF("Applying to [%li, +%li]\n", (long)start, (long)length);

	/* Create the network, add nrtracks instances of swapfile_in/out */
	net = filter_creat(NULL);
	gpsm_grp_foreach_item(files, it) {
		filter_t *swin, *swout;
		if (length <= 0 && wavesize - marker <= 0)
			goto no_swin;
		swin = net_add_gpsm_input(net, (gpsm_swfile_t *)it,
					  length > 0 ? start : marker,
					  length > 0 ? length : -1, 0);
		if (!swin)
			goto fail;
		filter_set_property(swin,"immutable","1");
		sprintf(position_buffer,"%8f",20.0);
		filter_set_property(swin,"canvas_x",position_buffer);
		sprintf(position_buffer,"%8f",y_position);
		filter_set_property(swin,"canvas_y",position_buffer);

	no_swin:
		swout = net_add_gpsm_output(net, (gpsm_swfile_t *)it,
					    length > 0 ? start : marker,
					    length > 0 ? length : -1,
					    0);
		if (!swout)
			goto fail;
		filter_set_property(swout,"immutable","1");
		sprintf(position_buffer,"%8f",420.0);
		filter_set_property(swout,"canvas_x",position_buffer);
		sprintf(position_buffer,"%8f",y_position);
		filter_set_property(swout,"canvas_y",position_buffer);

		y_position += 100;
	}
	gpsm_item_destroy((gpsm_item_t *)files);

	/* Prepare for undo -- NO(!?). FIXME -- Yes, still FIXME. */
	if (gpsm_op_prepare(item) == -1)
		DPRINTF("Error preparing for undo\n");
	gpsm_item_destroy(item);

	/* Pop up the custom generated canvas - the wave widget is
	 * updated by filtereditgui, if changed. */
	canvas = glame_filtereditgui_new(net, FALSE);
	return;

 fail:
	glame_error_dialog(_("Failed to create network"), NULL);
	gpsm_item_destroy(item);
	gpsm_item_destroy((gpsm_item_t *)files);
	filter_delete(net);
}

static GnomeUIInfo dummy1_menu[] = {
	GNOMEUIINFO_END
};
static GnomeUIInfo rmb_menu[] = {
	GNOMEUIINFO_SUBTREE(N_("Apply operation"), dummy1_menu),
	GNOMEUIINFO_ITEM(N_("Apply custom..."), NULL, apply_custom_cb, NULL),
	GNOMEUIINFO_SEPARATOR,
	GNOMEUIINFO_END
};
#define RMB_MENU_APPLY_OP_INDEX 0

/* Somehow only select "operations" */
static int choose_ops(plugin_t *plugin)
{
	/* Only use filters. */
	if (!plugin_query(plugin, PLUGIN_GPSMOP)
	    || strcmp(plugin_name(plugin), "import") == 0)
		return 0;

	return 1;
}

static GtkWidget *waveedit_build_menu(GtkWaveView *waveview)
{
	GtkWidget *menu;
	GtkMenu *op_menu;

	/* Build the menu, fixup lots of stuff. */
	menu = gnome_popup_menu_new(rmb_menu);

	op_menu = glame_gui_build_plugin_menu(choose_ops, applyop_cb);
	gtk_widget_show(GTK_WIDGET(op_menu));
	gtk_menu_item_set_submenu(GTK_MENU_ITEM(rmb_menu[RMB_MENU_APPLY_OP_INDEX].widget), GTK_WIDGET(op_menu));

	return menu;
}

/* Button press event. */
static gint waveedit_rmb_cb(GtkWidget *widget, GdkEventButton *event,
			    gpointer user_data) 
{
	GtkWaveView *waveview = GTK_WAVE_VIEW (widget);
	GtkWidget *menu;
  
	if (event->button != 3)
		return FALSE;

	menu = waveedit_build_menu(waveview);
	gnome_popup_menu_do_popup(menu, NULL, NULL, event, waveview,GTK_WIDGET(waveview));
	return FALSE;
}

static void handle_enter(GtkWidget *tree, GdkEventCrossing *event,
			 WaveeditGui *waveedit)
{
	if (event->type == GDK_ENTER_NOTIFY)
		active_waveedit = waveedit;
}

static gint event_block(GtkObject *object, GdkEventAny *event, gpointer data)
{
	return TRUE;
}


/*
 * Global API and scripting.
 */

static SCM gls_waveedit_get_marker()
{
	if (!active_waveedit)
		return SCM_UNSPECIFIED;
	return scm_long2num(gtk_wave_view_get_marker(
		GTK_WAVE_VIEW(active_waveedit->waveview)));
}

static SCM gls_waveedit_set_marker(SCM s_pos)
{
	SCM_ASSERT(gh_exact_p(s_pos), s_pos, SCM_ARG1, "waveedit-set-marker!");
	if (!active_waveedit)
		return SCM_UNSPECIFIED;
	gtk_wave_view_set_marker(GTK_WAVE_VIEW(active_waveedit->waveview),
				 gh_scm2long(s_pos));
	return SCM_UNSPECIFIED;
}

static SCM gls_waveedit_get_selection()
{
	gint32 start, length;
	if (!active_waveedit)
		return SCM_UNSPECIFIED;
	gtk_wave_view_get_selection(GTK_WAVE_VIEW(active_waveedit->waveview),
				    &start, &length);
	return scm_cons(scm_long2num(start), scm_long2num(length));
}

static SCM gls_waveedit_set_selection(SCM s_selection)
{
	SCM_ASSERT(gh_pair_p(s_selection)
		   && gh_exact_p(gh_car(s_selection))
		   && gh_exact_p(gh_cdr(s_selection)), s_selection,
		   SCM_ARG1, "waveedit-set-selection!");
	if (!active_waveedit)
		return SCM_UNSPECIFIED;
	gtk_wave_view_set_selection(GTK_WAVE_VIEW(active_waveedit->waveview),
				    gh_scm2long(gh_car(s_selection)),
				    gh_scm2long(gh_cdr(s_selection)));
	return SCM_UNSPECIFIED;
}

static SCM gls_waveedit_get_zoom()
{
	if (!active_waveedit)
		return SCM_UNSPECIFIED;
	return gh_double2scm(gtk_wave_view_get_zoom(
		GTK_WAVE_VIEW(active_waveedit->waveview)));
}

static SCM gls_waveedit_set_zoom(SCM s_zoom)
{
	SCM_ASSERT(gh_number_p(s_zoom), s_zoom,
		   SCM_ARG1, "waveedit-set-zoom!");
	if (!active_waveedit)
		return SCM_UNSPECIFIED;
	gtk_wave_view_set_zoom(GTK_WAVE_VIEW(active_waveedit->waveview),
			       gh_scm2double(s_zoom));
	return SCM_UNSPECIFIED;
}

static SCM gls_waveedit_get_scroll()
{
	GtkAdjustment *adjustment;
	SCM s_res = SCM_EOL;
	if (!active_waveedit)
		return SCM_UNSPECIFIED;
	adjustment = GTK_ADJUSTMENT(
		GTK_WAVE_VIEW(active_waveedit->waveview)->adjust);
	s_res = scm_cons(scm_long2num((long)adjustment->lower), s_res);
	s_res = scm_cons(scm_long2num((long)adjustment->upper), s_res);
	s_res = scm_cons(scm_long2num((long)adjustment->value), s_res);
	s_res = scm_cons(scm_long2num((long)adjustment->step_increment), 
			 s_res);
	s_res = scm_cons(scm_long2num((long)adjustment->page_increment), 
			 s_res);
	s_res = scm_cons(scm_long2num((long)adjustment->page_size), 
			 s_res);
	return s_res;
}

static SCM gls_waveedit_set_scroll_position(SCM s_pos)
{
	SCM_ASSERT(gh_exact_p(s_pos), s_pos,
		   SCM_ARG1, "waveedit-set-scroll-position!");
	if (!active_waveedit)
		return SCM_UNSPECIFIED;
	gtk_adjustment_set_value(GTK_ADJUSTMENT(
		GTK_WAVE_VIEW(active_waveedit->waveview)->adjust),
				 gh_scm2long(s_pos));
	return SCM_UNSPECIFIED;
}

static SCM gls_waveedit_new(SCM s_item)
{
	gpsm_item_t *item;
	WaveeditGui *w;
	SCM_ASSERT(gpsmitem_p(s_item), s_item, SCM_ARG1, "waveedit-new");
	item = scm2gpsmitem(s_item);
	w = glame_waveedit_gui_new(gpsm_item_label(item), item);
	if (w)
		gtk_widget_show_all(GTK_WIDGET(w));

	return SCM_UNSPECIFIED;
}

static SCM gls_waveedit_gpsm_grp()
{
	if (active_waveedit)
		return gpsmitem2scm((gpsm_item_t *)active_waveedit->swfiles);
	return SCM_BOOL_F;
}

static SCM gls_waveedit_play(SCM s_start, SCM s_end, SCM s_rec_start,
			     SCM s_restore, SCM s_loop, SCM s_extend,
			     SCM s_enable_record)
{
	SCM_ASSERT(gh_exact_p(s_start), s_start, SCM_ARG1, "waveedit-play");
	SCM_ASSERT(gh_exact_p(s_end), s_end, SCM_ARG2, "waveedit-play");
	SCM_ASSERT(gh_exact_p(s_rec_start), s_rec_start, SCM_ARG3, "waveedit-play");
	SCM_ASSERT(gh_boolean_p(s_restore), s_restore,
		   SCM_ARG4, "waveedit-play");
	SCM_ASSERT(gh_boolean_p(s_loop), s_loop,
		   SCM_ARG5, "waveedit-play");
	SCM_ASSERT(gh_boolean_p(s_extend), s_extend,
		   SCM_ARG6, "waveedit-play");
	SCM_ASSERT(gh_boolean_p(s_enable_record), s_enable_record,
		   SCM_ARG7, "waveedit-play");
	/* Scripts pass the marker, which is -1 if there is none. */
	if (active_waveedit)
		play(GTK_WAVE_VIEW(active_waveedit->waveview),
		     MAX(0, gh_scm2long(s_start)), gh_scm2long(s_end),
		     MAX(0, gh_scm2long(s_rec_start)),
		     gh_scm2bool(s_restore), gh_scm2bool(s_loop),
		     gh_scm2bool(s_extend), gh_scm2bool(s_enable_record));
	return SCM_UNSPECIFIED;
}

static SCM gls_waveedit_cut()
{
	if (!active_waveedit)
		return SCM_BOOL_F;
	cut_cb(NULL, GTK_WAVE_VIEW(active_waveedit->waveview));
	return SCM_UNSPECIFIED;
}

static SCM gls_waveedit_copy()
{
	if (!active_waveedit)
		return SCM_BOOL_F;
	copy_cb(NULL, GTK_WAVE_VIEW(active_waveedit->waveview));
	return SCM_UNSPECIFIED;
}

static SCM gls_waveedit_paste()
{
	if (!active_waveedit)
		return SCM_BOOL_F;
	paste_cb(NULL, GTK_WAVE_VIEW(active_waveedit->waveview));
	return SCM_UNSPECIFIED;
}

static SCM gls_waveedit_delete()
{
	if (!active_waveedit)
		return SCM_BOOL_F;
	delete_cb(NULL, GTK_WAVE_VIEW(active_waveedit->waveview));
	return SCM_UNSPECIFIED;
}

static SCM gls_waveedit_undo()
{
	if (!active_waveedit)
		return SCM_BOOL_F;
	undo_cb(NULL, GTK_WAVE_VIEW(active_waveedit->waveview));
	return SCM_UNSPECIFIED;
}

static SCM gls_waveedit_redo()
{
	if (!active_waveedit)
		return SCM_BOOL_F;
	redo_cb(NULL, GTK_WAVE_VIEW(active_waveedit->waveview));
	return SCM_UNSPECIFIED;
}

static SCM gls_waveedit_exportselection()
{
	if (!active_waveedit)
		return SCM_BOOL_F;
	exportselection_cb(NULL, GTK_WAVE_VIEW(active_waveedit->waveview));
	return SCM_UNSPECIFIED;
}

void glame_waveeditgui_init()
{
	gh_new_procedure1_0("waveedit-new",
			    gls_waveedit_new);
	gh_new_procedure0_0("waveedit-gpsm-grp",
			    gls_waveedit_gpsm_grp);
	gh_new_procedure0_0("waveedit-get-marker",
			    gls_waveedit_get_marker);
	gh_new_procedure1_0("waveedit-set-marker!",
			    gls_waveedit_set_marker);
	gh_new_procedure0_0("waveedit-get-selection",
			    gls_waveedit_get_selection);
	gh_new_procedure1_0("waveedit-set-selection!",
			    gls_waveedit_set_selection);
	gh_new_procedure0_0("waveedit-get-zoom",
			    gls_waveedit_get_zoom);
	gh_new_procedure1_0("waveedit-set-zoom!",
			    gls_waveedit_set_zoom);
	gh_new_procedure0_0("waveedit-get-scroll",
			    gls_waveedit_get_scroll);
	gh_new_procedure1_0("waveedit-set-scroll-position!",
			    gls_waveedit_set_scroll_position);
	gh_new_procedure("waveedit-play", (SCM (*)())gls_waveedit_play,
			 7, 0, 0);
	gh_new_procedure0_0("waveedit-cut", gls_waveedit_cut);
	gh_new_procedure0_0("waveedit-copy", gls_waveedit_copy);
	gh_new_procedure0_0("waveedit-paste", gls_waveedit_paste);
	gh_new_procedure0_0("waveedit-delete", gls_waveedit_delete);
	gh_new_procedure0_0("waveedit-undo", gls_waveedit_undo);
	gh_new_procedure0_0("waveedit-redo", gls_waveedit_redo);
	gh_new_procedure0_0("waveedit-export-selection", gls_waveedit_exportselection);
}

static void waveedit_gui_destroy(GtkObject *waveedit)
{
	GnomeAppClass* parent_class;
	parent_class = gtk_type_class(gnome_app_get_type());
	GTK_OBJECT_CLASS(parent_class)->destroy(waveedit);
	if (WAVEEDIT_GUI(waveedit)->swfiles){
		gpsm_item_destroy((gpsm_item_t *)WAVEEDIT_GUI(waveedit)->swfiles);
		WAVEEDIT_GUI(waveedit)->swfiles = NULL;
	}
}

static void waveedit_gui_class_init(WaveeditGuiClass *klass)
{
	GtkObjectClass *object_class;
	object_class = GTK_OBJECT_CLASS(klass);
	object_class->destroy = waveedit_gui_destroy;
}

static void waveedit_gui_init(WaveeditGui *waveedit)
{
	waveedit->root = NULL;
	waveedit->swfiles = NULL;
	waveedit->waveview = NULL;
	waveedit->wavebuffer = NULL;
}

GtkType waveedit_gui_get_type(void)
{
	static GtkType waveedit_gui_type = 0;
	
	if (!waveedit_gui_type){
		GtkTypeInfo waveedit_gui_info = {
			"WaveeditGui",
			sizeof(WaveeditGui),
			sizeof(WaveeditGuiClass),
			(GtkClassInitFunc)waveedit_gui_class_init,
			(GtkObjectInitFunc)waveedit_gui_init,
			NULL,NULL,(GtkClassInitFunc)NULL,};
		waveedit_gui_type = gtk_type_unique(
			gnome_app_get_type(), &waveedit_gui_info);
	}

	return waveedit_gui_type;
}

WaveeditGui *glame_waveedit_gui_new(const char *title, gpsm_item_t *item)
{
	WaveeditGui *window;
	gpsm_grp_t *swfiles;
	int num_channels;

	/* Create a data source object. We need a gpsm_grp_t for
	 * gtk_swapfile_buffer_new which is "flat", i.e. entirely
	 * consists of gpsm_swfile_t only. The easies way to get
	 * this is to use gpsm_collect_swfiles() - but cleanup is
	 * necessary for this solution. */
	swfiles = gpsm_collect_swfiles(item);
	if (!swfiles)
		return NULL;

	/* Create a Gtk+ window. */
	window = WAVEEDIT_GUI(gtk_type_new(waveedit_gui_get_type()));
	gnome_app_construct(GNOME_APP(window), "glame2", _(title));
	window->root = item;
	window->swfiles = swfiles;
	window->modified = 0;

	/* Create a GtkWaveView widget. */
	window->waveview = gtk_wave_view_new ();
	gtk_wave_view_set_select_channels (GTK_WAVE_VIEW(window->waveview), ~0);
	gtk_widget_set_usize(window->waveview, 400, 250);

	/* Set the zoom factor such that 1 pixel = 5 frames.
	 * A frame is equal to n samples at one point in time
	 * where n = number of channels. */
	gtk_wave_view_set_zoom (GTK_WAVE_VIEW(window->waveview), 500);
	gtk_wave_view_set_marker_scrolling_boundaries(GTK_WAVE_VIEW(window->waveview), 0.5, 0.5);
	/* Set the cache size to hold 8192 pixel columns of data.
	 * This means the user can scroll the widget's contents
	 * back and forth and we will cache the most recently
	 * displayed 8192 columns of data. */
	gtk_wave_view_set_cache_size (GTK_WAVE_VIEW(window->waveview), 8192);

	/* Create the swapfile buffer. */
	window->wavebuffer = (GtkSwapfileBuffer *)gtk_swapfile_buffer_new(window->swfiles);
	if (!window->wavebuffer) {
		DPRINTF("Unable to create wavebuffer\n");
		gtk_object_destroy(GTK_OBJECT(window->waveview));
		gtk_object_destroy(GTK_OBJECT(window));
		return NULL;
	}

	/* Add GtkWaveView to the window. */
	{
		GtkWidget *vbox;
		vbox = gtk_hbox_new(TRUE, 5);
		gtk_box_pack_start(GTK_BOX(vbox), GTK_WIDGET(window->waveview),
				   TRUE, TRUE, 5);
		gtk_widget_show(window->waveview);
		gtk_widget_show(vbox);
		gnome_app_set_contents(GNOME_APP(window), vbox);
	}

	/* Set the Waveform widget's data stream to point to our wavebuffer. */
	gtk_wave_view_set_buffer (GTK_WAVE_VIEW(window->waveview),
				  GTK_WAVE_BUFFER(window->wavebuffer));

	/* Adjust window height according to channels number */
	num_channels = gtk_wave_buffer_get_num_channels (gtk_wave_view_get_buffer(GTK_WAVE_VIEW(window->waveview)));
	gtk_window_set_default_size (GTK_WINDOW (window), 1000, (50 + 100 * (MIN (num_channels, 6))));
	
	/* Install the rmb menu and enter/leave callbacks. */
	gtk_signal_connect(GTK_OBJECT(window->waveview), "button_press_event",
			   (GtkSignalFunc)waveedit_rmb_cb, NULL);
	gtk_signal_connect(GTK_OBJECT(window), "enter_notify_event",
			   (GtkSignalFunc)handle_enter, window);
	gtk_signal_connect(GTK_OBJECT(window), "delete_event",
			   (GtkSignalFunc)event_block, NULL);

	/* Add accelerator handler. */
	glame_accel_install(GTK_WIDGET(window), "waveview", NULL);

	return window;
}
