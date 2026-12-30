/* Edits tracks when the disk is full.
 *
 * usage: disk-full-edit -c SWAPFILE, see run-test.sh */

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <errno.h>
#include <ftw.h>
#include <signal.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "clipboard.h"
#include "glmid.h"
#include "gpsm.h"
#include "gpsmop.h"
#include "swapfile.h"
#include "util.h"

#define TRACKS 2
#define CLUSTERS 3
#define CLUSTER_FRAMES 1000
#define FRAMES (CLUSTERS * CLUSTER_FRAMES)
#define OFFSET 500	/* of the second track in the group */
#define MAX_FRAMES 20000
#define UNLIMITED 1000000000

static const char *swapfile;


/* The disk. It has room for a number of writes and new files. When it is full,
 * can_overwrite allows writes to the blocks that a file already has. The
 * engine calls open64() and mmap64(), because Meson defines
 * _FILE_OFFSET_BITS=64.
 */

#define BLOCK 4096

static atomic_int space = UNLIMITED;
static int can_overwrite;

static int is_full(void)
{
	if (atomic_fetch_sub(&space, 1) > 0) {
		return 0;
	}
	space = 0;
	errno = ENOSPC;
	return 1;
}

ssize_t __real_write(int fd, const void *buf, size_t count);
ssize_t __wrap_write(int fd, const void *buf, size_t count);

ssize_t __wrap_write(int fd, const void *buf, size_t count)
{
	struct stat st;
	off_t room;

	/* Networks also write to pipes. */
	if (fstat(fd, &st) == -1 || !S_ISREG(st.st_mode) || !is_full()) {
		return __real_write(fd, buf, count);
	}
	room = (st.st_size + BLOCK - 1) / BLOCK * BLOCK
		- lseek(fd, 0, SEEK_CUR);
	if (!can_overwrite || room <= 0) {
		return -1;
	}
	return __real_write(fd, buf, MIN(count, room));
}

int __real_open64(const char *name, int flags, ...);
int __wrap_open64(const char *name, int flags, ...);

int __wrap_open64(const char *name, int flags, ...)
{
	va_list args;
	int mode = 0;

	if (flags & O_CREAT) {
		va_start(args, flags);
		mode = va_arg(args, int);
		va_end(args);
		if (access(name, F_OK) == -1 && is_full()) {
			return -1;
		}
	}
	return __real_open64(name, flags, mode);
}

void *__real_mmap64(void *start, size_t size, int prot, int flags, int fd,
		    off_t offset);
void *__wrap_mmap64(void *start, size_t size, int prot, int flags, int fd,
		    off_t offset);

/* The kernel sends SIGBUS at the first access to such a mapping. */
void *__wrap_mmap64(void *start, size_t size, int prot, int flags, int fd,
		    off_t offset)
{
	if (fd != -1 && (flags & MAP_SHARED) && (prot & PROT_WRITE)
	    && is_full()) {
		raise(SIGBUS);
	}
	return __real_mmap64(start, size, prot, flags, fd, offset);
}

ssize_t __real_sw_sendfile(swfd_t out, swfd_t in, size_t count, int mode);
ssize_t __wrap_sw_sendfile(swfd_t out, swfd_t in, size_t count, int mode);

static int copies = UNLIMITED;

/* A copy of a whole file shares its clusters and writes nothing at once, so a
 * full disk alone does not make it fail. */
ssize_t __wrap_sw_sendfile(swfd_t out, swfd_t in, size_t count, int mode)
{
	if (copies == 0) {
		errno = ENOSPC;
		return -1;
	}
	copies--;
	return __real_sw_sendfile(out, in, count, mode);
}


static void check(const char *name, int success)
{
	printf("%s %s.\n", name, success ? "passed" : "failed");
	fflush(stdout);
}

static float sample(int track, long pos)
{
	return 0.1 * (track + 1) + 0.0001 * pos;
}

static long read_file(long name, float *samples)
{
	swfd_t fd = sw_open(name, O_RDONLY);
	ssize_t size = sw_read(fd, samples, MAX_FRAMES * SAMPLE_SIZE);

	sw_close(fd);
	return size == -1 ? -1 : (long)(size / SAMPLE_SIZE);
}

