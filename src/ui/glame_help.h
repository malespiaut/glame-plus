/*
 * glame_help.h - opens the manual
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_HELP_H
#define _GLAME_HELP_H

#include <adwaita.h>

/* Opens the page of a node in doc/glame.texi, for example "Audio I/O". If that
 * fails, says so in a dialog. widget must be in a window. */
void glame_help_open(GtkWidget *widget, const char *node);

/* Adds the action "help.open", which takes the name of any node. */
void glame_help_install(GtkWidgetClass *widget_class);

/* The same, and F1 opens the node. Windows with shortcuts of the user bind F1
 * with glame_accel_bind_to() instead. */
void glame_help_bind(GtkWidgetClass *widget_class, const char *node);

#endif
