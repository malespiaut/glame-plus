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
		double drift = (double)filterpipe_sample_rate(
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

static int resample_tracks(gpsmop_job_t *job, gpsm_grp_t *tracks,
			   gpsm_swfile_t **copies, long rate)
{
	gpsm_item_t *track;
	int files = 0, i = 0;

	gpsm_grp_foreach_item(tracks, track) {
		if (must_convert(tracks, track, rate)) {
			job->total += gpsm_item_hsize(track);
			files++;
		}
	}
	if (files == 0) {
		return 0;
	}

	gpsm_grp_foreach_item(tracks, track) {
		gpsm_swfile_t *copy = copies[i++];
		/* An empty track only gets the new samplerate. */
		if (must_convert(tracks, track, rate)
		    && gpsm_item_hsize(track) > 0
		    && convert(job, track, copy, rate) == -1) {
			return -1;
		}
	}
	if (gpsmop_commit(tracks, copies) == -1) {
		return -1;
	}
	gpsm_grp_foreach_item(tracks, track) {
		gpsm_swapfile_set_samplerate(gpsm_swfile_filename(track), rate);
	}

	return 0;
}

int gpsmop_resample(gpsm_item_t *item, long rate,
		    gpsmop_progress_t progress, void *data)
{
	gpsmop_job_t job = { progress, data, 0, 0 };
	gpsm_grp_t *tracks;
	gpsm_swfile_t **copies;
	int res = -1;

	if (rate < GPSMOP_MIN_RATE || rate > GPSMOP_MAX_RATE) {
		return -1;
	}
	if (!(tracks = gpsm_collect_swfiles(item))) {
		return -1;
	}
	if ((copies = gpsmop_copy_tracks(tracks))) {
		res = resample_tracks(&job, tracks, copies, rate);
	}
	gpsmop_free_copies(tracks, copies);
	gpsm_item_destroy((gpsm_item_t *)tracks);

	return res;
}


/* Without a choice, all tracks get the samplerate of the first one. */
static int resample_gpsm(gpsm_item_t *item, long start, long length)
{
	gpsm_grp_t *tracks;
	long rate;

	if (!(tracks = gpsm_collect_swfiles(item))) {
		return -1;
	}
	rate = gpsm_swfile_samplerate(gpsm_grp_first(tracks));
	gpsm_item_destroy((gpsm_item_t *)tracks);

	return gpsmop_resample(item, rate, NULL, NULL);
}

int resample_register(plugin_t *p)
{
	plugin_set(p, PLUGIN_GPSMOP, resample_gpsm);
	plugin_set(p, PLUGIN_DESCRIPTION, "resample a gpsm subtree");
	plugin_set(p, PLUGIN_CATEGORY, "Frequency");
	plugin_set(p, PLUGIN_LABEL, "Resample");

	return 0;
}
