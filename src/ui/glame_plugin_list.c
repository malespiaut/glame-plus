/*
 * glame_plugin_list.c - a list of filters by category, with a search field
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <glib/gi18n.h>
#include "glame_plugin_list.h"

plugin_t *glame_plugin_list_get(GtkListBoxRow *row)
{
	return g_object_get_data(G_OBJECT(row), "plugin");
}

const char *glame_plugin_title(plugin_t *plugin)
{
	const char *label = plugin_query(plugin, PLUGIN_LABEL);

	return label ? label : plugin_name(plugin);
}

static const char *row_category(GtkListBoxRow *row)
{
	const char *category = plugin_query(glame_plugin_list_get(row),
					    PLUGIN_CATEGORY);

	return category ? category : _("Other");
}

static int compare_rows(GtkListBoxRow *a, GtkListBoxRow *b, gpointer data)
{
	int order = g_ascii_strcasecmp(row_category(a), row_category(b));

	return order ? order : g_ascii_strcasecmp(
		glame_plugin_title(glame_plugin_list_get(a)),
		glame_plugin_title(glame_plugin_list_get(b)));
}

static gboolean matches_search(GtkListBoxRow *row, gpointer search)
{
	const char *text = gtk_editable_get_text(search);
	plugin_t *plugin = glame_plugin_list_get(row);
	const char *help = plugin_query(plugin, PLUGIN_DESCRIPTION);
	char *all = g_strjoin(" ", glame_plugin_title(plugin),
			      plugin_name(plugin), row_category(row),
			      help ? help : "", NULL);
	gboolean matches = !*text || g_str_match_string(text, all, TRUE);

	g_free(all);

	return matches;
}

/* Puts the category above its first filter. */
static void update_header(GtkListBoxRow *row, GtkListBoxRow *before,
			  gpointer data)
{
	const char *category = row_category(row);
	GtkWidget *label;

	if (before
	    && g_ascii_strcasecmp(category, row_category(before)) == 0) {
		gtk_list_box_row_set_header(row, NULL);
		return;
	}
	label = gtk_label_new(category);
	gtk_label_set_xalign(GTK_LABEL(label), 0.0);
	gtk_widget_add_css_class(label, "heading");
	gtk_widget_set_margin_top(label, 18);
	gtk_widget_set_margin_bottom(label, 6);
	gtk_widget_set_margin_start(label, 12);
	gtk_list_box_row_set_header(row, label);
}

void glame_plugin_list_init(GtkListBox *list, GtkEditable *search)
{
	gtk_list_box_set_sort_func(list, compare_rows, NULL, NULL);
	gtk_list_box_set_filter_func(list, matches_search, search, NULL);
	gtk_list_box_set_header_func(list, update_header, NULL, NULL);
	/* "search-changed" comes later, but Enter must not take a filter that
	 * does not match. */
	g_signal_connect_object(search, "changed",
				G_CALLBACK(gtk_list_box_invalidate_filter),
				list, G_CONNECT_SWAPPED);
}

void glame_plugin_list_add(GtkListBox *list, plugin_t *plugin)
{
	const char *help = plugin_query(plugin, PLUGIN_DESCRIPTION);
	GtkWidget *row = adw_action_row_new();

	g_object_set_data(G_OBJECT(row), "plugin", plugin);
	adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row), FALSE);
	adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row),
				      glame_plugin_title(plugin));
	adw_action_row_set_subtitle(ADW_ACTION_ROW(row), help ? help : "");
	gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), TRUE);
	gtk_list_box_append(list, row);
}

plugin_t *glame_plugin_list_first(GtkListBox *list)
{
	GtkListBoxRow *row;
	int i;

	for (i = 0; (row = gtk_list_box_get_row_at_index(list, i)); i++) {
		if (gtk_widget_get_child_visible(GTK_WIDGET(row))) {
			return glame_plugin_list_get(row);
		}
	}

	return NULL;
}
