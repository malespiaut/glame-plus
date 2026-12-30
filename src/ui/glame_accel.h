/*
 * glame_accel.h - keyboard shortcuts that run Scheme code
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_ACCEL_H
#define _GLAME_ACCEL_H

#include <adwaita.h>

/* The kinds of windows. Each has its own shortcuts. */
typedef enum {
	GLAME_ACCEL_PROJECT,
	GLAME_ACCEL_WAVE,
	GLAME_ACCEL_NETWORK,
	GLAME_ACCEL_N_SCOPES
} glame_accel_scope_t;

/* The modifiers that count, unless a file says something else. */
#define GLAME_ACCEL_MASK (GDK_SHIFT_MASK | GDK_CONTROL_MASK | GDK_ALT_MASK)

typedef struct {
	guint key;
	guint state;		/* the modifiers that must be pressed */
	guint mask;		/* the modifiers that count */
	char *desc;		/* or NULL */
	char *code;		/* Scheme */
} glame_accel_t;

glame_accel_t *glame_accel_copy(const glame_accel_t *accel);
void glame_accel_free(glame_accel_t *accel);

/* Returns TRUE if there is a key press that fits both. */
gboolean glame_accel_overlap(const glame_accel_t *a, const glame_accel_t *b);

/* The name of the scope in the files. */
const char *glame_accel_scope_name(glame_accel_scope_t scope);

/* Reads the default shortcuts and ~/.glame-accels. Returns what is wrong with
 * that file, or NULL. The rest of it is used. */
char *glame_accel_load(void);

/* The GtkShortcuts of all windows of a kind. It changes when the user changes
 * them. */
GListModel *glame_accel_get_list(glame_accel_scope_t scope);
const glame_accel_t *glame_accel_get(GtkShortcut *shortcut);

/* Changes ~/.glame-accels and all windows. Without old, this adds a shortcut.
 * Without new, it removes one. The new one replaces those with the same key.
 * Returns FALSE and changes nothing if the file cannot be written. */
gboolean glame_accel_change(glame_accel_scope_t scope, const glame_accel_t *old,
			    const glame_accel_t *new, GError **error);

/* Removes all changes of the user. What GLAME does not know stays in the
 * file. */
gboolean glame_accel_reset(glame_accel_scope_t scope, GError **error);

/* Binds a key to an action of the widget. The user cannot change that, but can
 * use the key for something else. Without an action, this only remembers that
 * the widget uses the key. */
void glame_accel_bind(GtkWidgetClass *widget_class, glame_accel_scope_t scope,
		      guint key, GdkModifierType modifiers, const char *action);

/* The same for an action that takes a string. The strings must be static. */
void glame_accel_bind_to(GtkWidgetClass *widget_class,
			 glame_accel_scope_t scope, guint key,
			 GdkModifierType modifiers, const char *action,
			 const char *target);

/* Returns TRUE if a widget binds a key that the shortcut also uses. */
gboolean glame_accel_is_bound(glame_accel_scope_t scope,
			      const glame_accel_t *accel);

/* Makes the shortcuts work in the window. In the view, they come before what
 * its widgets do with the same keys. Also adds the action "win.shortcuts". */
void glame_accel_install(AdwApplicationWindow *window, GtkWidget *view,
			 glame_accel_scope_t scope);

#endif
