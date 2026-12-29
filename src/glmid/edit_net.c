/*
 * edit_net.c
 *
 * Copyright (C) 2001, 2002, 2003 Richard Guenther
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

#include <string.h>
#ifdef HAVE_ALLOCA_H
#include <alloca.h>
#endif
#include "util.h"
#include "swapfile.h"
#include "network_utils.h"
#include "edit_net.h"


/* Helpers to build networks.
 */

/* Returns the audio port number index with the given direction, or NULL.
 * LADSPA control ports do not count. */
static filter_port_t *audio_port(filter_t *node, int direction, int index)
{
	filter_port_t *port;

	filterportdb_foreach_port(filter_portdb(node), port) {
		if (port->flags != direction
		    || filterport_get_property(port, "!CONTROL")) {
			continue;
		}
		if (index-- == 0) {
			return port;
		}
	}

	return NULL;
}

static int count_inputs(filter_t *node)
{
	int cnt = 0;

	while (audio_port(node, FILTER_PORTFLAG_INPUT, cnt)) {
		cnt++;
	}

	return cnt;
}

static filter_pipe_t *connect_nodes(filter_t *source, filter_t *dest)
{
	return filterport_connect(
		filterportdb_get_port(filter_portdb(source), PORTNAME_OUT),
		filterportdb_get_port(filter_portdb(dest), PORTNAME_IN));
}

static int has_plugin(const char *name)
{
	return plugin_query(plugin_get(name), PLUGIN_FILTER) != NULL;
}

static filter_param_t *get_param(filter_t *node, const char *label)
{
	return filterparamdb_get_param(filter_paramdb(node), label);
}

static int init_net(edit_net_t *n, gpsm_item_t *item, long start, long length)
{
	memset(n, 0, sizeof(*n));
	if (!item || start < 0 || length < 0) {
		return -1;
	}
	n->start = start;
	n->length = length;
	n->net = filter_creat(NULL);
	n->tracks = gpsm_collect_swfiles(item);

	return n->net && n->tracks ? 0 : -1;
}


/* Preview and apply.
 */

int edit_net_accepts(plugin_t *plugin, int nr_tracks)
{
	filter_t *filter = plugin_query(plugin, PLUGIN_FILTER);
	const char *category = plugin_query(plugin, PLUGIN_CATEGORY);
	filter_port_t *port;
	int in = 0, out = 0;

	/* "ping" measures the latency of a network. */
	if (!filter || !category || strcmp(category, "Routing") == 0
	    || strcmp(plugin->name, "ping") == 0) {
		return 0;
	}

	filterportdb_foreach_port(filter_portdb(filter), port) {
		if (filterport_get_property(port, "!CONTROL")) {
			continue;
		}
		if (!FILTER_PORTS_ARE_COMPATIBLE(filterport_type(port),
						 FILTER_PORTTYPE_SAMPLE)) {
			return 0;
		}
		in += filterport_is_input(port);
		out += filterport_is_output(port);
	}

	/* A filter with one input gets a copy for each track. */
	return in == out && (in == 1 || (in > 1 && in == nr_tracks));
}

/* Sends track number nr through effect into dest. A filter with several inputs
 * takes as many tracks, so *node is the filter of the previous track. */
static int add_effect(edit_net_t *n, gpsm_item_t *track, int nr,
		      filter_t *effect, filter_t **node, filter_t *dest)
{
	int nr_inputs = count_inputs(effect);
	filter_t *swin;
	int channel;

	if (nr_inputs == 0) {
		return -1;
	}
	channel = nr % nr_inputs;
	if (channel == 0) {
		*node = filter_creat(effect);
		if (filter_add_node(n->net, *node, "effect") == -1) {
			filter_delete(*node);
			return -1;
		}
	}
	swin = net_add_gpsm_input(n->net, (gpsm_swfile_t *)track,
				  n->start, n->length, n->loop);
	if (!swin || !filterport_connect(
		    audio_port(swin, FILTER_PORTFLAG_OUTPUT, 0),
		    audio_port(*node, FILTER_PORTFLAG_INPUT, channel))
	    || !filterport_connect(
		    audio_port(*node, FILTER_PORTFLAG_OUTPUT, channel),
		    audio_port(dest, FILTER_PORTFLAG_INPUT, 0))) {
		return -1;
	}
	n->pos = get_param(swin, FILTERPARAM_LABEL_POS);

	return 0;
}

