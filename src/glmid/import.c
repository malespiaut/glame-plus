/*
 * import.c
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

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <libxml/xmlstring.h>
#ifdef HAVE_LIBMAD
#include <mad.h>
#endif
#ifdef HAVE_LIBVORBISFILE
#include <vorbis/vorbisfile.h>
#endif
#include "filter.h"
#include "glame_audiofile.h"
#include "glplugin.h"
#include "import.h"
#include "network_utils.h"
#include "swapfile.h"
#include "util.h"


/* Most frames that a reader returns at once. */
#define BLOCK_FRAMES 4096

/* Frames between two calls of the progress function. */
#define PROGRESS_FRAMES 32768

/* How much of a file to search for MP3 frames, and how many must follow each
 * other. */
#define MP3_SEARCH_SIZE (1024 * 1024)
#define MP3_MIN_FRAMES 5

/* Highest rate to resample to, in Hz. */
#define MAX_RATE 1000000

static const char no_memory[] = "Out of memory";
static const char cannot_write[] = "Cannot write to the swapfile, "
				   "the disk may be full";


/*
 * Readers, one for each library.
 */

typedef struct reader_s reader_t;
struct reader_s {
	import_info_t info;
	const char *error;
	int damaged;

	/* The last block: pointers to the samples of each channel. */
	SAMPLE **chan;
	/* Storage for the block, if the library does not provide it. */
	SAMPLE *buf;

	/* Returns the number of frames in the new block, 0 at the end of the
	 * file or -1 on error. */
	long (*read)(reader_t *r);
	void (*close)(reader_t *r);

	AFfilehandle af;
	SAMPLE *interleaved;
	long pos;
#ifdef HAVE_LIBMAD
	unsigned char *mp3;
	struct mad_header format;
	struct mad_stream stream;
	struct mad_frame frame;
	struct mad_synth synth;
#endif
#ifdef HAVE_LIBVORBISFILE
	OggVorbis_File vf;
#endif
};

/* For use as "return reader_fail(r, ...)". */
static int reader_fail(reader_t *r, const char *error)
{
	r->error = error;
	return -1;
}

/* Allocate the block for the number of channels in r->info. */
static int reader_alloc(reader_t *r)
{
	int i, channels = r->info.channels;

	if (channels < 1 || r->info.rate < 1) {
		return reader_fail(r, "The file has no channels or no sample rate");
	}
	r->chan = ALLOCN(channels, SAMPLE *);
	r->buf = ALLOCN((size_t)channels * BLOCK_FRAMES, SAMPLE);
	if (!r->chan || !r->buf) {
		return reader_fail(r, no_memory);
	}
	for (i = 0; i < channels; i++) {
		r->chan[i] = r->buf + (size_t)i * BLOCK_FRAMES;
	}
	return 0;
}

/* WAV and the other formats of libaudiofile. */

static long af_read(reader_t *r)
{
	int i, channels = r->info.channels;
	long frame, frames;

	frames = MIN(BLOCK_FRAMES, r->info.frames - r->pos);
	if (frames == 0) {
		return 0;
	}
	frames = afReadFrames(r->af, AF_DEFAULT_TRACK, r->interleaved, frames);
	if (frames < 0) {
		return reader_fail(r, "Error reading the file");
	}
	if (frames == 0) {
		r->damaged = 1;
	}
	r->pos += frames;

	for (frame = 0; frame < frames; frame++) {
		for (i = 0; i < channels; i++) {
			r->chan[i][frame] = r->interleaved[frame * channels + i];
		}
	}
	return frames;
}

static void af_close(reader_t *r)
{
	afCloseFile(r->af);
	free(r->interleaved);
}

static int af_open(reader_t *r, const char *filename)
{
	int format;

	r->af = afOpenFile(filename, "r", NULL);
	if (r->af == AF_NULL_FILEHANDLE) {
		return reader_fail(r, "Unknown or unsupported file format");
	}
	r->read = af_read;
	r->close = af_close;

	format = afGetFileFormat(r->af, NULL);
	r->info.format = afQueryPointer(AF_QUERYTYPE_FILEFMT, AF_QUERY_LABEL,
					format, 0, 0);
	r->info.rate = afGetRate(r->af, AF_DEFAULT_TRACK);
	r->info.channels = afGetChannels(r->af, AF_DEFAULT_TRACK);
	r->info.frames = MAX(0, afGetFrameCount(r->af, AF_DEFAULT_TRACK));
	if (reader_alloc(r) == -1) {
		return -1;
	}
	r->interleaved = ALLOCN((size_t)r->info.channels * BLOCK_FRAMES, SAMPLE);
	if (!r->interleaved) {
		return reader_fail(r, no_memory);
	}

	if (afSetVirtualSampleFormat(r->af, AF_DEFAULT_TRACK,
				     AF_SAMPFMT_FLOAT, 32) == -1
	    || afSetVirtualPCMMapping(r->af, AF_DEFAULT_TRACK,
				      1.0, 0.0, -1.0, 1.0) == -1) {
		return reader_fail(r, "Cannot convert the samples of the file");
	}
	return 0;
}

