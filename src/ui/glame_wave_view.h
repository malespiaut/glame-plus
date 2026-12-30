/*
 * glame_wave_view.h - the waveform of the tracks in a group
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_WAVE_VIEW_H
#define _GLAME_WAVE_VIEW_H

#include <gtk/gtk.h>
#include "gpsm.h"

/* Shows the tracks of a group below each other, under a time ruler, and follows
 * their changes. Put it into a GtkScrolledWindow. Ctrl+scroll and pinching
 * zoom.
 *
 * The user can select a range by dragging, and set the marker with a click.
 * Shift+click extends the selection from the marker. With the arrow keys, Home
 * and End, Ctrl moves the marker, Shift one edge of the selection, and
 * Ctrl+Shift the other one. When samples are inserted or cut, marker and
 * selection stay with their audio, also if the tracks differ in length. If
 * several tracks have it, an active one decides.
 *
 * Each track has toggles on the left: active, record, mute and solo. Edits are
 * for the active tracks, and only they show the selection.
 *
 * The signal "changed" comes when marker, selection, length or the active
 * tracks may have changed. This can be in the middle of an edit, so do not
 * change or link tracks in a handler.
 *
 * Positions are samples from the start of the group. They are doubles, which
 * are exact up to 2^53 samples, and can lie between two samples. The horizontal
 * adjustment counts in pixels, as scrolling does. */
#define GLAME_TYPE_WAVE_VIEW (glame_wave_view_get_type())
G_DECLARE_FINAL_TYPE(GlameWaveView, glame_wave_view, GLAME, WAVE_VIEW,
		     GtkWidget)

/* Shows the whole length at first. The time comes from the samplerate of the
 * first track. A group inside the group is an empty row. Once the group is
 * destroyed, the view is empty. */
GtkWidget *glame_wave_view_new(gpsm_grp_t *group);

/* The zoom is in samples per pixel. */
#define GLAME_WAVE_VIEW_MIN_ZOOM (1.0 / 32)

double glame_wave_view_get_zoom(GlameWaveView *self);

/* Keeps the middle of the view in its place. The largest zoom shows the whole
 * length, and keeps doing so when that or the size of the view changes. Use
 * G_MAXDOUBLE for it. */
void glame_wave_view_set_zoom(GlameWaveView *self, double zoom);

/* Fills the view with this range, as far as the limits of the zoom allow. */
void glame_wave_view_zoom_to(GlameWaveView *self, gint64 start, gint64 length);

/* Convert between samples and pixels from the left edge of the waves. */
double glame_wave_view_to_sample(GlameWaveView *self, double x);
double glame_wave_view_to_x(GlameWaveView *self, double sample);

/* The marker is from 0 to the length of the group. */
gint64 glame_wave_view_get_marker(GlameWaveView *self);
void glame_wave_view_set_marker(GlameWaveView *self, gint64 marker);

/* Sets the marker while the tracks play. Screen readers stay silent. */
void glame_wave_view_play_marker(GlameWaveView *self, gint64 marker);

/* Like glame_wave_view_play_marker(), and scrolls to keep the marker visible:
 * in the middle, if it moves to the right. */
void glame_wave_view_follow_marker(GlameWaveView *self, gint64 marker);

/* Returns the length, which is 0 if nothing is selected. */
gint64 glame_wave_view_get_selection(GlameWaveView *self, gint64 *start);
void glame_wave_view_set_selection(GlameWaveView *self, gint64 start,
				   gint64 length);

/* The tracks are numbered in the order of the group. */
gboolean glame_wave_view_is_active(GlameWaveView *self, guint track);

/* Returns the track_flags_t that edit_net_play() expects. */
int glame_wave_view_get_flags(GlameWaveView *self, guint track);

#endif
