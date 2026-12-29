/* Cutting, copying and pasting ranges of tracks.
 *
 * usage: clipboard -c SWAPFILE, see run-test.sh */

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <stdio.h>
#include <stdlib.h>
#include "clipboard.h"
#include "glmid.h"
#include "swapfile.h"

#define LONG_TRACK 5000
#define SHORT_TRACK 1000
#define LATE_START 3000

#define START 2000
#define LENGTH 200

static const char *swapfile;

static void check(const char *name, int success)
{
	printf("%s %s.\n", name, success ? "passed" : "failed");
	fflush(stdout);
}

static float sample(int track, long pos)
{
	return (track + 1) * 10000 + pos;
}

static void add_track(gpsm_grp_t *grp, int track, long start, long length)
{
	gpsm_swfile_t *swfile = gpsm_newswfile("track");
	swfd_t fd = sw_open(gpsm_swfile_filename(swfile), O_RDWR);
	float *samples = malloc(length * SAMPLE_SIZE);
	long i;

	for (i = 0; i < length; i++) {
		samples[i] = sample(track, i);
	}
	sw_write(fd, samples, length * SAMPLE_SIZE);
	sw_close(fd);
	free(samples);
	gpsm_invalidate_swapfile(gpsm_swfile_filename(swfile));
	gpsm_item_place(grp, (gpsm_item_t *)swfile, start, track);
}

/* One track has the whole range, one ends before it, and one starts behind
 * it. */
static gpsm_grp_t *new_group(void)
{
	gpsm_grp_t *grp = gpsm_newgrp("group");

	add_track(grp, 0, 0, LONG_TRACK);
	add_track(grp, 1, 0, SHORT_TRACK);
	add_track(grp, 2, LATE_START, SHORT_TRACK);

	return grp;
}

static gpsm_item_t *get_track(gpsm_grp_t *grp, int i)
{
	gpsm_item_t *item = gpsm_grp_first(grp);

	while (i--) {
		item = gpsm_grp_next(grp, item);
	}

	return item;
}

/* The track has length samples: those of the original from start on, without
 * the range [pos, pos + cut[. */
static int has_samples(gpsm_grp_t *grp, int track, long start, long length,
		       long pos, long cut)
{
	gpsm_item_t *item = get_track(grp, track);
	float *samples = malloc((length + 1) * SAMPLE_SIZE);
	swfd_t fd = sw_open(gpsm_swfile_filename(item), O_RDONLY);
	int equal = gpsm_item_hsize(item) == length
		&& sw_read(fd, samples, (length + 1) * SAMPLE_SIZE)
		== length * SAMPLE_SIZE;
	long i;

	sw_close(fd);
	for (i = 0; i < length && equal; i++) {
		equal = samples[i] == sample(track, start + i
					     + (i < pos ? 0 : cut));
	}
	free(samples);

	return equal;
}

static int has_range(gpsm_grp_t *grp, int track, long start, long length)
{
	return has_samples(grp, track, start, length, 0, 0);
}

/* The original, except for a cut in the first track. */
static int is_group(gpsm_grp_t *grp, long pos, long cut)
{
	return has_samples(grp, 0, 0, LONG_TRACK - cut, pos, cut)
		&& has_range(grp, 1, 0, SHORT_TRACK)
		&& has_range(grp, 2, 0, SHORT_TRACK);
}

/* What a track does not have is silent in the clipboard, so that the tracks
 * stay together where it is pasted. */
static int is_clip(void)
{
	gpsm_grp_t *clip = clipboard_get();
	float samples[LENGTH + 1];
	int track, equal = 1;
	long i;

	for (track = 0; track < 3; track++) {
		gpsm_item_t *item = get_track(clip, track);
		swfd_t fd = sw_open(gpsm_swfile_filename(item), O_RDONLY);

		equal = equal && gpsm_item_hsize(item) == LENGTH
			&& sw_read(fd, samples, sizeof(samples))
			== LENGTH * SAMPLE_SIZE;
		sw_close(fd);
		for (i = 0; i < LENGTH && equal; i++) {
			equal = samples[i]
				== (track == 0 ? sample(0, START + i) : 0);
		}
	}
	gpsm_item_destroy((gpsm_item_t *)clip);

	return equal;
}

