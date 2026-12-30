/*
 * clipboard.c
 *
 * Copyright (C) 2001, 2002, 2004 Richard Guenther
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

#include "glame_types.h"
#include "swapfile.h"
#include "gpsm.h"
#include "clipboard.h"


static gpsm_grp_t *root = NULL;


void clipboard_empty()
{
	gpsm_item_destroy((gpsm_item_t *)root);
	root = NULL;
}

int clipboard_is_empty()
{
	return root == NULL;
}

long clipboard_hsize()
{
	if (!root)
		return 0;
	return gpsm_item_hsize(root);
}

long clipboard_vsize()
{
	if (!root)
		return 0;
	return gpsm_item_vsize(root);
}


gpsm_grp_t *clipboard_get()
{
	gpsm_grp_t *grp;
	gpsm_item_t *item;
	gpsm_swfile_t *swfile;

	if (!root)
		return NULL;

	grp = gpsm_newgrp("clipboard");
	gpsm_grp_foreach_item(root, item) {
		if (!(swfile = gpsm_swfile_cow((gpsm_swfile_t *)item))) {
			gpsm_item_destroy((gpsm_item_t *)grp);
			return NULL;
		}
		gpsm_item_place(grp, (gpsm_item_t *)swfile,
				0, gpsm_item_vsize(grp));
	}

	return grp;
}


int clipboard_can_paste(gpsm_item_t *item)
{
	gpsm_item_t *it;

	if (!item || !root)
		return 0;

	if (GPSM_ITEM_IS_SWFILE(item))
		return gpsm_grp_nritems(root) == 1;
	gpsm_grp_foreach_item(item, it)
		if (!GPSM_ITEM_IS_SWFILE(it))
			return 0;

	return gpsm_grp_nritems(root) == gpsm_grp_nritems(item);
}


/* Copies [pos, pos + size[ from source to the new file dest. Handles
 * out-of source file positions and sizes (pads/prepends with zeros).
 * Returns 0 on success, -1 on error. */
int copy_one(gpsm_swfile_t *dest, gpsm_swfile_t *source,
	     long pos, long size, int extra_flags)
{
	swfd_t sfd = -1, dfd = -1;
	long start, length;
	int res = 0;

	sfd = sw_open(gpsm_swfile_filename(source), O_RDONLY);
	if (dest)
		dfd = sw_open(gpsm_swfile_filename(dest), O_WRONLY);
	if (sfd == -1 || (dest && dfd == -1))
		goto err;
	start = MAX(0, pos);
	if (sw_lseek(sfd, start*SAMPLE_SIZE, SEEK_SET) == -1)
		res = -1;
	if (dest)
		if (sw_lseek(dfd, -MIN(0, pos)*SAMPLE_SIZE, SEEK_SET) == -1)
			res = -1;
	/* Negative if source ends before the range, or starts behind it. */
	length = MIN(gpsm_item_hsize(source) - MAX(0, pos),
		     (size + MIN(0, pos)));
	length = MAX(0, length);
	res |= sw_sendfile(dest ? dfd : SW_NOFILE, sfd, length*SAMPLE_SIZE,
			   SWSENDFILE_INSERT|extra_flags);
	if (extra_flags == SWSENDFILE_CUT && res == 0 && length > 0)
		gpsm_notify_swapfile_cut(gpsm_swfile_filename(source),
					 start, length);
	if (dest) {
		res |= sw_ftruncate(dfd, size*SAMPLE_SIZE);
		gpsm_invalidate_swapfile(gpsm_swfile_filename(dest));
	}
	if (res != 0)
		goto err;
	if (dest)
		sw_close(dfd);
	sw_close(sfd);
	return 0;

 err:
	if (dest) {
		sw_ftruncate(dfd, 0);
		sw_close(dfd);
	}
	sw_close(sfd);
	return -1;
}

/* Pastes from source to dest at position pos. Handles out-of dest file
 * positions. Returns 0 on success, -1 on error. */
