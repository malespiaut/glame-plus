/*
 * glame_network_pipe.h - a connection in a GlameNetworkView
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_NETWORK_PIPE_H
#define _GLAME_NETWORK_PIPE_H

#include <adwaita.h>
#include "filter.h"

/* Draws a pipe as a curve, and shows its parameters while the pointer rests on
 * it. The selected pipe is the one with the focus. Where pipes cross, the
 * pointer is on the nearest one. */
#define GLAME_TYPE_NETWORK_PIPE (glame_network_pipe_get_type())
G_DECLARE_FINAL_TYPE(GlameNetworkPipe, glame_network_pipe,
		     GLAME, NETWORK_PIPE, GtkWidget)

/* The parent removes the widget when the pipe is deleted. */
GtkWidget *glame_network_pipe_new(filter_pipe_t *pipe);

filter_pipe_t *glame_network_pipe_get_pipe(GlameNetworkPipe *self);

/* Reads again which ports the pipe connects. */
void glame_network_pipe_sync(GlameNetworkPipe *self);

/* Allocates the widget for a curve from start to end, which are points in the
 * parent. */
void glame_network_pipe_place(GlameNetworkPipe *self,
			      const graphene_point_t *start,
			      const graphene_point_t *end);

/* Shows a message at the pipe for some seconds, or until the pointer enters or
 * leaves it. */
void glame_network_pipe_show_text(GlameNetworkPipe *self, const char *text);

/* The curve of a pipe from an output at start to an input at end. */
GskPath *glame_network_pipe_curve(const graphene_point_t *start,
				  const graphene_point_t *end);

#endif