/* Inserts the samples as one cluster at the file pointer. */
static void insert_cluster(swfd_t fd, const float *samples, long frames)
{
	long name = 4711;
	swfd_t tmp = sw_open(name, O_RDWR | O_CREAT | O_EXCL);

	sw_write(tmp, samples, frames * SAMPLE_SIZE);
	sw_lseek(tmp, 0, SEEK_SET);
	sw_sendfile(fd, tmp, frames * SAMPLE_SIZE, SWSENDFILE_INSERT);
	sw_close(tmp);
	sw_unlink(name);
}

static gpsm_grp_t *new_tracks(void)
{
	gpsm_grp_t *grp = gpsm_newgrp("tracks");
	float samples[FRAMES];
	int track, i;

	for (track = 0; track < TRACKS; track++) {
		gpsm_swfile_t *swfile = gpsm_newswfile("track");
		swfd_t fd = sw_open(gpsm_swfile_filename(swfile), O_RDWR);

		for (i = 0; i < FRAMES; i++) {
			samples[i] = sample(track, i);
		}
		for (i = 0; i < CLUSTERS; i++) {
			insert_cluster(fd, samples + i * CLUSTER_FRAMES,
				       CLUSTER_FRAMES);
		}
		sw_close(fd);
		gpsm_invalidate_swapfile(gpsm_swfile_filename(swfile));
		gpsm_item_place(grp, (gpsm_item_t *)swfile,
				track * OFFSET, track);
	}
	gpsm_item_place(gpsm_root(), (gpsm_item_t *)grp, 0,
			gpsm_item_vsize(gpsm_root()));
	return grp;
}

static int is_unchanged(gpsm_grp_t *grp)
{
	static float samples[MAX_FRAMES];
	gpsm_item_t *item;
	int track = 0;
	long i;

	gpsm_grp_foreach_item(grp, item) {
		if (gpsm_item_hsize(item) != FRAMES
		    || read_file(gpsm_swfile_filename(item), samples)
		       != FRAMES) {
			return 0;
		}
		for (i = 0; i < FRAMES; i++) {
			if (samples[i] != sample(track, i)) {
				return 0;
			}
		}
		track++;
	}
	return track == TRACKS;
}


/* The operations. They change the middle of all clusters.
 */

#define START 700
#define LENGTH 2000

static int op_normalize(gpsm_item_t *item)
{
	return gpsmop_normalize(item, START, LENGTH, 1.0, 0, NULL, NULL);
}

static int op_mix(gpsm_item_t *item)
{
	gpsm_grp_t *grp = gpsmop_mix(item, START, LENGTH, GPSMOP_STEREO,
				     NULL, 0, NULL, NULL);

	return grp ? 0 : -1;
}

static int op_fade(gpsm_item_t *item)
{
	int (*fade)(gpsm_item_t *, long, long) =
		plugin_query(plugin_get("fadein"), PLUGIN_GPSMOP);

	return fade(item, START, LENGTH);
}

static int op_delete(gpsm_item_t *item)
{
	return clipboard_delete(item, START, LENGTH);
}

static int op_crop(gpsm_item_t *item)
{
	return clipboard_crop(item, START, LENGTH);
}

static int op_cut(gpsm_item_t *item)
{
	return clipboard_cut(item, START, LENGTH);
}

static int op_paste(gpsm_item_t *item)
{
	return clipboard_paste(item, START);
}

/* This is before the start of the second track. */
static int op_paste_before(gpsm_item_t *item)
{
	return clipboard_paste(item, OFFSET / 2);
}

static int op_replace(gpsm_item_t *item)
{
	return clipboard_replace(item, START);
}

static int op_clipboard_mix(gpsm_item_t *item)
{
	clipboard_mix_t *mix = clipboard_mix_new(item, START);
	int res;

	if (!mix) {
		return -1;
	}
	res = clipboard_mix_run(mix, NULL, NULL);
	if (res == 0) {
		res = clipboard_mix_commit(mix);
	}
	clipboard_mix_free(mix);

	return res;
}

