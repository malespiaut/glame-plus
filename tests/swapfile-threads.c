/* One thread reads the swapfile while another one changes it, as the peak cache
 * of the wave editor does.
 *
 * usage: swapfile-threads -c SWAPFILE, see run-test.sh */

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "swapfile.h"

/* More than the swapfile keeps in memory with the smallest cache. */
#define N_FILES 400
#define FILE_LONGS 512
#define FILE_BYTES ((ssize_t)(FILE_LONGS * sizeof(long)))
#define ROUNDS 60

#define EDITED_FILE (3 * N_FILES)
#define PART_BYTES 65536

#define SPLIT_FILE (3 * N_FILES + 1)
#define SPLIT_BYTES (1 << 20)
#define SPLITS 500
#define EDIT_BYTES 400
#define READ_BYTES 4096
#define SAMPLES_BYTE 1
/* They wait for each other, which leaves time for an edit in between. */
#define N_READERS 3

/* Not in a header, but not static either. */
void swcluster_set_cache(int maxlru, int maxfds, int maxmaps, size_t maxvm);

static int done;	/* atomic */
static int reads;	/* atomic, by read_behind() */

static void check(const char *name, int passed)
{
	printf("%s %s.\n", name, passed ? "passed" : "failed");
}

static int write_file(long name, long value)
{
	long buf[FILE_LONGS];
	swfd_t fd = sw_open(name, O_RDWR | O_CREAT);
	ssize_t res;
	int i;

	for (i = 0; i < FILE_LONGS; i++) {
		buf[i] = value;
	}
	res = sw_write(fd, buf, FILE_BYTES);
	sw_close(fd);

	return res == FILE_BYTES;
}

static int file_has(long name, long value)
{
	long buf[FILE_LONGS];
	swfd_t fd = sw_open(name, O_RDONLY);
	ssize_t res = sw_read(fd, buf, FILE_BYTES);
	int i;

	sw_close(fd);
	if (res != FILE_BYTES) {
		return 0;
	}
	for (i = 0; i < FILE_LONGS; i++) {
		if (buf[i] != value) {
			return 0;
		}
	}

	return 1;
}

/* Reads files that nobody changes. Returns NULL if one is wrong. */
static void *read_files(void *data)
{
	void *ok = data;
	long i;

	while (!__atomic_load_n(&done, __ATOMIC_ACQUIRE)) {
		for (i = 0; i < N_FILES; i++) {
			if (!file_has(N_FILES + i, i)) {
				ok = NULL;
			}
		}
	}

	return ok;
}

/* Writes other files, and makes copies that share their clusters. */
static int write_files(void)
{
	int ok = 1;
	long i, round;
	swfd_t from, to;

	for (round = 0; round < ROUNDS; round++) {
		for (i = 0; i < N_FILES; i++) {
			from = sw_open(i, O_RDONLY);
			to = sw_open(2 * N_FILES + i, O_RDWR | O_CREAT);
			sw_ftruncate(to, 0);
			sw_sendfile(to, from, FILE_BYTES, SWSENDFILE_INSERT);
			sw_close(from);
			sw_close(to);

			ok &= write_file(i, round);
			ok &= file_has(i, round);
			ok &= file_has(2 * N_FILES + i, round - 1);
		}
	}

	return ok;
}

static void test_other_files(void)
{
	pthread_t thread;
	void *read_ok;
	int ok = 1;
	long i;

	for (i = 0; i < N_FILES; i++) {
		ok &= write_file(i, -1);
		ok &= write_file(N_FILES + i, i);
	}

	pthread_create(&thread, NULL, read_files, &done);
	ok &= write_files();
	__atomic_store_n(&done, 1, __ATOMIC_RELEASE);
	pthread_join(thread, &read_ok);

	check("Writing while a thread reads other files", ok);
	check("Reading while a thread writes other files", read_ok != NULL);
}

