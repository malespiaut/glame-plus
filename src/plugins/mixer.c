/*
 * mixer.c
 *
 * $Id: mixer.c,v 1.22 2004/12/26 20:59:02 richi Exp $
 *
 * Copyright (C) 2002, 2003 Laurent Georget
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

PLUGIN(mixer)


static filter_pipe_t *connect_nodes(filter_t *source, const char *out,
				    filter_t *dest, const char *in)
{
	return filterport_connect(
		filterportdb_get_port(filter_portdb(source), out),
		filterportdb_get_port(filter_portdb(dest), in));
}

static int set_param(filter_t *node, const char *label, double val)
{
	return filterparam_set(
		filterparamdb_get_param(filter_paramdb(node), label), &val);
}

/* Sets the band with number nr. The plugin computes NaN if a frequency is too
 * high, also that of a band without gain. */
static int set_band(filter_t *eq, int nr, int rate, const gpsmop_band_t *band)
{
	double freq = band->gain == 0.0 ? rate/4.0 : band->freq;
	char label[64];

	if (freq <= 0.0 || freq > GPSMOP_MAX_BAND_FREQ*rate) {
		return -1;
	}
	snprintf(label, sizeof(label), "Band %i frequency (Hz)", nr);
	if (set_param(eq, label, freq) == -1) {
		return -1;
	}
	snprintf(label, sizeof(label), "Band %i gain (dB)", nr);
	return set_param(eq, label, band->gain);
}

/* Adds the equalizer behind node and returns it. */
static filter_t *add_equalizer(filter_t *net, filter_t *node, int rate,
			       const gpsmop_channel_t *channel)
{
	filter_t *eq;
	/* The shelves are not used. Keep them away from the limits of the
	 * frequency, like a band without gain. */
	double shelf = rate/4.0;

	if (!(eq = net_add_plugin_by_name(net, "triplePara"))
	    || !connect_nodes(node, PORTNAME_OUT, eq, "Input")
	    || set_param(eq, "Low-shelving gain (dB)", 0.0) == -1
	    || set_param(eq, "Low-shelving frequency (Hz)", shelf) == -1
	    || set_param(eq, "High-shelving gain (dB)", 0.0) == -1
	    || set_param(eq, "High-shelving frequency (Hz)", shelf) == -1
	    || set_band(eq, 1, rate, &channel->low) == -1
	    || set_band(eq, 2, rate, &channel->mid) == -1
	    || set_band(eq, 3, rate, &channel->high) == -1) {
		return NULL;
	}

	return eq;
}

static int add_track(filter_t *net, gpsm_item_t *track, long start,
		     long length, const gpsmop_channel_t *channel)
{
	filter_t *node, *volume, *pan;
	const char *out = PORTNAME_OUT;

	if (!(node = net_add_gpsm_input(net, (gpsm_swfile_t *)track,
					start, length, 0))) {
		return -1;
	}
	if (channel->low.gain != 0.0 || channel->mid.gain != 0.0
	    || channel->high.gain != 0.0) {
		if (!(node = add_equalizer(net, node,
					   gpsm_swfile_samplerate(track),
					   channel))) {
			return -1;
		}
		out = "Output";
	}

	volume = net_add_plugin_by_name(net, "volume_adjust");
	pan = net_add_plugin_by_name(net, "pan2");
	if (!volume || !pan
	    || set_param(volume, "dbgain", channel->gain) == -1
	    || set_param(pan, "position", channel->position) == -1
	    || !connect_nodes(node, out, volume, PORTNAME_IN)
	    || !connect_nodes(volume, PORTNAME_OUT, pan, PORTNAME_IN)) {
		return -1;
	}

	return 0;
}

static int add_tracks(filter_t *net, gpsm_grp_t *tracks, long start,
		      long length, const gpsmop_channel_t *channels)
{
	gpsm_item_t *track;
	int i = 0;

	gpsm_grp_foreach_item(tracks, track) {
		gpsmop_channel_t channel = {
			.position = gpsm_swfile_position(track)
		};
		/* From start, with silence before the track. */
		long size = MIN(length, gpsm_item_hposition(track)
				+ gpsm_item_hsize(track) - start);

		if (channels) {
			channel = channels[i++];
		}
		if (size > 0 && add_track(net, track, start, size,
					  &channel) == -1) {
			return -1;
		}
	}

	return 0;
}

