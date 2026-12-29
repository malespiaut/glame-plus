/* The long part of an operation can run outside of the main thread, as the GUI
 * does it. Such a thread must not run Scheme code.
 *
 * usage: operation-thread, in an empty directory. See run-test.sh */

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include "swapfile.h"
#include "glmid.h"
#include "gpsm.h"
#include "gpsmop.h"

#define FRAMES 10000
#define RATE 8000

static void check(const char *name, int success)
{
	printf("%s %s.\n", name, success ? "passed" : "failed");
}

/* A track with this value in all samples. */
static gpsm_item_t *new_track(SAMPLE value)
{
	static SAMPLE samples[FRAMES];
	gpsm_swfile_t *track = gpsm_newswfile_with("track", RATE, 0.0);
	swfd_t fd = sw_open(gpsm_swfile_filename(track), O_RDWR);
	int i;

	for (i = 0; i < FRAMES; i++) {
		samples[i] = value;
	}
	sw_write(fd, samples, sizeof(samples));
	sw_close(fd);
	gpsm_invalidate_swapfile(gpsm_swfile_filename(track));

	return (gpsm_item_t *)track;
}

static int has(gpsm_item_t *track, double value)
{
	static SAMPLE samples[FRAMES];
	swfd_t fd = sw_open(gpsm_swfile_filename(track), O_RDONLY);
	ssize_t size = sw_read(fd, samples, sizeof(samples));
	int i;

	sw_close(fd);
	if (size != sizeof(samples) || gpsm_item_hsize(track) != FRAMES
	    || gpsm_swfile_samplerate(track) != RATE) {
		return 0;
	}
	for (i = 0; i < FRAMES; i++) {
		if (fabs(samples[i] - value) > 0.001) {
			return 0;
		}
	}

	return 1;
}

typedef struct {
	gpsmop_task_t *task;
	int calls;		/* of the progress function until it cancels */
	int result;
} run_t;

/* The GUI also cancels with 1, not with -1. */
static int count_down(double part, void *data)
{
	run_t *run = data;

	return --run->calls <= 0;
}

static void *run_task(void *data)
{
	run_t *run = data;

	run->result = gpsmop_task_run(run->task, count_down, run);

	return NULL;
}

/* Returns what gpsmop_task_run() returns, or -2 without a task. */
static int run_in_thread(gpsmop_task_t *task, int calls)
{
	run_t run = { task, calls };
	pthread_t thread;

	if (!task) {
		return -2;
	}
	pthread_create(&thread, NULL, run_task, &run);
	pthread_join(thread, NULL);

	return run.result;
}

#define ALWAYS 1000000

/* Returns the group with the result, or NULL if it has not nr tracks. */
static gpsm_grp_t *mix(gpsm_grp_t *grp, gpsmop_mix_t mode,
		       const gpsmop_channel_t *channels, int nr)
{
	const int items = gpsm_grp_nritems(gpsm_root());
	gpsmop_task_t *task = gpsmop_mix_task((gpsm_item_t *)grp, 0, FRAMES,
					      mode, channels, channels ? 2 : 0);
	gpsm_grp_t *result = NULL;
	gpsm_item_t *item;

	if (run_in_thread(task, ALWAYS) == 0
	    && gpsm_grp_nritems(gpsm_root()) == items
	    && gpsmop_task_commit(task) == 0) {
		gpsm_grp_foreach_item(gpsm_root(), item) {
			result = (gpsm_grp_t *)item;
		}
	}
	gpsmop_task_free(task);

	return result && gpsm_grp_nritems(result) == nr ? result : NULL;
}

static int half(gpsm_item_t *item, long start, long length,
		gpsmop_progress_t progress, void *data)
{
	SAMPLE sample = 0.125;
	gpsm_item_t *track;
	long i;

	gpsm_grp_foreach_item(item, track) {
		swfd_t fd = sw_open(gpsm_swfile_filename(track), O_RDWR);

		sw_lseek(fd, start * SAMPLE_SIZE, SEEK_SET);
		for (i = 0; i < length; i++) {
			sw_write(fd, &sample, SAMPLE_SIZE);
		}
		sw_close(fd);
		if (progress(0.5, data) != 0) {
			return -1;
		}
	}

	return 0;
}

static gpsm_grp_t *new_group(void)
{
	gpsm_grp_t *grp = gpsm_newgrp("group");

	gpsm_item_place(grp, new_track(0.5), 0, 0);
	gpsm_item_place(grp, new_track(0.25), 0, 1);
	gpsm_item_place(gpsm_root(), (gpsm_item_t *)grp, 0,
			gpsm_item_vsize(gpsm_root()));

	return grp;
}

static int group_has(gpsm_grp_t *grp, double first, double second)
{
	gpsm_item_t *track = gpsm_grp_first(grp);

	return has(track, first) && has(gpsm_grp_next(grp, track), second);
}

/* The tracks change with commit and not before, as one undo step. */
static int edits_in_steps(gpsm_grp_t *grp, gpsmop_task_t *task,
			  double first, double second)
{
	gpsm_item_t *item = (gpsm_item_t *)grp;
	int right = run_in_thread(task, ALWAYS) == 0
		&& group_has(grp, 0.5, 0.25) && !gpsm_op_can_undo(item)
		&& gpsmop_task_commit(task) == 0
		&& group_has(grp, first, second)
		&& gpsm_op_undo_and_forget(item) == 0
		&& group_has(grp, 0.5, 0.25) && !gpsm_op_can_undo(item);

	gpsmop_task_free(task);

	return right;
}

