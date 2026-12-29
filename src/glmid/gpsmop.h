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
