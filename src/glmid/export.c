/*
 * export.c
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

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#define _GNU_SOURCE	/* memfd_create() */
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include "util.h"
#include "filter.h"
#include "glplugin.h"
#include "glame_audiofile.h"
#include "network_utils.h"
#include "export.h"


#define WRITE_AF "write_file"
#define WRITE_MP3 "write_mp3_file"
#define WRITE_OGG "write_oggvorbis_file"

#define LAME_MODE_MONO 3

struct export {
	filter_t *net;
	filter_t *writer;
	filter_launchcontext_t *context;
	gpsm_grp_t *tracks;	/* flat copy of the exported item */
	long frames;
	char *filename;
	char *tmpname;		/* NULL if there is no temporary file */
};

const export_format_t export_formats[] = {
	{ "16 bit signed", AF_SAMPFMT_TWOSCOMP, 16 },
	{ "24 bit signed", AF_SAMPFMT_TWOSCOMP, 24 },
	{ "32 bit signed", AF_SAMPFMT_TWOSCOMP, 32 },
	{ "8 bit unsigned", AF_SAMPFMT_UNSIGNED, 8 },
	{ "32 bit float", AF_SAMPFMT_FLOAT, 32 },
	{ "64 bit float", AF_SAMPFMT_DOUBLE, 64 },
	{ NULL }
};

const char *const export_tags[EXPORT_NR_TAGS] = {
	"Title", "Artist", "Album", "Year", "Comment", "Track", "Genre"
};


/*
 * File types
 */

#ifdef HAVE_AUDIOFILE
static void ignore_af_error(long id, const char *message)
{
}

/* libaudiofile cannot list what a type supports, so try to create a file. Read
 * it back, because some types silently store fewer channels. */
static int can_write(int filetype, const export_format_t *format,
		     int compression, int channels)
{
	AFfilesetup setup;
	AFfilehandle file;
	AFerrfunc old_handler;
	int fd, res = 0;

	if ((fd = memfd_create("glame-export", 0)) == -1) {
		return 0;
	}
	setup = afNewFileSetup();
	afInitFileFormat(setup, filetype);
	afInitChannels(setup, AF_DEFAULT_TRACK, channels);
	afInitSampleFormat(setup, AF_DEFAULT_TRACK, format->format,
			   format->width);
	afInitCompression(setup, AF_DEFAULT_TRACK, compression);

	old_handler = afSetErrorHandler(ignore_af_error);
	file = afOpenFD(dup(fd), "w", setup);
	if (file != AF_NULL_FILEHANDLE) {
		afCloseFile(file);
		lseek(fd, 0, SEEK_SET);
		/* Files without a header need the setup for reading, too. */
		file = afOpenFD(dup(fd), "r", filetype == AF_FILE_RAWDATA
				? setup : AF_NULL_FILESETUP);
	}
	if (file != AF_NULL_FILEHANDLE) {
		res = afGetChannels(file, AF_DEFAULT_TRACK) == channels;
		afCloseFile(file);
	}
	afSetErrorHandler(old_handler);

	afFreeFileSetup(setup);
	close(fd);

	return res;
}
#else
/* What from_float() in glame_audiofile.c and the WAV standard have in
 * common. */
static int can_write(int filetype, const export_format_t *format,
		     int compression, int channels)
{
	return (format->format == AF_SAMPFMT_TWOSCOMP && format->width == 16)
		|| (format->format == AF_SAMPFMT_UNSIGNED
		    && format->width == 8);
}
#endif

static void add_compression(export_type_t *type, int filetype, int id,
			    const char *name)
{
	export_compression_t *compression;
	unsigned int formats = 0, stereo_formats = 0;
	int i;

	for (i = 0; export_formats[i].name; i++) {
		if (can_write(filetype, &export_formats[i], id, 1)) {
			formats |= 1 << i;
		}
		if (can_write(filetype, &export_formats[i], id, 2)) {
			stereo_formats |= 1 << i;
		}
	}
	if (!formats || !name
	    || type->nr_compressions == EXPORT_MAX_COMPRESSIONS) {
		return;
	}
	compression = &type->compressions[type->nr_compressions++];
	compression->name = name;
	compression->id = id;
	compression->formats = formats;
	compression->stereo_formats = stereo_formats;
}

