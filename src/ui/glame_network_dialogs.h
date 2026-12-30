/*
 * glame_network_dialogs.h - dialogs of the network editor
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_NETWORK_DIALOGS_H
#define _GLAME_NETWORK_DIALOGS_H

#include <adwaita.h>
#include "filter.h"

/* The name of the page about the filter, for glame_help_open(). */
const char *glame_filter_help(filter_t *filter);

/* Each of these shows a dialog over parent, a widget in a window with the action
 * of glame_help_bind(). The dialogs follow the network, and close when what they
 * show is deleted. */

/* The parameters of one or more filters. If all are of the same type, there is
 * one set of controls, and each change applies to all of them. */
void glame_show_node_params(GtkWidget *parent, GPtrArray *filters);

/* The parameters at one end of a pipe. */
void glame_show_pipe_params(GtkWidget *parent, filter_pipe_t *pipe,
			    filter_paramdb_t *params, const char *title);

/* The description of a filter, its ports and its parameters. */
void glame_show_node_about(GtkWidget *parent, filter_t *filter);

/* The ports and parameters that a network offers as its own, to delete. */
void glame_show_network_params(GtkWidget *parent, filter_t *net);

void glame_show_error(GtkWidget *parent, const char *text);

/* Closes the dialog at the signal deleted of the emitter, which announces that
 * something in the dialog goes away. */
void glame_dialog_close_at(AdwDialog *dialog, glsig_emitter_t *emitter,
			   long deleted);

#endif
