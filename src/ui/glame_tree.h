/*
 * glame_tree.h - the projects, groups and tracks of the main window
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_TREE_H
#define _GLAME_TREE_H

#include <adwaita.h>
#include "glame_item.h"

#define GLAME_TYPE_TREE (glame_tree_get_type())
G_DECLARE_FINAL_TYPE(GlameTree, glame_tree, GLAME, TREE, AdwBin)

/* Shows what is in root, and follows its changes. */
void glame_tree_set_root(GlameTree *self, gpsm_grp_t *root);

/* Lets the user edit the name of the selected item in its row. Beeps if there
 * is none, or if it is a special group: the engine finds those by name. */
void glame_tree_rename(GlameTree *self);

/* Both return a new reference, or NULL. The focus is on the selected row, until
 * the user moves it with Ctrl and an arrow key. If the focus has left the tree,
 * this is the last row that had it. */
GlameItem *glame_tree_get_selected(GlameTree *self);
GlameItem *glame_tree_get_focused(GlameTree *self);

/* The menu for an item. It needs the actions of glame_tree_actions_new() with
 * the prefix "tree". */
GMenuModel *glame_tree_get_item_menu(GlameTree *self);

/* Returns a new reference to the selected group. Returns NULL if none is
 * selected, or a special one, which only the engine fills. */
GlameItem *glame_tree_get_group(GlameTree *self);

/* Where an item goes, relative to another one. */
typedef enum {
	GLAME_PLACE_BEFORE,
	GLAME_PLACE_INTO,	/* at the end of a group */
	GLAME_PLACE_AFTER
} glame_place_t;

/* Remembers the selected item for glame_tree_paste(). It stays where it is
 * until then. Beeps if there is none, or if it is a special group. */
void glame_tree_cut(GlameTree *self);

/* Moves the item from glame_tree_cut() to a place relative to the selected
 * one, for a track after it instead of into it. Beeps if gpsm does not allow
 * that, or if it would change nothing. */
void glame_tree_paste(GlameTree *self, glame_place_t place);

#endif