static void add_compressions(export_type_t *type, int filetype)
{
	int i, count, *ids;

	add_compression(type, filetype, AF_COMPRESSION_NONE, "none");

	count = afQueryLong(AF_QUERYTYPE_FILEFMT, AF_QUERY_COMPRESSION_TYPES,
			    AF_QUERY_VALUE_COUNT, filetype, 0);
	if (count <= 0) {
		return;
	}
	ids = afQueryPointer(AF_QUERYTYPE_FILEFMT, AF_QUERY_COMPRESSION_TYPES,
			     AF_QUERY_VALUES, filetype, 0);
	for (i = 0; i < count; i++) {
		add_compression(type, filetype, ids[i],
				afQueryPointer(AF_QUERYTYPE_COMPRESSION,
					       AF_QUERY_LABEL, ids[i], 0, 0));
	}
}

static const char *type_extension(const char *name)
{
	if (!strcmp(name, "wave")) {
		return "wav";
	}
	if (!strcmp(name, "aiff")) {
		return "aif";
	}
	if (!strcmp(name, "next")) {
		return "au";
	}
	return name;
}

#define MAX_TYPES 32

const export_type_t *export_types(void)
{
	static export_type_t types[MAX_TYPES + 3];
	export_type_t *type = types;
	int i, count, *ids;

	if (types[0].name) {
		return types;
	}

	count = afQueryLong(AF_QUERYTYPE_FILEFMT, AF_QUERY_ID_COUNT, 0, 0, 0);
	ids = afQueryPointer(AF_QUERYTYPE_FILEFMT, AF_QUERY_IDS, 0, 0, 0);
	for (i = 0; i < MIN(count, MAX_TYPES); i++) {
		add_compressions(type, ids[i]);
		if (type->nr_compressions == 0) {
			continue;
		}
		type->name = afQueryPointer(AF_QUERYTYPE_FILEFMT,
					    AF_QUERY_LABEL, ids[i], 0, 0);
		type->extension = type_extension(type->name);
		type->plugin = WRITE_AF;
		type->filetype = i + 1;	/* 0 is auto */
		type->id = ids[i];
		type++;
	}
	if (plugin_get(WRITE_MP3)) {
		type->name = "mp3";
		type->extension = "mp3";
		type->plugin = WRITE_MP3;
		type++;
	}
	if (plugin_get(WRITE_OGG)) {
		type->name = "ogg vorbis";
		type->extension = "ogg";
		type->plugin = WRITE_OGG;
	}

	return types;
}

static const export_type_t *find_type(const char *name, const char *filename)
{
	const export_type_t *type;
	const char *suffix;

	if (name) {
		for (type = export_types(); type->name; type++) {
			if (!strcmp(type->name, name)) {
				return type;
			}
		}
		return NULL;
	}

	if (!(suffix = strrchr(filename, '.'))) {
		return NULL;
	}
	suffix++;
	for (type = export_types(); type->name; type++) {
		if (!strcasecmp(type->extension, suffix)
		    || !strcasecmp(type->name, suffix)) {
			return type;
		}
	}
	return NULL;
}


/*
 * Network
 */

static int set_long(filter_t *f, const char *label, long val)
{
	return filterparam_set(
		filterparamdb_get_param(filter_paramdb(f), label), &val);
}

static int set_string(filter_t *f, const char *label, const char *val)
{
	return filterparam_set(
		filterparamdb_get_param(filter_paramdb(f), label), &val);
}