/* MP3. */

#ifdef HAVE_LIBMAD
static int mp3_same_format(const struct mad_header *a,
			   const struct mad_header *b)
{
	return a->layer == b->layer && a->samplerate == b->samplerate
	       && !((a->flags ^ b->flags) & MAD_FLAG_FREEFORMAT);
}

/* Search for the next header from the byte after pos, not after the frame that
 * starts there. */
static void mp3_search_after(struct mad_stream *stream,
			     const unsigned char *pos)
{
	stream->next_frame = pos + 1;
	stream->sync = 0;
}

/* Decode the next header. Returns 0 or -1, and sets stream->error, like
 * mad_header_decode(). A header with another format, unless that is not known
 * yet, is an error: it may be audio data that looks like a header, so do not
 * skip the length that it claims, which can be most of the file. */
static int mp3_next(struct mad_stream *stream, struct mad_header *header,
		    const struct mad_header *format)
{
	if (mad_header_decode(header, stream) == 0) {
		if (format->layer == 0 || mp3_same_format(header, format)) {
			return 0;
		}
		/* A header with a free bitrate is likely to be audio data or a
		 * tag, any other one to be a frame. */
		stream->error = header->flags & MAD_FLAG_FREEFORMAT
				? MAD_ERROR_LOSTSYNC : MAD_ERROR_BADFRAMELEN;
	} else if (stream->error == MAD_ERROR_BUFLEN
		   && stream->next_frame == stream->this_frame) {
		/* The frame would end after the file. */
		stream->error = MAD_ERROR_LOSTSYNC;
	} else {
		return -1;
	}
	mp3_search_after(stream, stream->this_frame);
	return -1;
}

static long mp3_read(reader_t *r)
{
	struct mad_pcm *pcm = &r->synth.pcm;
	int i, skipped = 0, skipped_frame = 0;
	long j;

	/* Decode the next good frame. Something bad is only damage if it is
	 * between good frames, or a frame: tags come before and after them. */
	while (mp3_next(&r->stream, &r->frame.header, &r->format) == -1
	       || mad_frame_decode(&r->frame, &r->stream) == -1) {
		if (r->stream.error == MAD_ERROR_BUFLEN) {
			if (skipped_frame) {
				r->damaged = 1;
			}
			return 0;
		}
		if (!MAD_RECOVERABLE(r->stream.error)) {
			return reader_fail(r, mad_stream_errorstr(&r->stream));
		}
		skipped = 1;
		/* The errors before this one are about finding a header. */
		if (r->stream.error >= MAD_ERROR_BADCRC) {
			skipped_frame = 1;
		}
	}
	if (skipped && r->pos > 0) {
		r->damaged = 1;
	}

	/* The number of channels may change between frames. */
	mad_synth_frame(&r->synth, &r->frame);
	for (i = 0; i < r->info.channels; i++) {
		mad_fixed_t *data = pcm->samples[MIN(i, pcm->channels - 1)];

		for (j = 0; j < pcm->length; j++) {
			r->chan[i][j] = mad_f_todouble(data[j]);
		}
	}
	r->pos += pcm->length;
	return pcm->length;
}

static void mp3_close(reader_t *r)
{
	mad_synth_finish(&r->synth);
	mad_frame_finish(&r->frame);
	mad_stream_finish(&r->stream);
	free(r->mp3);
}

/* Set the format to that of a frame. */
static void mp3_set_format(reader_t *r, const struct mad_header *header)
{
	r->format = *header;
	r->info.rate = header->samplerate;
	r->info.channels = MAD_NCHANNELS(header);
}

