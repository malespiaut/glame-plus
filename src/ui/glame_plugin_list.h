/*
 * glame_plugin_list.h - a list of filters by category, with a search field
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_PLUGIN_LIST_H
#define _GLAME_PLUGIN_LIST_H

#include <adwaita.h>
#include "glplugin.h"

/* Sorts the rows of an empty list by category, with a heading for each one, and
 * lets it show only what matches the text in search. */
void glame_plugin_list_init(GtkListBox *list, GtkEditable *search);

void glame_plugin_list_add(GtkListBox *list, plugin_t *plugin);

/* Returns the plugin of a row. */
plugin_t *glame_plugin_list_get(GtkListBoxRow *row);

/* Returns the first plugin that matches the search, or NULL. */
plugin_t *glame_plugin_list_first(GtkListBox *list);

/* Returns the label of a plugin, or its name if it has none. */
const char *glame_plugin_title(plugin_t *plugin);

#endif
