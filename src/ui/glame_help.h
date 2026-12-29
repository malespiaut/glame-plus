/*
 * glame_help.h - opens the manual
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_HELP_H
#define _GLAME_HELP_H

#include <adwaita.h>

/* Opens a node of the manual, for example "Echo". If that fails, calls failed
 * later with widget and a message. widget must be in a window. */
void glame_help_open(GtkWidget *widget, const char *node,
		     void (*failed)(GtkWidget *widget, const char *error));

#endif
