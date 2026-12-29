/*
 * glame_param.h - rows that show and change filter parameters
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_PARAM_H
#define _GLAME_PARAM_H

#include <adwaita.h>
#include "filter.h"

/* Returns an AdwPreferencesRow with the control that suits the hints and the
 * type of the parameter. Returns NULL for a parameter that is hidden or that
 * the user cannot edit.
 *
 * The row shows each new value, whoever sets it. If the parameter refuses a
 * value, the row shows the old one again. A text field first marks what is
 * refused, until it loses the focus.
 *
 * When the parameter is deleted, the row leaves its AdwPreferencesGroup. In
 * another container, such as an AdwExpanderRow, it stays, but does nothing. */
GtkWidget *glame_param_new(filter_param_t *param);

/* Returns whether glame_param_new() has a row for the parameter. */
gboolean glame_param_is_editable(filter_param_t *param);

/* Returns whether one of the parameters has a row. */
gboolean glame_param_has_rows(filter_paramdb_t *db);

/* Gives dest the value of source, which has the same type, and the points of
 * its curve. Returns -1 if dest refuses it. */
int glame_param_copy(filter_param_t *dest, filter_param_t *source);

/* Returns an AdwPreferencesGroup with a row for each parameter. */
GtkWidget *glame_param_panel_new(filter_paramdb_t *db);

#endif