/* Runs the operation with room for more and more writes until it works. */
static int fails_cleanly(int (*op)(gpsm_item_t *), int undo_step)
{
	int writes, res = -1;

	for (writes = 0; res == -1 && writes < 1000; writes++) {
		gpsm_grp_t *grp = new_tracks();
		gpsm_item_t *item = (gpsm_item_t *)grp;
		int unchanged = 1;

		if (undo_step) {
			gpsm_op_prepare(item);
		}
		space = writes;
		res = op(item);
		if (res == -1) {
			unchanged = is_unchanged(grp);
		}
		space = UNLIMITED;
		if (res == -1) {
			unchanged = unchanged && is_unchanged(grp)
				&& gpsm_op_can_undo(item) == undo_step;
		} else if (op != op_mix && is_unchanged(grp)) {
			fprintf(stderr, "works, but changes nothing\n");
			res = -1;
			writes = 1000;
		} else if (undo_step || gpsm_op_can_undo(item)) {
			unchanged = gpsm_op_undo(item) == 0;
			/* Some operations add a step of their own. */
			if (undo_step && gpsm_op_can_undo(item)) {
				unchanged = gpsm_op_undo(item) == 0;
			}
			unchanged = unchanged && is_unchanged(grp);
		}
		gpsm_item_destroy(item);
		if (!unchanged) {
			fprintf(stderr, "changed after %i writes\n", writes);
			return 0;
		}
	}
	fprintf(stderr, "works with %i writes\n", writes - 1);
	return res == 0;
}

static void check_operations(void)
{
	static const struct {
		const char *name;
		int (*op)(gpsm_item_t *);
	} ops[] = {
		{ "Normalize", op_normalize },
		{ "Mix to new tracks", op_mix },
		{ "Fade", op_fade },
		{ "Delete", op_delete },
		{ "Crop", op_crop },
		{ "Cut", op_cut },
		{ "Paste", op_paste },
		{ "Paste before the start", op_paste_before },
		{ "Replace", op_replace },
		{ "Mix", op_clipboard_mix },
	};
	gpsm_grp_t *source = new_tracks();
	char name[64];
	int i, undo_step;

	for (i = 0; i < sizeof(ops)/sizeof(ops[0]); i++) {
		for (undo_step = 0; undo_step < 2; undo_step++) {
			clipboard_copy((gpsm_item_t *)source, 300, 1500);
			snprintf(name, sizeof(name), "%s with%s undo step",
				 ops[i].name, undo_step ? "" : "out");
			check(name, fails_cleanly(ops[i].op, undo_step));
		}
	}
	gpsm_item_destroy((gpsm_item_t *)source);
}


/* Copies of groups. They return the number of tracks, or 0 on error.
 */

static int count_tracks(gpsm_grp_t *copy)
{
	gpsm_grp_t *links;
	int count;

	if (!copy) {
		return 0;
	}
	links = gpsm_collect_swfiles((gpsm_item_t *)copy);
	/* An empty copy is not an error. */
	count = links ? gpsm_grp_nritems(links) : -1;
	gpsm_item_destroy((gpsm_item_t *)links);
	gpsm_item_destroy((gpsm_item_t *)copy);
	return count;
}

static int copy_group(gpsm_grp_t *grp)
{
	return count_tracks(gpsm_grp_cow(grp));
}

static int copy_clipboard(gpsm_grp_t *grp)
{
	return count_tracks(clipboard_get());
}

static int copy_for_mix(gpsm_grp_t *grp)
{
	clipboard_mix_t *mix = clipboard_mix_new((gpsm_item_t *)grp, START);

	if (!mix) {
		return 0;
	}
	clipboard_mix_free(mix);
	return TRACKS;
}

/* The sync writes files that are only in memory. */
static int count_files(void)
{
	SWDIR *dir;
	int count = 0;

	swapfile_sync();
	dir = sw_opendir();
	while (sw_readdir(dir) != -1) {
		count++;
	}
	sw_closedir(dir);
	return count;
}

/* Lets each of the needed copies fail once. */
static int copies_all_or_none(int (*copy)(gpsm_grp_t *), gpsm_grp_t *grp,
			      int needed)
{
	int files = count_files();
	int i, tracks;

	for (i = 0; i < needed; i++) {
		copies = i;
		tracks = copy(grp);
		copies = UNLIMITED;
		if (tracks != 0 || count_files() != files) {
			fprintf(stderr, "not all after %i copies\n", i);
			return 0;
		}
	}
	return copy(grp) == TRACKS && count_files() == files;
}