/* Reads a file that changes. It may get old or new samples, but no error. */
static void *read_edited(void *data)
{
	static char buf[4 * PART_BYTES];
	swfd_t fd = *(swfd_t *)data;
	void *ok = data;

	while (!__atomic_load_n(&done, __ATOMIC_ACQUIRE)) {
		sw_lseek(fd, 0, SEEK_SET);
		if (sw_read(fd, buf, sizeof(buf)) < PART_BYTES) {
			ok = NULL;
		}
	}

	return ok;
}

static void test_same_file(void)
{
	static char buf[4 * PART_BYTES];
	pthread_t thread;
	swfd_t fd, reader;
	void *read_ok;
	int i, ok = 1;

	fd = sw_open(EDITED_FILE, O_RDWR | O_CREAT);
	reader = sw_open(EDITED_FILE, O_RDONLY);
	ok &= sw_write(fd, buf, sizeof(buf)) == sizeof(buf);

	done = 0;
	pthread_create(&thread, NULL, read_edited, &reader);
	for (i = 0; i < 1000; i++) {
		sw_lseek(fd, PART_BYTES + 4 * i, SEEK_SET);
		ok &= sw_sendfile(SW_NOFILE, fd, PART_BYTES,
				  SWSENDFILE_CUT) == 0;
		sw_lseek(fd, 0, SEEK_END);
		ok &= sw_write(fd, buf, PART_BYTES) == PART_BYTES;
	}
	__atomic_store_n(&done, 1, __ATOMIC_RELEASE);
	pthread_join(thread, &read_ok);
	sw_close(fd);
	sw_close(reader);

	check("Changing a file while a thread reads it", ok);
	check("Reading a file while a thread changes it", read_ok != NULL);
}

/* Reads one place of a file that has the same byte everywhere, so what it gets
 * must be complete and right, whatever moves. */
static void *read_behind(void *data)
{
	char buf[READ_BYTES], expected[READ_BYTES];
	swfd_t fd = *(swfd_t *)data;
	void *ok = data;

	memset(expected, SAMPLES_BYTE, READ_BYTES);
	while (!__atomic_load_n(&done, __ATOMIC_ACQUIRE)) {
		memset(buf, 0, READ_BYTES);
		sw_lseek(fd, SPLIT_BYTES - READ_BYTES, SEEK_SET);
		if (sw_read(fd, buf, READ_BYTES) != READ_BYTES
		    || memcmp(buf, expected, READ_BYTES) != 0) {
			ok = NULL;
		}
		__atomic_add_fetch(&reads, 1, __ATOMIC_RELEASE);
	}

	return ok;
}

/* Each edit splits the cluster that the threads read, in front of its place. */
static void test_split(int mode, const char *name)
{
	static char buf[SPLIT_BYTES];
	pthread_t threads[N_READERS];
	swfd_t fd, from, readers[N_READERS];
	void *read_ok;
	int i, seen, ok = 1;

	memset(buf, SAMPLES_BYTE, SPLIT_BYTES);
	fd = sw_open(SPLIT_FILE, O_RDWR | O_CREAT | O_TRUNC);
	from = sw_open(SPLIT_FILE + 1, O_RDWR | O_CREAT | O_TRUNC);
	ok &= sw_write(fd, buf, SPLIT_BYTES) == SPLIT_BYTES;
	ok &= sw_write(from, buf, EDIT_BYTES) == EDIT_BYTES;

	done = 0;
	for (i = 0; i < N_READERS; i++) {
		readers[i] = sw_open(SPLIT_FILE, O_RDONLY);
		pthread_create(&threads[i], NULL, read_behind, &readers[i]);
	}
	for (i = 0; i < SPLITS; i++) {
		/* Else the edits keep the locks, and the threads wait. */
		seen = __atomic_load_n(&reads, __ATOMIC_ACQUIRE);
		while (__atomic_load_n(&reads, __ATOMIC_ACQUIRE) == seen) {
			sched_yield();
		}
		sw_lseek(fd, (2 * i + 1) * EDIT_BYTES, SEEK_SET);
		sw_lseek(from, 0, SEEK_SET);
		ok &= sw_sendfile(fd, from, EDIT_BYTES, mode) == 0;
	}
	__atomic_store_n(&done, 1, __ATOMIC_RELEASE);
	for (i = 0; i < N_READERS; i++) {
		pthread_join(threads[i], &read_ok);
		ok &= read_ok != NULL;
		sw_close(readers[i]);
	}
	sw_close(fd);
	sw_close(from);

	check(name, ok);
}