/* Adds a temporary swfile for the filtered track number nr. */
static filter_t *add_result(edit_net_t *n, int nr)
{
	gpsm_swfile_t *result = gpsm_newswfile("Apply");

	gpsm_vbox_insert(n->result, (gpsm_item_t *)result, 0, nr);

	return net_add_gpsm_output(n->net, result, 0, -1, 0);
}

/* Sends all tracks through copies of effect, which follow its parameters, into
 * render. If render is NULL, saves the result and does not follow. */
static int add_effects(edit_net_t *n, filter_t *effect, filter_t *render)
{
	filter_t *template, *dest, *node = NULL, *prev = NULL;
	gpsm_item_t *track;
	int res = 0;
	int i = 0;

	/* Use copies of a copy. Linking adds signal handlers to effect, which
	 * must not get into the next node. */
	if (!(template = filter_creat(effect))) {
		return -1;
	}
	gpsm_grp_foreach_item(n->tracks, track) {
		dest = render ? render : add_result(n, i);
		if (!dest
		    || add_effect(n, track, i++, template, &node, dest) == -1) {
			res = -1;
			break;
		}
		if (render && node != prev) {
			net_link_params(node, effect);
			prev = node;
		}
	}
	filter_delete(template);

	return res;
}

edit_net_error_t edit_net_preview(edit_net_t *n, gpsm_item_t *item,
				  long start, long length,
				  filter_t *effect, int options)
{
	filter_t *render;

	if (init_net(n, item, start, length) == -1 || length == 0) {
		return EDIT_NET_FAILED;
	}
	if (!has_plugin("audio_out")) {
		return EDIT_NET_NO_OUTPUT;
	}
	n->loop = (options & EDIT_NET_LOOP) != 0;

	return net_add_audio_out(n->net, &render)
		&& add_effects(n, effect, render) == 0
		? EDIT_NET_OK : EDIT_NET_FAILED;
}

edit_net_error_t edit_net_apply(edit_net_t *n, gpsm_item_t *item,
				long start, long length, filter_t *effect)
{
	if (init_net(n, item, start, length) == -1 || length == 0) {
		return EDIT_NET_FAILED;
	}

	return (n->result = gpsm_newgrp("Apply"))
		&& add_effects(n, effect, NULL) == 0
		? EDIT_NET_OK : EDIT_NET_FAILED;
}

/* Replaces length samples at start in track by the open file source. */
static int replace_range(gpsm_item_t *track, swfd_t source, swfd_t dest,
			 long start, long length, apply_mode_t mode)
{
	long filename = gpsm_swfile_filename(track);
	long skip = MAX(0, -start);
	long cut, insert;
	struct sw_stat sst, dst;

	if (sw_fstat(source, &sst) == -1 || sw_fstat(dest, &dst) == -1) {
		return -1;
	}

	/* The range may begin before the track and end after it. */
	start += skip;
	cut = MIN(length - skip, (long)(dst.size/SAMPLE_SIZE) - start);
	if (cut <= 0) {
		return 0;
	}
	insert = MAX(0, (long)(sst.size/SAMPLE_SIZE) - skip);
	if (mode == APPLY_KEEP_LENGTH) {
		cut = insert = MIN(cut, insert);
	}

	if (sw_lseek(dest, start*SAMPLE_SIZE, SEEK_SET) == -1
	    || sw_sendfile(SW_NOFILE, dest, cut*SAMPLE_SIZE,
			   SWSENDFILE_CUT) == -1
	    || sw_lseek(dest, start*SAMPLE_SIZE, SEEK_SET) == -1
	    || (insert > 0
		&& (sw_lseek(source, skip*SAMPLE_SIZE, SEEK_SET) == -1
		    || sw_sendfile(dest, source, insert*SAMPLE_SIZE,
				   SWSENDFILE_INSERT) == -1))) {
		return -1;
	}

	if (insert > cut) {
		gpsm_notify_swapfile_insert(filename, start + cut,
					    insert - cut);
	} else if (insert < cut) {
		gpsm_notify_swapfile_cut(filename, start, cut - insert);
	}
	gpsm_notify_swapfile_change(filename, start, MIN(cut, insert));

	return 0;
}

