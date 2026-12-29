/*
 * main.c
 *
 * $Id: main.c,v 1.134 2005/03/11 17:00:16 richi Exp $
 *
 * Copyright (C) 2000, 2001, 2002, 2003, 2004 Johannes Hirche,
 *	Richard Guenther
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

#include <gnome.h>
#include <stdlib.h>
#include <unistd.h>
#ifdef HAVE_LIBGLADE
#include <glade/glade.h>
#endif
#include <libintl.h>
#include "glmid.h"
#include "tree/gltree.h"
#include "waveeditgui.h"
#include "edit_filter/filtereditgui.h"
#include "util/glame_gui_utils.h"
#include "util/gtknob.h"
#include "gpsm.h"
#include "clipboard.h"
#include "glame_accelerator.h"
#include "glame_console.h"
#include "network_utils.h"
#include "importexport.h"


GtkWidget *glame_appbar;

/* Globals. */
static GtkWidget *swapfile;
static GtkWidget *app;

/* Forward declarations. */ 
 static void create_new_project_cb(GtkWidget *menu, void * blah); 
 static void edit_file_cb(GtkWidget *menu, void *data); 
 static void record_wave_cb(GtkWidget *menu, void *data);
 static void import_cb(GtkWidget *menu, void *data); 
 static void show_console_cb(GtkWidget *menu, void *blah); 
 static void emptytrash_cb(GtkWidget *menu, void *blah); 
 static void sync_cb(GtkWidget *menu, void *blah); 
 static void gui_quit(GtkWidget *widget, gpointer data); 
 static GtkWidget* glame_about(void); 
/* Menus. */
 static GnomeUIInfo swapfile_menu_uiinfo[] = { 
 	GNOMEUIINFO_MENU_NEW_ITEM (N_("_New Project"), N_("Creates a new Project group"), create_new_project_cb, NULL), 
 	GNOMEUIINFO_ITEM (N_("Edit File..."), N_("Imports a file and opens the waveedit window"), edit_file_cb, NULL), 
	GNOMEUIINFO_ITEM (N_("Record Wave..."), N_("Opens a new waveedit window for recording"), record_wave_cb, NULL),
 	GNOMEUIINFO_ITEM (N_("Import..."), N_("Imports a file"), import_cb, NULL), 
 	GNOMEUIINFO_SEPARATOR, 
 	GNOMEUIINFO_ITEM (N_("Empty [deleted]"), N_("Kills [deleted] folder"), emptytrash_cb, NULL), 
 	GNOMEUIINFO_SEPARATOR, 
 	GNOMEUIINFO_ITEM (N_("Show _console"), N_("Shows the GLAME console"), show_console_cb, NULL), 
 	GNOMEUIINFO_ITEM (N_("Sync"), N_("Syncs meta to disk"), sync_cb, NULL), 
 	GNOMEUIINFO_SEPARATOR, 
 	GNOMEUIINFO_MENU_EXIT_ITEM (gui_quit, NULL), 
 	GNOMEUIINFO_END 
 }; 

static void new_network_cb(GtkWidget *menu, void *blah); 
void glame_load_network(GtkWidget *bla, void *blu);
static void load_plugin_cb(GtkWidget* foo, void *bar);
static GnomeUIInfo filter_menu_uiinfo[] = { 
 	GNOMEUIINFO_MENU_NEW_ITEM(N_("New Filternetwork"), N_("Creates a new filternetwork"), new_network_cb, NULL), 
	GNOMEUIINFO_MENU_OPEN_ITEM(glame_load_network, NULL), 
 	GNOMEUIINFO_SEPARATOR, 
 	GNOMEUIINFO_ITEM(N_("Load Plugin"),N_("Loads and registers a plugin"), load_plugin_cb,NULL),
 	GNOMEUIINFO_END 
 };