/* Count the frames. If mp3_find() found none, the first one sets the format. */
static void mp3_scan(reader_t *r, const unsigned char *data, size_t size)
{
	struct mad_stream stream;
	struct mad_header header;

	mad_stream_init(&stream);
	mad_header_init(&header);
	mad_stream_buffer(&stream, data, size);
	while (1) {
		if (mp3_next(&stream, &header, &r->format) == -1) {
			if (MAD_RECOVERABLE(stream.error)) {
				continue;
			}
			break;
		}
		if (r->format.layer == 0) {
			mp3_set_format(r, &header);
		}
		r->info.frames += 32 * MAD_NSBSAMPLES(&header);
	}
	mad_header_finish(&header);
	mad_stream_finish(&stream);
}

/* Search from the offset start for the longest run of frames with the same
 * format, and use that format. The first header alone can be wrong: if the file
 * is cut, it may be audio data. Returns 0 if this is surely MP3, or -1. */
static int mp3_find(reader_t *r, const char *filename, long start)
{
	struct mad_stream stream;
	struct mad_header header, any, first;
	const unsigned char *first_pos = NULL;
	unsigned char *data;
	int err, found = 0, longest = 0, res = -1;
	FILE *file;

	if (!(data = calloc(1, MP3_SEARCH_SIZE + MAD_BUFFER_GUARD))) {
		return -1;
	}
	if (!(file = fopen(filename, "r"))) {
		free(data);
		return -1;
	}
	fseek(file, start, SEEK_SET);
	mad_stream_init(&stream);
	mad_header_init(&header);
	mad_header_init(&any);
	mad_stream_buffer(&stream, data,
			  fread(data, 1, MP3_SEARCH_SIZE, file)
			  + MAD_BUFFER_GUARD);
	fclose(file);

	while (res == -1) {
		err = mp3_next(&stream, &header, &any);
		if (found == 1 && (err || !mp3_same_format(&header, &first))) {
			/* A single header may be wrong, and hide others. */
			mp3_search_after(&stream, first_pos);
			found = 0;
			continue;
		}
		if (err) {
			if (!MAD_RECOVERABLE(stream.error)) {
				break;
			}
			found = 0;
			continue;
		}
		if (found == 0 || !mp3_same_format(&header, &first)) {
			found = 0;
			first = header;
			first_pos = stream.this_frame;
		}
		found++;
		/* Other data can look like one frame, but hardly like several
		 * in a row. The layers 1 and 2 and the free bitrate are never
		 * sure: programs have many bytes that look like them. */
		if (found >= MP3_MIN_FRAMES && header.layer == MAD_LAYER_III
		    && !(header.flags & MAD_FLAG_FREEFORMAT)) {
			res = 0;
		}
		if (found > longest || res == 0) {
			longest = found;
			mp3_set_format(r, &header);
		}
	}
	mad_header_finish(&header);
	mad_header_finish(&any);
	mad_stream_finish(&stream);
	free(data);
	return res;
}

/* Open a file after mp3_find(), with the same offset. */
static int mp3_open(reader_t *r, const char *filename, long start)
{
	struct stat st;
	size_t size;
	FILE *file;
	unsigned char *mp3;

	r->read = mp3_read;
	r->close = mp3_close;
	r->info.format = "mp3";
	mad_stream_init(&r->stream);
	mad_frame_init(&r->frame);
	mad_synth_init(&r->synth);

	/* libmad needs some zeroes at the end to decode the last frame. */
	if (stat(filename, &st) == -1) {
		return reader_fail(r, strerror(errno));
	}
	r->mp3 = mp3 = calloc(1, st.st_size + MAD_BUFFER_GUARD);
	if (!mp3) {
		return reader_fail(r, no_memory);
	}
	if (!(file = fopen(filename, "r"))) {
		return reader_fail(r, strerror(errno));
	}
	size = fread(mp3, 1, st.st_size, file);
	fclose(file);

	start = MIN(start, size);
	size += MAD_BUFFER_GUARD - start;

	mp3_scan(r, mp3 + start, size);
	if (r->info.frames == 0) {
		return reader_fail(r, "The file has no MP3 audio");
	}
	mad_stream_buffer(&r->stream, mp3 + start, size);
	return reader_alloc(r);
}
#else
static int mp3_find(reader_t *r, const char *filename, long start)
{
	return -1;
}

static int mp3_open(reader_t *r, const char *filename, long start)
{
	return reader_fail(r, "No MP3 support: install libmad and rebuild GLAME");
}
#endif

/* Ogg Vorbis. */

