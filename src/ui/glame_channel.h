/*
 * glame_channel.h - the controls of the mixer for one track
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_CHANNEL_H
#define _GLAME_CHANNEL_H

#include <adwaita.h>
#include "gpsmop.h"

/* The signal "changed" comes after each change of a value, of solo or mute. */
#define GLAME_TYPE_CHANNEL (glame_channel_get_type())
G_DECLARE_FINAL_TYPE(GlameChannel, glame_channel, GLAME, CHANNEL,
		     AdwPreferencesGroup)

/* Starts with the position of the track, and without changing its sound. The
 * equalizer only appears if gpsmop_has_equalizer(). */
GlameChannel *glame_channel_new(gpsm_swfile_t *track);

/* The values, without regard to solo and mute. */
gpsmop_channel_t glame_channel_get(GlameChannel *self);
gboolean glame_channel_is_solo(GlameChannel *self);
gboolean glame_channel_is_mute(GlameChannel *self);

#endif
