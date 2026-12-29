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

/* Compares the track with its original without the range [pos, pos + cut[. */
static int is_track(gpsm_grp_t *grp, int track, long length, long pos, long cut)
{
	gpsm_item_t *item = get_track(grp, track);
	float *samples = malloc((length + 1) * SAMPLE_SIZE);
	swfd_t fd = sw_open(gpsm_swfile_filename(item), O_RDONLY);
	long i, n = sw_read(fd, samples, (length + 1) * SAMPLE_SIZE);
	int equal = n == (length - cut) * SAMPLE_SIZE
		&& gpsm_item_hsize(item) == length - cut;

	sw_close(fd);
	for (i = 0; i < length - cut && equal; i++) {
		equal = samples[i] == sample(track, i < pos ? i : i + cut);
	}
	free(samples);

	return equal;
}

static int is_group(gpsm_grp_t *grp, long pos, long cut)
{
	return is_track(grp, 0, LONG_TRACK, pos, cut)
		&& is_track(grp, 1, SHORT_TRACK, 0, 0)
		&& is_track(grp, 2, SHORT_TRACK, 0, 0);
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

static void run_tests(void)
{
	if (gpsm_init(swapfile, 5) == -1) {
		exit(1);
	}
	check_missing_range();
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
