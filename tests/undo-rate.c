/* Undo and redo restore the samplerate together with the samples, also after a
 * restart and in projects from before the steps had a samplerate.
 *
 * usage: undo-rate -c SWAPFILE, see run-test.sh */

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "swapfile.h"
#include "glmid.h"
#include "gpsm.h"

static const char *swapfile;

static void check(const char *name, int success)
{
	printf("%s %s.\n", name, success ? "passed" : "failed");
}

static void set_samples(gpsm_swfile_t *track, SAMPLE value, int count)
{
	swfd_t fd = sw_open(gpsm_swfile_filename(track), O_RDWR|O_TRUNC);

	while (count-- > 0) {
		sw_write(fd, &value, sizeof(value));
	}
	sw_close(fd);
	gpsm_invalidate_swapfile(gpsm_swfile_filename(track));
}

static int has(gpsm_swfile_t *track, SAMPLE value, int count, int rate)
{
	swfd_t fd = sw_open(gpsm_swfile_filename(track), O_RDONLY);
	SAMPLE sample = -1.0;

	sw_read(fd, &sample, sizeof(sample));
	sw_close(fd);

	return sample == value && gpsm_item_hsize(track) == count
		&& gpsm_swfile_samplerate(track) == rate;
}

/* Changes a track like resampling does, as one step. */
static void convert(gpsm_swfile_t *track, SAMPLE value, int count, int rate)
{
	gpsm_op_prepare((gpsm_item_t *)track);
	set_samples(track, value, count);
	gpsm_swapfile_set_samplerate(gpsm_swfile_filename(track), rate);
}

static gpsm_swfile_t *new_track(void)
{
	gpsm_swfile_t *track = gpsm_newswfile("track");

	gpsm_swfile_set_samplerate(track, 44100);
	set_samples(track, 0.25, 4);
	gpsm_item_place(gpsm_root(), (gpsm_item_t *)track,
			0, gpsm_item_vsize(gpsm_root()));

	return track;
}

static void test_undo(void)
{
	gpsm_swfile_t *track = new_track();
	gpsm_item_t *item = (gpsm_item_t *)track;

	convert(track, 0.5, 2, 22050);
	check("Undo", gpsm_op_undo(item) == 0 && has(track, 0.25, 4, 44100));
	check("Redo", gpsm_op_redo(item) == 0 && has(track, 0.5, 2, 22050));
	check("Undo after redo",
	      gpsm_op_undo(item) == 0 && has(track, 0.25, 4, 44100));
	gpsm_op_redo_and_forget(item);
	check("Redo and forget", has(track, 0.5, 2, 22050));
	convert(track, 0.75, 1, 11025);
	gpsm_op_undo_and_forget(item);
	check("Undo and forget", has(track, 0.5, 2, 22050));
	gpsm_item_destroy(item);
}

static int have_rates(gpsm_swfile_t *first, gpsm_swfile_t *second,
		      int rate1, int rate2)
{
	return gpsm_swfile_samplerate(first) == rate1
		&& gpsm_swfile_samplerate(second) == rate2;
}

enum target { ONE_LINK, GROUP };

/* Converts the second link, or the group of both, to rate. The links have
 * different samplerates, and undo must give each its own. */
static void test_rates(const char *name, enum target target,
		       int rate1, int rate2, int rate)
{
	gpsm_grp_t *grp = gpsm_newgrp("links");
	gpsm_swfile_t *first = new_track();
	gpsm_swfile_t *second = gpsm_swfile_link(first);
	gpsm_item_t *item = target == GROUP
		? (gpsm_item_t *)grp : (gpsm_item_t *)second;
	int undone, redone;

	gpsm_item_place(gpsm_root(), (gpsm_item_t *)grp,
			0, gpsm_item_vsize(gpsm_root()));
	gpsm_item_place(grp, (gpsm_item_t *)first, 0, 0);
	gpsm_item_place(grp, (gpsm_item_t *)second, 0, 1);
	gpsm_swfile_set_samplerate(first, rate1);
	gpsm_swfile_set_samplerate(second, rate2);

	gpsm_op_prepare(item);
	set_samples(first, 0.5, 2);
	gpsm_swapfile_set_samplerate(gpsm_swfile_filename(first), rate);
	undone = gpsm_op_undo(item) == 0 && has(first, 0.25, 4, rate1)
		&& has(second, 0.25, 4, rate2);
	redone = gpsm_op_redo(item) == 0 && has(first, 0.5, 2, rate)
		&& has(second, 0.5, 2, rate);
	check(name, undone && redone && gpsm_op_undo(item) == 0
	      && have_rates(first, second, rate1, rate2));
	gpsm_item_destroy((gpsm_item_t *)grp);
}

