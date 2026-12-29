#ifndef _EXPORT_H
#define _EXPORT_H

/*
 * export.h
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

/* Exports a gpsm item to an audio file. */

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include "gpsm.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A sample format. The names are for the settings, and to show. */
typedef struct {
	const char *name;
	int format;		/* AF_SAMPFMT_* */
	int width;		/* in bits */
} export_format_t;

/* All sample formats, up to one without a name. */
extern const export_format_t export_formats[];

typedef struct {
	const char *name;
	int id;			/* AF_COMPRESSION_* */
	unsigned int formats;	/* bit i is set if export_formats[i] works */
	unsigned int stereo_formats;	/* the same, for two channels */
} export_compression_t;

#define EXPORT_MAX_COMPRESSIONS 16

typedef struct {
	const char *name;
	const char *extension;	/* without the dot */
	const char *plugin;	/* the filter that writes the file */
	int filetype;		/* the "filetype" parameter of write_file */
	int id;			/* AF_FILE_* */

	/* The first one is the default. There are none for MP3 and Ogg Vorbis,
	 * which have settings of their own and no sample format. */
	int nr_compressions;
	export_compression_t compressions[EXPORT_MAX_COMPRESSIONS];
} export_type_t;

/* Returns the file types that this GLAME can write, up to one without a
 * name. Only lists what works, with some types only for one channel. Call this
 * from the main thread first. */
const export_type_t *export_types(void);

typedef enum {
	EXPORT_ORIGINAL,	/* one channel for each track. If the type
				 * cannot hold them, stereo or else mono. */
	EXPORT_MONO,
	EXPORT_STEREO
} export_render_t;

/* Labels of the tags, in the order of export_settings_t. */
#define EXPORT_NR_TAGS 7
extern const char *const export_tags[EXPORT_NR_TAGS];

typedef struct {
	const char *type;	 /* NULL: choose by the file extension */
	const char *format;	 /* NULL: 16 bit signed */
	const char *compression; /* NULL: the default of the type */
	export_render_t render;

	/* The part to export, in samples. Without length, up to the end. */
	long start;
	long length;

	/* Values for the parameters of the filters write_mp3_file and
	 * write_oggvorbis_file. */
	int mp3_quality;
	int mp3_mode;
	int mp3_bitrate;
	int ogg_quality;
	const char *tags[EXPORT_NR_TAGS]; /* NULL: no tag */
} export_settings_t;

#define EXPORT_SETTINGS_INIT \
	{ .mp3_quality = 2, .mp3_mode = 1, .mp3_bitrate = 8, .ogg_quality = 4 }

typedef struct export export_t;

/* Starts to export item, and returns at once. The samples go to a temporary
 * file next to filename, so an existing file stays as it is until
 * export_finish(). Returns NULL on error, and a message in *error. */
export_t *export_start(gpsm_item_t *item, const char *filename,
		       const export_settings_t *settings, const char **error);

/* Stops the export and waits until it has stopped. Any thread may call this.
 * Then only export_cancel() is allowed, and does not have to wait. */
void export_stop(export_t *exp);

/* Returns how much is written, from 0.0 to 1.0. */
float export_progress(export_t *exp);

/* Returns 1 if export_finish() will not have to wait, else 0. */
int export_is_ready(export_t *exp);

/* Waits for the end, moves the file into place and frees exp. Returns NULL on
 * success, else a message. */
const char *export_finish(export_t *exp);

/* Stops the export, deletes the temporary file and frees exp. */
void export_cancel(export_t *exp);

#ifdef __cplusplus
}
#endif

#endif
