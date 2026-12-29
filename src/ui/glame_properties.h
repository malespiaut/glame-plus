/*
 * glame_properties.h - the dialog for the properties of a group or track
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_PROPERTIES_H
#define _GLAME_PROPERTIES_H

#include <adwaita.h>
#include "glame_item.h"

#define GLAME_TYPE_PROPERTIES (glame_properties_get_type())
G_DECLARE_FINAL_TYPE(GlameProperties, glame_properties, GLAME, PROPERTIES,
		     AdwDialog)

/* Lets the user change the name, and the sample rate and stereo position of a
 * track. The item must not be gone. */
GlameProperties *glame_properties_new(GlameItem *item);

#endif