static int paste_one(gpsm_swfile_t *dest, gpsm_swfile_t *source,
		     long pos, int flags)
{
	swfd_t sfd, dfd;
	int res = 0;

	sfd = sw_open(gpsm_swfile_filename(source), O_RDONLY);
	dfd = sw_open(gpsm_swfile_filename(dest), O_WRONLY);
	if (sfd == -1 || dfd == -1)
		goto err;
	/* The only difficult case is negative pos - others are handled
	 * by sw_sendfile. */
	if (pos < 0) {
		/* We need to prepend -pos "zeros" to dest. */
		swfd_t zfd;
		long name;
		while ((zfd = sw_open(name = rand(), O_RDWR|O_CREAT|O_EXCL)) == -1)
			;
		sw_unlink(name);
		sw_ftruncate(zfd, -pos*SAMPLE_SIZE);
		res |= sw_sendfile(dfd, zfd, -pos*SAMPLE_SIZE,
				   flags);
		sw_close(zfd);
	}
	if (sw_lseek(dfd, abs(pos)*SAMPLE_SIZE, SEEK_SET) == -1)
		res = -1;
	res |= sw_sendfile(dfd, sfd, gpsm_item_hsize(source)*SAMPLE_SIZE,
			   flags);
	if (flags & SWSENDFILE_INSERT)
		gpsm_notify_swapfile_insert(gpsm_swfile_filename(dest),
					    MIN(gpsm_item_hsize(dest), MAX(0, pos)),
					    (-MIN(0, pos) + gpsm_item_hsize(source) + MAX(0, pos - gpsm_item_hsize(dest))));
	else
		gpsm_notify_swapfile_change(gpsm_swfile_filename(dest),
					    MIN(gpsm_item_hsize(dest), MAX(0, pos)),
					    (-MIN(0, pos) + gpsm_item_hsize(source) + MAX(0, pos - gpsm_item_hsize(dest))));
	if (res != 0)
		goto err;
	sw_close(dfd);
	sw_close(sfd);
	return 0;

 err:
	sw_close(dfd);
	sw_close(sfd);
	return -1;
}


static int delete_range(gpsm_item_t *item, long pos, long size)
{
	gpsm_item_t *it;

	if (!item || pos < 0 || size <= 0)
		return -1;
	if (GPSM_ITEM_IS_GRP(item) && gpsm_grp_nritems(item) == 0)
		return -1;

	if (GPSM_ITEM_IS_SWFILE(item)) {
		return copy_one(NULL, (gpsm_swfile_t *)item,
				pos, size, SWSENDFILE_CUT);
	}

	gpsm_grp_foreach_item(item, it) {
		if (!GPSM_ITEM_IS_SWFILE(it))
			return -1;
		if (copy_one(NULL, (gpsm_swfile_t *)it,
			     pos - gpsm_item_hposition(it), size,
			     SWSENDFILE_CUT) == -1)
			return -1;
	}

	return 0;
}

int clipboard_delete(gpsm_item_t *item, long pos, long size)
{
	struct op *op = gpsm_op_save(item);

	return op ? gpsm_op_finish(op, delete_range(item, pos, size)) : -1;
}

static int crop_range(gpsm_item_t *item, long pos, long size)
{
	long behind;

	if (!item || pos < 0 || size <= 0)
		return -1;

	behind = gpsm_item_hsize(item) - (pos + size);
	if (behind > 0 && delete_range(item, pos + size, behind) == -1)
		return -1;

	return pos > 0 ? delete_range(item, 0, pos) : 0;
}

int clipboard_crop(gpsm_item_t *item, long pos, long size)
{
	struct op *op = gpsm_op_save(item);

	return op ? gpsm_op_finish(op, crop_range(item, pos, size)) : -1;
}