/* Returns NULL on success, else a message. */
static const char *set_af_params(filter_t *writer, const export_type_t *type,
				 const export_settings_t *settings)
{
	const export_compression_t *compression = NULL;
	int i, format = 0;

	for (i = 0; i < type->nr_compressions && !compression; i++) {
		if (!settings->compression
		    || !strcmp(type->compressions[i].name,
			       settings->compression)) {
			compression = &type->compressions[i];
		}
	}
	if (!compression) {
		return "The file type does not support this compression";
	}

	while (settings->format && export_formats[format].name
	       && strcmp(export_formats[format].name, settings->format)) {
		format++;
	}
	if (!export_formats[format].name
	    || !(compression->formats & (1 << format))) {
		return "The file type or compression does not support this"
			" sample format";
	}

	if (set_long(writer, "filetype", type->filetype) == -1
	    || set_long(writer, "sampleformat",
			export_formats[format].format) == -1
	    || set_long(writer, "samplewidth",
			export_formats[format].width) == -1
	    || set_long(writer, "compression", compression->id) == -1) {
		return "Cannot set the file format";
	}
	return NULL;
}

/* The tag parameters are called prefix plus label. */
static const char *set_tags(filter_t *writer, const char *prefix,
			    const export_settings_t *settings)
{
	char label[32];
	int i;

	for (i = 0; i < EXPORT_NR_TAGS; i++) {
		if (!settings->tags[i]) {
			continue;
		}
		snprintf(label, sizeof(label), "%s%s", prefix, export_tags[i]);
		if (set_string(writer, label, settings->tags[i]) == -1) {
			return "Cannot set the tags";
		}
	}
	return NULL;
}

static const char *set_writer_params(filter_t *writer,
				     const export_type_t *type,
				     const export_settings_t *settings)
{
	if (!strcmp(type->plugin, WRITE_AF)) {
		return set_af_params(writer, type, settings);
	}

	if (!strcmp(type->plugin, WRITE_OGG)) {
		if (set_long(writer, "vorbis encoding quality",
			     settings->ogg_quality) == -1) {
			return "Cannot set the Ogg Vorbis quality";
		}
		return set_tags(writer, "", settings);
	}

	if (set_long(writer, "lame encoding quality",
		     settings->mp3_quality) == -1
	    || set_long(writer, "lame mode",
			settings->render == EXPORT_MONO
			? LAME_MODE_MONO : settings->mp3_mode) == -1
	    || set_long(writer, "lame encoding bitrate",
			settings->mp3_bitrate) == -1) {
		return "Cannot set the MP3 quality";
	}
	return set_tags(writer, "Id3tag_", settings);
}

static long get_long(filter_t *f, const char *label)
{
	return filterparam_val_long(
		filterparamdb_get_param(filter_paramdb(f), label));
}

/* Whether a file with the settings of the writer can have these channels. */
static int can_hold(const export_type_t *type, filter_t *writer, int channels)
{
	export_format_t format = { NULL };

	if (strcmp(type->plugin, WRITE_AF)) {
		return channels <= 2;
	}
	format.format = get_long(writer, "sampleformat");
	format.width = get_long(writer, "samplewidth");
	return can_write(type->id, &format, get_long(writer, "compression"),
			 channels);
}

/* Changes *render to what the writer needs. Returns NULL on success, else a
 * message. */
static const char *choose_render(const export_type_t *type, filter_t *writer,
				 export_render_t *render, int nr_tracks)
{
	int channels = *render == EXPORT_MONO ? 1 : 2;

	/* The MP3 filter needs two channels. LAME does the mono conversion. */
	if (!strcmp(type->plugin, WRITE_MP3)) {
		*render = EXPORT_STEREO;
		return NULL;
	}
	if (*render == EXPORT_ORIGINAL) {
		if (can_hold(type, writer, nr_tracks)) {
			return NULL;
		}
		channels = nr_tracks > 2 && can_hold(type, writer, 2) ? 2 : 1;
		*render = channels == 2 ? EXPORT_STEREO : EXPORT_MONO;
	}
	if (!can_hold(type, writer, channels)) {
		return "The file type does not support this number of"
			" channels";
	}
	/* Do not render if the number of channels is right already. */
	if (channels == nr_tracks) {
		*render = EXPORT_ORIGINAL;
	}
	return NULL;
}

