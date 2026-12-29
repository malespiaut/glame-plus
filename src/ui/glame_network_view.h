/*
 * glame_network_view.h - a canvas with the nodes of a filter network
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_NETWORK_VIEW_H
#define _GLAME_NETWORK_VIEW_H

#include <adwaita.h>
#include "filter.h"

/* Shows each node of the network as a GlameNetworkNode, which the user can
 * drag. Follows changes of the network. Put it into a GtkScrolledWindow. The
 * values of its adjustments are the position in the network that is shown at
 * the top left, which can be negative. */
#define GLAME_TYPE_NETWORK_VIEW (glame_network_view_get_type())
G_DECLARE_FINAL_TYPE(GlameNetworkView, glame_network_view,
		     GLAME, NETWORK_VIEW, GtkWidget)

/* Does not take ownership of the network. Once the network is deleted, the
 * view is empty. */
GtkWidget *glame_network_view_new(filter_t *net);

#endif