static GnomeUIInfo help_menu_uiinfo[] =
{ 
	GNOMEUIINFO_ITEM_DATA(N_("_Help"),N_("Opens a gnome help browser"),glame_help_goto,(gpointer)"info:glame",NULL), 
 	GNOMEUIINFO_ITEM_DATA(N_("Quick Start Guide"), N_("Opens a gnome help browser with the quick start guide"), glame_help_goto, (gpointer)"info:glame#Quick_Start_Guide", NULL), 
 	GNOMEUIINFO_ITEM_DATA(N_("List key-bindings"), N_("Lists the current key-bindings"), glame_accel_widget_data_cb, (gpointer)"list_keybindings", NULL), 
 	GNOMEUIINFO_SEPARATOR, 
 	GNOMEUIINFO_MENU_ABOUT_ITEM (glame_about, NULL), 
 	GNOMEUIINFO_END 
}; 


static GnomeUIInfo menubar_uiinfo[] = 
{ 
   { 
     GNOME_APP_UI_SUBTREE, N_("_Project"), 
     NULL, 
     swapfile_menu_uiinfo, NULL, NULL, 
     GNOME_APP_PIXMAP_NONE, NULL, 
     0, (GdkModifierType)0, NULL 
   }, 
   { 
     GNOME_APP_UI_SUBTREE, N_("_Filternetwork"), 
     NULL, 
     filter_menu_uiinfo, NULL, NULL, 
     GNOME_APP_PIXMAP_NONE, NULL, 
     0, (GdkModifierType)0, NULL 
   }, 
   GNOMEUIINFO_MENU_HELP_TREE (help_menu_uiinfo), 
   GNOMEUIINFO_END 
 }; 


static void show_console_cb(GtkWidget *menu, void * blah) 
{ 
	glame_console_show(); 
} 

static void sync_cb(GtkWidget *menu, void * blah) 
{ 
 	gpsm_sync(); 
} 

static void emptytrash_cb(GtkWidget *menu, void * blah) 
{ 
        gpsm_grp_t *deleted; 

 	if (!(deleted = gpsm_find_grp_label(gpsm_root(), NULL, GPSM_GRP_DELETED_LABEL))) 
 		return; 
	gpsm_item_destroy((gpsm_item_t *)deleted); 
	gpsm_sync(); 
} 

static void new_network_cb(GtkWidget *menu, void * blah) 
{ 
 	GtkWidget *feg; 
 	feg = glame_filtereditgui_new(NULL, FALSE); 
 	gtk_quit_add_destroy(1, GTK_OBJECT(feg)); 
 	gtk_widget_show(feg); 
} 

static void create_new_project_cb(GtkWidget *menu, void * blah) 
{ 
	gpsm_grp_t *grp; 

	/* Create new gpsm group. */
 	grp = gpsm_newgrp(_("New project")); 
 	if (gpsm_item_place(gpsm_root(), (gpsm_item_t *)grp, 
 			    0, gpsm_item_vsize(gpsm_root())) == -1 
 	    && gpsm_item_place(gpsm_root(), (gpsm_item_t *)grp, 
 			       0, gpsm_item_vsize(gpsm_root())+1) == -1) 
		DPRINTF("Cannot insert new group!?\n");
} 