filter_t *gpsmop_mix_net(gpsm_item_t *item, long start, long length,
			 const gpsmop_channel_t *channels, int nr_channels)
{
	gpsm_grp_t *tracks;
	filter_t *net = NULL;

	if (start < 0 || !(tracks = gpsm_collect_swfiles(item))) {
		return NULL;
	}
	if (gpsm_group_common_samplerate(tracks) != -1
	    && (!channels || nr_channels == gpsm_grp_nritems(tracks))) {
		net = filter_creat(NULL);
		if (add_tracks(net, tracks, start, length, channels) == -1) {
			filter_delete(net);
			net = NULL;
		}
	}
	gpsm_item_destroy((gpsm_item_t *)tracks);

	return net;
}


/* Adds a new track for an output of render to grp. Returns the node that
 * writes it. */
static filter_t *add_output(filter_t *net, filter_t *render, gpsm_grp_t *grp,
			    const char *label, double position)
{
	gpsm_swfile_t *track;
	filter_t *out;
	filter_pipe_t *pipe;

	/* The pipe tells the samplerate below. Do not read one from the
	 * configuration, that works only in the main thread. */
	if (!(track = gpsm_newswfile_with(label, GLAME_DEFAULT_SAMPLERATE,
					  position))) {
		return NULL;
	}
	if (gpsm_vbox_insert(grp, (gpsm_item_t *)track, 0,
			     gpsm_grp_nritems(grp)) == -1) {
		gpsm_item_destroy((gpsm_item_t *)track);
		return NULL;
	}
	if (!(out = net_add_gpsm_output(net, track, 0, -1, 0))
	    || !(pipe = connect_nodes(render, PORTNAME_OUT,
				      out, PORTNAME_IN))) {
		return NULL;
	}
	filterparam_set(filterparamdb_get_param(filterpipe_sourceparamdb(pipe),
						"position"), &position);
	gpsm_swfile_set(track, filterpipe_sample_rate(pipe), position);

	return out;
}

/* Runs the network and stores its output as tracks of grp. */
static int mix_to_group(gpsmop_job_t *job, filter_t *net, gpsm_grp_t *grp,
			gpsmop_mix_t mode)
{
	filter_t *render, *out;
	gpsm_item_t *track;

	if (!(render = net_add_plugin_by_name(net, "render"))
	    || net_apply_node(net, render) == -1) {
		return -1;
	}
	if (mode == GPSMOP_MONO) {
		out = add_output(net, render, grp, "mixed",
				 FILTER_PIPEPOS_CENTRE);
	} else if ((out = add_output(net, render, grp, "mixed left",
				     FILTER_PIPEPOS_LEFT))) {
		out = add_output(net, render, grp, "mixed right",
				 FILTER_PIPEPOS_RIGHT);
	}
	if (!out || gpsmop_run(job, net, out) == -1) {
		return -1;
	}

	gpsm_grp_foreach_item(grp, track) {
		gpsm_invalidate_swapfile(gpsm_swfile_filename(track));
	}
	return gpsm_item_place(gpsm_root(), (gpsm_item_t *)grp, 0,
			       gpsm_item_vsize(gpsm_root()));
}

gpsm_grp_t *gpsmop_mix(gpsm_item_t *item, long start, long length,
		       gpsmop_mix_t mode,
		       const gpsmop_channel_t *channels, int nr_channels,
		       gpsmop_progress_t progress, void *data)
{
	gpsmop_job_t job = { progress, data, 0, 0 };
	char label[128];
	filter_t *net;
	gpsm_grp_t *grp;

	/* An empty range has nothing to mix. */
	job.total = MIN(length, gpsm_item_hsize(item) - start);
	if (job.total <= 0) {
		return NULL;
	}
	if (!(net = gpsmop_mix_net(item, start, length,
				   channels, nr_channels))) {
		return NULL;
	}

	snprintf(label, sizeof(label), "Mixed: %s", gpsm_item_label(item));
	grp = gpsm_newgrp(label);
	if (mix_to_group(&job, net, grp, mode) == -1) {
		gpsm_item_destroy((gpsm_item_t *)grp);
		grp = NULL;
	}
	filter_delete(net);

	return grp;
}


static int mixer_gpsm(gpsm_item_t *item, long start, long length)
{
	return gpsmop_mix(item, start, length, GPSMOP_STEREO,
			  NULL, 0, NULL, NULL) ? 0 : -1;
}

int mixer_register(plugin_t * p)
{
	plugin_set(p, PLUGIN_GPSMOP, mixer_gpsm);
	plugin_set(p, PLUGIN_DESCRIPTION,
		   "mix selected items with volume adjusts");
	plugin_set(p, PLUGIN_CATEGORY, "Volume");
	return 0;
}
