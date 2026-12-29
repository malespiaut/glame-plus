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

#define _GNU_SOURCE	/* asprintf() */
#include <stdio.h>
#include <stdlib.h>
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

/* Adds the equalizer. The shelves are not used. Keep them away from the limits
 * of the frequency, like a band without gain. */
static filter_t *add_equalizer(filter_t *net, int rate)
{
	filter_t *eq;
	double shelf = rate/4.0;

	if (!(eq = net_add_plugin_by_name(net, "triplePara"))
	    || set_param(eq, "Low-shelving gain (dB)", 0.0) == -1
	    || set_param(eq, "Low-shelving frequency (Hz)", shelf) == -1
	    || set_param(eq, "High-shelving gain (dB)", 0.0) == -1
	    || set_param(eq, "High-shelving frequency (Hz)", shelf) == -1) {
		return NULL;
	}

	return eq;
}

static int uses_equalizer(const gpsmop_channel_t *channel)
{
	return channel->low.gain != 0.0 || channel->mid.gain != 0.0
		|| channel->high.gain != 0.0;
}

/* The nodes of a track. */
typedef struct {
	filter_t *eq;		/* or NULL */
	filter_t *volume;
	filter_t *pan;
} strip_t;

static int set_strip(const strip_t *strip, int rate,
		     const gpsmop_channel_t *channel)
{
	if (strip->eq
	    ? set_band(strip->eq, 1, rate, &channel->low) == -1
	    || set_band(strip->eq, 2, rate, &channel->mid) == -1
	    || set_band(strip->eq, 3, rate, &channel->high) == -1
	    : uses_equalizer(channel)) {
		return -1;
	}

	return set_param(strip->volume, "dbgain", channel->gain) == -1
		|| set_param(strip->pan, "position", channel->position) == -1
		? -1 : 0;
}

/* What a network is for. A preview has all equalizers, to follow changes. */
typedef enum {
	FOR_RESULT,
	FOR_PREVIEW
} purpose_t;

static int add_track(filter_t *net, gpsm_item_t *track, long start,
		     long length, const gpsmop_channel_t *channel,
		     purpose_t purpose, strip_t *strip)
{
	const int rate = gpsm_swfile_samplerate(track);
	const char *out = PORTNAME_OUT;
	filter_t *node;

	if (!(node = net_add_gpsm_input(net, (gpsm_swfile_t *)track,
					start, length, 0))) {
		return -1;
	}
	if (uses_equalizer(channel)
	    || (purpose == FOR_PREVIEW && gpsmop_has_equalizer())) {
		strip->eq = add_equalizer(net, rate);
		if (!strip->eq || !connect_nodes(node, PORTNAME_OUT,
						 strip->eq, "Input")) {
			return -1;
		}
		node = strip->eq;
		out = "Output";
	}

	strip->volume = net_add_plugin_by_name(net, "volume_adjust");
	strip->pan = net_add_plugin_by_name(net, "pan2");
	if (!strip->volume || !strip->pan
	    || set_strip(strip, rate, channel) == -1
	    || !connect_nodes(node, out, strip->volume, PORTNAME_IN)
	    || !connect_nodes(strip->volume, PORTNAME_OUT,
			      strip->pan, PORTNAME_IN)) {
		return -1;
	}

	return 0;
}

/* Fills strips, or leaves those empty that are not in the range. */
static int add_tracks(filter_t *net, gpsm_grp_t *tracks, long start,
		      long length, const gpsmop_channel_t *channels,
		      purpose_t purpose, strip_t *strips)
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
			channel = channels[i];
		}
		if (size > 0 && add_track(net, track, start, size, &channel,
					  purpose, &strips[i]) == -1) {
			return -1;
		}
		i++;
	}

	return 0;
}

/* Builds the network that reads the range of all tracks and applies the
 * channels. Its outputs are open. */
static filter_t *build_net(gpsm_grp_t *tracks, long start, long length,
			   const gpsmop_channel_t *channels, int nr_channels,
			   purpose_t purpose, strip_t *strips)
{
	filter_t *net;

	if (start < 0 || length <= 0
	    || gpsm_group_common_samplerate(tracks) == -1
	    || (channels && nr_channels != gpsm_grp_nritems(tracks))) {
		return NULL;
	}
	net = filter_creat(NULL);
	if (add_tracks(net, tracks, start, length, channels, purpose, strips)
	    == -1) {
		filter_delete(net);
		return NULL;
	}

	return net;
}


/* Preview.
 */

struct gpsmop_preview {
	filter_t *net;
	filter_param_t *pos;	/* or NULL */
	long length;
	int rate;
	int nr_channels;
	strip_t strips[];
};

int gpsmop_has_equalizer(void)
{
	return plugin_get("triplePara") != NULL;
}

gpsmop_preview_t *gpsmop_preview_new(gpsm_item_t *item, long start, long length,
				     const gpsmop_channel_t *channels,
				     int nr_channels)
{
	gpsm_grp_t *tracks = gpsm_collect_swfiles(item);
	gpsmop_preview_t *preview;
	filter_t *out;

	if (!tracks) {
		return NULL;
	}
	length = MIN(length, gpsm_item_hsize(item) - start);
	preview = calloc(1, sizeof(*preview)
			 + nr_channels * sizeof(strip_t));
	preview->length = length;
	preview->rate = gpsm_group_common_samplerate(tracks);
	preview->nr_channels = nr_channels;
	preview->net = build_net(tracks, start, length, channels, nr_channels,
				 FOR_PREVIEW, preview->strips);
	gpsm_item_destroy((gpsm_item_t *)tracks);
	if (!preview->net || !(out = net_apply_audio_out(preview->net))) {
		gpsmop_preview_free(preview);
		return NULL;
	}
	preview->pos = filterparamdb_get_param(filter_paramdb(out),
					       FILTERPARAM_LABEL_POS);

	return preview;
}

