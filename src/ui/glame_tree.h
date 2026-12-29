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

/* Returns a new reference to the selected item, or NULL. */
GlameItem *glame_tree_get_selected(GlameTree *self);

/* Lets the user edit the name of the selected item in its row. Beeps if there
 * is none, or if it is a special group: the engine finds those by name. */
void glame_tree_rename(GlameTree *self);

/* Returns a new reference to the selected group. Returns NULL if none is
 * selected, or a special one, which only the engine fills. */
GlameItem *glame_tree_get_group(GlameTree *self);

#endif
