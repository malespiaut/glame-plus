/*
 * fade.c
 * $Id: fader.c,v 1.3 2001/06/13 12:54:28 mag Exp $
 *
 * Copyright (C) 2001, 2002, 2003, 2004 Alexander Ehlert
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
 */

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
#include "filter.h"
#include "util.h"
#include "glplugin.h"
#include "gpsm.h"
#include "gpsmop.h"
#include "swapfile.h"

PLUGIN_SET(fader, "fadein fadeout")

typedef enum {
	FADE_IN,
	FADE_OUT
} fade_t;

/* Fades size samples at pos in the file. The first one is number first of the
 * length samples of the fade. */
static int fade_samples(swfd_t fd, long pos, long size, long first,
			long length, fade_t direction)
{
	SAMPLE s[4096];
	long i;

	if (sw_lseek(fd, pos*SAMPLE_SIZE, SEEK_SET) == -1
	    || sw_read(fd, s, size*SAMPLE_SIZE) != size*SAMPLE_SIZE) {
		return -1;
	}
	for (i = 0; i < size; i++) {
		double gain = (double)(first + i)/length;
		s[i] *= direction == FADE_IN ? gain : 1.0 - gain;
	}
	if (sw_lseek(fd, pos*SAMPLE_SIZE, SEEK_SET) == -1
	    || sw_write(fd, s, size*SAMPLE_SIZE) != size*SAMPLE_SIZE) {
		return -1;
	}

	return 0;
}

/* See gpsmop_func_t. */
static int fade(gpsm_item_t *item, long start, long length,
		gpsmop_progress_t progress, void *data, fade_t direction)
{
	gpsm_item_t *track;
	double finished = 0.0;
	int res = 0;

	gpsm_grp_foreach_item(item, track) {
		long offset = start - gpsm_item_hposition(track);
		long pos = MAX(0, offset);
		long end = MIN(offset + length, gpsm_item_hsize(track));
		swfd_t fd;

		if (pos >= end) {
			continue;
		}
		if ((fd = sw_open(gpsm_swfile_filename(track), O_RDWR)) == -1) {
			return -1;
		}
		while (pos < end && res == 0) {
			long size = MIN(4096, end - pos);

			res = fade_samples(fd, pos, size, pos - offset,
					   length, direction);
			pos += size;
			finished += (double)size/length
				/ gpsm_grp_nritems(item);
			if (progress && progress(MIN(1.0, finished), data)) {
				res = -1;
			}
		}
		sw_close(fd);
	}

	return res;
}

static int fadein_gpsm(gpsm_item_t *item, long start, long length,
		       gpsmop_progress_t progress, void *data)
{
	return fade(item, start, length, progress, data, FADE_IN);
}

static int fadeout_gpsm(gpsm_item_t *item, long start, long length,
			gpsmop_progress_t progress, void *data)
{
	return fade(item, start, length, progress, data, FADE_OUT);
}

int fadein_register(plugin_t *p)
{
	plugin_set(p, PLUGIN_CATEGORY, "Volume");
	plugin_set(p, PLUGIN_DESCRIPTION, "do a linear volume" 
			" envelope for selection");
  	plugin_set(p, PLUGIN_GPSMOP, fadein_gpsm);
	plugin_set(p, PLUGIN_LABEL, "Fade In");
	return 0;
}

int fadeout_register(plugin_t *p)
{
	plugin_set(p, PLUGIN_CATEGORY, "Volume");
	plugin_set(p, PLUGIN_DESCRIPTION, "do a linear volume" 
			" envelope for selection");
  	plugin_set(p, PLUGIN_GPSMOP, fadeout_gpsm);
	plugin_set(p, PLUGIN_LABEL, "Fade Out");
	return 0;
}
