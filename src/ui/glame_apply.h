/*
 * glame_apply.h - the dialog that applies a filter
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_APPLY_H
#define _GLAME_APPLY_H

#include <adwaita.h>
#include "gpsm.h"

/* Lets the user choose a filter, change its parameters, and listen to the
 * result before applying it. Present it over a GlameWaveWindow, which then
 * blocks other edits while a filter runs.
 *
 * Closing the dialog cancels what runs, and changes nothing. The signal
 * "applied" comes when the tracks have changed, as one undo step. */
#define GLAME_TYPE_APPLY (glame_apply_get_type())
G_DECLARE_FINAL_TYPE(GlameApply, glame_apply, GLAME, APPLY, AdwDialog)

/* Applies to length samples from start on, and takes the group of tracks. */
GlameApply *glame_apply_new(gpsm_item_t *tracks, long start, long length);

#endif
