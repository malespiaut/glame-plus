/*
 * glame_accel_script.c - Scheme procedures for keyboard shortcuts
 *
 * Copyright (C) 2001, 2002 Richard Guenther
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <stdlib.h>
#include "glame_accel_dialog.h"
#include "glame_accel_script.h"
#include "glame_window.h"
#include "glscript.h"

/* Returns #f if there is no window for the dialog. */
static SCM gls_accel_edit_dialog(SCM s_scope, SCM s_edit)
{
	const char *caller = "glame-accel-edit-dialog";
	GApplication *app = g_application_get_default();
	GtkWindow *window;
	char *scope;

	SCM_ASSERT(scm_is_string(s_scope), s_scope, SCM_ARG1, caller);
	SCM_ASSERT(scm_is_bool(s_edit), s_edit, SCM_ARG2, caller);
	window = app ? gtk_application_get_active_window(GTK_APPLICATION(app))
		: NULL;
	if (!window) {
		return SCM_BOOL_F;
	}
	scope = scm_to_utf8_string(s_scope);
	glame_accel_dialog_show(window, scope, scm_is_true(s_edit)
				? GLAME_ACCEL_EDIT : GLAME_ACCEL_READ_ONLY);
	free(scope);

	return SCM_UNSPECIFIED;
}

/* Returns the selected item of the project window, or #f. */
static SCM gls_swapfilegui_active_item(void)
{
	GApplication *app = g_application_get_default();
	GList *window = app ? gtk_application_get_windows(GTK_APPLICATION(app))
		: NULL;
	GlameItem *item;
	gpsm_item_t *gpsm;

	while (window && !GLAME_IS_WINDOW(window->data)) {
		window = window->next;
	}
	item = window ? glame_window_get_selected(window->data) : NULL;
	gpsm = item ? glame_item_get_gpsm(item) : NULL;
	g_clear_object(&item);

	return gpsm ? gpsmitem2scm(gpsm) : SCM_BOOL_F;
}

void glame_accel_script_init(void)
{
	scm_c_define_gsubr("glame-accel-edit-dialog", 2, 0, 0,
			   gls_accel_edit_dialog);
	scm_c_define_gsubr("swapfilegui-active-item", 0, 0, 0,
			   gls_swapfilegui_active_item);
}