static int connect_at(filter_t *render, filter_t *writer, double pos)
{
	filter_pipe_t *pipe;

	pipe = filterport_connect(
		filterportdb_get_port(filter_portdb(render), PORTNAME_OUT),
		filterportdb_get_port(filter_portdb(writer), PORTNAME_IN));
	if (!pipe) {
		return -1;
	}
	return filterparam_set(filterparamdb_get_param(
		filterpipe_sourceparamdb(pipe), "position"), &pos);
}

/* Returns the node that takes the tracks, or NULL on error. */
static filter_t *add_render(filter_t *net, filter_t *writer,
			    export_render_t mode)
{
	filter_t *render;
	int res;

	if (mode == EXPORT_ORIGINAL) {
		return writer;
	}
	if (!(render = net_add_plugin_by_name(net, "render"))) {
		return NULL;
	}
	if (mode == EXPORT_MONO) {
		res = connect_at(render, writer, FILTER_PIPEPOS_CENTRE);
	} else {
		res = connect_at(render, writer, FILTER_PIPEPOS_LEFT);
		if (res == 0) {
			res = connect_at(render, writer, FILTER_PIPEPOS_RIGHT);
		}
	}
	return res == 0 ? render : NULL;
}

/* Returns NULL on success, else a message. */
static const char *build_network(export_t *exp, const export_type_t *type,
				 const export_settings_t *settings)
{
	gpsm_item_t *it, *first = gpsm_grp_first(exp->tracks);
	export_render_t render = settings->render;
	filter_t *dest;
	const char *error;

	if (!first) {
		return "There are no tracks to export";
	}
	if (!(exp->net = filter_creat(NULL))
	    || !(exp->writer = net_add_plugin_by_name(exp->net,
						      type->plugin))
	    || set_string(exp->writer, "filename", exp->tmpname) == -1) {
		return "Cannot create the filter that writes the file";
	}
	if ((error = set_writer_params(exp->writer, type, settings))) {
		return error;
	}

	if ((error = choose_render(type, exp->writer, &render,
				   gpsm_grp_nritems(exp->tracks)))) {
		return error;
	}
	dest = add_render(exp->net, exp->writer, render);
	gpsm_grp_foreach_item(exp->tracks, it) {
		if (gpsm_swfile_samplerate(it)
		    != gpsm_swfile_samplerate(first)) {
			return "The tracks have different sample rates";
		}
		if (!net_add_gpsm_input(exp->net, (gpsm_swfile_t *)it,
					settings->start,
					settings->length ? settings->length
					: -1, 0)) {
			return "Cannot read the tracks";
		}
	}
	if (!dest || net_apply_node(exp->net, dest) == -1) {
		return "Cannot connect the exporting network";
	}
	return NULL;
}

static const char *network_error(filter_t *net)
{
	filter_t *n;

	filter_foreach_node(net, n) {
		if (filter_has_error(n) && filter_errstr(n)) {
			return filter_errstr(n);
		}
	}
	return "The exporting network failed";
}


/*
 * Files
 */

/* Create an empty file in the directory of exp->filename. */
static int create_tmpfile(export_t *exp)
{
	const char *base = strrchr(exp->filename, '/');
	int dirlen = base ? base + 1 - exp->filename : 0;
	char tmpname[PATH_MAX];
	int i, len, fd = -1;

	/* Unlike mkstemp(), this gives the file the usual permissions. */
	for (i = 0; i < 100 && fd == -1; i++) {
		len = snprintf(tmpname, sizeof(tmpname), "%.*s.glame-%d-%d.tmp",
			       dirlen, exp->filename, (int)getpid(), i);
		if (len >= sizeof(tmpname)) {
			errno = ENAMETOOLONG;
			return -1;
		}
		fd = open(tmpname, O_WRONLY | O_CREAT | O_EXCL, 0666);
		if (fd == -1 && errno != EEXIST) {
			return -1;
		}
	}
	if (fd != -1) {
		exp->tmpname = strdup(tmpname);
	}
	return fd;
}

