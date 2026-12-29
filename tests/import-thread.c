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

typedef struct {
	import_level_t level;
	double cancel_at;	/* the fraction of the progress */
	double fraction;	/* the last one, or -1.0 if they went back */
	gpsm_grp_t *grp;
	const char *message;
} import_t;

static int report(double fraction, void *data)
{
	import_t *import = data;

	import->fraction = fraction >= import->fraction ? fraction : -1.0;

	return fraction >= import->cancel_at;
}

static void *import_wav(void *data)
{
	import_t *import = data;

	import->grp = import_file("in.wav", 0, import->level, report, import,
				  &import->message);

	return NULL;
}

static import_t import_in_thread(import_level_t level, double cancel_at)
{
	import_t import = { level, cancel_at };
	pthread_t thread;

	pthread_create(&thread, NULL, import_wav, &import);
	pthread_join(thread, NULL);

	return import;
}

static int count_files(void)
{
	SWDIR *dir = sw_opendir();
	int count = 0;

	while (sw_readdir(dir) != -1) {
		count++;
	}
	sw_closedir(dir);

	return count;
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
	import_t import;
	int files;

	swapfile_creat("swapfile", 0);
	gpsm_init("swapfile", 5);

	write_wav("in.wav", 8192, -16384);
	import = import_in_thread(IMPORT_KEEP_LEVEL, 2.0);
	check("Import in a thread", has_both(import.grp, 0.25, -0.5));

	import = import_in_thread(IMPORT_NORMALIZE, 2.0);
	check("Normalized import", has_both(import.grp, 0.5, -1.0));
	check("Progress of a normalized import",
	      import.fraction > 0.75 && import.fraction <= 1.0);

	/* Decoding is the first half, scaling the last quarter. */
	files = count_files();
	import = import_in_thread(IMPORT_NORMALIZE, 0.8);
	check("Cancel while normalizing",
	      !import.grp && !import.message && import.fraction >= 0.8
	      && count_files() == files);

	write_wav("in.wav", 0, 0);
	import = import_in_thread(IMPORT_NORMALIZE, 2.0);
	check("Normalized import of silence", has_both(import.grp, 0.0, 0.0));

	gpsm_close();
	exit(0);
}

int main(int argc, char **argv)
{
	glame_init(run_tests, 0, NULL);

	return 1;
}
