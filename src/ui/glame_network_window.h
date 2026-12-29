/*
 * glame_network_window.h - a window of the network editor
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_NETWORK_WINDOW_H
#define _GLAME_NETWORK_WINDOW_H

#include <adwaita.h>
#include "filter.h"

/* Shows a network with a GlameNetworkView. Closes when the network is
 * deleted. */
#define GLAME_TYPE_NETWORK_WINDOW (glame_network_window_get_type())
G_DECLARE_FINAL_TYPE(GlameNetworkWindow, glame_network_window,
		     GLAME, NETWORK_WINDOW, AdwApplicationWindow)

/* Opens a window for the network, or shows the one that it already has. Does
 * not take ownership of the network. parent is a widget in a window of the
 * application. */
void glame_network_window_open(GtkWidget *parent, filter_t *net);

#endif
