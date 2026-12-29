/*
 * glame_preferences.h - the preferences dialog
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_PREFERENCES_H
#define _GLAME_PREFERENCES_H

#include <adwaita.h>

/* Saves and applies each change at once. Needs an open swapfile. */
#define GLAME_TYPE_PREFERENCES (glame_preferences_get_type())
G_DECLARE_FINAL_TYPE(GlamePreferences, glame_preferences,
		     GLAME, PREFERENCES, AdwPreferencesDialog)

GlamePreferences *glame_preferences_new(void);

/* Uses the swapfile in this folder from the next start on. Creates it if
 * there is none. */
void glame_preferences_set_folder(GlamePreferences *self, const char *folder);

#endif