/* Cut and copy operations. Mode 1 == cut, 2 == copy. */
static int clipboard_cut_copy(gpsm_item_t *item, long pos, long size,
			      int sendfile_flags)
{
	gpsm_grp_t *grp;
	gpsm_item_t *it;

	if (!item || pos < 0 || size <= 0)
		return -1;
	if (GPSM_ITEM_IS_GRP(item) && gpsm_grp_nritems(item) == 0)
		return -1;

	grp = gpsm_newgrp("clipboard");

	if (GPSM_ITEM_IS_SWFILE(item)) {
		gpsm_swfile_t *swfile;
		swfile = gpsm_newswfile("track");
		gpsm_swfile_set(swfile, gpsm_swfile_samplerate(item),
				gpsm_swfile_position(item));
		gpsm_item_place(grp, (gpsm_item_t *)swfile,
				0, gpsm_item_vsize(grp));
		if (copy_one(swfile, (gpsm_swfile_t *)item,
			     pos, size, sendfile_flags) == -1)
			goto err;
		goto ok;
	}

	gpsm_grp_foreach_item(item, it) {
		gpsm_swfile_t *swfile;
		if (!GPSM_ITEM_IS_SWFILE(it))
			goto err;
		swfile = gpsm_newswfile("track");
		gpsm_swfile_set(swfile, gpsm_swfile_samplerate(it),
				gpsm_swfile_position(it));
		gpsm_item_place(grp, (gpsm_item_t *)swfile,
				0, gpsm_item_vsize(grp));
		if (copy_one(swfile, (gpsm_swfile_t *)it,
			     pos - gpsm_item_hposition(it), size,
			     sendfile_flags) == -1)
			goto err;
	}

 ok:
	gpsm_item_destroy((gpsm_item_t *)root);
	root = grp;
	return 0;

 err:
	gpsm_item_destroy((gpsm_item_t *)grp);
	return -1;
}

int clipboard_cut(gpsm_item_t *item, long pos, long size)
{
	struct op *op = gpsm_op_save(item);

	return op ? gpsm_op_finish(op, clipboard_cut_copy(item, pos, size,
							  SWSENDFILE_CUT)) : -1;
}

int clipboard_copy(gpsm_item_t *item, long pos, long size)
{
	return clipboard_cut_copy(item, pos, size, 0);
}

/* Pastes or replaces, depending on the flags for sw_sendfile. */
static int paste_tracks(gpsm_item_t *item, long pos, int flags)
{
	gpsm_swfile_t *source, *dest;

	if (!item || pos < 0 || !clipboard_can_paste(item))
		return -1;

	/* paste from single file into single file is simple. */
	source = (gpsm_swfile_t *)gpsm_grp_first(root);
	if (GPSM_ITEM_IS_SWFILE(item))
		return paste_one((gpsm_swfile_t *)item, source,
				 pos, flags);

	/* now for the complicated multi-file to group case. */
	dest = (gpsm_swfile_t *)gpsm_grp_first(item);
	do {
		if (paste_one(dest, source,
			      pos - gpsm_item_hposition(dest),
			      flags) == -1)
			return -1;

		source = (gpsm_swfile_t *)gpsm_grp_next(root, source);
		dest = (gpsm_swfile_t *)gpsm_grp_next(item, dest);
	} while (source && dest);

	return 0;
}

int clipboard_paste(gpsm_item_t *item, long pos)
{
	struct op *op = gpsm_op_save(item);

	return op ? gpsm_op_finish(op, paste_tracks(item, pos,
						    SWSENDFILE_INSERT)) : -1;
}

int clipboard_replace(gpsm_item_t *item, long pos)
{
	struct op *op = gpsm_op_save(item);

	return op ? gpsm_op_finish(op, paste_tracks(item, pos, 0)) : -1;
}


struct clipboard_mix {
	gpsm_grp_t *tracks;	/* links */
	gpsm_swfile_t **copies;	/* of the tracks */
	gpsm_grp_t *clip;
	long pos;
};

