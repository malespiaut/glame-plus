/*
 * glame_tree_actions.h - what the user can do with projects, groups and tracks
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_TREE_ACTIONS_H
#define _GLAME_TREE_ACTIONS_H

#include <gtk/gtk.h>
#include "glame_item.h"
#include "gpsm.h"

/* Returns a group with an action for each operation. Dialogs appear over the
 * widget, which must live as long as the actions. Use one group for each menu,
 * because an action needs the items that were current when its menu opened. */
GActionGroup *glame_tree_actions_new(GtkWidget *widget);

/* Call this when the menu opens. Enables the actions that apply. All use item,
 * but link and copy put source into target. Each can be NULL. */
void glame_tree_actions_update(GActionGroup *actions, GlameItem *item,
			       GlameItem *target, GlameItem *source);

/* Returns a new group with an empty left and right track. */
gpsm_grp_t *glame_new_stereo_group(const char *label);

#endif