#ifdef HAVE_LIBVORBISFILE
static long ogg_read(reader_t *r)
{
	vorbis_info *vi;
	long frames;
	float **pcm;
	int i, section;

	/* A hole is missing data: go on after it. */
	while ((frames = ov_read_float(&r->vf, &pcm, BLOCK_FRAMES,
				       &section)) == OV_HOLE) {
		r->damaged = 1;
	}
	if (frames < 0) {
		return reader_fail(r, "The Ogg file is damaged");
	}
	if (frames == 0) {
		return 0;
	}

	/* Each section of a file has its own format. */
	vi = ov_info(&r->vf, -1);
	if (vi->channels != r->info.channels || vi->rate != r->info.rate) {
		return reader_fail(r, "The sections of the Ogg file have "
				   "different sample rates or channels");
	}
	for (i = 0; i < r->info.channels; i++) {
		r->chan[i] = pcm[i];
	}
	return frames;
}

static void ogg_close(reader_t *r)
{
	ov_clear(&r->vf);
}

static int ogg_open(reader_t *r, const char *filename)
{
	vorbis_info *vi;

	if (ov_fopen(filename, &r->vf) < 0) {
		return reader_fail(r, "The Ogg file is damaged or is not Vorbis");
	}
	r->read = ogg_read;
	r->close = ogg_close;

	vi = ov_info(&r->vf, -1);
	r->info.format = "ogg";
	r->info.rate = vi->rate;
	r->info.channels = vi->channels;
	r->info.frames = MAX(0, ov_pcm_total(&r->vf, -1));
	if (vi->channels > 2) {
		return reader_fail(r, "Ogg files with more than two channels "
				   "are not supported");
	}
	return reader_alloc(r);
}
#else
static int ogg_open(reader_t *r, const char *filename)
{
	return reader_fail(r, "No Ogg support: install libvorbisfile and "
			   "rebuild GLAME");
}
#endif

/* All formats. */

static int reader_detect(reader_t *r, const char *filename)
{
	unsigned char magic[10] = { 0 };
	FILE *file;
	size_t size;
	long tag;
	int err;

	if (!(file = fopen(filename, "r"))) {
		return reader_fail(r, strerror(errno));
	}
	size = fread(magic, 1, sizeof(magic), file);
	err = ferror(file) ? errno : 0;
	fclose(file);
	if (err) {
		return reader_fail(r, strerror(err));
	}
	if (size == 0) {
		return reader_fail(r, "The file is empty");
	}

	if (memcmp(magic, "OggS", 4) == 0) {
		return ogg_open(r, filename);
	}
	/* Skip the ID3 tag, because pictures in it can look like frames. Its
	 * size has 7 bits in each byte. */
	if (memcmp(magic, "ID3", 3) == 0) {
		tag = 10 + ((magic[6] & 127) << 21 | (magic[7] & 127) << 14
			    | (magic[8] & 127) << 7 | (magic[9] & 127));
		mp3_find(r, filename, tag);
		return mp3_open(r, filename, tag);
	}
	/* An MPEG frame starts with 11 set bits. Layer 0 is not MP3 but AAC. */
	if (magic[0] == 0xff && (magic[1] & 0xe0) == 0xe0
	    && (magic[1] & 0x06) != 0) {
		mp3_find(r, filename, 0);
		return mp3_open(r, filename, 0);
	}
	if (af_open(r, filename) == 0) {
		return 0;
	}
	if (r->af == AF_NULL_FILEHANDLE && mp3_find(r, filename, 0) == 0) {
		r->error = NULL;
		return mp3_open(r, filename, 0);
	}
	return -1;
}

static void reader_free(reader_t *r)
{
	if (r->close) {
		r->close(r);
	}
	free(r->chan);
	free(r->buf);
	free(r);
}

/* Returns NULL and sets message on error. */
static reader_t *reader_new(const char *filename, const char **message)
{
	reader_t *r;

	*message = no_memory;
	if (!(r = ALLOC(reader_t))) {
		return NULL;
	}
	if (reader_detect(r, filename) == -1) {
		*message = r->error;
		reader_free(r);
		return NULL;
	}
	*message = NULL;
	return r;
}


/*
 * Decoding a whole file.
 */

/* The part of the total progress that one step stands for. */
typedef struct {
	import_progress_t func;
	void *data;
	double start;
	double size;
} progress_t;

