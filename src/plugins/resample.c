/*
 * resample.c
 * $Id: resample.c,v 1.7 2006/11/25 11:26:52 richi Exp $
 *
 * Copyright (C) 2003, 2004 Richard Guenther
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

#include "filter.h"
#include "util.h"
#include "glplugin.h"
#include "gpsm.h"
#include "gpsmop.h"
#include "network_utils.h"

PLUGIN(resample)


/* Writes the converted track to its copy. */
static int convert(gpsmop_job_t *job, gpsm_item_t *track, gpsm_swfile_t *copy,
		   long rate)
{
	filter_t *net, *in, *resample, *out;
	int res = -1;

	net = filter_creat(NULL);
	in = net_add_gpsm_input(net, (gpsm_swfile_t *)track,
				gpsm_item_hposition(track), -1, 0);
	resample = net_add_plugin_by_name(net, "Resample");
	out = net_add_gpsm_output(net, copy, 0,
				  (double)gpsm_item_hsize(track) * rate
				  / gpsm_swfile_samplerate(track),
				  2 /* truncate */);
	if (in && resample && out
	    && filterparam_set(filterparamdb_get_param(filter_paramdb(resample),
						       "frequency"), &rate) == 0
	    && net_apply_node(net, resample) == 0
	    && net_apply_node(net, out) == 0) {
		/* The network cannot reach every rate exactly. */
		double drift = filterpipe_sample_exact_rate(
			filterport_get_pipe(filterportdb_get_port(
				filter_portdb(out), PORTNAME_IN))) / rate;
		filterparam_set(filterparamdb_get_param(
			filter_paramdb(resample), "drift"), &drift);
		res = gpsmop_run(job, net, in);
	}
	filter_delete(net);

	return res;
}

/* Whether to convert the file of track from the samplerate of track. Links to
 * the same file can have different ones, but it is converted only once: from
 * the first one that differs from rate. */
static int must_convert(gpsm_grp_t *tracks, gpsm_item_t *track, long rate)
{
	gpsm_item_t *link;

	gpsm_grp_foreach_item(tracks, link) {
		if (gpsm_swfile_filename(link) == gpsm_swfile_filename(track)
		    && gpsm_swfile_samplerate(link) != rate) {
			return link == track;
		}
	}

	return 0;
}

typedef struct {
	gpsmop_task_t task;
	gpsm_swfile_t **copies;	/* of the source */
	long rate;
} resample_t;

static int run_resample(gpsmop_task_t *task, gpsmop_job_t *job)
{
	resample_t *op = (resample_t *)task;
	gpsm_grp_t *tracks = task->source;
	gpsm_item_t *track;
	int i = 0;

	gpsm_grp_foreach_item(tracks, track) {
		if (must_convert(tracks, track, op->rate)) {
			job->total += gpsm_item_hsize(track);
			task->changed = 1;
		}
	}

	gpsm_grp_foreach_item(tracks, track) {
		gpsm_swfile_t *copy = op->copies[i++];
		/* An empty track only gets the new samplerate. */
		if (must_convert(tracks, track, op->rate)
		    && gpsm_item_hsize(track) > 0
		    && convert(job, track, copy, op->rate) == -1) {
			return -1;
		}
	}

	return 0;
}

static int commit_resample(gpsmop_task_t *task)
{
	resample_t *op = (resample_t *)task;
	gpsm_item_t *track;

	if (gpsmop_commit(task->tracks, op->copies) == -1) {
		return -1;
	}
	gpsm_grp_foreach_item(task->tracks, track) {
		gpsm_swapfile_set_samplerate(gpsm_swfile_filename(track),
					     op->rate);
	}

	return 0;
}

static void cleanup_resample(gpsmop_task_t *task)
{
	gpsmop_free_copies(task->source, ((resample_t *)task)->copies);
}

gpsmop_task_t *gpsmop_resample_task(gpsm_item_t *item, long rate)
{
	resample_t *op;

	if (rate < GPSMOP_MIN_RATE || rate > GPSMOP_MAX_RATE
	    || !(op = gpsmop_task_new(sizeof(*op), item))) {
		return NULL;
	}
	op->task.run = run_resample;
	op->task.commit = commit_resample;
	op->task.cleanup = cleanup_resample;
	op->rate = rate;
	if (!(op->copies = gpsmop_copy_tracks(op->task.source))) {
		gpsmop_task_free(&op->task);
		return NULL;
	}

	return &op->task;
}

int gpsmop_resample(gpsm_item_t *item, long rate,
		    gpsmop_progress_t progress, void *data)
{
	return gpsmop_task_finish(gpsmop_resample_task(item, rate),
				  progress, data);
}


/* Without PLUGIN_GPSMOP, because it needs input: see gpsmop_resample(). */
int resample_register(plugin_t *p)
{
	plugin_set(p, PLUGIN_DESCRIPTION, "resample a gpsm subtree");
	plugin_set(p, PLUGIN_CATEGORY, "Frequency");
	plugin_set(p, PLUGIN_GUI_HELP_PATH, "Resample");
	plugin_set(p, PLUGIN_LABEL, "Resample");

	return 0;
}