int edit_net_apply_finish(edit_net_t *n, apply_mode_t mode)
{
	gpsm_item_t *track, *result;

	if (filter_has_error(n->net)
	    || gpsm_op_prepare((gpsm_item_t *)n->tracks) == -1) {
		return -1;
	}

	result = gpsm_grp_first(n->result);
	gpsm_grp_foreach_item(n->tracks, track) {
		swfd_t source = sw_open(gpsm_swfile_filename(result), O_RDONLY);
		swfd_t dest = sw_open(gpsm_swfile_filename(track), O_RDWR);
		int res = -1;

		if (source != -1 && dest != -1) {
			res = replace_range(
				track, source, dest,
				n->start - gpsm_item_hposition(track),
				n->length, mode);
		}
		sw_close(source);
		sw_close(dest);
		if (res == -1) {
			gpsm_op_undo_and_forget((gpsm_item_t *)n->tracks);
			return -1;
		}
		result = gpsm_grp_next(n->result, result);
	}

	return 0;
}


/* Play and record.
 */

static int track_plays(int flags, int solo_mode)
{
	if (flags & TRACK_SOLO) {
		return 1;
	}
	if (flags & TRACK_MUTE) {
		return 0;
	}

	return !solo_mode || (flags & TRACK_RECORD);
}

/* Adds the audio input, with the sample rate of the tracks. It stops by itself,
 * unless with EDIT_NET_EXTEND. */
static filter_t *add_audio_in(edit_net_t *n, int options)
{
	filter_t *ain = net_add_plugin_by_name(n->net, "audio_in");
	int rate = gpsm_swfile_samplerate(gpsm_grp_first(n->tracks));
	double duration;

	if (!ain) {
		return NULL;
	}
	filterparam_set_long(get_param(ain, "rate"), rate);
	if (!(options & EDIT_NET_EXTEND)) {
		/* One more sample, because the plugins round down. */
		duration = (double)(n->length + 1) / rate;
		filterparam_set(get_param(ain, "duration"), &duration);
	}

	return ain;
}

/* Records into track, and also plays the input if render is not NULL. */
static edit_net_error_t record_track(edit_net_t *n, gpsm_swfile_t *track,
				     filter_t *ain, filter_t *render,
				     long rec_start, int options)
{
	filter_t *one2n, *swout;
	long size = -1;

	if (!(options & EDIT_NET_EXTEND)) {
		size = n->start + n->length - rec_start;
	}
	if (!(swout = net_add_gpsm_output(n->net, track, rec_start, size, 0))) {
		return EDIT_NET_FAILED;
	}
	filterparam_set_long(get_param(swout, "drop"), rec_start - n->start);
	if (!n->pos) {
		n->pos = get_param(swout, FILTERPARAM_LABEL_POS);
	}

	if (!render) {
		return connect_nodes(ain, swout)
			? EDIT_NET_OK : EDIT_NET_TOO_MANY_TRACKS;
	}
	if (!(one2n = net_add_plugin_by_name(n->net, "one2n"))) {
		return EDIT_NET_FAILED;
	}
	if (!connect_nodes(ain, one2n)) {
		return EDIT_NET_TOO_MANY_TRACKS;
	}

	return connect_nodes(one2n, render) && connect_nodes(one2n, swout)
		? EDIT_NET_OK : EDIT_NET_FAILED;
}

static edit_net_error_t play_track(edit_net_t *n, gpsm_swfile_t *track,
				   filter_t *render, long length)
{
	filter_t *swin = net_add_gpsm_input(n->net, track, n->start, length,
					    n->loop);

	return swin && connect_nodes(swin, render)
		? EDIT_NET_OK : EDIT_NET_FAILED;
}

/* Checks if the options make sense for these tracks. Counts the tracks that
 * play and record. */
static edit_net_error_t check_play(const edit_net_t *n, const int *flags,
				   int solo_mode, long rec_start, int options,
				   int *play_cnt, int *rec_cnt)
{
	int nr_tracks = gpsm_grp_nritems(n->tracks);
	int i;

	*play_cnt = *rec_cnt = 0;
	for (i = 0; i < nr_tracks; i++) {
		*play_cnt += track_plays(flags[i], solo_mode) != 0;
		*rec_cnt += (flags[i] & TRACK_RECORD) != 0;
	}
	if (*play_cnt > 0 && !has_plugin("audio_out")) {
		return EDIT_NET_NO_OUTPUT;
	}
	if (*rec_cnt > 0 && !has_plugin("audio_in")) {
		return EDIT_NET_NO_INPUT;
	}
	if (!(options & EDIT_NET_RECORD)) {
		if (*play_cnt == 0) {
			return EDIT_NET_NOTHING_TO_PLAY;
		}
		return n->length > 0 ? EDIT_NET_OK : EDIT_NET_FAILED;
	}
	if (*rec_cnt == 0) {
		return EDIT_NET_NOTHING_TO_RECORD;
	}
	if (rec_start < n->start
	    || (!(options & EDIT_NET_EXTEND)
		&& rec_start >= n->start + n->length)) {
		return EDIT_NET_FAILED;
	}

	return EDIT_NET_OK;
}