static void check_copies(void)
{
	gpsm_grp_t *grp = new_tracks();

	clipboard_copy((gpsm_item_t *)grp, START, LENGTH);
	check("Copy of the clipboard",
	      copies_all_or_none(copy_clipboard, grp, TRACKS));
	check("Copies for a mix",
	      copies_all_or_none(copy_for_mix, grp, 2 * TRACKS));
	/* The first track stays, the second goes into a group in the group. */
	gpsm_item_group(gpsm_grp_next(grp, gpsm_grp_first(grp)));
	check("Copy of a group", copies_all_or_none(copy_group, grp, TRACKS));
	gpsm_item_destroy((gpsm_item_t *)grp);
}


/* Random edits of swapfile files, compared to arrays.
 */

#define FILES 4

static float model[FILES][MAX_FRAMES];
static long model_size[FILES];

/* Replaces cut samples at pos in file dest by the array samples. */
static void model_replace(int dest, long pos, long cut,
			  const float *samples, long count)
{
	float *file = model[dest];

	memmove(file + pos + count, file + pos + cut,
		(model_size[dest] - pos - cut) * sizeof(float));
	memcpy(file + pos, samples, count * sizeof(float));
	model_size[dest] += count - cut;
}

static int model_matches(void)
{
	static float samples[MAX_FRAMES];
	int i;

	for (i = 0; i < FILES; i++) {
		if (read_file(i + 1, samples) != model_size[i]
		    || memcmp(samples, model[i],
			      model_size[i] * sizeof(float)) != 0) {
			return 0;
		}
	}
	return 1;
}

/* Writes a random part, or grows or shrinks the file. */
static void resize_or_write(swfd_t fd, int file, long pos, long count)
{
	static float samples[MAX_FRAMES];
	static float value;
	long i, size = model_size[file];
	int do_write = rand() % 2;
	ssize_t res;

	for (i = 0; i < count; i++) {
		samples[i] = do_write ? value++ : 0.0;
	}
	if (do_write) {
		sw_lseek(fd, pos * SAMPLE_SIZE, SEEK_SET);
		res = sw_write(fd, samples, count * SAMPLE_SIZE);
		if (res > 0) {
			res /= SAMPLE_SIZE;
			model_replace(file, pos, MIN(res, size - pos),
				      samples, res);
		}
	} else if (size > MAX_FRAMES / 4) {
		if (sw_ftruncate(fd, pos * SAMPLE_SIZE) == 0) {
			model_size[file] = pos;
		}
	} else if (sw_ftruncate(fd, (size + count) * SAMPLE_SIZE) == 0) {
		model_replace(file, size, 0, samples, count);
	}
}

static void random_edit(void)
{
	static float samples[MAX_FRAMES];
	int in = rand() % FILES, out = rand() % FILES;
	int mode = rand() % 4;
	long spos = rand() % (model_size[in] + 1);
	long dpos = rand() % (model_size[out] + 1);
	long count = MIN(rand() % 1000 + 1, model_size[in] - spos);
	swfd_t ifd = sw_open(in + 1, O_RDWR);
	swfd_t ofd = sw_open(out + 1, O_RDWR);

	if (in == out || count == 0) {
		resize_or_write(ofd, out, dpos, rand() % 1000 + 1);
	} else if (model_size[out] + count < MAX_FRAMES / 2) {
		sw_lseek(ifd, spos * SAMPLE_SIZE, SEEK_SET);
		sw_lseek(ofd, dpos * SAMPLE_SIZE, SEEK_SET);
		memcpy(samples, model[in] + spos, count * sizeof(float));
		if (sw_sendfile(ofd, ifd, count * SAMPLE_SIZE, mode) == 0) {
			model_replace(out, dpos, mode & SWSENDFILE_INSERT
				      ? 0 : MIN(count, model_size[out] - dpos),
				      samples, count);
			if (mode & SWSENDFILE_CUT) {
				model_replace(in, spos, count, NULL, 0);
			}
		}
	} else {
		sw_lseek(ofd, dpos * SAMPLE_SIZE, SEEK_SET);
		count = model_size[out] - dpos;
		if (count > 0
		    && sw_sendfile(SW_NOFILE, ofd, count * SAMPLE_SIZE,
				   SWSENDFILE_CUT) == 0) {
			model_replace(out, dpos, count, NULL, 0);
		}
	}
	sw_close(ifd);
	sw_close(ofd);
}

static int random_edits_match(int max_space)
{
	int i;

	for (i = 0; i < 3000; i++) {
		if (max_space) {
			space = rand() % max_space;
		}
		random_edit();
		space = UNLIMITED;
		if (!model_matches()) {
			fprintf(stderr, "wrong after edit %i\n", i);
			return 0;
		}
	}
	return 1;
}