/* Returns nonzero to cancel. */
static int progress_report(progress_t *p, double done, double total)
{
	double fraction = total > 0 ? MIN(1.0, done / total) : 0.0;

	return p->func && p->func(p->start + p->size * fraction, p->data);
}

/* Gets each block of a file. Returns 0 or -1 after setting r->error. */
typedef int (*block_func_t)(reader_t *r, long frames, void *data);

/* Decode the file. Returns the number of frames, or -1 on error or if
 * cancelled. */
static long decode(reader_t *r, block_func_t func, void *data,
		   progress_t *progress, const char **message)
{
	long frames, pos = 0, next_report = 0;

	while ((frames = r->read(r)) > 0) {
		if (pos >= next_report) {
			if (progress_report(progress, pos, r->info.frames)) {
				*message = NULL;
				return -1;
			}
			next_report = pos + PROGRESS_FRAMES;
		}
		if (func(r, frames, data) == -1) {
			break;
		}
		pos += frames;
	}
	if (!r->error && pos == 0) {
		r->error = "The file has no audio data";
	}
	if (r->error) {
		*message = r->error;
		return -1;
	}
	if (r->damaged) {
		*message = "The file is damaged or incomplete, "
			   "some audio is missing";
	}
	return pos;
}


/*
 * Statistics.
 */

typedef struct {
	double sum;
	double square_sum;
} sums_t;

static int add_to_sums(reader_t *r, long frames, void *data)
{
	sums_t *sums = data;
	double sample;
	long j;
	int i;

	for (i = 0; i < r->info.channels; i++) {
		for (j = 0; j < frames; j++) {
			sample = r->chan[i][j];
			sums[i].sum += sample;
			sums[i].square_sum += sample * sample;
		}
	}
	return 0;
}

int import_get_stats(const char *filename, import_stats_t *stats,
		     import_progress_t progress, void *data,
		     const char **message)
{
	progress_t p = { progress, data, 0.0, 1.0 };
	reader_t *r;
	sums_t *sums;
	double dc_offset;
	long frames;
	int i;

	if (!(r = reader_new(filename, message))) {
		return -1;
	}
	if (!(sums = ALLOCN(r->info.channels, sums_t))) {
		*message = no_memory;
		reader_free(r);
		return -1;
	}

	frames = decode(r, add_to_sums, sums, &p, message);
	stats->rms = 0.0;
	stats->dc_offset = 0.0;
	for (i = 0; frames > 0 && i < r->info.channels; i++) {
		dc_offset = sums[i].sum / frames;
		if (fabs(dc_offset) > fabs(stats->dc_offset)) {
			stats->dc_offset = dc_offset;
		}
		stats->rms = MAX(stats->rms, sqrt(sums[i].square_sum / frames));
	}
	free(sums);
	reader_free(r);
	return frames > 0 ? 0 : -1;
}

int import_get_info(const char *filename, import_info_t *info,
		    const char **message)
{
	reader_t *r;

	if (!(r = reader_new(filename, message))) {
		return -1;
	}
	*info = r->info;
	reader_free(r);
	return 0;
}


/*
 * Import.
 */

/* A new group for the file, with one empty swfile per channel. */
static gpsm_grp_t *new_tracks(const char *filename, int rate, int channels)
{
	const char *slash = strrchr(filename, '/');
	char *label, *c, track[32];
	gpsm_grp_t *grp;
	gpsm_swfile_t *swfile;
	float position;
	int i;

	/* Labels are saved as XML, which must be valid UTF-8. */
	label = strdup(slash ? slash + 1 : filename);
	if (!label) {
		return NULL;
	}
	if (!xmlCheckUTF8((xmlChar *)label)) {
		for (c = label; *c; c++) {
			if (*c & 0x80) {
				*c = '?';
			}
		}
	}
	grp = gpsm_newgrp(label);
	free(label);
	if (!grp) {
		return NULL;
	}

	for (i = 0; i < channels; i++) {
		snprintf(track, sizeof(track), "track-%i", i);
		position = FILTER_PIPEPOS_CENTRE;
		if (channels > 1 && i < 2) {
			position = i == 0 ? FILTER_PIPEPOS_LEFT
					  : FILTER_PIPEPOS_RIGHT;
		}
		if (!(swfile = gpsm_newswfile_with(track, rate, position))) {
			gpsm_item_destroy((gpsm_item_t *)grp);
			return NULL;
		}
		gpsm_item_place(grp, (gpsm_item_t *)swfile, 0, i);
	}
	return grp;
}

