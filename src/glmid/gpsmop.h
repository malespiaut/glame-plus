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
 * Returns 0 to continue, -1 to cancel. */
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

/* Builds the network that reads the range of all tracks and applies the
 * channels. Its outputs are open, for example for net_apply_audio_out().
 * There is one channel for each track, in the order of
 * gpsm_collect_swfiles(). If channels is NULL, the tracks keep their gain
 * and position. Returns NULL on error, also if the tracks have different
 * samplerates, or if a band has a gain and its frequency is out of range or
 * the LADSPA plugin triplePara is missing. */
filter_t *gpsmop_mix_net(gpsm_item_t *item, long start, long length,
			 const gpsmop_channel_t *channels, int nr_channels);

/* Mixes the range of all tracks to new tracks, in a new group at the end of
 * the project. The item stays as it is, so there is nothing to undo.
 * Returns the group, or NULL on error or if cancelled. */
gpsm_grp_t *gpsmop_mix(gpsm_item_t *item, long start, long length,
		       gpsmop_mix_t mode,
		       const gpsmop_channel_t *channels, int nr_channels,
		       gpsmop_progress_t progress, void *data);

#define GPSMOP_MIN_RATE 2756
#define GPSMOP_MAX_RATE 192000

/* Converts all tracks to samplerate rate, from GPSMOP_MIN_RATE to
 * GPSMOP_MAX_RATE. There is no range, because a track has one samplerate.
 * Needs the plugin Resample, which needs FFTW 2. Returns 0 on success, -1
 * on error or if cancelled. */
int gpsmop_resample(gpsm_item_t *item, long rate,
		    gpsmop_progress_t progress, void *data);


/* For the implementation of operations. */

typedef struct {
	gpsmop_progress_t progress;	/* or NULL */
	void *data;
	long done, total;		/* in samples */
} gpsmop_job_t;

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
