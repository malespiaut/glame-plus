/*
 * glame_plugin_name.h - the dialog for the name and the category of a plugin
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_PLUGIN_NAME_H
#define _GLAME_PLUGIN_NAME_H

#include <adwaita.h>
#include "filter.h"

/* Asks what the plugin of a network is called. Emits "applied" when the user
 * agrees, with a name that a plugin can have. The handler closes the dialog, or
 * calls glame_plugin_name_show_error(). */
#define GLAME_TYPE_PLUGIN_NAME (glame_plugin_name_get_type())
G_DECLARE_FINAL_TYPE(GlamePluginName, glame_plugin_name, GLAME, PLUGIN_NAME,
		     AdwDialog)

/* Starts with the name and the category that the network has, see glmid.h.
 * apply is the label of the button, with a mnemonic. */
GlamePluginName *glame_plugin_name_new(const char *title, const char *apply,
				       filter_t *net);

const char *glame_plugin_name_get_name(GlamePluginName *self);
const char *glame_plugin_name_category(GlamePluginName *self);

/* Shows what is wrong with the name, until the user changes it. */
void glame_plugin_name_show_error(GlamePluginName *self, const char *text);

#endif
