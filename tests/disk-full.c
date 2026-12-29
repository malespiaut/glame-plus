/* Imports a file when the disk has too little space.
 *
 * usage: disk-full -c SWAPFILE, see run-test.sh */

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "glmid.h"
#include "gpsm.h"
#include "import.h"
#include "swapfile.h"
#include "util.h"

#define RATE 8000
#define FRAMES 20000
#define TRACK_SIZE (FRAMES * SAMPLE_SIZE)

static const char *swapfile;

/* Bytes that sw_write() can still write. */
static size_t space;

ssize_t __real_sw_write(swfd_t fd, const void *buf, size_t count);
ssize_t __wrap_sw_write(swfd_t fd, const void *buf, size_t count);

ssize_t __wrap_sw_write(swfd_t fd, const void *buf, size_t count)
{
	count = MIN(count, space);
	if (count == 0) {
		errno = ENOSPC;
		return -1;
	}
	space -= count;
	return __real_sw_write(fd, buf, count);
}

/* Write a 16 bit mono WAV file. */
static void write_wav(const char *filename)
{
	/* The sizes are 40036 and 40000 bytes, the rate is 8000 Hz. */
	static const unsigned char header[44] =
		"RIFF\x64\x9c\0\0WAVEfmt \x10\0\0\0\1\0\1\0"
		"\x40\x1f\0\0\x80\x3e\0\0\2\0\x10\0data\x40\x9c\0";
	static const short samples[FRAMES] = { 16384 };
	FILE *file = fopen(filename, "w");

	if (!file || fwrite(header, sizeof(header), 1, file) != 1
	    || fwrite(samples, sizeof(samples), 1, file) != 1
	    || fclose(file) != 0) {
		perror(filename);
		exit(1);
	}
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

/* The import must fail with the right message and leave no file. */
static void check_import(const char *name, int rate, import_level_t level,
			 size_t limit)
{
	const char *message = NULL;
	int files = count_files(), passed;
	gpsm_grp_t *grp;

	space = limit;
	grp = import_file("in.wav", rate, level, NULL, NULL, &message);
	passed = !grp && message && strstr(message, "disk may be full")
		&& count_files() == files;
	printf("%s %s.\n", name, passed ? "passed" : "failed");
	if (!passed) {
		fprintf(stderr, "message: %s\n", message ? message : "none");
	}
}

static void run_tests(void)
{
	if (gpsm_init(swapfile, 5) == -1) {
		exit(1);
	}
	write_wav("in.wav");
	check_import("Import to a full disk", 0, IMPORT_KEEP_LEVEL,
		     TRACK_SIZE / 2);
	check_import("Normalize to a full disk", 0, IMPORT_NORMALIZE,
		     TRACK_SIZE + TRACK_SIZE / 2);
	/* Enough for the import, but not for the copy with twice the rate. */
	if (plugin_get("Resample")) {
		check_import("Resample to a full disk", 2 * RATE,
			     IMPORT_KEEP_LEVEL, 2 * TRACK_SIZE);
	}
	exit(0);
}

int main(int argc, char **argv)
{
	if (argc != 3 || swapfile_creat(argv[2], 1024) == -1) {
		return 1;
	}
	swapfile = argv[2];
	glame_init(run_tests, 0, NULL);
	return 1;
}
