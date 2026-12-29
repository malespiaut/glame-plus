/*
 * glame_network_node.h - a filter in a GlameNetworkView
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_NETWORK_NODE_H
#define _GLAME_NETWORK_NODE_H

#include <adwaita.h>
#include "filter.h"

/* Shows the icon, the name and the ports of a filter in a network. Follows
 * changes of the filter, and leaves its parent when the filter is deleted. */
#define GLAME_TYPE_NETWORK_NODE (glame_network_node_get_type())
G_DECLARE_FINAL_TYPE(GlameNetworkNode, glame_network_node,
		     GLAME, NETWORK_NODE, GtkWidget)

GtkWidget *glame_network_node_new(filter_t *filter);

filter_t *glame_network_node_get_filter(GlameNetworkNode *self);

/* Shows the filter as it is now. For changes that only its network signals. */
void glame_network_node_sync(GlameNetworkNode *self);

/* The position is stored in the filter, and saved with the network. */
void glame_network_node_get_pos(GlameNetworkNode *self, double *x, double *y);
void glame_network_node_set_pos(GlameNetworkNode *self, double x, double y);

/* Returns whether widget, inside a node, is one of its ports. */
gboolean glame_network_node_is_port(GtkWidget *widget);

/* Hides the parameter values, until the pointer enters again. */
void glame_network_node_popdown(GlameNetworkNode *self);

#endif