static void edit_file_cleanup_cb(GtkObject *widget, gpsm_item_t *file) 
{ 
 	gpsm_item_destroy(file); 
} 
static void edit_file_mark_modified_cb(glsig_handler_t *h, long sig, va_list va) 
{ 
 	WaveeditGui *we = WAVEEDIT_GUI(glsig_handler_private(h)); 
 	we->modified = 1; 
} 
static void edit_file_cb(GtkWidget *menu, void *data) 
{ 
 	gpsm_item_t *file, *item; 
 	WaveeditGui *we; 

/* Run the import dialog. */
 	file = glame_import_dialog(GTK_WINDOW(app)); 
	if (!file) 
 		return; 

 	/* Open the waveedit window and register a handler for gpsm 
 	 * deletion after widget destroy. Also register handlers for 
 	 * track modification to update bool. */
 	we = glame_waveedit_gui_new(gpsm_item_label(file), file); 
 	if (!we) { 
		glame_error_dialog(_("Cannot open wave editor"), NULL);
 		gpsm_item_destroy(file); 
 		return; 
 	} 
 	gtk_signal_connect(GTK_OBJECT(we), "destroy", 
 			   (GtkSignalFunc)edit_file_cleanup_cb, file); 
 	gpsm_grp_foreach_item(file, item) 
 		glsig_add_handler(gpsm_item_emitter(item), GPSM_SIG_SWFILE_CHANGED|GPSM_SIG_SWFILE_CUT|GPSM_SIG_SWFILE_INSERT, 
 				  edit_file_mark_modified_cb, we); 
 	gtk_quit_add_destroy(1, GTK_OBJECT(we)); 
 	gtk_widget_show_all(GTK_WIDGET(we)); 
} 

static void record_wave_cb(GtkWidget *menu, void *data) 
{ 
	gpsm_grp_t *grp;
	gpsm_swfile_t *left, *right;
 	gpsm_item_t *item; 
 	WaveeditGui *we; 

	/* Create a new stereo track.  */
	grp = gpsm_newgrp(_("New wave"));
	left = gpsm_newswfile(_("left"));
	gpsm_swfile_set_position(left, FILTER_PIPEPOS_LEFT);
	right = gpsm_newswfile(_("right"));
	gpsm_swfile_set_position(right, FILTER_PIPEPOS_RIGHT);
	gpsm_vbox_insert(grp, (gpsm_item_t *)left, 0, 0);
	gpsm_vbox_insert(grp, (gpsm_item_t *)right, 0, 1);

 	/* Open the waveedit window and register a handler for gpsm 
 	 * deletion after widget destroy. Also register handlers for 
 	 * track modification to update bool. */
 	we = glame_waveedit_gui_new("New wave", grp); 
 	if (!we) { 
		glame_error_dialog(_("Cannot open wave editor"), NULL);
 		gpsm_item_destroy(grp); 
 		return; 
 	} 
 	gtk_signal_connect(GTK_OBJECT(we), "destroy", 
 			   (GtkSignalFunc)edit_file_cleanup_cb, grp); 
 	gpsm_grp_foreach_item(grp, item) 
 		glsig_add_handler(gpsm_item_emitter(item), GPSM_SIG_SWFILE_CHANGED|GPSM_SIG_SWFILE_CUT|GPSM_SIG_SWFILE_INSERT, 
 				  edit_file_mark_modified_cb, we); 
 	gtk_quit_add_destroy(1, GTK_OBJECT(we)); 
 	gtk_widget_show_all(GTK_WIDGET(we)); 
} 

static void import_cb(GtkWidget *menu, void *data) 
{ 
 	gpsm_item_t *file; 
 	gpsm_grp_t *deleted; 
 	int res; 

 	/* Run the import dialog. */ 
 	file = glame_import_dialog(GTK_WINDOW(app)); 
 	if (!file) 
 		return; 

 	if ((deleted = gpsm_find_grp_label(gpsm_root(), NULL, GPSM_GRP_DELETED_LABEL))) 
 		gpsm_item_remove((gpsm_item_t *)deleted); 
 	res = gpsm_vbox_insert(gpsm_root(), file, 
 			       0, gpsm_item_vsize(gpsm_root())); 
 	if (deleted) 
 		gpsm_item_place(gpsm_root(), (gpsm_item_t *)deleted, 
 				0, GPSM_GRP_DELETED_VPOS); 
 	if (res == -1) { 
 		glame_error_dialog(_("Cannot place imported wave"), NULL); 
 		gpsm_item_destroy(file); 
 	} 
 } 

