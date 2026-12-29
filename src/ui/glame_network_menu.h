/*
 * glame_network_menu.h - the context menus of a GlameNetworkView
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_NETWORK_MENU_H
#define _GLAME_NETWORK_MENU_H

#include <gio/gio.h>
#include "filter.h"

/* The entries are the actions of GlameNetworkView. They leave out what is never
 * possible with the node or the pipe. Free the menus with g_object_unref(). */
GMenuModel *glame_canvas_menu_new(void);
GMenuModel *glame_node_menu_new(filter_t *filter, int n_selected);
GMenuModel *glame_port_menu_new(void);
GMenuModel *glame_pipe_menu_new(filter_pipe_t *pipe);

#endif