/* The first call comes before something has happened. */
static int cancels(gpsm_grp_t *grp, gpsmop_task_t *task, int calls)
{
	const int items = gpsm_grp_nritems(gpsm_root());
	int right = run_in_thread(task, calls) == -1;

	gpsmop_task_free(task);

	return right && group_has(grp, 0.5, 0.25)
		&& !gpsm_op_can_undo((gpsm_item_t *)grp)
		&& gpsm_grp_nritems(gpsm_root()) == items;
}

static void check_edits(void)
{
	gpsm_grp_t *grp = new_group();
	gpsm_item_t *item = (gpsm_item_t *)grp;
	plugin_t *plugin = plugin_add("half");
	const double *loudness;
	gpsmop_task_t *task;

	plugin_set(plugin, PLUGIN_GPSMOP, half);
	check("Normalize in steps", edits_in_steps(grp,
		gpsmop_normalize_task(item, 0, FRAMES, 1.0, 0), 1.0, 0.5));
	check("Operation of a plugin in steps", edits_in_steps(grp,
		gpsmop_plugin_task(plugin, item, 0, FRAMES), 0.125, 0.125));
	check("Plugin without an operation",
	      !gpsmop_plugin_task(plugin_get("mix"), item, 0, FRAMES));

	check("Cancel normalize", cancels(grp,
		gpsmop_normalize_task(item, 0, FRAMES, 1.0, 0), 1));
	check("Cancel an operation of a plugin", cancels(grp,
		gpsmop_plugin_task(plugin, item, 0, FRAMES), 2));
	check("Cancel a fade", cancels(grp,
		gpsmop_plugin_task(plugin_get("fadeout"), item, 0, FRAMES),
		2));
	check("Cancel mix", cancels(grp,
		gpsmop_mix_task(item, 0, FRAMES, GPSMOP_MONO, NULL, 0), 1));

	task = gpsmop_measure_task(item, 0, FRAMES, 0);
	check("Measure", run_in_thread(task, ALWAYS) == 0
	      && (loudness = gpsmop_loudness(task))
	      && fabs(loudness[0] - 0.5) < 0.001
	      && fabs(loudness[1] - 0.25) < 0.001
	      && gpsmop_task_commit(task) == 0
	      && !gpsm_op_can_undo(item));
	gpsmop_task_free(task);

	/* The tracks may go meanwhile. */
	task = gpsmop_normalize_task(item, 0, FRAMES, 1.0, 0);
	gpsm_item_destroy(item);
	check("Destroy the tracks during an operation",
	      run_in_thread(task, ALWAYS) == 0
	      && gpsmop_task_commit(task) == 0);
	gpsmop_task_free(task);
}

static SAMPLE sample_at(gpsm_item_t *track, long pos)
{
	swfd_t fd = sw_open(gpsm_swfile_filename(track), O_RDONLY);
	SAMPLE sample = NAN;

	sw_lseek(fd, pos * SAMPLE_SIZE, SEEK_SET);
	sw_read(fd, &sample, SAMPLE_SIZE);
	sw_close(fd);

	return sample;
}

/* The second track starts later, within the fade. The gain is that of the time,
 * so it is the same in both. */
static void check_fade(const char *name, const char *plugin, int is_in)
{
	const long start = 1000, length = 8000, offset = 3000;
	gpsm_grp_t *grp = gpsm_newgrp("group");
	int right, i;

	gpsm_item_place(grp, new_track(0.5), 0, 0);
	gpsm_item_place(grp, new_track(0.5), offset, 1);
	right = gpsmop_task_finish(gpsmop_plugin_task(plugin_get(plugin),
			(gpsm_item_t *)grp, start, length), NULL, NULL) == 0;
	for (i = 0; i < FRAMES; i++) {
		double gain = i < start || i >= start + length ? 1.0
			: is_in ? (double)(i - start) / length
			: 1.0 - (double)(i - start) / length;
		gpsm_item_t *track = gpsm_grp_first(grp);

		right = right
			&& fabs(sample_at(track, i) - 0.5 * gain) < 0.0001;
		track = gpsm_grp_next(grp, track);
		right = right && (i < offset || fabs(
			sample_at(track, i - offset) - 0.5 * gain) < 0.0001);
	}
	check(name, right);
	gpsm_item_destroy((gpsm_item_t *)grp);
}

static void run_tests(void)
{
	/* The first track gets quieter and moves to the left, the second one
	 * to the right. */
	const gpsmop_channel_t channels[] = {
		{ .gain = -20.0, .position = -M_PI_2 },
		{ .position = M_PI_2 }
	};
	gpsm_grp_t *grp, *result;

	swapfile_creat("swapfile", 0);
	gpsm_init("swapfile", 5);
	grp = new_group();
	result = mix(grp, GPSMOP_MONO, NULL, 1);
	check("Mix to mono in a thread",
	      result && has(gpsm_grp_first(result), 0.75));
	result = mix(grp, GPSMOP_STEREO, channels, 2);
	check("Mix to stereo in a thread",
	      result && group_has(result, 0.05, 0.25));
	check_edits();
	check_fade("Fade in", "fadein", 1);
	check_fade("Fade out", "fadeout", 0);

	gpsm_close();
	exit(0);
}

int main(int argc, char **argv)
{
	glame_init(run_tests, 0, NULL);

	return 1;
}