/* Reads the end of a file that gets shorter and longer. The end may be
 * missing, but that is no error. */
static void *read_end(void *data)
{
	char buf[READ_BYTES];
	swfd_t fd = *(swfd_t *)data;
	void *ok = data;

	while (!__atomic_load_n(&done, __ATOMIC_ACQUIRE)) {
		sw_lseek(fd, READ_BYTES, SEEK_SET);
		if (sw_read(fd, buf, READ_BYTES) == -1) {
			ok = NULL;
		}
	}

	return ok;
}

/* Asks for the same place. Size and cluster must be from the same moment. */
static void *stat_end(void *data)
{
	struct sw_stat st;
	swfd_t fd = *(swfd_t *)data;
	void *ok = data;

	sw_lseek(fd, READ_BYTES, SEEK_SET);
	while (!__atomic_load_n(&done, __ATOMIC_ACQUIRE)) {
		if (sw_fstat(fd, &st) == -1) {
			ok = NULL;
		} else if (st.size == 2 * READ_BYTES) {
			if (st.cluster_start > READ_BYTES
			    || st.cluster_end < READ_BYTES
			    || st.cluster_end >= st.size) {
				ok = NULL;
			}
		} else if (st.size > READ_BYTES || st.cluster_size != 0) {
			ok = NULL;
		}
	}

	return ok;
}

static void test_shorter(void *(*reads_end)(void *), const char *name)
{
	static char buf[2 * READ_BYTES];
	pthread_t thread;
	swfd_t fd, reader;
	void *read_ok;
	int i, ok = 1;

	fd = sw_open(SPLIT_FILE, O_RDWR | O_CREAT | O_TRUNC);
	reader = sw_open(SPLIT_FILE, O_RDONLY);
	/* A cluster that never had data is saved with the locks in another
	 * order. ThreadSanitizer reports that, but nobody else uses it then. */
	ok &= sw_write(fd, buf, sizeof(buf)) == sizeof(buf);

	done = 0;
	pthread_create(&thread, NULL, reads_end, &reader);
	for (i = 0; i < 20000; i++) {
		ok &= sw_ftruncate(fd, 2 * READ_BYTES) == 0;
		ok &= sw_ftruncate(fd, READ_BYTES) == 0;
	}
	__atomic_store_n(&done, 1, __ATOMIC_RELEASE);
	pthread_join(thread, &read_ok);
	sw_close(fd);
	sw_close(reader);

	check(name, ok && read_ok != NULL);
}

int main(int argc, char **argv)
{
	swcluster_set_cache(0, 0, 0, 0);
	if (swapfile_creat(argv[2], 0) == -1
	    || swapfile_open(argv[2], 0) == -1) {
		perror(argv[2]);
		return 1;
	}
	test_other_files();
	test_same_file();
	test_split(0, "Reading behind samples that are replaced");
	test_split(SWSENDFILE_INSERT, "Reading behind an insertion");
	test_shorter(read_end, "Reading the end while a file gets shorter");
	test_shorter(stat_end, "sw_fstat() while a file gets shorter");
	swapfile_close();
	/* This looks for damage. */
	check("Opening the swapfile again", swapfile_open(argv[2], 0) == 0);
	swapfile_close();

	return 0;
}
