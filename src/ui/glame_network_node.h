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
 * changes of the filter, and leaves its parent when the filter is deleted.
 * Emits "changed" after it followed a change, for example of the ports. */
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

/* Returns the port that widget, inside a node, shows, or NULL. */
filter_port_t *glame_network_node_get_port(GtkWidget *widget);

/* Returns the widget that shows port, or NULL. It stays the same as long as
 * the port exists. */
GtkWidget *glame_network_node_find_port(GlameNetworkNode *self,
					filter_port_t *port);

/* How long a message at a node or a pipe shows. */
#define GLAME_NETWORK_MESSAGE_SECONDS 5

/* Shows a message at a widget inside the node for some seconds. */
void glame_network_node_show_text(GlameNetworkNode *self, GtkWidget *widget,
				  const char *text);

/* Shows for some seconds why the filter has failed. Returns FALSE if it has
 * not. */
gboolean glame_network_node_show_error(GlameNetworkNode *self);

/* Hides the message or the parameter values, until the pointer enters again. */
void glame_network_node_popdown(GlameNetworkNode *self);

/* Returns whether the network offers this port as its own. */
gboolean glame_network_is_external(filter_port_t *port);

/* Returns whether the user must not change the parameters of the filter. */
gboolean glame_network_is_immutable(filter_t *filter);

/* Appends text, which can have any encoding. */
void glame_network_append_text(GString *string, const char *text);

/* Returns the value of a parameter for the user. Free it with g_free(). */
char *glame_network_value_text(filter_param_t *param);

/* Appends a line with the name and the value of a parameter. */
void glame_network_append_value(GString *text, filter_param_t *param);

#endif
