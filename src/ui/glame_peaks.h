/*
 * glame_peaks.h - minimum and maximum of the samples of a track
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_PEAKS_H
#define _GLAME_PEAKS_H

#include <gio/gio.h>
#include "gpsm.h"

/* What a waveform needs to draw a track. Reads the samples in a thread and keeps
 * the results in memory: about 4 MB for an hour, and at most about 17 MB per
 * track, or twice that for a moment. After a change of the track, only what the
 * change affects is read again. Use it from the main thread.
 *
 * Move samples only in the main thread, and send the signal before returning to
 * the main loop. That means inserting, cutting, and also replacing, which does
 * both. Otherwise, samples that were read before the signal can stay wrong.
 * Other threads may overwrite samples with sw_write().
 *
 * The signal "changed" says that glame_peaks_get() has new answers, because
 * they are ready or because the track has changed. It may come while gpsm is
 * in the middle of a change, so do not change the track in a handler.
 *
 * The object may outlive the track, which then counts as empty. As with every
 * GlameJob, wait for the work to end before closing the swapfile. The running
 * application does. */
#define GLAME_TYPE_PEAKS (glame_peaks_get_type())
G_DECLARE_FINAL_TYPE(GlamePeaks, glame_peaks, GLAME, PEAKS, GObject)

/* min > max stands for no samples: the bucket is not known yet, it lies behind
 * the end of the track, or it cannot be read. */
typedef struct {
	float min, max;
} glame_peak_t;

/* The most buckets that one call of glame_peaks_get() can ask for. */
#define GLAME_PEAKS_MAX_BUCKETS 16384

GlamePeaks *glame_peaks_new(gpsm_swfile_t *track);

/* Divides the track into buckets of zoom samples, from its start, and fills
 * peaks with the extremes of n buckets from number first on. The last bucket of
 * the track may have fewer samples.
 *
 * Never waits. Returns TRUE if everything is known. If not, the missing buckets
 * are computed, and "changed" comes when some of them are ready. Only the
 * latest call counts, so ask again after "changed". */
gboolean glame_peaks_get(GlamePeaks *self, gint64 first, int n, int zoom,
			 glame_peak_t *peaks);

#endif
