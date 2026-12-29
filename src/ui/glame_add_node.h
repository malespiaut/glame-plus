/*
 * glame_add_node.h - the dialog that chooses a filter for a network
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_ADD_NODE_H
#define _GLAME_ADD_NODE_H

#include <adwaita.h>

/* Lists all filters by category, and lets the user search. Emits "chosen" with
 * the plugin_t after it has closed. */
#define GLAME_TYPE_ADD_NODE (glame_add_node_get_type())
G_DECLARE_FINAL_TYPE(GlameAddNode, glame_add_node, GLAME, ADD_NODE, AdwDialog)

GlameAddNode *glame_add_node_new(void);

#endif
