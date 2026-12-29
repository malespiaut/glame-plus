#ifndef _IMPORT_H
#define _IMPORT_H

/*
 * import.h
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
 *
 */

#include "gpsm.h"

/* Import of audio files: MP3, Ogg Vorbis, and everything that libaudiofile
 * reads. The type is detected from the content of the file.
 *
 * On failure, all functions set message to a constant string that says why, or
 * to NULL if the progress function cancelled. On success message is NULL, or a
 * warning if the file is damaged and only a part of it could be read. */

typedef struct {
	const char *format;	/* "wave", "mp3", "ogg", ... */
	int rate;		/* in Hz */
	int channels;
	long frames;		/* as announced by the file, 0 if unknown */
} import_info_t;

typedef struct {
	double rms;		/* of the loudest channel */
	double dc_offset;	/* of the channel with the largest one */
} import_stats_t;

/* Called from time to time with the finished fraction, from 0.0 to 1.0, in the
 * thread that called the import function. Return nonzero to cancel. */
typedef int (*import_progress_t)(double fraction, void *data);

/* Queries the format of a file. Returns 0 on success, -1 on error. */
int import_get_info(const char *filename, import_info_t *info,
		    const char **message);

/* Reads the whole file to compute its statistics. The progress function may be
 * NULL. Returns 0 on success, -1 on error or if cancelled. */
int import_get_stats(const char *filename, import_stats_t *stats,
		     import_progress_t progress, void *data,
		     const char **message);

typedef enum {
	IMPORT_KEEP_LEVEL,
	/* Scale all channels by the same factor, so that the highest sample
	 * reaches full scale. Does nothing if the file is silent. */
	IMPORT_NORMALIZE
} import_level_t;

/* Imports a file into a new group with one swfile per channel. Resamples to
 * rate, unless it is 0, and then sets the level. The progress function may be
 * NULL. You have to insert the group into the tree yourself. Returns NULL on
 * error or if cancelled, and then leaves nothing in the swapfile. */
gpsm_grp_t *import_file(const char *filename, int rate, import_level_t level,
			import_progress_t progress, void *data,
			const char **message);

#endif