static void check_random_edits(void)
{
	int i;

	for (i = 0; i < FILES; i++) {
		sw_close(sw_open(i + 1, O_RDWR | O_CREAT | O_EXCL));
	}
	srand(1);
	check("Random edits", random_edits_match(0));
	check("Random edits with a full disk", random_edits_match(8));
}


static int repair_swapfile(void)
{
	return swapfile_open(swapfile, 0) == -1 && errno == EUCLEAN
		&& swapfile_fsck(swapfile, 0) != -1
		&& swapfile_open(swapfile, 0) == 0;
}

/* Closes GLAME while the disk is full. The next start has to repair the
 * swapfile, but then finds all samples. */
static void check_close(void)
{
	gpsm_grp_t *grp;
	long name;

	gpsm_close();
	check("Opening the swapfile again",
	      swapfile_open(swapfile, 0) == 0 && model_matches());
	swapfile_close();

	gpsm_init(swapfile, 5);
	grp = new_tracks();
	name = gpsm_swfile_filename(gpsm_grp_first(grp));
	gpsm_sync();
	space = 0;
	gpsm_op_prepare((gpsm_item_t *)grp);
	check("Normalize before closing with a full disk",
	      op_normalize((gpsm_item_t *)grp) == -1);
	gpsm_close();
	space = UNLIMITED;
	check("Repair after closing with a full disk",
	      repair_swapfile());
	check("The samples after closing with a full disk",
	      read_file(name, model[0]) == FRAMES
	      && model[0][FRAMES - 1] == sample(0, FRAMES - 1)
	      && model_size[1] == read_file(2, model[0])
	      && memcmp(model[0], model[1], model_size[1]) == 0);
	swapfile_close();
}


/* A file whose tree on the disk is full and fills half a block.
 */

#define TREE_CLUSTERS 64
#define TREE_FRAMES 100	/* per cluster */

static swfd_t new_full_tree(long name)
{
	swfd_t fd = sw_open(name, O_RDWR | O_CREAT | O_EXCL);
	int i;

	for (i = 0; i < TREE_CLUSTERS * TREE_FRAMES; i++) {
		model[0][i] = sample(0, i);
	}
	model_size[0] = TREE_CLUSTERS * TREE_FRAMES;
	for (i = 0; i < TREE_CLUSTERS; i++) {
		insert_cluster(fd, model[0] + i * TREE_FRAMES, TREE_FRAMES);
	}
	return fd;
}

/* Appends so many clusters that the tree needs a second block. One edit, so
 * that nothing writes the tree in between. */
static void grow_tree(swfd_t fd)
{
	long name = 4715;
	swfd_t source = sw_open(name, O_RDWR | O_CREAT);
	int i;

	for (i = 0; i <= TREE_CLUSTERS; i++) {
		insert_cluster(source, model[0], TREE_FRAMES);
	}
	sw_lseek(source, 0, SEEK_SET);
	sw_lseek(fd, 0, SEEK_END);
	sw_sendfile(fd, source, i * TREE_FRAMES * SAMPLE_SIZE,
		    SWSENDFILE_INSERT);
	sw_close(source);
}

/* Takes back an edit that made the tree grow to two blocks, and then closes
 * the swapfile while the disk has no block for the second one. */
static void check_tree_growth(void)
{
	static float samples[MAX_FRAMES];
	long name = 4712;
	swfd_t fd;

	swapfile_open(swapfile, 0);
	fd = new_full_tree(name);
	swapfile_sync();
	grow_tree(fd);
	sw_ftruncate(fd, model_size[0] * SAMPLE_SIZE);
	space = 0;
	can_overwrite = 1;
	swapfile_close();
	can_overwrite = 0;
	space = UNLIMITED;
	check("Repair after a tree that did not fit",
	      repair_swapfile());
	check("The samples after a tree that did not fit",
	      read_file(name, samples) == model_size[0]
	      && memcmp(samples, model[0],
			model_size[0] * sizeof(float)) == 0);
	swapfile_close();
}

/* Cuts half of a cluster in a tree that grows and does not fit. A copy shares
 * the cluster. Deleting the copy frees a block, and must not cost the other
 * half of the cluster. */