edit_net_error_t edit_net_play(edit_net_t *n, gpsm_item_t *item,
			       const int *tracks, long start, long length,
			       long rec_start, int options)
{
	filter_t *aout, *render = NULL, *ain = NULL;
	gpsm_item_t *track;
	edit_net_error_t res;
	int nr_tracks, play_cnt, rec_cnt, i;
	int solo_mode = 0;
	int *flags;

	if (init_net(n, item, start, length) == -1) {
		return EDIT_NET_FAILED;
	}

	nr_tracks = gpsm_grp_nritems(n->tracks);
	flags = alloca(nr_tracks * sizeof(int));
	for (i = 0; i < nr_tracks; i++) {
		flags[i] = tracks[i];
		if (!(options & EDIT_NET_RECORD)) {
			flags[i] &= ~TRACK_RECORD;
		}
		solo_mode |= flags[i] & TRACK_SOLO;
	}
	res = check_play(n, flags, solo_mode, rec_start, options,
			 &play_cnt, &rec_cnt);
	if (res != EDIT_NET_OK) {
		return res;
	}
	n->loop = (options & EDIT_NET_LOOP) && rec_cnt == 0;

	/* Create the network. */
	if (play_cnt > 0) {
		if (!(aout = net_add_audio_out(n->net, &render))) {
			return EDIT_NET_FAILED;
		}
		n->pos = get_param(aout, FILTERPARAM_LABEL_POS);
	}
	if (rec_cnt > 0 && !(ain = add_audio_in(n, options))) {
		return EDIT_NET_FAILED;
	}
	i = 0;
	gpsm_grp_foreach_item(n->tracks, track) {
		int records = flags[i] & TRACK_RECORD;
		int plays = track_plays(flags[i++], solo_mode);

		if (records) {
			res = record_track(n, (gpsm_swfile_t *)track, ain,
					   plays ? render : NULL,
					   rec_start, options);
		}
		if (plays && res == EDIT_NET_OK) {
			res = play_track(n, (gpsm_swfile_t *)track, render,
					 records ? rec_start - start : length);
		}
		if (res != EDIT_NET_OK) {
			return res;
		}
	}

	if (rec_cnt > 0) {
		if (gpsm_op_prepare((gpsm_item_t *)n->tracks) == -1) {
			return EDIT_NET_FAILED;
		}
		n->undo_saved = 1;
	}

	return EDIT_NET_OK;
}

long edit_net_play_finish(edit_net_t *n)
{
	filter_t *node;
	long xruns = 0;

	filter_foreach_node(n->net, node) {
		filter_param_t *param;
		long filename, start, size;

		if ((param = get_param(node, "XRUNs"))) {
			xruns = filterparam_val_long(param);
		}

		/* Only swapfile_out nodes have a changed range. */
		if (!(param = get_param(node, "changed_start"))) {
			continue;
		}
		start = filterparam_val_long(param);
		size = filterparam_val_long(get_param(node, "changed_end"))
			- start + 1;
		filename = filterparam_val_long(get_param(node, "filename"));
		if (start < 0) {
			continue;
		}

		/* A failed write may have changed samples after changed_end.
		 * Only the message tells, the node's error number is reset. */
		if (filter_errstr(node)) {
			gpsm_invalidate_swapfile(filename);
			n->undo_saved = 0;
		} else if (size > 0) {
			gpsm_notify_swapfile_change(filename, start, size);
			n->undo_saved = 0;
		}
	}

	return xruns;
}


long edit_net_position(const edit_net_t *n)
{
	long pos = filterparam_val_long(n->pos);

	return n->start + (n->loop ? pos % n->length : pos);
}

void edit_net_cleanup(edit_net_t *n)
{
	if (n->undo_saved) {
		gpsm_op_forget((gpsm_item_t *)n->tracks);
	}
	filter_delete(n->net);
	if (n->result) {
		gpsm_item_destroy((gpsm_item_t *)n->result);
	}
	if (n->tracks) {
		gpsm_item_destroy((gpsm_item_t *)n->tracks);
	}
	memset(n, 0, sizeof(*n));
}