static void load_plugin_cb(GtkWidget*bla,void*blu) 
{ 
 	GtkWidget *dialog; 
 	char *filename;

	dialog = gtk_file_chooser_dialog_new(
		_("Load Plugin"), NULL,
		GTK_FILE_CHOOSER_ACTION_OPEN,
		GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
		GTK_STOCK_OPEN, GTK_RESPONSE_ACCEPT, NULL);
	if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
		filename = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dialog));
		if (glame_load_plugin(filename) == -1) 
			glame_error_dialog(_("Error loading plugin"), NULL);
		g_free(filename);
	}
	gtk_widget_destroy(dialog);
} 



/*
 * The GLAME About dialog.
 */

static GtkWidget* glame_about(void)
{
	/* FIXME: gnome_about_new() apparently does not gettext() the
	 * authors argument, and gettext() cannot handle argvz-style
	 * string arrays. Looks like we might have to work around the
	 * issue by allocating dynamically. But it sucks. Leave it
	 * untranslated for now.
	 */
	GdkPixbuf* log;
	const gchar *authors[]={
		N_("Richard Guenther"),
		N_("Alexander Ehlert"),
		N_("Daniel Kobras"),
		N_("Johannes Hirche"),
		N_("and others"),
		NULL
	};
	const gchar *documenters[]={
		N_("Richard Guenther"),
		N_("Daniel Kobras"),
		N_("Alexander Ehlert"),
		NULL
	};
	GtkWidget *about;
	char *logo;
	
	logo = GLAME_LOGO;

	if (access(logo, R_OK) == -1)
		logo = "../data/pixmaps/glame-logo.jpg";
	log = gdk_pixbuf_new_from_file(logo,NULL);
	about = gnome_about_new ("GLAME", 
				 VERSION, 
				 _("Copyright (C) 1999-2004 R. Guenther, A. Ehlert, J. Hirche, D. Kobras and others"),
				 _(
				   "This program is free software; you can redistribute it and/or modify "
				   "it under the terms of the GNU General Public License as published by "
				   "the Free Software Foundation; either version 2 of the License, or "
				   "(at your option) any later version.\n"
				   "This program is distributed in the hope that it will be useful, "
				   "but WITHOUT ANY WARRANTY; without even the implied warranty of "
				   "MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the "
				   "GNU General Public License for more details.\n"
				   "You should have received a copy of the GNU General Public License "
				   "along with this program; if not, write to the Free Software "
				   "Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA"),
				 authors,
				 documenters,
				 _("Daniel Kobras\nLaurent Georget\nBenno Senoner\nAllan Lyckegaard"),
				 log);
	gtk_object_set_data (GTK_OBJECT (about), "about", about);
	gtk_window_set_modal (GTK_WINDOW (about), FALSE);
	gtk_window_set_wmclass (GTK_WINDOW (about), "Glameabout", "Glame");
	gtk_window_set_position (GTK_WINDOW (about), GTK_WIN_POS_CENTER_ALWAYS);
	gtk_widget_show(about);
	return about;
}

/*
 * Real main and cleanup stuff.
 */

static void on_swapfile_panic(const char *msg)
{
	char message[1024];

	/* Tell the user what happened. */
	snprintf(message, 1023,
		 _("The GLAME swapfile subsystem is about to commit suicide.\n"
		 "The reason for this is:\n"
		 "    %s\n"
		 "The current pending libc error is:\n"
		 "    %s\n"
		 "Just restart GLAME after fixing the above (which may be\n"
		 "an internal GLAME error, too).\n\n"
		 "-- BYE BYE.\n"),
		 msg, strerror(errno));
	glame_error_dialog(message, NULL);

	/* Try to save the current gpsm tree. May even lock up. Ugh. */
	gpsm_sync();
}

