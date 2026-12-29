/* Tracks can be mixed outside of the main thread, as the GUI does it. Such a
 * thread must not run Scheme code.
 *
 * usage: mix-thread, in an empty directory. See run-test.sh */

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
	gpsm_item_t *item;
	gpsmop_mix_t mode;
	const gpsmop_channel_t *channels;
	gpsm_grp_t *result;
} mix_t;

static void *mix(void *data)
{
	mix_t *mix = data;

	mix->result = gpsmop_mix(mix->item, 0, FRAMES, mix->mode,
				 mix->channels, mix->channels ? 2 : 0,
				 NULL, NULL);

	return NULL;
}

/* Returns the group with the result, or NULL if it has not nr tracks. */
static gpsm_grp_t *mix_in_thread(gpsm_grp_t *grp, gpsmop_mix_t mode,
				 const gpsmop_channel_t *channels, int nr)
{
	mix_t args = { (gpsm_item_t *)grp, mode, channels };
	pthread_t thread;

	pthread_create(&thread, NULL, mix, &args);
	pthread_join(thread, NULL);

	return args.result && gpsm_grp_nritems(args.result) == nr
		? args.result : NULL;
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
	gpsm_item_t *left;

	swapfile_creat("swapfile", 0);
	gpsm_init("swapfile", 5);
	grp = gpsm_newgrp("group");
	gpsm_item_place(grp, new_track(0.5), 0, 0);
	gpsm_item_place(grp, new_track(0.25), 0, 1);
	gpsm_item_place(gpsm_root(), (gpsm_item_t *)grp, 0, 0);

	result = mix_in_thread(grp, GPSMOP_MONO, NULL, 1);
	check("Mix to mono in a thread",
	      result && has(gpsm_grp_first(result), 0.75));

	result = mix_in_thread(grp, GPSMOP_STEREO, channels, 2);
	left = result ? gpsm_grp_first(result) : NULL;
	check("Mix to stereo in a thread",
	      left && has(left, 0.05)
	      && has(gpsm_grp_next(result, left), 0.25));

	gpsm_close();
	exit(0);
}

int main(int argc, char **argv)
{
	glame_init(run_tests, 0, NULL);

	return 1;
}
