/* Files can be imported outside of the main thread, as the GUI does it. Such a
 * thread must not run Scheme code.
 *
 * usage: import-thread, in an empty directory. See run-test.sh */

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "swapfile.h"
#include "glmid.h"
#include "gpsm.h"
#include "import.h"

#define FRAMES 10000

static void check(const char *name, int success)
{
	printf("%s %s.\n", name, success ? "passed" : "failed");
}

static void put(FILE *file, uint32_t value, int bytes)
{
	while (bytes-- > 0) {
		fputc(value & 255, file);
		value >>= 8;
	}
}

/* A stereo WAV file at 8000 Hz with 16 bits. All samples of a channel are the
 * same. */
static void write_wav(const char *name, int left, int right)
{
	FILE *file = fopen(name, "w");
	int i;

	fputs("RIFF", file);
	put(file, 36 + 4 * FRAMES, 4);
	fputs("WAVEfmt ", file);
	put(file, 16, 4);
	put(file, 1, 2);
	put(file, 2, 2);
	put(file, 8000, 4);
	put(file, 4 * 8000, 4);
	put(file, 4, 2);
	put(file, 16, 2);
	fputs("data", file);
	put(file, 4 * FRAMES, 4);
	for (i = 0; i < FRAMES; i++) {
		put(file, left, 2);
		put(file, right, 2);
	}
	fclose(file);
}

static void *import_wav(void *grp)
{
	const char *message;

	*(gpsm_grp_t **)grp = import_file("in.wav", 0, NULL, NULL, &message);

	return NULL;
}

static gpsm_grp_t *import_in_thread(void)
{
	gpsm_grp_t *grp = NULL;
	pthread_t thread;

	pthread_create(&thread, NULL, import_wav, &grp);
	pthread_join(thread, NULL);

	return grp;
}

/* Whether the track has this value in all samples. */
static int has(gpsm_item_t *track, double value)
{
	static SAMPLE samples[FRAMES];
	swfd_t fd = sw_open(gpsm_swfile_filename(track), O_RDONLY);
	ssize_t size = sw_read(fd, samples, sizeof(samples));
	int i;

	sw_close(fd);
	if (size != sizeof(samples) || gpsm_item_hsize(track) != FRAMES
	    || gpsm_swfile_samplerate(track) != 8000) {
		return 0;
	}
	for (i = 0; i < FRAMES; i++) {
		if (samples[i] < value - 0.001 || samples[i] > value + 0.001) {
			return 0;
		}
	}

	return 1;
}

static int has_both(gpsm_grp_t *grp, double left, double right)
{
	gpsm_item_t *first;

	if (!grp || gpsm_grp_nritems(grp) != 2) {
		return 0;
	}
	first = gpsm_grp_first(grp);

	return has(first, left) && has(gpsm_grp_next(grp, first), right);
}

static void run_tests(void)
{
	swapfile_creat("swapfile", 0);
	gpsm_init("swapfile", 5);

	write_wav("in.wav", 8192, -16384);
	check("Import in a thread", has_both(import_in_thread(), 0.25, -0.5));

	gpsm_close();
	exit(0);
}

int main(int argc, char **argv)
{
	glame_init(run_tests, 0, NULL);

	return 1;
}
