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

/* Convert between samples and pixels from the left edge of the view. */
double glame_wave_view_to_sample(GlameWaveView *self, double x);
double glame_wave_view_to_x(GlameWaveView *self, double sample);

#endif
