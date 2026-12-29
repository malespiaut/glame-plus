/*
 * glame_wave_window.h - the wave editor
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_WAVE_WINDOW_H
#define _GLAME_WAVE_WINDOW_H

#include <adwaita.h>
#include "glame_job.h"
#include "gpsm.h"

/* Shows a track or the tracks of a group, and edits them. Any number of windows
 * can show the same tracks.
 *
 * Closing the window asks first if it would lose changes, because the tracks
 * are not in the project tree. */
#define GLAME_TYPE_WAVE_WINDOW (glame_wave_window_get_type())
G_DECLARE_FINAL_TYPE(GlameWaveWindow, glame_wave_window, GLAME, WAVE_WINDOW,
		     AdwApplicationWindow)

/* Opens a window that shares the audio of the item, which may then be
 * destroyed. If an item cannot be edited, a dialog over the parent, a widget in
 * a window of the application, says why. */
void glame_wave_window_open(GtkWidget *parent, gpsm_item_t *item);

typedef enum {
	GLAME_RUN_READ,		/* nothing is lost if it is cancelled */
	GLAME_RUN_EDIT		/* closing the window may ask first */
} glame_run_kind_t;

/* Returns FALSE while a job uses one of the tracks of the window. */
gboolean glame_wave_window_can_run(GlameWaveWindow *self);

/* Shows the progress of a job that uses the tracks of the window, and takes the
 * reference to it. Until the job has finished, nobody can edit these tracks in
 * any wave editor. Closing the window cancels the job. */
void glame_wave_window_run(GlameWaveWindow *self, GlameJob *job,
			   glame_run_kind_t kind);

/* Closes all wave editors. If one of them would lose changes, it asks the user
 * instead, or shows the dialog that it already has. Then all stay open, and
 * this returns FALSE. */
gboolean glame_wave_window_close_all(GtkApplication *app);

#endif
