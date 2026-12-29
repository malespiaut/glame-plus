/*
 * normalize.c
 * $Id: normalize.c,v 1.23 2004/10/23 13:09:29 richi Exp $
 *
 * Copyright (C) 2001, 2002, 2003 Alexander Ehlert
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
#include "filter.h"
#include "util.h"
#include "glplugin.h"
#include "gpsm.h"
#include "gpsmop.h"
#include "network_utils.h"

PLUGIN(normalize)


/* The part of a track that is inside the range, relative to the track. */
typedef struct {
	long start, length;
} part_t;

static part_t get_part(gpsm_item_t *track, long start, long length)
{
	part_t part;
	long end = start + MIN(length, gpsm_item_hposition(track)
			       + gpsm_item_hsize(track) - start);

	part.start = MAX(0, start - gpsm_item_hposition(track));
	part.length = MAX(0, end - gpsm_item_hposition(track) - part.start);
	return part;
}

static int measure(gpsmop_job_t *job, gpsm_item_t *track, part_t part,
		   long freq, double *loudness)
{
	filter_t *net, *in, *ssp, *maxrms;
	long bsize = 1;
	int res = -1;

	if (freq > 0) {
		bsize = MAX(gpsm_swfile_samplerate(track)/freq, 1);
	}

	net = filter_creat(NULL);
	in = net_add_gpsm_input(net, (gpsm_swfile_t *)track,
				gpsm_item_hposition(track) + part.start,
				part.length, 0);
	ssp = net_add_plugin_by_name(net, "ssp_streamer");
	maxrms = net_add_plugin_by_name(net, "maxrms");
	if (in && ssp && maxrms
	    && filterparam_set(filterparamdb_get_param(filter_paramdb(ssp),
						       "bsize"), &bsize) == 0
	    && net_apply_node(net, ssp) == 0
	    && net_apply_node(net, maxrms) == 0
	    && gpsmop_run(job, net, in) == 0) {
		*loudness = filterparam_val_double(filterparamdb_get_param(
			filter_paramdb(maxrms), "maxrms"));
		res = 0;
	}
	filter_delete(net);

	return res;
}

/* Writes the scaled part to the copy of the track. */
static int scale(gpsmop_job_t *job, gpsm_item_t *track, gpsm_swfile_t *copy,
		 part_t part, double factor)
{
	filter_t *net, *in, *volume, *out;
	int res = -1;

	net = filter_creat(NULL);
	in = net_add_gpsm_input(net, (gpsm_swfile_t *)track,
				gpsm_item_hposition(track) + part.start,
				part.length, 0);
	volume = net_add_plugin_by_name(net, "volume_adjust");
	out = net_add_gpsm_output(net, copy, part.start, part.length, 0);
	if (in && volume && out
	    && filterparam_set(filterparamdb_get_param(filter_paramdb(volume),
						       "factor"), &factor) == 0
	    && net_apply_node(net, volume) == 0
	    && net_apply_node(net, out) == 0) {
		res = gpsmop_run(job, net, in);
	}
	filter_delete(net);

	return res;
}

typedef struct {
	gpsmop_task_t task;
	gpsm_swfile_t **copies;	/* of the source, or NULL to only measure */
	double *loudness;	/* of each track */
	long start, length;
	double level;
	long freq;
} normalize_t;

/* Measures all tracks. */
static int run_measure(gpsmop_task_t *task, gpsmop_job_t *job)
{
	normalize_t *op = (normalize_t *)task;
	gpsm_item_t *track;
	int i = 0;

	/* Measuring and scaling both process all samples. */
	gpsm_grp_foreach_item(task->source, track) {
		job->total += (op->copies ? 2 : 1)
			* get_part(track, op->start, op->length).length;
	}

	gpsm_grp_foreach_item(task->source, track) {
		part_t part = get_part(track, op->start, op->length);
		if (part.length > 0
		    && measure(job, track, part, op->freq,
			       &op->loudness[i]) == -1) {
			return -1;
		}
		i++;
	}

	return 0;
}

static int run_normalize(gpsmop_task_t *task, gpsmop_job_t *job)
{
	normalize_t *op = (normalize_t *)task;
	gpsm_item_t *track;
	double loudest = 0.0;
	int i;

	if (run_measure(task, job) == -1) {
		return -1;
	}
	for (i = 0; i < gpsm_grp_nritems(task->source); i++) {
		loudest = MAX(loudest, op->loudness[i]);
	}
	if (loudest == 0.0) {
		return 0;
	}

	i = 0;
	gpsm_grp_foreach_item(task->source, track) {
		part_t part = get_part(track, op->start, op->length);
		gpsm_swfile_t *copy = op->copies[i++];
		if (part.length > 0
		    && scale(job, track, copy, part,
			     op->level/loudest) == -1) {
			return -1;
		}
	}
	task->changed = 1;

	return 0;
}

static int commit_normalize(gpsmop_task_t *task)
{
	return gpsmop_commit(task->tracks, ((normalize_t *)task)->copies);
}

static void cleanup_normalize(gpsmop_task_t *task)
{
	normalize_t *op = (normalize_t *)task;

	gpsmop_free_copies(task->source, op->copies);
	free(op->loudness);
}

gpsmop_task_t *gpsmop_measure_task(gpsm_item_t *item, long start, long length,
				   long freq)
{
	normalize_t *op;

	if (freq < 0 || !(op = gpsmop_task_new(sizeof(*op), item))) {
		return NULL;
	}
	op->task.run = run_measure;
	op->task.cleanup = cleanup_normalize;
	op->start = start;
	op->length = length;
	op->freq = freq;
	op->loudness = calloc(gpsm_grp_nritems(op->task.source),
			      sizeof(*op->loudness));
	if (!op->loudness) {
		gpsmop_task_free(&op->task);
		return NULL;
	}

	return &op->task;
}

const double *gpsmop_loudness(const gpsmop_task_t *task)
{
	return ((const normalize_t *)task)->loudness;
}

gpsmop_task_t *gpsmop_normalize_task(gpsm_item_t *item, long start,
				     long length, double level, long freq)
{
	gpsmop_task_t *task;
	normalize_t *op;

	if (level <= 0.0
	    || !(task = gpsmop_measure_task(item, start, length, freq))) {
		return NULL;
	}
	op = (normalize_t *)task;
	task->run = run_normalize;
	task->commit = commit_normalize;
	op->level = level;
	if (!(op->copies = gpsmop_copy_tracks(task->source))) {
		gpsmop_task_free(task);
		return NULL;
	}

	return task;
}

int gpsmop_normalize(gpsm_item_t *item, long start, long length,
		     double level, long freq,
		     gpsmop_progress_t progress, void *data)
{
	return gpsmop_task_finish(gpsmop_normalize_task(item, start, length,
							level, freq),
				  progress, data);
}


/* Without PLUGIN_GPSMOP, because it needs input: see gpsmop_normalize(). */
int normalize_register(plugin_t *p)
{
	plugin_set(p, PLUGIN_DESCRIPTION, "normalizes a gpsm subtree");
	plugin_set(p, PLUGIN_CATEGORY, "Volume");
	plugin_set(p, PLUGIN_LABEL, "Normalize");
	plugin_set(p, PLUGIN_GUI_HELP_PATH, "Normalize");
	
	return 0;
}
/* Generalization strikes 240 lines for a simple function :) */