static int write_tracks(reader_t *r, long frames, void *data)
{
	swfd_t *fds = data;
	ssize_t size = frames * SAMPLE_SIZE;
	int i;

	for (i = 0; i < r->info.channels; i++) {
		if (sw_write(fds[i], r->chan[i], size) != size) {
			return reader_fail(r, cannot_write);
		}
	}
	return 0;
}

/* Decode the file into the tracks of the group. Returns 0 on success, -1 on
 * error or if cancelled. */
static int fill_tracks(reader_t *r, gpsm_grp_t *grp, progress_t *progress,
		       const char **message)
{
	gpsm_item_t *item;
	swfd_t *fds;
	long frames;
	int i = 0;

	if (!(fds = ALLOCN(r->info.channels, swfd_t))) {
		*message = no_memory;
		return -1;
	}
	gpsm_grp_foreach_item(grp, item) {
		fds[i++] = sw_open(gpsm_swfile_filename(item), O_RDWR);
	}
	frames = decode(r, write_tracks, fds, progress, message);
	while (i > 0) {
		sw_close(fds[--i]);
	}
	free(fds);
	if (frames == -1) {
		return -1;
	}

	gpsm_grp_foreach_item(grp, item) {
		gpsm_invalidate_swapfile(gpsm_swfile_filename(item));
	}
	return 0;
}

/* Run a network that streams from into to. Returns 0 on success, -1 on error
 * or if cancelled. */
static int resample_track(gpsm_swfile_t *from, gpsm_swfile_t *to,
			  progress_t *progress, const char **message)
{
	filter_t *net, *in, *resample, *out;
	filter_pipe_t *pipe;
	filter_param_t *pos;
	filter_launchcontext_t *context = NULL;
	long rate = gpsm_swfile_samplerate(to), length;
	int res = -1;

	*message = "Cannot run the resampling plugin";
	net = filter_creat(NULL);
	in = net_add_gpsm_input(net, from, 0, -1, 0);
	resample = net_add_plugin_by_name(net, "Resample");
	/* The plugin appends silence, so limit the length. */
	length = (double)gpsm_item_hsize(from) * rate
		 / gpsm_swfile_samplerate(from) + 0.5;
	out = net_add_gpsm_output(net, to, 0, length, 3);
	if (!in || !resample || !out
	    || filterparam_set_long(filterparamdb_get_param(
			filter_paramdb(resample), "frequency"), rate) == -1
	    || !filterport_connect(
			filterportdb_get_port(filter_portdb(in), PORTNAME_OUT),
			filterportdb_get_port(filter_portdb(resample),
					      PORTNAME_IN))
	    || !(pipe = filterport_connect(
			filterportdb_get_port(filter_portdb(resample),
					      PORTNAME_OUT),
			filterportdb_get_port(filter_portdb(out),
					      PORTNAME_IN)))) {
		goto cleanup;
	}
	/* The plugin rounds the rate to one that it can do. */
	filterparam_set_double(filterparamdb_get_param(
			filter_paramdb(resample), "drift"),
			filterpipe_sample_exact_rate(pipe) / rate);

	if (!(context = filter_launch(net, GLAME_BULK_BUFSIZE))
	    || filter_start(context) == -1) {
		goto cleanup;
	}
	pos = filterparamdb_get_param(filter_paramdb(in), FILTERPARAM_LABEL_POS);
	while (!filter_is_ready(context)) {
		if (progress_report(progress, filterparam_val_long(pos),
				    gpsm_item_hsize(from))) {
			filter_terminate(context);
			*message = NULL;
			goto cleanup;
		}
		usleep(40000);
	}
	if (filter_wait(context) == 0) {
		gpsm_invalidate_swapfile(gpsm_swfile_filename(to));
		res = 0;
	}

cleanup:
	if (context) {
		filter_launchcontext_unref(&context);
		if (*message && filter_has_error(out)) {
			*message = cannot_write;
		}
	}
	filter_delete(net);
	return res;
}