static void resize_horiz_cb(GtkWidget *widget, GtkRequisition *req,
			    GtkWidget *window)
{
	static int last_width = 0, last_height = 0;
	if (last_width == req->width && last_height == req->height)
		return;
	last_width = req->width;
	last_height = req->height;
	gtk_window_set_default_size(GTK_WINDOW(window),
				    req->width + 10,
				    window->allocation.height);
}

static void gui_quit(GtkWidget *widget, gpointer data)
{
	/* This doesnt seem to destroy windows "correctly"
	 * - cleanup is still missing for Edit File... */
	gtk_main_quit();
}

static void gui_main()
{
	GtkWidget *dock, *scrollview;

	/* Init GUI dependend subsystems. */
	glame_accel_init();
	glame_waveeditgui_init();
	glame_filtereditgui_init();

	/* Register a swapfile panic handler. */
	swapfile_register_panic_handler(on_swapfile_panic);

	/* create swapfile gui - in a scrolled window */
	swapfile = glame_gltree_init(gpsm_root());
	if (!swapfile)
		return;
	scrollview = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrollview),
				       GTK_POLICY_NEVER,
				       GTK_POLICY_ALWAYS);
	gtk_scrolled_window_set_placement(GTK_SCROLLED_WINDOW(scrollview),
					  GTK_CORNER_TOP_RIGHT);
	gtk_scrolled_window_add_with_viewport(GTK_SCROLLED_WINDOW(scrollview),
					      swapfile);
	gtk_widget_show(swapfile);
	gtk_widget_show(scrollview);

	/* Create main window. */
	app = gnome_app_new ("glame0.7", NULL);
	gtk_object_set_data (GTK_OBJECT (app), "app", app);
	dock = GNOME_APP (app)->dock;
	gtk_widget_ref (dock);
	gtk_object_set_data_full (GTK_OBJECT (app), "dock", dock,
                                 (GtkDestroyNotify) gtk_widget_unref);
	gtk_widget_show (dock);
	gnome_app_create_menus (GNOME_APP (app), menubar_uiinfo);
	glame_appbar = gnome_appbar_new (TRUE, TRUE, GNOME_PREFERENCES_NEVER);
	gtk_widget_show (glame_appbar);
	gnome_app_set_statusbar (GNOME_APP (app), glame_appbar);
	gnome_app_install_menu_hints (GNOME_APP (app), menubar_uiinfo);

	/* Connect signals and insert swapfile gui into the main window. */
	gtk_signal_connect(GTK_OBJECT(app), "delete-event",
			   GTK_SIGNAL_FUNC(gui_quit), NULL);
	gnome_app_set_contents(GNOME_APP(app), scrollview);
	gtk_window_set_default_size(GTK_WINDOW(app), 300, 200);
	gtk_widget_show(app);

	/* Connect auto-horizontal-resize callback. */
	gtk_signal_connect(GTK_OBJECT(swapfile), "size_request",
			   (GtkSignalFunc)resize_horiz_cb, app);

	/* Pop up console. */
	glame_console_init();
	glame_console_printf("%s%s%s",
_("    GLAME version "), VERSION, _(", Copyright (C) 1999-2004 by\n"
"    Alexander Ehlert, Richard Guenther, Johannes Hirche,\n"
"    Daniel Kobras and others.\n"
"    GLAME comes with ABSOLUTELY NO WARRANTY. This is free software,\n"
"    and you are welcome to redistribute it under certain conditions.\n\n"));
#ifndef HAVE_LADSPA
	glame_console_printf("WARNING! This copy of GLAME was compiled without LADSPA plugin support\n");
#endif
#ifndef HAVE_LIBGLADE
	glame_console_printf("WARNING! This copy of GLAME was compiled without libglade support\n");
#endif

	/* Main event loop */
       	gtk_main();

	/* Cleanup after gtk - tear down GLAME midlayer/backends. */
	clipboard_empty();
	gpsm_close();
	/* glame_accel_sync(); -- disabled, until we get GUI support */

	/* Exit to guile here - no way back. */
}
