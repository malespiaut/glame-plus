/*
 * glame_network_window.h - a window of the network editor
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_NETWORK_WINDOW_H
#define _GLAME_NETWORK_WINDOW_H

#include <adwaita.h>
#include "filter.h"
#include "glame_network_view.h"
#include "gpsm.h"

/* Shows a network with a GlameNetworkView. Closes when the network is
 * deleted.
 *
 * Actions:
 * - "editor.run": runs the network, or stops it. Marks the nodes that fail.
 * - "editor.save": saves the network in its file, or asks for one
 * - "editor.save-as": asks for the name, the category and the file
 * - "editor.register": makes a plugin of the network
 * A network that is a node of another one can neither run alone, nor has it a
 * file: "editor.save-as" saves a copy. */
#define GLAME_TYPE_NETWORK_WINDOW (glame_network_window_get_type())
G_DECLARE_FINAL_TYPE(GlameNetworkWindow, glame_network_window,
		     GLAME, NETWORK_WINDOW, AdwApplicationWindow)

/* Opens a window for the network, or shows the one that it already has. Does
 * not take ownership of the network. parent is a widget in a window of the
 * application. */
void glame_network_window_open(GtkWidget *parent, filter_t *net);

/* Opens an editor that takes the network. Closing it asks first if the network
 * has changes that are not saved.
 *
 * filename is the file of the network, or NULL. tracks, or NULL, is a group of
 * the tracks that the network changes, which the window takes. Each run is then
 * an undo step of these tracks, and nobody can edit them meanwhile. */
void glame_network_window_edit(GtkWidget *parent, filter_t *net,
			       const char *filename, gpsm_grp_t *tracks);

/* Returns whether closing the window asks first. */
gboolean glame_network_window_unsaved(GlameNetworkWindow *self);

/* Returns the network editor that had the focus last, or NULL if none is open.
 */
GlameNetworkWindow *glame_network_window_active(void);

GlameNetworkView *glame_network_window_get_view(GlameNetworkWindow *self);

/* Returns the network, which belongs to the window or to another network. */
filter_t *glame_network_window_get_net(GlameNetworkWindow *self);

#endif
