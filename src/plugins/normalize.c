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

/* Raises loudest to the loudness of the part, if that is higher. */
static int measure(gpsmop_job_t *job, gpsm_item_t *track, part_t part,
		   long freq, double *loudest)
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
		double rms = filterparam_val_double(filterparamdb_get_param(
			filter_paramdb(maxrms), "maxrms"));
		*loudest = MAX(*loudest, rms);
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

static int normalize_tracks(gpsmop_job_t *job, gpsm_grp_t *tracks,
			    gpsm_swfile_t **copies, long start, long length,
			    double level, long freq)
{
	gpsm_item_t *track;
	double loudest = 0.0;
	int i = 0;

	/* Measuring and scaling both process all samples. */
	gpsm_grp_foreach_item(tracks, track) {
		job->total += 2*get_part(track, start, length).length;
	}

	gpsm_grp_foreach_item(tracks, track) {
		part_t part = get_part(track, start, length);
		if (part.length > 0
		    && measure(job, track, part, freq, &loudest) == -1) {
			return -1;
		}
	}
	if (loudest == 0.0) {
		return 0;
	}

	gpsm_grp_foreach_item(tracks, track) {
		part_t part = get_part(track, start, length);
		gpsm_swfile_t *copy = copies[i++];
		if (part.length > 0
		    && scale(job, track, copy, part, level/loudest) == -1) {
			return -1;
		}
	}

	return gpsmop_commit(tracks, copies);
}

int gpsmop_normalize(gpsm_item_t *item, long start, long length,
		     double level, long freq,
		     gpsmop_progress_t progress, void *data)
{
	gpsmop_job_t job = { progress, data, 0, 0 };
	gpsm_grp_t *tracks;
	gpsm_swfile_t **copies;
	int res = -1;

	if (level <= 0.0 || freq < 0) {
		return -1;
	}
	if (!(tracks = gpsm_collect_swfiles(item))) {
		return -1;
	}
	if ((copies = gpsmop_copy_tracks(tracks))) {
		res = normalize_tracks(&job, tracks, copies, start, length,
				       level, freq);
	}
	gpsmop_free_copies(tracks, copies);
	gpsm_item_destroy((gpsm_item_t *)tracks);

	return res;
}


static int normalize_gpsm(gpsm_item_t *item, long start, long length)
{
	return gpsmop_normalize(item, start, length, 1.0, 0, NULL, NULL);
}

int normalize_register(plugin_t *p)
{
	plugin_set(p, PLUGIN_GPSMOP, normalize_gpsm);
	plugin_set(p, PLUGIN_DESCRIPTION, "normalizes a gpsm subtree");
	plugin_set(p, PLUGIN_CATEGORY, "Volume");
	
	return 0;
}
/* Generalization strikes 240 lines for a simple function :) */
