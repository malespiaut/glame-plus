/*
 * gltree.cpp
 *
 * $Id: gltree.c,v 1.11 2006/03/07 20:26:09 ochonpaul Exp $
 *
 * Copyright (C) 2003, 2004 Johannes Hirche, Richard Guenther, Laurent Georget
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
#include "gltree.h"
#include "waveeditgui.h"
#include "util/glame_gui_utils.h"
#include "glscript.h"


/* Forwards.  */
static gboolean click_cb(GtkWidget * treeview, GdkEventButton * event,
			 gpointer userdata);
static void edit_wave_cb(GtkWidget *, gpointer);
static void export_cb(GtkWidget *bla, gpointer treeview); 


/* Global statics.  */
static GtkTreeView *gltree_tree = NULL;
static GlameGpsmStore *gltree_store = NULL;
static GtkTreeIter gltree_iter;

GtkWidget *glame_gltree_init(gpsm_grp_t *newroot)
{
	GtkTreeSelection *selection;
	GtkCellRenderer *renderer;
	GtkTreeViewColumn *column;

	// only ever have one of us
	if (gltree_tree)
		abort();

	gltree_store = glame_gpsm_store_new(newroot);
	gltree_tree = GTK_TREE_VIEW(gtk_tree_view_new_with_model(GTK_TREE_MODEL(gltree_store)));
	
	renderer = gtk_cell_renderer_text_new();
	column = gtk_tree_view_column_new_with_attributes(_("Label"),
							  renderer,
							  "text", GPSM_STORE_LABEL,
							  NULL);
	gtk_tree_view_append_column(GTK_TREE_VIEW(gltree_tree), column);
	column = gtk_tree_view_column_new_with_attributes(_("Size"),
							  renderer,
							  "text", GPSM_STORE_SIZE,
							  NULL);
	gtk_tree_view_append_column(GTK_TREE_VIEW(gltree_tree), column);
	column = gtk_tree_view_column_new_with_attributes(_("Tracks"),
							  renderer,
							  "text", GPSM_STORE_NRTRACKS,
							  NULL);
	gtk_tree_view_append_column(GTK_TREE_VIEW(gltree_tree), column);
	column = gtk_tree_view_column_new_with_attributes(_("Duration"),
							  renderer,
							  "text", GPSM_STORE_TRACK_DURATION,
							  NULL);
	gtk_tree_view_append_column(GTK_TREE_VIEW(gltree_tree), column);
	column = gtk_tree_view_column_new_with_attributes(_("Rate"),
							  renderer,
							  "text", GPSM_STORE_TRACK_SR,
							  NULL);
	gtk_tree_view_append_column(GTK_TREE_VIEW(gltree_tree), column);
	// single selections (for now)
	selection = gtk_tree_view_get_selection(GTK_TREE_VIEW(gltree_tree));
	gtk_tree_selection_set_mode(selection, GTK_SELECTION_SINGLE);

	// show the header(s)
	gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(gltree_tree), TRUE);

	g_signal_connect(gltree_tree, "button-press-event",
			 (GCallback)click_cb, NULL);

	return GTK_WIDGET(gltree_tree);
}

/* Menu event - Apply operation. */
static void applyop_cb(GtkWidget *bla, plugin_t *plugin)
{
	gpsmop_func_t operation;
	GtkTreeIter *iter = &gltree_iter;
	gpsm_item_t *item;

	item = glame_gpsm_store_get_item(iter);

	if (!(operation = (gpsmop_func_t)plugin_query(plugin, PLUGIN_GPSMOP))) {
		DPRINTF("No such operation %s\n", plugin_name(plugin));
		return;
	}
	DPRINTF("Executing operation %s on %s [%li, %li[\n",
		plugin_name(plugin), gpsm_item_label(item),
		(long)0, (long)gpsm_item_hsize(item));

	if (operation(item, 0, gpsm_item_hsize(item)) == -1)
		glame_error_dialog(_("Error executing"), NULL);

	DPRINTF("%s finished.\n", plugin_name(plugin));
	// deselect_all(active_);
}


static int choose_ops(plugin_t *plugin)
{
	/* Only use filters, hide Import */
	if (!plugin_query(plugin, PLUGIN_GPSMOP)
	    || strcmp(plugin_name(plugin), "import") == 0)
		return 0;

	return 1;
}

static void heading_from_label(gchar *heading, const char *label, int size)
{
	if (strlen(label) >= size) {
		strncpy(heading, label, size-4);
		memset(&heading[size-4], '.', 3);
		heading[size-1] = '\0';
	} else
		strcpy(heading, label);
}

