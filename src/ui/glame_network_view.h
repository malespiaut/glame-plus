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
 * the top left, which can be negative.
 *
 * Actions, for the child with the focus:
 * - "network.connect": connects a port to the next one that gets this action
 * - "network.delete": deletes a pipe */
#define GLAME_TYPE_NETWORK_VIEW (glame_network_view_get_type())
G_DECLARE_FINAL_TYPE(GlameNetworkView, glame_network_view,
		     GLAME, NETWORK_VIEW, GtkWidget)

/* Does not take ownership of the network. Once the network is deleted, the
 * view is empty. */
GtkWidget *glame_network_view_new(filter_t *net);

#endif