static void check_delete_copy(void)
{
	static float samples[MAX_FRAMES];
	long name = 4716, copy_name = 4717;
	long cut = TREE_FRAMES / 2;
	swfd_t fd, copy;

	swapfile_open(swapfile, 0);
	fd = new_full_tree(name);
	swapfile_sync();
	copy = sw_open(copy_name, O_RDWR | O_CREAT | O_EXCL);
	sw_lseek(fd, 0, SEEK_SET);
	sw_sendfile(copy, fd, model_size[0] * SAMPLE_SIZE, SWSENDFILE_INSERT);
	sw_close(copy);
	grow_tree(fd);
	sw_lseek(fd, 0, SEEK_SET);
	sw_sendfile(SW_NOFILE, fd, cut * SAMPLE_SIZE, SWSENDFILE_CUT);
	space = 0;
	can_overwrite = 1;
	sw_close(fd);
	space = 1;
	sw_unlink(copy_name);
	space = 0;
	swapfile_close();
	can_overwrite = 0;
	space = UNLIMITED;
	check("Repair after deleting a copy", repair_swapfile());
	check("The samples after deleting a copy",
	      read_file(name, samples)
	      == model_size[0] - cut + (TREE_CLUSTERS + 1) * TREE_FRAMES
	      && memcmp(samples, model[0] + cut,
			(model_size[0] - cut) * sizeof(float)) == 0);
	swapfile_close();
}


/* Syncs a new file, which is still open, while the disk is full. This must
 * return, and a later sync must write the file. */
static void check_sync(void)
{
	static float samples[MAX_FRAMES];
	char filename[256];
	long name = 4718;
	swfd_t fd;

	snprintf(filename, sizeof(filename), "%s/%lX", swapfile, name);
	swapfile_open(swapfile, 0);
	fd = sw_open(name, O_RDWR | O_CREAT | O_EXCL);
	sw_write(fd, model[0], CLUSTER_FRAMES * SAMPLE_SIZE);
	space = 0;
	swapfile_sync();
	check("Sync with a full disk", access(filename, F_OK) == -1);
	space = UNLIMITED;
	swapfile_sync();
	check("Sync after a full disk", access(filename, F_OK) == 0);
	sw_close(fd);
	swapfile_close();
	check("The samples after a sync with a full disk",
	      swapfile_open(swapfile, 0) == 0
	      && read_file(name, samples) == CLUSTER_FRAMES
	      && memcmp(samples, model[0],
			CLUSTER_FRAMES * SAMPLE_SIZE) == 0);
	swapfile_close();
}


static long disk_usage;

static int add_size(const char *name, const struct stat *st, int type)
{
	if (type == FTW_F && strstr(name, "/clusters.data/")) {
		disk_usage += st->st_size;
	}
	return 0;
}

static long data_on_disk(void)
{
	disk_usage = 0;
	ftw(swapfile, add_size, 16);
	return disk_usage;
}

/* Cuts one and a half of two clusters while a copy shares them, like an edit
 * with an undo step, and then drops the copy. */
static void check_cut_frees_space(void)
{
	float samples[CLUSTER_FRAMES] = { 0.5 };
	long size = 2 * CLUSTER_FRAMES * SAMPLE_SIZE;
	long before;
	swfd_t fd, copy;

	swapfile_open(swapfile, 0);
	before = data_on_disk();
	fd = sw_open(4713, O_RDWR | O_CREAT | O_EXCL);
	copy = sw_open(4714, O_RDWR | O_CREAT | O_EXCL);
	insert_cluster(fd, samples, CLUSTER_FRAMES);
	insert_cluster(fd, samples, CLUSTER_FRAMES);
	sw_lseek(fd, 0, SEEK_SET);
	sw_sendfile(copy, fd, size, SWSENDFILE_INSERT);
	sw_lseek(fd, 0, SEEK_SET);
	sw_sendfile(SW_NOFILE, fd, size / 4 * 3, SWSENDFILE_CUT);
	sw_close(copy);
	sw_unlink(4714);
	check("Freeing the space of cut samples",
	      data_on_disk() - before == size / 4);
	swapfile_close();
}

static void run_tests(void)
{
	if (gpsm_init(swapfile, 5) == -1) {
		exit(1);
	}
	check_operations();
	check_copies();
	check_random_edits();
	check_close();
	check_tree_growth();
	check_delete_copy();
	check_sync();
	check_cut_frees_space();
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