/* Returns a resampled copy of the group, or NULL on error or if cancelled. */
static gpsm_grp_t *resample_tracks(const char *filename, gpsm_grp_t *grp,
				   int rate, progress_t *progress,
				   const char **message)
{
	int channels = gpsm_grp_nritems(grp);
	gpsm_grp_t *copy;
	gpsm_item_t *from, *to;

	if (!(copy = new_tracks(filename, rate, channels))) {
		*message = no_memory;
		return NULL;
	}
	progress->size /= channels;
	to = gpsm_grp_first(copy);
	gpsm_grp_foreach_item(grp, from) {
		if (resample_track((gpsm_swfile_t *)from, (gpsm_swfile_t *)to,
				   progress, message) == -1) {
			gpsm_item_destroy((gpsm_item_t *)copy);
			return NULL;
		}
		progress->start += progress->size;
		to = gpsm_grp_next(copy, to);
	}
	return copy;
}

/* Multiply all samples by factor, and set peak to the highest absolute value
 * that they had before. Returns 0 on success, -1 on error or if cancelled. */
static int scale_tracks(gpsm_grp_t *grp, SAMPLE factor, SAMPLE *peak,
			progress_t *progress, const char **message)
{
	double done = 0.0, total = (double)gpsm_grp_nritems(grp)
				   * gpsm_item_hsize(grp);
	SAMPLE buf[BLOCK_FRAMES];
	gpsm_item_t *item;
	ssize_t size;
	swfd_t fd;
	int i;

	*peak = 0.0;
	gpsm_grp_foreach_item(grp, item) {
		fd = sw_open(gpsm_swfile_filename(item), O_RDWR);
		while ((size = sw_read(fd, buf, sizeof(buf))) > 0) {
			if (progress_report(progress, done, total)) {
				*message = NULL;
				goto fail;
			}
			for (i = 0; i < size / SAMPLE_SIZE; i++) {
				*peak = MAX(*peak, fabsf(buf[i]));
				buf[i] *= factor;
			}
			if (factor != 1.0
			    && (sw_lseek(fd, -size, SEEK_CUR) == -1
				|| sw_write(fd, buf, size) != size)) {
				*message = cannot_write;
				goto fail;
			}
			done += size / SAMPLE_SIZE;
		}
		if (size == -1) {
			*message = "Cannot read the swapfile";
			goto fail;
		}
		sw_close(fd);
	}
	return 0;

fail:
	sw_close(fd);
	return -1;
}

static int normalize_tracks(gpsm_grp_t *grp, progress_t *progress,
			    const char **message)
{
	SAMPLE peak;

	progress->size /= 2;
	if (scale_tracks(grp, 1.0, &peak, progress, message) == -1) {
		return -1;
	}
	if (peak == 0.0) {
		return 0;
	}
	progress->start += progress->size;
	return scale_tracks(grp, 1.0 / peak, &peak, progress, message);
}

gpsm_grp_t *import_file(const char *filename, int rate, import_level_t level,
			import_progress_t progress, void *data,
			const char **message)
{
	progress_t p = { progress, data, 0.0, 1.0 };
	const char *resample_message;
	gpsm_grp_t *grp, *copy;
	double step;
	reader_t *r;
	int res, resample;

	if (!(r = reader_new(filename, message))) {
		return NULL;
	}
	resample = rate != 0 && rate != r->info.rate;
	if (resample) {
		if (rate < 0 || rate > MAX_RATE) {
			*message = "The sample rate must be between 1 and "
				   "1000000 Hz";
			goto fail;
		}
		if (!plugin_get("Resample")) {
			*message = "Cannot resample: the plugin Resample is "
				   "missing, it needs FFTW 2";
			goto fail;
		}
	}
	step = 1.0 / (1 + resample + (level == IMPORT_NORMALIZE));
	p.size = step;

	if (!(grp = new_tracks(filename, r->info.rate, r->info.channels))) {
		*message = "Cannot create tracks in the swapfile";
		goto fail;
	}
	res = fill_tracks(r, grp, &p, message);
	reader_free(r);
	if (res == -1) {
		gpsm_item_destroy((gpsm_item_t *)grp);
		return NULL;
	}

	if (resample) {
		p.start = step;
		copy = resample_tracks(filename, grp, rate, &p,
				       &resample_message);
		gpsm_item_destroy((gpsm_item_t *)grp);
		if (!(grp = copy)) {
			*message = resample_message;
			return NULL;
		}
	}
	if (level == IMPORT_NORMALIZE) {
		p.start = 1.0 - step;
		p.size = step;
		if (normalize_tracks(grp, &p, message) == -1) {
			gpsm_item_destroy((gpsm_item_t *)grp);
			return NULL;
		}
	}
	return grp;

fail:
	reader_free(r);
	return NULL;
}
