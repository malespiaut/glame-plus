/*
 * glame_network_view.h - a canvas with the nodes and pipes of a network
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_NETWORK_VIEW_H
#define _GLAME_NETWORK_VIEW_H

#include <adwaita.h>
#include "filter.h"

/* Shows each node of the network as a GlameNetworkNode, which the user can
 * drag, and each pipe as a GlameNetworkPipe. Dragging from port to port adds a
 * pipe. Follows changes of the network. Put it into a GtkScrolledWindow. The
 * values of its adjustments are the position in the network that is shown at
 * the top left, times the zoom, which can be negative.
 *
 * Selected nodes have GTK_STATE_FLAG_SELECTED. A click selects a node and what
 * is in its group, Shift or Ctrl and a click adds or removes it, and dragging
 * from free space selects all nodes in a box.
 *
 * Actions for the child with the focus:
 * - "network.connect": connects a port to the next one that gets this action,
 *   or selects only this node
 * - "network.toggle": adds the node to the selection, or removes it
 * - "network.delete": deletes the pipe, or without one the selection
 *
 * Actions for the selection, which do nothing without one:
 * - "network.copy": copies the nodes and the pipes between them, for all views
 * - "network.delete-selection": deletes the nodes
 * - "network.group", "network.ungroup": lets nodes move as one
 * - "network.collapse": puts two or more nodes into a new network
 * - "network.expand": replaces a single network with its nodes
 *
 * Other actions:
 * - "network.paste": puts the copy at the pointer, or into the middle
 * - "network.zoom-in", "network.zoom-out": so does Ctrl and the mouse wheel
 * - "network.view-all": centers all nodes, smaller if they do not fit */
#define GLAME_TYPE_NETWORK_VIEW (glame_network_view_get_type())
G_DECLARE_FINAL_TYPE(GlameNetworkView, glame_network_view,
		     GLAME, NETWORK_VIEW, GtkWidget)

/* Does not take ownership of the network. Once the network is deleted, the
 * view is empty. */
GtkWidget *glame_network_view_new(filter_t *net);

/* Call this after the network has run, or after its errors are cleared. Marks
 * the nodes that have failed, shows their errors, and gives one of them the
 * focus. Returns FALSE if there are none. */
gboolean glame_network_view_show_error(GlameNetworkView *self);

gboolean glame_network_view_selected(GlameNetworkView *self,
				     filter_t *node);

/* Shows the nodes factor times as large, within the limits of the zoom. */
void glame_network_view_zoom_by(GlameNetworkView *self, double factor);

/* Shows changes of the network that sent no signal. */
void glame_network_view_redraw(GlameNetworkView *self);

/* Returns the network with the copied nodes, or NULL. All views share it. */
filter_t *glame_network_get_clipboard(void);

/* Takes the network. */
void glame_network_set_clipboard(filter_t *net);

#endif