/* Set the names in exp and create the temporary file. Returns NULL on success,
 * else a message. */
static const char *open_files(export_t *exp, const char *filename)
{
	struct stat st;
	int fd, exists;

	/* Replace the target of a symbolic link, not the link. */
	exp->filename = realpath(filename, NULL);
	exists = exp->filename != NULL;
	if (!exists) {
		if (errno != ENOENT) {
			return strerror(errno);
		}
		exp->filename = strdup(filename);
	} else {
		if (stat(exp->filename, &st) == -1) {
			return strerror(errno);
		}
		if (!S_ISREG(st.st_mode)) {
			return "This is not a regular file";
		}
		if (access(exp->filename, W_OK) == -1) {
			return strerror(errno);
		}
	}

	if ((fd = create_tmpfile(exp)) == -1) {
		return strerror(errno);
	}
	if (exists) {
		fchmod(fd, st.st_mode & 0777);
	}
	close(fd);

	return NULL;
}


/*
 * Interface
 */

/* The network must not be running. */
static void export_free(export_t *exp)
{
	if (exp->context) {
		filter_launchcontext_unref(&exp->context);
	}
	filter_delete(exp->net);
	if (exp->tracks) {
		gpsm_item_destroy((gpsm_item_t *)exp->tracks);
	}
	if (exp->tmpname) {
		unlink(exp->tmpname);
	}
	free(exp->tmpname);
	free(exp->filename);
	free(exp);
}

export_t *export_start(gpsm_item_t *item, const char *filename,
		       const export_settings_t *settings, const char **error)
{
	const export_type_t *type;
	export_t *exp;

	if (!(type = find_type(settings->type, filename))) {
		*error = "Unknown file type";
		return NULL;
	}
	if (!(exp = ALLOC(export_t))) {
		*error = "Out of memory";
		return NULL;
	}
	if ((*error = open_files(exp, filename))) {
		goto fail;
	}
	if (!(exp->tracks = gpsm_flatten(item))) {
		*error = "Cannot copy the tracks";
		goto fail;
	}
	exp->frames = settings->length ? settings->length
		: gpsm_item_hsize(exp->tracks) - settings->start;
	if ((*error = build_network(exp, type, settings))) {
		goto fail;
	}
	if (!(exp->context = filter_launch(exp->net, GLAME_BULK_BUFSIZE))
	    || filter_start(exp->context) == -1) {
		*error = network_error(exp->net);
		goto fail;
	}
	return exp;

 fail:
	export_free(exp);
	return NULL;
}

float export_progress(export_t *exp)
{
	filter_param_t *pos = filterparamdb_get_param(
		filter_paramdb(exp->writer), FILTERPARAM_LABEL_POS);

	if (exp->frames <= 0) {
		return 0.0;
	}
	return MIN(1.0, (float)filterparam_val_get_pos(pos) / exp->frames);
}

int export_is_ready(export_t *exp)
{
	return filter_is_ready(exp->context);
}

const char *export_finish(export_t *exp)
{
	const char *error = NULL;

	if (filter_wait(exp->context) != 0) {
		error = network_error(exp->net);
	} else if (rename(exp->tmpname, exp->filename) == -1) {
		error = strerror(errno);
	} else {
		free(exp->tmpname);
		exp->tmpname = NULL;
	}
	export_free(exp);

	return error;
}

void export_stop(export_t *exp)
{
	filter_terminate(exp->context);
}

void export_cancel(export_t *exp)
{
	export_stop(exp);
	export_free(exp);
}