void
view_swfile_popup_menu(GtkWidget * treeview, GdkEventButton * event,
		       gpointer which)
{
        GtkWidget *menu, *menuitem, *op_menu;
	gchar heading[24];

	menu = gtk_menu_new();

	heading_from_label(heading, gpsm_item_label(glame_gpsm_store_get_item(which)), 24);
	menuitem = gtk_menu_item_new_with_label(heading);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), menuitem);

	menuitem = gtk_separator_menu_item_new();
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), menuitem);

	menuitem = gtk_menu_item_new_with_label(_("Edit"));
	g_signal_connect(menuitem, "activate",
			 (GCallback) edit_wave_cb, which);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), menuitem);

	menuitem = gtk_separator_menu_item_new();
	gtk_menu_shell_append(GTK_MENU_SHELL(menu),menuitem );

	menuitem = gtk_menu_item_new_with_label(_("Apply Operation"));
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), menuitem);

	op_menu = GTK_WIDGET(glame_gui_build_plugin_menu(choose_ops, applyop_cb));
	gtk_menu_item_set_submenu (GTK_MENU_ITEM(menuitem) , op_menu);

	menuitem = gtk_separator_menu_item_new();
	gtk_menu_shell_append(GTK_MENU_SHELL(menu),menuitem );

	menuitem = gtk_menu_item_new_with_label(_("Export..."));
	g_signal_connect(menuitem, "activate",
			 (GCallback) export_cb, which);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), menuitem);

	gtk_widget_show_all(menu);

	/* Note: event can be NULL here when called from view_onPopupMenu;
	 *  gdk_event_get_time() accepts a NULL argument */
	gtk_menu_popup(GTK_MENU(menu), NULL, NULL, NULL, NULL,
		       (event != NULL) ? event->button : 0,
		       gdk_event_get_time((GdkEvent *) event));

}

void
view_grp_popup_menu(GtkWidget * treeview, GdkEventButton * event,
		    gpointer which)
{
	GtkWidget *menu, *menuitem, *op_menu;
	gchar heading[24];

	menu = gtk_menu_new();

	heading_from_label(heading, gpsm_item_label(glame_gpsm_store_get_item(which)), 24);
	menuitem = gtk_menu_item_new_with_label(heading);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), menuitem);
	
	menuitem = gtk_separator_menu_item_new();
	gtk_menu_shell_append(GTK_MENU_SHELL(menu),menuitem );

	menuitem = gtk_menu_item_new_with_label(_("Edit"));
	g_signal_connect(menuitem, "activate",
			 (GCallback) edit_wave_cb, which);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), menuitem);

	menuitem = gtk_separator_menu_item_new();
	gtk_menu_shell_append(GTK_MENU_SHELL(menu),menuitem );

	menuitem = gtk_menu_item_new_with_label(_("Apply Operation"));
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), menuitem);

	op_menu = GTK_WIDGET(glame_gui_build_plugin_menu(choose_ops, applyop_cb));
	gtk_menu_item_set_submenu (GTK_MENU_ITEM(menuitem) , op_menu);

	menuitem = gtk_separator_menu_item_new();
	gtk_menu_shell_append(GTK_MENU_SHELL(menu),menuitem );
	
	menuitem = gtk_menu_item_new_with_label(_("Export..."));
	g_signal_connect(menuitem, "activate",
			 (GCallback) export_cb, which);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), menuitem);

	gtk_widget_show_all(menu);

	/* Note: event can be NULL here when called from view_onPopupMenu;
	 *  gdk_event_get_time() accepts a NULL argument */
	gtk_menu_popup(GTK_MENU(menu), NULL, NULL, NULL, NULL,
		       (event != NULL) ? event->button : 0,
		       gdk_event_get_time((GdkEvent *) event));

}


static gboolean
click_cb(GtkWidget * treeview, GdkEventButton * event, gpointer userdata)
{
	GtkTreeModel *model = GTK_TREE_MODEL(gltree_store);
	GtkTreePath *path;
	gpsm_item_t *item = NULL;
	GtkTreeSelection *selection;

	selection = gtk_tree_view_get_selection(GTK_TREE_VIEW(treeview));

	/* Get tree path for row that was clicked */
	gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(treeview),
				      (int) event->x, (int) event->y,
				      &path, NULL, NULL, NULL);
	if (!path)
		return FALSE;

	if (gtk_tree_model_get_iter(model, &gltree_iter, path))
	  item = glame_gpsm_store_get_item(&gltree_iter);
	gtk_tree_path_free(path);
	if (!item)
		return FALSE;

	// double click
	if (event->type == GDK_2BUTTON_PRESS && event->button == 1) {
		edit_wave_cb(NULL, &gltree_iter);
		return TRUE;
	}
	// single click with the right mouse button 
	else if (event->type == GDK_BUTTON_PRESS && event->button == 3) {
		if (GPSM_ITEM_IS_SWFILE(item))
			view_swfile_popup_menu(treeview, event, &gltree_iter);
		else if (GPSM_ITEM_IS_GRP(item))
		        view_grp_popup_menu(treeview, event, &gltree_iter);
		return TRUE;
	}

	return FALSE;
}


static void
edit_wave_cb(GtkWidget *widget, gpointer which)
{
	GtkTreeIter *iter = (GtkTreeIter *)which;
	GtkTreeModel *model = GTK_TREE_MODEL(gltree_store);
	gchar *label;
	gpsm_item_t *item;
	WaveeditGui *we;

	item = glame_gpsm_store_get_item(iter);
	gtk_tree_model_get(model, iter, GPSM_STORE_LABEL, &label, -1);

	if (GPSM_ITEM_IS_GRP (item) && gpsm_grp_nritems (item) == 0){
		glame_error_dialog (_("You need to add some tracks to the project."), NULL);
		return;
	}

	we = glame_waveedit_gui_new(label, item);
	if (!we) {
		glame_error_dialog(_("Cannot open wave editor."), NULL);
		return;
	}
	gtk_quit_add_destroy(1, GTK_OBJECT(we));
	gtk_widget_show_all(GTK_WIDGET(we));
}


static void export_cb(GtkWidget *menu, gpointer which)
{
	GtkTreeIter *iter = (GtkTreeIter *)which;
        gpsm_item_t *item;

	item = glame_gpsm_store_get_item(iter);
	gnome_dialog_run_and_close(glame_export_dialog(item, NULL));
}
