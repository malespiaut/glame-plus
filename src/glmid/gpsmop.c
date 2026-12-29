/*
 * gpsmop.c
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

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <unistd.h>
#include "util.h"
#include "swapfile.h"
#include "gpsmop.h"


static int report_progress(gpsmop_job_t *job, long pos)
{
	if (!job->progress) {
		return 0;
	}
	return job->progress(MIN(1.0, (double)(job->done + pos) / job->total),
			     job->data);
}

int gpsmop_run(gpsmop_job_t *job, filter_t *net, filter_t *node)
{
	filter_launchcontext_t *context;
	filter_param_t *pos;
	int res;

	if (report_progress(job, 0) == -1) {
		return -1;
	}
	if (!(context = filter_launch(net, GLAME_BULK_BUFSIZE))) {
		return -1;
	}
	if (filter_start(context) == -1) {
		filter_launchcontext_unref(&context);
		return -1;
	}

	pos = filterparamdb_get_param(filter_paramdb(node),
				      FILTERPARAM_LABEL_POS);
	while (job->progress && !filter_is_ready(context)) {
		if (report_progress(job, filterparam_val_long(pos)) == -1) {
			filter_terminate(context);
			filter_launchcontext_unref(&context);
			return -1;
		}
		usleep(10000);
	}
	res = filter_wait(context);
	filter_launchcontext_unref(&context);
	job->done += filterparam_val_long(pos);

	return res == 0 ? 0 : -1;
}


/* The number of the first track that uses the same file as track. */
static int first_link(gpsm_grp_t *tracks, gpsm_item_t *track)
{
	gpsm_item_t *link;
	int i = 0;

	gpsm_grp_foreach_item(tracks, link) {
		if (gpsm_swfile_filename(link) == gpsm_swfile_filename(track)) {
			break;
		}
		i++;
	}

	return i;
}

gpsm_swfile_t **gpsmop_copy_tracks(gpsm_grp_t *tracks)
{
	gpsm_swfile_t **copies;
	gpsm_item_t *track;
	int first, i = 0;

	if (!(copies = ALLOCN(gpsm_grp_nritems(tracks), gpsm_swfile_t *))) {
		return NULL;
	}
	gpsm_grp_foreach_item(tracks, track) {
		first = first_link(tracks, track);
		copies[i] = first < i ? copies[first]
			: gpsm_swfile_cow((gpsm_swfile_t *)track);
		if (!copies[i++]) {
			gpsmop_free_copies(tracks, copies);
			return NULL;
		}
	}

	return copies;
}

void gpsmop_free_copies(gpsm_grp_t *tracks, gpsm_swfile_t **copies)
{
	gpsm_item_t *track;
	int i = 0;

	if (!copies) {
		return;
	}
	gpsm_grp_foreach_item(tracks, track) {
		if (first_link(tracks, track) == i) {
			gpsm_item_destroy((gpsm_item_t *)copies[i]);
		}
		i++;
	}
	free(copies);
}

static int replace_samples(long dest, long source)
{
	swfd_t in, out;
	struct sw_stat st;
	int res = -1;

	if ((in = sw_open(source, O_RDONLY)) == -1) {
		return -1;
	}
	if ((out = sw_open(dest, O_RDWR)) == -1) {
		sw_close(in);
		return -1;
	}
	if (sw_fstat(in, &st) == 0
	    && sw_ftruncate(out, 0) == 0
	    && sw_sendfile(out, in, st.size, SWSENDFILE_INSERT) != -1) {
		res = 0;
	}
	sw_close(in);
	sw_close(out);

	return res;
}

int gpsmop_commit(gpsm_grp_t *tracks, gpsm_swfile_t **copies)
{
	gpsm_item_t *track;
	int i = 0;

	if (gpsm_op_prepare((gpsm_item_t *)tracks) == -1) {
		return -1;
	}
	gpsm_grp_foreach_item(tracks, track) {
		if (replace_samples(gpsm_swfile_filename(track),
				    gpsm_swfile_filename(copies[i++])) == -1) {
			gpsm_op_undo_and_forget((gpsm_item_t *)tracks);
			return -1;
		}
		gpsm_invalidate_swapfile(gpsm_swfile_filename(track));
	}

	return 0;
}