clipboard_mix_t *clipboard_mix_new(gpsm_item_t *item, long pos)
{
	clipboard_mix_t *mix;

	if (pos < 0 || !clipboard_can_paste(item)
	    || !(mix = ALLOC(clipboard_mix_t))) {
		return NULL;
	}
	mix->tracks = GPSM_ITEM_IS_GRP(item) ? gpsm_grp_link((gpsm_grp_t *)item)
		: gpsm_collect_swfiles(item);
	mix->copies = gpsmop_copy_tracks(mix->tracks);
	mix->clip = clipboard_get();
	mix->pos = pos;
	if (!mix->copies || !mix->clip) {
		clipboard_mix_free(mix);
		return NULL;
	}

	return mix;
}

typedef struct {
	gpsmop_progress_t progress;
	void *data;
	double done, total;	/* in samples */
} mix_progress_t;

/* Adds size samples of source from start on to dest at pos. */
static int mix_one(gpsm_swfile_t *dest, long pos, gpsm_swfile_t *source,
		   long start, long size, mix_progress_t *progress)
{
	SAMPLE ss[4096], ds[4096];
	swfd_t sfd = sw_open(gpsm_swfile_filename(source), O_RDONLY);
	swfd_t dfd = sw_open(gpsm_swfile_filename(dest), O_RDWR);
	int res = sfd == -1 || dfd == -1 ? -1 : 0;
	long done, i;
	ssize_t bytes;

	for (done = 0; done < size && res == 0; done += i) {
		bytes = MIN(sizeof(ss), (size - done) * SAMPLE_SIZE);
		sw_lseek(sfd, (start + done) * SAMPLE_SIZE, SEEK_SET);
		sw_lseek(dfd, (pos + done) * SAMPLE_SIZE, SEEK_SET);
		if (sw_read(sfd, ss, bytes) != bytes
		    || sw_read(dfd, ds, bytes) != bytes) {
			res = -1;
		}
		for (i = 0; i < bytes / SAMPLE_SIZE && res == 0; i++) {
			ds[i] += ss[i];
		}
		sw_lseek(dfd, (pos + done) * SAMPLE_SIZE, SEEK_SET);
		if (res == 0 && sw_write(dfd, ds, bytes) != bytes) {
			res = -1;
		}
		progress->done += i;
		if (progress->progress && progress->progress(
			    progress->done / progress->total,
			    progress->data) != 0) {
			res = -1;
		}
	}
	sw_close(sfd);
	sw_close(dfd);

	return res;
}

int clipboard_mix_run(clipboard_mix_t *mix, gpsmop_progress_t progress,
		      void *data)
{
	mix_progress_t state = { progress, data, 0, 1 };
	gpsm_item_t *track, *source;
	gpsm_swfile_t *copy;
	long pos, start;
	int i = 0;

	/* At least what is really mixed */
	gpsm_grp_foreach_item(mix->clip, source) {
		state.total += gpsm_item_hsize(source);
	}
	source = gpsm_grp_first(mix->clip);
	gpsm_grp_foreach_item(mix->tracks, track) {
		/* The track may start behind the position. */
		pos = mix->pos - gpsm_item_hposition(track);
		start = MAX(0, -pos);
		pos = MAX(0, pos);
		copy = mix->copies[i++];
		if (mix_one(copy, pos, (gpsm_swfile_t *)source, start,
			    MIN(gpsm_item_hsize(source) - start,
				gpsm_item_hsize(copy) - pos),
			    &state) == -1) {
			return -1;
		}
		source = gpsm_grp_next(mix->clip, source);
	}

	return 0;
}

int clipboard_mix_commit(clipboard_mix_t *mix)
{
	return gpsmop_commit(mix->tracks, mix->copies);
}

void clipboard_mix_free(clipboard_mix_t *mix)
{
	gpsmop_free_copies(mix->tracks, mix->copies);
	gpsm_item_destroy((gpsm_item_t *)mix->tracks);
	gpsm_item_destroy((gpsm_item_t *)mix->clip);
	free(mix);
}
