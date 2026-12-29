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

#include <stdlib.h>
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

	if (report_progress(job, 0) != 0) {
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
		if (report_progress(job, filterparam_val_long(pos)) != 0) {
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


/* Tasks.
 */

/* Copies the tracks to the same places in a new group. */
static gpsm_grp_t *copy_group(gpsm_grp_t *tracks)
{
	gpsm_swfile_t **copies = gpsmop_copy_tracks(tracks);
	gpsm_grp_t *grp;
	gpsm_item_t *track;
	int i = 0;

	if (!copies) {
		return NULL;
	}
	grp = gpsm_newgrp(gpsm_item_label(tracks));
	gpsm_grp_foreach_item(tracks, track) {
		gpsm_swfile_t *copy = first_link(tracks, track) == i
			? copies[i] : gpsm_swfile_link(copies[i]);

		/* Each link has its own samplerate and position. */
		gpsm_swfile_set(copy, gpsm_swfile_samplerate(track),
				gpsm_swfile_position(track));
		gpsm_item_place(grp, (gpsm_item_t *)copy,
				gpsm_item_hposition(track),
				gpsm_item_vposition(track));
		i++;
	}
	free(copies);

	return grp;
}

void *gpsmop_task_new(size_t size, gpsm_item_t *item)
{
	gpsmop_task_t *task = calloc(1, size);

	if (!task) {
		return NULL;
	}
	if (!(task->tracks = gpsm_collect_swfiles(item))
	    || !(task->source = copy_group(task->tracks))) {
		gpsmop_task_free(task);
		return NULL;
	}

	return task;
}

int gpsmop_task_run(gpsmop_task_t *task, gpsmop_progress_t progress,
		    void *data)
{
	gpsmop_job_t job = { progress, data, 0, 0 };

	return task->run(task, &job);
}

int gpsmop_task_commit(gpsmop_task_t *task)
{
	return task->changed ? task->commit(task) : 0;
}

void gpsmop_task_free(gpsmop_task_t *task)
{
	if (!task) {
		return;
	}
	if (task->cleanup) {
		task->cleanup(task);
	}
	gpsm_item_destroy((gpsm_item_t *)task->source);
	gpsm_item_destroy((gpsm_item_t *)task->tracks);
	free(task);
}

int gpsmop_task_finish(gpsmop_task_t *task, gpsmop_progress_t progress,
		       void *data)
{
	int res = -1;

	if (task && gpsmop_task_run(task, progress, data) == 0) {
		res = gpsmop_task_commit(task);
	}
	gpsmop_task_free(task);

	return res;
}


/* Operations of plugins.
 */

typedef struct {
	gpsmop_task_t task;
	gpsmop_func_t func;
	long start, length;
} plugin_task_t;

static int run_plugin(gpsmop_task_t *task, gpsmop_job_t *job)
{
	plugin_task_t *op = (plugin_task_t *)task;

	task->changed = 1;
	return op->func((gpsm_item_t *)task->source, op->start, op->length,
			job->progress, job->data);
}

static int commit_plugin(gpsmop_task_t *task)
{
	gpsm_swfile_t *copies[gpsm_grp_nritems(task->source)];
	gpsm_item_t *track;
	int i = 0;

	gpsm_grp_foreach_item(task->source, track) {
		copies[i++] = (gpsm_swfile_t *)track;
	}

	return gpsmop_commit(task->tracks, copies);
}

gpsmop_task_t *gpsmop_plugin_task(plugin_t *plugin, gpsm_item_t *item,
				  long start, long length)
{
	gpsmop_func_t func = plugin_query(plugin, PLUGIN_GPSMOP);
	plugin_task_t *op;

	if (!func || !(op = gpsmop_task_new(sizeof(*op), item))) {
		return NULL;
	}
	op->task.run = run_plugin;
	op->task.commit = commit_plugin;
	op->func = func;
	op->start = start;
	op->length = length;

	return &op->task;
}
