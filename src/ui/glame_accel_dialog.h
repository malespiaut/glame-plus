/*
 * glame_accel_dialog.h - the dialog that shows and changes keyboard shortcuts
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_ACCEL_DIALOG_H
#define _GLAME_ACCEL_DIALOG_H

#include <adwaita.h>

#define GLAME_TYPE_ACCEL_DIALOG (glame_accel_dialog_get_type())
G_DECLARE_FINAL_TYPE(GlameAccelDialog, glame_accel_dialog, GLAME, ACCEL_DIALOG,
		     AdwDialog)

typedef enum {
	GLAME_ACCEL_READ_ONLY,
	GLAME_ACCEL_EDIT
} glame_accel_mode_t;

/* Shows the shortcuts of a scope, see glame_accel_scope_name(), or all of them
 * for "". Does nothing while the window has a dialog. */
void glame_accel_dialog_show(GtkWindow *window, const char *scope,
			     glame_accel_mode_t mode);

#endif
