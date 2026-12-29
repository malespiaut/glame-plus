/*
 * glame_redirect.h - the dialog that adds a port or a parameter to a network
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_REDIRECT_H
#define _GLAME_REDIRECT_H

#include <adwaita.h>
#include "filter.h"

/* Asks for a name, and gives the network of a node a port or a parameter that
 * leads to the one of the node. Closes when the node is deleted. */
#define GLAME_TYPE_REDIRECT (glame_redirect_get_type())
G_DECLARE_FINAL_TYPE(GlameRedirect, glame_redirect, GLAME, REDIRECT, AdwDialog)

GlameRedirect *glame_redirect_new_port(filter_port_t *port);

/* Lets the user choose one of the parameters, or all of them. The filter must
 * have one that glame_param_new() can show. */
GlameRedirect *glame_redirect_new_param(filter_t *filter);

#endif