filter_t *gpsmop_preview_net(gpsmop_preview_t *preview)
{
	return preview->net;
}

double gpsmop_preview_position(gpsmop_preview_t *preview)
{
	return preview->pos ? (double)filterparam_val_long(preview->pos)
		/ preview->length : 0.0;
}

int gpsmop_preview_update(gpsmop_preview_t *preview,
			  const gpsmop_channel_t *channels)
{
	int i;

	for (i = 0; i < preview->nr_channels; i++) {
		if (preview->strips[i].volume
		    && set_strip(&preview->strips[i], preview->rate,
				 &channels[i]) == -1) {
			return -1;
		}
	}

	return 0;
}

void gpsmop_preview_free(gpsmop_preview_t *preview)
{
	filter_delete(preview->net);
	free(preview);
}


/* Mix to new tracks.
 */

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

typedef struct {
	gpsmop_task_t task;
	filter_t *net;
	filter_t *out;		/* node that tells the position */
	long length;
	gpsm_grp_t *result;	/* in the project after commit */
} mix_t;

static int run_mix(gpsmop_task_t *task, gpsmop_job_t *job)
{
	mix_t *op = (mix_t *)task;

	job->total = op->length;
	task->changed = 1;
	return gpsmop_run(job, op->net, op->out);
}

static int commit_mix(gpsmop_task_t *task)
{
	mix_t *op = (mix_t *)task;
	gpsm_item_t *track;

	gpsm_grp_foreach_item(op->result, track) {
		gpsm_invalidate_swapfile(gpsm_swfile_filename(track));
	}

	return gpsm_item_place(gpsm_root(), (gpsm_item_t *)op->result, 0,
			       gpsm_item_vsize(gpsm_root()));
}

static void cleanup_mix(gpsmop_task_t *task)
{
	mix_t *op = (mix_t *)task;

	filter_delete(op->net);
	if (op->result && !gpsm_item_parent(op->result)) {
		gpsm_item_destroy((gpsm_item_t *)op->result);
	}
}

/* Connects the network to new tracks of the result. */
static int add_outputs(mix_t *op, gpsmop_mix_t mode)
{
	filter_t *render;

	if (!(render = net_add_plugin_by_name(op->net, "render"))
	    || net_apply_node(op->net, render) == -1) {
		return -1;
	}
	if (mode == GPSMOP_MONO) {
		op->out = add_output(op->net, render, op->result, "mixed",
				     FILTER_PIPEPOS_CENTRE);
	} else if ((op->out = add_output(op->net, render, op->result,
					 "mixed left", FILTER_PIPEPOS_LEFT))) {
		op->out = add_output(op->net, render, op->result,
				     "mixed right", FILTER_PIPEPOS_RIGHT);
	}

	return op->out ? 0 : -1;
}

gpsmop_task_t *gpsmop_mix_task(gpsm_item_t *item, long start, long length,
			       gpsmop_mix_t mode,
			       const gpsmop_channel_t *channels,
			       int nr_channels)
{
	char *label;
	strip_t *strips;
	mix_t *op;

	/* An empty range has nothing to mix. */
	length = MIN(length, gpsm_item_hsize(item) - start);
	if (length <= 0 || !(op = gpsmop_task_new(sizeof(*op), item))) {
		return NULL;
	}
	op->task.run = run_mix;
	op->task.commit = commit_mix;
	op->task.cleanup = cleanup_mix;
	op->length = length;
	if (asprintf(&label, "Mixed: %s", gpsm_item_label(item)) == -1) {
		gpsmop_task_free(&op->task);
		return NULL;
	}
	op->result = gpsm_newgrp(label);
	free(label);
	strips = calloc(gpsm_grp_nritems(op->task.source), sizeof(*strips));
	op->net = build_net(op->task.source, start, length, channels,
			    nr_channels, FOR_RESULT, strips);
	free(strips);
	if (!op->net || add_outputs(op, mode) == -1) {
		gpsmop_task_free(&op->task);
		return NULL;
	}

	return &op->task;
}

gpsm_grp_t *gpsmop_mix(gpsm_item_t *item, long start, long length,
		       gpsmop_mix_t mode,
		       const gpsmop_channel_t *channels, int nr_channels,
		       gpsmop_progress_t progress, void *data)
{
	gpsmop_task_t *task = gpsmop_mix_task(item, start, length, mode,
					      channels, nr_channels);
	gpsm_grp_t *result = task ? ((mix_t *)task)->result : NULL;

	return gpsmop_task_finish(task, progress, data) == 0 ? result : NULL;
}


/* Without PLUGIN_GPSMOP, because it needs input: see gpsmop_mix(). */
int mixer_register(plugin_t * p)
{
	plugin_set(p, PLUGIN_DESCRIPTION,
		   "mix selected items with volume adjusts");
	plugin_set(p, PLUGIN_CATEGORY, "Volume");
	plugin_set(p, PLUGIN_GUI_HELP_PATH, "Mixer");
	plugin_set(p, PLUGIN_LABEL, "Mixer");
	return 0;
}
