#ifndef _EDIT_NET_H
#define _EDIT_NET_H

/*
 * edit_net.h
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

/* Networks that preview or apply a filter on a range of gpsm tracks, or play
 * and record them. For each network
 * - build it with edit_net_preview(), edit_net_apply() or edit_net_play()
 * - run n->net with filter_launch() and filter_start(), then poll
 *   filter_is_ready() or stop it with filter_terminate()
 * - call edit_net_apply_finish() or edit_net_play_finish()
 * - call edit_net_cleanup(), whatever happened before, but never while the
 *   network runs.
 * Call these functions from the main thread, they send gpsm signals. Positions
 * and lengths are in samples, positions relative to the item.
 */

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include "filter.h"
#include "gpsm.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
	EDIT_NET_OK,
	EDIT_NET_FAILED,		/* bad range or cannot connect */
	EDIT_NET_NO_OUTPUT,		/* no audio output plugin */
	EDIT_NET_NO_INPUT,		/* no audio input plugin */
	EDIT_NET_NOTHING_TO_PLAY,	/* every track is muted */
	EDIT_NET_NOTHING_TO_RECORD,	/* no track is set to record */
	EDIT_NET_TOO_MANY_TRACKS	/* more than the input can record */
} edit_net_error_t;

/* Options for edit_net_preview() and edit_net_play(). */
typedef enum {
	EDIT_NET_LOOP = 1,	/* repeat until stopped, not while recording */
	EDIT_NET_RECORD = 2,	/* record into tracks with TRACK_RECORD */
	EDIT_NET_EXTEND = 4	/* record until stopped, past the range */
} edit_net_options_t;

/* State of a track in edit_net_play(). */
typedef enum {
	TRACK_RECORD = 1,
	TRACK_MUTE = 2,
	TRACK_SOLO = 4
} track_flags_t;

typedef enum {
	APPLY_KEEP_LENGTH,	/* never move what follows the range */
	APPLY_CHANGE_LENGTH	/* replace the range by the whole result */
} apply_mode_t;

typedef struct {
	filter_t *net;
	gpsm_grp_t *tracks;	/* links to the edited swfiles */
	long start, length;
	int undo_saved;		/* nonzero while nothing was recorded into the
				 * saved undo step */
	/* private */
	gpsm_grp_t *result;	/* output of the applied filter, by track */
	filter_param_t *pos;
	int loop;
} edit_net_t;

/* Returns nonzero if edit_net_preview() and edit_net_apply() can use the plugin
 * as effect on nr_tracks tracks, and if a user may want that. */
int edit_net_accepts(plugin_t *plugin, int nr_tracks);

/* Plays the range of item through effect. Parameters set on effect while the
 * network runs change the sound. effect stays owned by the caller. */
edit_net_error_t edit_net_preview(edit_net_t *n, gpsm_item_t *item,
				  long start, long length,
				  filter_t *effect, int options);

/* Runs the range of item through a copy of effect into temporary swfiles. */
edit_net_error_t edit_net_apply(edit_net_t *n, gpsm_item_t *item,
				long start, long length, filter_t *effect);

/* Copies the result of edit_net_apply() into the tracks, as one undo step. Call
 * it when the network has ended by itself, but not after filter_terminate():
 * that leaves a partial result without an error. Returns 0 on success. If the
 * network or the copy failed, returns -1 and leaves the tracks unchanged. */
int edit_net_apply_finish(edit_net_t *n, apply_mode_t mode);

/* Plays the range of item, and records with EDIT_NET_RECORD, as one undo step.
 * tracks holds the track_flags_t of each swfile, in the order of
 * gpsm_collect_swfiles(). A track plays if it is solo. Without solo, it plays
 * unless muted, or unless another track is solo and it does not record.
 * Recording starts at rec_start. Before that, recorded tracks play their old
 * content. */
edit_net_error_t edit_net_play(edit_net_t *n, gpsm_item_t *item,
			       const int *tracks, long start, long length,
			       long rec_start, int options);

/* Sends the gpsm signals for what was recorded. Call it also after an error or
 * a stop. Returns the number of overruns of the audio input. */
long edit_net_play_finish(edit_net_t *n);

/* Returns the position in item that the running network has reached. */
long edit_net_position(const edit_net_t *n);

/* Frees all but n itself. Drops the undo step if no track can have changed. */
void edit_net_cleanup(edit_net_t *n);

#ifdef __cplusplus
}
#endif

#endif
