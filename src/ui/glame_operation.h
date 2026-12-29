/*
 * glame_operation.h - the operations on a selection or a whole group
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_OPERATION_H
#define _GLAME_OPERATION_H

#include <adwaita.h>
#include "gpsm.h"

/* The dialog of an operation that needs input. Closing it cancels what runs,
 * and changes nothing. */
#define GLAME_TYPE_OPERATION (glame_operation_get_type())
G_DECLARE_FINAL_TYPE(GlameOperation, glame_operation, GLAME, OPERATION,
		     AdwDialog)

/* Fills the menu with all operations. These are normalize, mixer, resample, and
 * all plugins with PLUGIN_GPSMOP. The target of the action is the name of the
 * plugin. */
void glame_operation_fill_menu(GMenu *menu, const char *action);

/* The operation has no range, so it needs all tracks that belong together. */
gboolean glame_operation_takes_all(const char *plugin);

/* The length of an item that may change until the operation starts. */
#define GLAME_WHOLE_ITEM -1

/* Runs an operation, or first shows its dialog over the parent. While it runs,
 * nobody can edit the tracks in any wave editor. If the parent is in a wave
 * editor, that shows the progress. The item may be destroyed afterwards. */
void glame_operation_start(GtkWidget *parent, const char *plugin,
			   gpsm_item_t *item, long start, long length);

#endif
