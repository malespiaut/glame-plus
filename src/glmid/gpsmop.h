#ifndef _GPSMOP_H
#define _GPSMOP_H

/*
 * gpsmop.h
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 *
 */

#include "filter.h"
#include "gpsm.h"

#ifdef __cplusplus
extern "C" {
#endif


/* Operations on the tracks of a gpsm item. They run in the calling thread,
 * which also emits the gpsm signals. A range is relative to the item, in
 * samples. An operation that fails or is cancelled changes nothing. */


/* Called while an operation runs, with the finished part from 0.0 to 1.0.
 * Returns 0 to continue, anything else to cancel. */
typedef int (*gpsmop_progress_t)(double part, void *data);

/* Scales the range of all tracks by the same factor, so that the loudest
 * one reaches level, where 1.0 is full scale. Loudness is the highest RMS
 * value over one period of freq, in Hz, or the peak if freq is 0. Does
 * nothing if the range is silent. Returns 0 on success, -1 on error or if
 * cancelled. */
int gpsmop_normalize(gpsm_item_t *item, long start, long length,
		     double level, long freq,
		     gpsmop_progress_t progress, void *data);

/* One band of the equalizer. The gain is in dB. The frequency is in Hz, above
 * 0 and at most GPSMOP_MAX_BAND_FREQ times the samplerate of the track. */
typedef struct {
	double freq, gain;
} gpsmop_band_t;

#define GPSMOP_MAX_BAND_FREQ 0.49

/* How the mixer treats a track. The gain is in dB, the position as in
 * gpsm_swfile_position(). A band changes nothing if its gain is 0, and may
 * then have any frequency. */
typedef struct {
	double gain;
	double position;
	gpsmop_band_t low, mid, high;
} gpsmop_channel_t;

typedef enum {
	GPSMOP_MONO,
	GPSMOP_STEREO
} gpsmop_mix_t;

/* Whether the LADSPA plugin triplePara is there. Without it, a band with a gain
 * is an error. */
int gpsmop_has_equalizer(void);

/* Mixes the range of all tracks to new tracks, in a new group at the end of
 * the project. There is one channel for each track, in the order of
 * gpsm_collect_swfiles(). If channels is NULL, the tracks keep their gain
 * and position. The item stays as it is, so there is nothing to undo.
 * Returns the group, or NULL on error or if cancelled, also if the tracks
 * have different samplerates or a band is out of range. */
gpsm_grp_t *gpsmop_mix(gpsm_item_t *item, long start, long length,
		       gpsmop_mix_t mode,
		       const gpsmop_channel_t *channels, int nr_channels,
		       gpsmop_progress_t progress, void *data);

/* Plays the mix of the range in stereo, without changing anything. Run the
 * network, and free the preview only when it has stopped. All of this belongs
 * in the main thread. gpsmop_preview_new() returns NULL on error, also if there
 * is no audio output. gpsmop_preview_update() changes the channels while the
 * network runs. */
typedef struct gpsmop_preview gpsmop_preview_t;

gpsmop_preview_t *gpsmop_preview_new(gpsm_item_t *item, long start, long length,
				     const gpsmop_channel_t *channels,
				     int nr_channels);
filter_t *gpsmop_preview_net(gpsmop_preview_t *preview);
/* Returns the finished part, from 0.0 to 1.0. */
double gpsmop_preview_position(gpsmop_preview_t *preview);
int gpsmop_preview_update(gpsmop_preview_t *preview,
			  const gpsmop_channel_t *channels);
void gpsmop_preview_free(gpsmop_preview_t *preview);

#define GPSMOP_MIN_RATE 2756
#define GPSMOP_MAX_RATE 192000

/* Converts all tracks to samplerate rate, from GPSMOP_MIN_RATE to
 * GPSMOP_MAX_RATE. There is no range, because a track has one samplerate.
 * Needs the plugin Resample, which needs FFTW 2. Returns 0 on success, -1
 * on error or if cancelled. */
int gpsmop_resample(gpsm_item_t *item, long rate,
		    gpsmop_progress_t progress, void *data);


/* The same operations in steps, to run the long one in another thread:
 * - create the task
 * - gpsmop_task_run() once. It uses only copies, so any thread may call it,
 *   while the tracks are shown or even edited.
 * - if that succeeded, gpsmop_task_commit() gives the tracks the result, as one
 *   undo step. That takes back what changed in them since the first step.
 * - gpsmop_task_free(), in any case
 * All steps but gpsmop_task_run() belong in the main thread. The functions that
 * create a task return NULL on error, the others return 0 or -1. The item may
 * be destroyed after the first step. */
typedef struct gpsmop_task gpsmop_task_t;

gpsmop_task_t *gpsmop_normalize_task(gpsm_item_t *item, long start,
				     long length, double level, long freq);
gpsmop_task_t *gpsmop_mix_task(gpsm_item_t *item, long start, long length,
			       gpsmop_mix_t mode,
			       const gpsmop_channel_t *channels,
			       int nr_channels);
gpsmop_task_t *gpsmop_resample_task(gpsm_item_t *item, long rate);

/* Only measures the loudness that gpsmop_normalize() uses. Commit does
 * nothing. After running it, gpsmop_loudness() returns the values of the
 * tracks, in the order of gpsm_collect_swfiles(). */
gpsmop_task_t *gpsmop_measure_task(gpsm_item_t *item, long start, long length,
				   long freq);
const double *gpsmop_loudness(const gpsmop_task_t *task);

int gpsmop_task_run(gpsmop_task_t *task, gpsmop_progress_t progress,
		    void *data);
int gpsmop_task_commit(gpsmop_task_t *task);
void gpsmop_task_free(gpsmop_task_t *task);


/* The type of PLUGIN_GPSMOP, for operations that need no input. Such a function
 * edits the range of the item in place, and may change the length of tracks. The
 * item is a flat group with copies of the tracks that nobody else uses, and undo
 * is up to the caller. So the function must not call gpsm_op_prepare(). It may
 * run in any thread, so it must not run Scheme code. progress is as above, or
 * NULL. Returns 0 on success, -1 on error or if cancelled. */
typedef int (*gpsmop_func_t)(gpsm_item_t *item, long start, long length,
			     gpsmop_progress_t progress, void *data);

/* Returns NULL if the plugin has no such function. */
gpsmop_task_t *gpsmop_plugin_task(plugin_t *plugin, gpsm_item_t *item,
				  long start, long length);


/* For the implementation of operations. */

typedef struct {
	gpsmop_progress_t progress;	/* or NULL */
	void *data;
	long done, total;		/* in samples */
} gpsmop_job_t;

/* The start of a larger struct with the values of an operation. */
struct gpsmop_task {
	gpsm_grp_t *tracks;	/* links to what commit changes */
	gpsm_grp_t *source;	/* a copy of the tracks, for run */
	int changed;		/* run has a result to commit */
	int (*run)(gpsmop_task_t *task, gpsmop_job_t *job);
	int (*commit)(gpsmop_task_t *task);
	void (*cleanup)(gpsmop_task_t *task);	/* or NULL */
};

/* Allocates size bytes, zeroed, and copies the tracks of item. Links to the
 * same file stay links to one copy. Returns NULL on error. */
void *gpsmop_task_new(size_t size, gpsm_item_t *item);

/* Runs, commits and frees a new task, or NULL. Returns 0 or -1. */
int gpsmop_task_finish(gpsmop_task_t *task, gpsmop_progress_t progress,
		       void *data);

/* Runs net and reports its progress, which is the position of node. Adds
 * the processed samples to job->done. Returns 0 on success, -1 on error or
 * if cancelled. */
int gpsmop_run(gpsmop_job_t *job, filter_t *net, filter_t *node);

/* Copies the tracks of a group from gpsm_collect_swfiles(). An operation
 * writes to the copies. Tracks that link to the same file share one copy.
 * Returns NULL on error. */
gpsm_swfile_t **gpsmop_copy_tracks(gpsm_grp_t *tracks);
void gpsmop_free_copies(gpsm_grp_t *tracks, gpsm_swfile_t **copies);

/* Gives the tracks the samples of their copies, as one undo step. Returns
 * 0 on success, -1 on error. */
int gpsmop_commit(gpsm_grp_t *tracks, gpsm_swfile_t **copies);


#ifdef __cplusplus
}
#endif

#endif