/* A range that only one of the tracks has. */
static void check_missing_range(void)
{
	gpsm_grp_t *grp = new_group();
	gpsm_item_t *item = (gpsm_item_t *)grp;

	gpsm_op_prepare(item);
	check("Delete where some tracks have nothing",
	      clipboard_delete(item, START, LENGTH) == 0
	      && is_group(grp, START, LENGTH));
	check("Undo of delete", gpsm_op_undo(item) == 0 && is_group(grp, 0, 0));

	check("Copy where some tracks have nothing",
	      clipboard_copy(item, START, LENGTH) == 0
	      && is_group(grp, 0, 0) && is_clip());

	clipboard_empty();
	gpsm_op_prepare(item);
	check("Cut where some tracks have nothing",
	      clipboard_cut(item, START, LENGTH) == 0
	      && is_group(grp, START, LENGTH) && is_clip());
	check("Undo of cut", gpsm_op_undo(item) == 0 && is_group(grp, 0, 0));
	gpsm_item_destroy(item);
}

/* Each track keeps only what it has of the range. */
static void check_crop(void)
{
	gpsm_grp_t *grp = new_group();
	gpsm_item_t *item = (gpsm_item_t *)grp;

	gpsm_op_prepare(item);
	check("Crop", clipboard_crop(item, 500, 3000) == 0
	      && has_range(grp, 0, 500, 3000)
	      && has_range(grp, 1, 500, SHORT_TRACK - 500)
	      && has_range(grp, 2, 0, 500));
	check("Undo of crop", gpsm_op_undo(item) == 0 && is_group(grp, 0, 0));
	check("Crop to everything",
	      clipboard_crop(item, 0, gpsm_item_hsize(item)) == 0
	      && is_group(grp, 0, 0));
	check("Crop to nothing", clipboard_crop(item, 500, 0) == -1
	      && is_group(grp, 0, 0));
	gpsm_item_destroy(item);
}

#define MIX_START 2900

static void fill_clipboard(void)
{
	gpsm_grp_t *grp = gpsm_newgrp("clip");
	int track;

	for (track = 0; track < 3; track++) {
		add_track(grp, track, 0, LENGTH);
	}
	clipboard_copy((gpsm_item_t *)grp, 0, LENGTH);
	gpsm_item_destroy((gpsm_item_t *)grp);
}

/* From position start in the group on, track has the clip. */
static int is_mixed(gpsm_grp_t *grp, int track, long start, long length)
{
	gpsm_item_t *item = get_track(grp, track);
	long pos = start - gpsm_item_hposition(item);
	float *samples = malloc(length * SAMPLE_SIZE);
	swfd_t fd = sw_open(gpsm_swfile_filename(item), O_RDONLY);
	int equal = gpsm_item_hsize(item) == length
		&& sw_read(fd, samples, length * SAMPLE_SIZE)
		== length * SAMPLE_SIZE;
	long i;

	sw_close(fd);
	for (i = 0; i < length && equal; i++) {
		equal = samples[i] == sample(track, i)
			+ (i >= pos && i < pos + LENGTH
			   ? sample(track, i - pos) : 0);
	}
	free(samples);

	return equal;
}

static int cancel_later(double part, void *data)
{
	int *calls = data;

	return ++*calls == 2 && part > 0.0 && part < 1.0;
}

static void check_mix(void)
{
	gpsm_grp_t *grp = new_group();
	gpsm_item_t *item = (gpsm_item_t *)grp;
	clipboard_mix_t *mix;
	int calls = 0;

	fill_clipboard();
	mix = clipboard_mix_new(item, MIX_START);
	clipboard_empty();
	check("Mix changes nothing before its end",
	      clipboard_mix_run(mix, NULL, NULL) == 0 && is_group(grp, 0, 0));
	check("Mix with tracks that start and end elsewhere",
	      clipboard_mix_commit(mix) == 0
	      && is_mixed(grp, 0, MIX_START, LONG_TRACK)
	      && has_range(grp, 1, 0, SHORT_TRACK)
	      && is_mixed(grp, 2, MIX_START, SHORT_TRACK));
	clipboard_mix_free(mix);
	check("Undo of mix", gpsm_op_undo(item) == 0 && is_group(grp, 0, 0));

	fill_clipboard();
	mix = clipboard_mix_new(item, MIX_START);
	check("Cancelled mix",
	      clipboard_mix_run(mix, cancel_later, &calls) == -1
	      && calls == 2 && is_group(grp, 0, 0));
	clipboard_mix_free(mix);
	check("Mix with another number of tracks",
	      !clipboard_mix_new(gpsm_grp_first(grp), 0));
	gpsm_item_destroy(item);
}

static void run_tests(void)
{
	if (gpsm_init(swapfile, 5) == -1) {
		exit(1);
	}
	check_missing_range();
	check_crop();
	check_mix();
	clipboard_empty();
	gpsm_close();
	exit(0);
}

int main(int argc, char **argv)
{
	if (argc != 3 || swapfile_creat(argv[2], 0) == -1) {
		return 1;
	}
	swapfile = argv[2];
	glame_init(run_tests, 0, NULL);

	return 1;
}