static void test_links(void)
{
	gpsm_swfile_t *track = new_track();
	gpsm_swfile_t *link = gpsm_swfile_link(track);
	gpsm_swfile_t *later;

	convert(track, 0.5, 2, 22050);
	gpsm_op_undo((gpsm_item_t *)track);
	check("Undo with a link", has(link, 0.25, 4, 44100));

	/* The step changes only samples, so undo must do the same. */
	gpsm_swfile_set_samplerate(link, 8000);
	gpsm_op_prepare((gpsm_item_t *)track);
	set_samples(track, 0.5, 4);
	gpsm_op_undo((gpsm_item_t *)track);
	check("Undo keeps another samplerate of a link",
	      has(track, 0.25, 4, 44100) && has(link, 0.25, 4, 8000));

	/* Setting a samplerate by hand is not part of the step before it. */
	gpsm_op_prepare((gpsm_item_t *)track);
	set_samples(track, 0.5, 4);
	gpsm_swfile_set_samplerate(track, 48000);
	gpsm_swfile_set_samplerate(link, 11025);
	gpsm_op_undo((gpsm_item_t *)track);
	check("Undo keeps samplerates that were set by hand",
	      has(track, 0.25, 4, 48000) && has(link, 0.25, 4, 11025));
	gpsm_swfile_set_samplerate(track, 44100);
	gpsm_swfile_set_samplerate(link, 8000);

	/* The step does not know this link, and its source is gone. */
	convert(track, 0.5, 2, 22050);
	later = gpsm_swfile_link(link);
	gpsm_item_destroy((gpsm_item_t *)link);
	gpsm_op_undo((gpsm_item_t *)track);
	check("Undo with a link from after the step",
	      has(track, 0.25, 4, 44100) && has(later, 0.25, 4, 8000));

	gpsm_item_destroy((gpsm_item_t *)later);
	gpsm_item_destroy((gpsm_item_t *)track);

	test_rates("Undo of one link", ONE_LINK, 8000, 4000, 8000);
	test_rates("Undo of a group of links", GROUP, 8000, 4000, 4000);
	test_rates("Undo of a group in the other order", GROUP,
		   4000, 8000, 4000);
	test_rates("Undo of a group with two new samplerates", GROUP,
		   8000, 4000, 16000);
}

/* Removes all from start to end, but not end itself. */
static void cut_all(char *xml, const char *start, const char *end)
{
	char *from;

	while ((from = strstr(xml, start))) {
		char *to = strstr(from + strlen(start), end);
		memmove(from, to, strlen(to) + 1);
	}
}

/* Makes the saved project like one from before steps had samplerates. */
static void make_old_project(void)
{
	static char xml[8192];
	swfd_t fd;

	swapfile_open(swapfile, 0);
	fd = sw_open(0, O_RDWR);
	sw_read(fd, xml, sizeof(xml) - 1);
	cut_all(xml, "<link ", "</pair>");
	cut_all(xml, " id=", " rate=");
	sw_ftruncate(fd, 0);
	sw_lseek(fd, 0, SEEK_SET);
	sw_write(fd, xml, strlen(xml));
	sw_close(fd);
	swapfile_close();
}

static void restart(gpsm_swfile_t **track, gpsm_swfile_t **link)
{
	gpsm_close();
	gpsm_init(swapfile, 5);
	*track = gpsm_find_swfile_label(gpsm_root(), NULL, "track");
	*link = gpsm_find_swfile_label(gpsm_root(), NULL, "link");
}

static void test_restart(void)
{
	gpsm_swfile_t *track = new_track();
	gpsm_swfile_t *link = gpsm_swfile_link(track);
	gpsm_swfile_t *later;

	/* As if another run of the program had made many links. */
	link->id = 1000;
	gpsm_item_set_label((gpsm_item_t *)link, "link");
	gpsm_item_place(gpsm_root(), (gpsm_item_t *)link,
			0, gpsm_item_vsize(gpsm_root()));
	gpsm_swfile_set_samplerate(link, 8000);
	convert(track, 0.5, 2, 22050);
	restart(&track, &link);
	later = gpsm_swfile_link(track);
	check("New id after a restart", link->id == 1000 && later->id > 1000);
	gpsm_item_destroy((gpsm_item_t *)later);
	check("Undo after a restart", gpsm_op_undo((gpsm_item_t *)track) == 0
	      && has(track, 0.25, 4, 44100) && has(link, 0.25, 4, 8000));
	restart(&track, &link);
	check("Redo after a restart", gpsm_op_redo((gpsm_item_t *)track) == 0
	      && has(track, 0.5, 2, 22050) && has(link, 0.5, 2, 22050));
	gpsm_close();

	/* An old step cannot tell the samplerate, so the track keeps its own. */
	make_old_project();
	gpsm_init(swapfile, 5);
	track = gpsm_find_swfile_label(gpsm_root(), NULL, "track");
	check("Undo in an old project", gpsm_op_undo((gpsm_item_t *)track) == 0
	      && has(track, 0.25, 4, 22050));
	check("Redo in an old project", gpsm_op_redo((gpsm_item_t *)track) == 0
	      && has(track, 0.5, 2, 22050));
	gpsm_close();
}

static void run_tests(void)
{
	swapfile_creat(swapfile, 0);
	gpsm_init(swapfile, 5);
	test_undo();
	test_links();
	test_restart();
	exit(0);
}

int main(int argc, char **argv)
{
	if (argc != 3) {
		return 1;
	}
	swapfile = argv[2];
	glame_init(run_tests, 0, NULL);

	return 1;
}
