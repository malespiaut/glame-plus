/* Creating, opening, closing and repairing swapfiles.
 *
 * usage: open_swapfile -c SWAPFILE, see run-test.sh */

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include "swapfile.h"
#include "glmid.h"
#include "gpsm.h"

static const char *swapfile;
static long track_name;

static void check(const char *name, int success)
{
	printf("%s %s.\n", name, success ? "passed" : "failed");
}

/* Runs a shell command on the swapfile, which it finds in $S. */
static int shell(const char *command)
{
	setenv("S", swapfile, 1);

	return system(command);
}

/* Leaves a closed swapfile with one track in one group. */
static void creat_project(void)
{
	static SAMPLE samples[1000];
	gpsm_grp_t *group;
	gpsm_swfile_t *track;
	swfd_t fd;

	shell("rm -rf $S");
	swapfile_creat(swapfile, 0);
	gpsm_init(swapfile, 5);
	group = gpsm_newgrp("project");
	track = gpsm_newswfile("track");
	track_name = gpsm_swfile_filename(track);
	fd = sw_open(track_name, O_RDWR);
	sw_write(fd, samples, sizeof(samples));
	sw_close(fd);
	gpsm_item_place(group, (gpsm_item_t *)track, 0, 0);
	gpsm_item_place(gpsm_root(), (gpsm_item_t *)group, 0, 0);
	gpsm_close();
}

/* Is the track of creat_project() in the group with this label? */
static int has_track(const char *label)
{
	gpsm_grp_t *group;

	if (!gpsm_root()
	    || !(group = gpsm_find_grp_label(gpsm_root(), NULL, label)))
		return 0;

	return gpsm_grp_nritems(group) == 1;
}

static void test_restart(void)
{
	creat_project();
	gpsm_init(swapfile, 5);
	check("Tree after a restart", has_track("project"));
	gpsm_close();
}

/* Leaves a track in the closed swapfile that is not in the tree. */
static void leave_track(long name, int frames)
{
	SAMPLE samples[frames];
	swfd_t fd;

	memset(samples, 0, sizeof(samples));
	swapfile_open(swapfile, 0);
	fd = sw_open(name, O_RDWR|O_CREAT|O_EXCL);
	sw_write(fd, samples, sizeof(samples));
	sw_close(fd);
	swapfile_close();
}

/* Moves the group with this label in the closed swapfile. */
static void place_group(const char *label, long vpos)
{
	gpsm_grp_t *group;

	gpsm_init(swapfile, 5);
	group = gpsm_find_grp_label(gpsm_root(), NULL, label);
	gpsm_item_place(gpsm_root(), (gpsm_item_t *)group, 0, vpos);
	gpsm_close();
}

/* Opens the swapfile twice. Both times, the group must have this number of
 * tracks, and new items must have a place in the root. */
static void check_recovered(const char *name, int nr_tracks)
{
	gpsm_grp_t *group;
	int i, success = 1;

	for (i = 0; i < 2; i++) {
		gpsm_init(swapfile, 5);
		group = gpsm_find_grp_label(gpsm_root(), NULL,
					    GPSM_GRP_UNRECOGNIZED_LABEL);
		success = success && group
			&& gpsm_grp_nritems(group) == nr_tracks
			&& gpsm_grp_is_vbox(gpsm_root());
		gpsm_close();
	}
	check(name, success);
}

/* A project can be where the group of the recovered tracks belongs. */
static void test_recovered(void)
{
	gpsm_grp_t *group;
	int irregular;

	creat_project();
	leave_track(1, 10);
	check_recovered("Recovered track", 1);

	creat_project();
	place_group("project", GPSM_GRP_UNRECOGNIZED_VPOS);
	leave_track(1, 10);
	check_recovered("Recovered track, place in use", 1);

	creat_project();
	leave_track(1, 10);
	place_group("project", GPSM_GRP_UNRECOGNIZED_VPOS + 1);
	leave_track(2, 10);
	check_recovered("Second recovered track", 2);
	leave_track(3, 2000);
	check_recovered("Longer recovered track", 3);

	/* The group is neither a vbox nor a hbox, so it takes no more. */
	creat_project();
	leave_track(1, 10);
	gpsm_init(swapfile, 5);
	group = gpsm_find_grp_label(gpsm_root(), NULL,
				    GPSM_GRP_UNRECOGNIZED_LABEL);
	gpsm_item_place(group, (gpsm_item_t *)gpsm_newswfile("a"), 20, 0);
	gpsm_item_place(group, (gpsm_item_t *)gpsm_newswfile("b"), 5, 1);
	irregular = !gpsm_grp_is_vbox(group) && !gpsm_grp_is_hbox(group);
	gpsm_close();
	leave_track(2, 10);
	gpsm_init(swapfile, 5);
	check("Recovered track beside an irregular group", irregular
	      && gpsm_find_swfile_filename(gpsm_root(), NULL, 2));
	gpsm_close();
}

static void lock_by(pid_t pid)
{
	char command[64];

	snprintf(command, sizeof(command), "echo %i > $S/.lock", (int)pid);
	shell(command);
}

/* Leaves the lock of a process that is gone, like after a crash. */
static void lock_by_crashed(void)
{
	pid_t pid = fork();

	if (pid == 0) {
		_exit(0);
	}
	waitpid(pid, NULL, 0);
	lock_by(pid);
}

/* Opening the swapfile must fail with this error and change nothing. */
static void check_refused(const char *name, int error)
{
	int refused;

	shell("rm -rf copy; cp -a $S copy 2> /dev/null");
	errno = 0;
	refused = gpsm_open(swapfile, 5, GPSM_NO_REPAIR) == -1
		&& errno == error && !gpsm_root();
	check(name, refused && (error == ENOENT
				|| shell("diff -r -x .lock copy $S") == 0));
}

static void test_refused(void)
{
	shell("rm -rf $S");
	check_refused("Missing swapfile", ENOENT);

	shell("echo precious > $S");
	check("Creating over a file",
	      swapfile_creat(swapfile, 0) == -1 && errno == EEXIST
	      && shell("test \"$(cat $S)\" = precious") == 0);
	check_refused("File instead of a swapfile", ENOTDIR);

	shell("rm $S; mkdir $S; echo precious > $S/file");
	check_refused("Folder instead of a swapfile", ENOTDIR);
	check("No lock in a folder", shell("test ! -e $S/.lock") == 0);

	creat_project();
	lock_by(getppid());
	check_refused("Swapfile in use", EBUSY);
	check("No repair while in use", gpsm_init(swapfile, 5) == -1
	      && errno == EBUSY);

	creat_project();
	shell("chmod 0 $S");
	errno = 0;
	check("No permission", gpsm_open(swapfile, 5, GPSM_NO_REPAIR) == -1
	      && errno == EACCES);
	shell("chmod 700 $S");
}

/* Refuses the swapfile first, then repairs it. */
static void check_repair(const char *damage, const char *group)
{
	char name[64];

	snprintf(name, sizeof(name), "%s: refused", damage);
	check_refused(name, EUCLEAN);
	snprintf(name, sizeof(name), "%s: repaired", damage);
	check(name, gpsm_init(swapfile, 5) == 0 && has_track(group));
	gpsm_close();
	snprintf(name, sizeof(name), "%s: clean", damage);
	check(name, gpsm_open(swapfile, 5, GPSM_NO_REPAIR) == 0
	      && has_track(group));
	gpsm_close();
}

/* Reads the track to its end, which walks through its whole tree. */
static int can_read_track(void)
{
	static char buffer[1024*1024];
	struct sw_stat st;
	ssize_t size;
	off_t total = 0;
	swfd_t fd;

	if (swapfile_open(swapfile, 0) == -1) {
		return 0;
	}
	fd = sw_open(track_name, O_RDONLY);
	sw_fstat(fd, &st);
	while ((size = sw_read(fd, buffer, sizeof(buffer))) > 0) {
		total += size;
	}
	sw_close(fd);
	swapfile_close();

	return total > 0 && total == st.size;
}

static void test_damaged(void)
{
	char command[128];
	swfd_t fd;

	creat_project();
	lock_by_crashed();
	check_repair("Stale lock", "project");

	creat_project();
	snprintf(command, sizeof(command), "truncate -s 3 $S/%lX", track_name);
	shell(command);
	/* The same process gives a lost track the same random name again, so
	 * the tree finds it. */
	check_repair("Short file", "project");

	/* Overwrites one byte of the tree height, then of the number of
	 * clusters. The file still has the size for the lowest height bits. */
	creat_project();
	snprintf(command, sizeof(command), "printf '\\1' | dd of=$S/%lX "
		 "bs=1 seek=1 conv=notrunc status=none", track_name);
	shell(command);
	check_repair("Too high tree", "project");

	creat_project();
	snprintf(command, sizeof(command), "printf '\\1' | dd of=$S/%lX "
		 "bs=1 seek=5 conv=notrunc status=none", track_name);
	shell(command);
	check_repair("Too many clusters", "project");

	/* Three clusters, one of them not counted. */
	creat_project();
	swapfile_open(swapfile, 0);
	fd = sw_open(track_name, O_RDWR);
	sw_ftruncate(fd, 20*1024*1024);
	sw_close(fd);
	swapfile_close();
	snprintf(command, sizeof(command), "printf '\\2' | dd of=$S/%lX "
		 "bs=1 seek=4 conv=notrunc status=none", track_name);
	shell(command);
	check_repair("Too few clusters", "project");
	check("Too few clusters: readable", can_read_track());
	check("Too few clusters: samples kept",
	      shell("test $(find $S/clusters.data -type f -size +1M | wc -l)"
		    " = 3") == 0);

	creat_project();
	snprintf(command, sizeof(command), "head -c 32 /dev/zero > $S/%lX",
		 track_name);
	shell(command);
	check_repair("Too low tree", "project");

	/* The highest bit of the size of the only cluster. */
	creat_project();
	snprintf(command, sizeof(command), "printf '\\200' | dd of=$S/%lX "
		 "bs=1 seek=35 conv=notrunc status=none", track_name);
	shell(command);
	check_repair("Negative cluster size", "project");

	/* GLAME died between creating a cluster and setting its size. */
	creat_project();
	shell(": > $S/clusters.data/0/77");
	lock_by_crashed();
	check_repair("Empty unused cluster", "project");

	creat_project();
	shell("truncate -s 0 $(find $S/clusters.data -size 4000c)");
	check_repair("Empty track", "project");
	check("Empty clusters deleted",
	      shell("find $S/clusters.data -type f -empty | grep -q .") != 0);

	creat_project();
	shell("for f in $S/clusters.meta/*/*; do : > $f; done");
	check_repair("Lost references", "project");

	creat_project();
	swapfile_open(swapfile, 0);
	fd = sw_open(0, O_RDWR|O_TRUNC);
	sw_write(fd, "<swapfile>", 10);
	sw_close(fd);
	swapfile_close();
	check_repair("Broken tree", GPSM_GRP_UNRECOGNIZED_LABEL);
}

/* Neither opening nor repairing may take this for damage. */
static void check_forbidden(const char *files, const char *command)
{
	char name[64];

	creat_project();
	shell("rm -rf copy; cp -a $S copy");
	shell(command);

	errno = 0;
	snprintf(name, sizeof(name), "%s: refused", files);
	check(name, gpsm_open(swapfile, 5, GPSM_NO_REPAIR) == -1
	      && errno == EACCES && shell("test ! -e $S/.lock") == 0);

	lock_by_crashed();
	errno = 0;
	snprintf(name, sizeof(name), "%s: not repaired", files);
	check(name, gpsm_init(swapfile, 5) == -1 && errno == EACCES
	      && shell("test -e $S/.lock") == 0);

	shell("chmod -R u+rw $S");
	snprintf(name, sizeof(name), "%s: unchanged", files);
	check(name, shell("diff -r -x .lock copy $S") == 0);
}

static void test_forbidden(void)
{
	check_forbidden("Unreadable tree", "chmod 0 $S/0");
	check_forbidden("Read-only files", "chmod a-w $S/[0-9A-F]*");
	check_forbidden("Read-only references",
			"chmod a-w $S/clusters.meta/*/*");
	check_forbidden("Unreadable samples", "chmod 0 $S/clusters.data/*/*");
}

/* More clusters than fit in the cache. */
static void test_many_clusters(void)
{
	SAMPLE sample = 0;
	swfd_t fd;
	int i;

	creat_project();
	swapfile_open(swapfile, 0);
	for (i = 1; i <= 2100; i++) {
		fd = sw_open(i, O_RDWR|O_CREAT);
		sw_write(fd, &sample, sizeof(sample));
		sw_close(fd);
	}
	swapfile_close();
	shell("cp -a $S/clusters.data data");
	shell("find $S/clusters.meta -type f -exec truncate -s 0 {} +");
	lock_by_crashed();
	check("Many lost references", swapfile_fsck(swapfile, 0) != -1
	      && shell("diff -r data $S/clusters.data") == 0);
}

static void test_other_files(void)
{
	creat_project();
	shell("echo precious > $S/data.txt; mkdir $S/backup");
	check("Other files", gpsm_open(swapfile, 5, GPSM_NO_REPAIR) == 0
	      && has_track("project"));
	gpsm_close();
	check("Other files kept", shell("test -d $S/backup && "
					"test -f $S/data.txt") == 0);
}

/* Simulates a full disk: mkdir() or write() fails after some calls. */
static int mkdirs_left = -1;
static int writes_left = -1;

/* How many writes fail then. -1 is all. Not all fail on a real full disk,
 * where a file can still change without growing. */
static int writes_failing = -1;

int __real_mkdir(const char *name, mode_t mode);
int __wrap_mkdir(const char *name, mode_t mode);

int __wrap_mkdir(const char *name, mode_t mode)
{
	if (mkdirs_left == 0) {
		errno = ENOSPC;
		return -1;
	}
	if (mkdirs_left > 0) {
		mkdirs_left--;
	}

	return __real_mkdir(name, mode);
}

ssize_t __real_write(int fd, const void *buf, size_t size);
ssize_t __wrap_write(int fd, const void *buf, size_t size);

ssize_t __wrap_write(int fd, const void *buf, size_t size)
{
	if (writes_left == 0) {
		if (writes_failing > 0 && --writes_failing == 0) {
			writes_left = -1;
		}
		errno = ENOSPC;
		return -1;
	}
	if (writes_left > 0) {
		writes_left--;
	}

	return __real_write(fd, buf, size);
}

/* Repairs a swapfile that lost the file of its track, with a disk that is
 * full after some writes. Returns whether that was enough. */
static int repair_on_full_disk(int writes, int *correct)
{
	char command[64];
	int repaired;

	creat_project();
	snprintf(command, sizeof(command), "rm $S/%lX", track_name);
	shell(command);
	lock_by_crashed();

	errno = 0;
	writes_left = writes;
	repaired = gpsm_init(swapfile, 5) == 0;
	writes_left = -1;
	if (!repaired) {
		*correct &= errno == ENOSPC && !gpsm_root()
			&& shell("test -e $S/.lock") == 0
			&& gpsm_init(swapfile, 5) == 0;
	}
	*correct &= has_track("project")
		&& shell("find $S/clusters.data -size 4000c | grep -q .") == 0;
	gpsm_close();

	return repaired;
}

static void test_failed_repair(void)
{
	struct rlimit limit, none;
	int correct = 1, writes = 0;

	while (!repair_on_full_disk(writes, &correct)) {
		writes++;
	}
	check("Repair on a full disk", correct && writes > 0);

	/* Now not even the lock can be written. */
	creat_project();
	lock_by_crashed();
	signal(SIGXFSZ, SIG_IGN);
	getrlimit(RLIMIT_FSIZE, &limit);
	none = limit;
	none.rlim_cur = 0;
	setrlimit(RLIMIT_FSIZE, &none);
	errno = 0;
	correct = gpsm_init(swapfile, 5) == -1 && errno == EFBIG;
	setrlimit(RLIMIT_FSIZE, &limit);
	check("Repair without a lock", correct);
	check_refused("Still needs repair", EUCLEAN);
}

/* Saves a changed tree with a disk that is full after some writes. Returns
 * whether that was enough. The old tree must stay if it was not. */
static int save_on_full_disk(int writes, int failing, int *correct)
{
	pid_t pid;
	int saved;

	creat_project();
	fflush(stdout);
	pid = fork();
	if (pid == 0) {
		/* GLAME may abort here, with this signal. */
		signal(SIGSEGV, _exit);
		gpsm_init(swapfile, 5);
		gpsm_item_place(gpsm_root(),
				(gpsm_item_t *)gpsm_newgrp("new"), 0, 1);
		writes_left = writes;
		writes_failing = failing;
		gpsm_close();
		_exit(0);
	}
	waitpid(pid, NULL, 0);

	*correct &= gpsm_init(swapfile, 5) == 0 && has_track("project");
	saved = gpsm_find_grp_label(gpsm_root(), NULL, "new") != NULL;
	gpsm_close();

	return saved;
}

static void check_failed_save(const char *name, int failing)
{
	int correct = 1, writes = 0;

	while (writes < 100
	       && !save_on_full_disk(writes, failing, &correct)) {
		writes++;
	}
	check(name, correct && writes > 0 && writes < 100);
}

static void test_failed_save(void)
{
	check_failed_save("Old tree kept on a full disk", -1);
	check_failed_save("Old tree kept after a write error", 1);
}

static void test_failed_creat(void)
{
	char name[300];

	shell("rm -rf $S");
	mkdirs_left = 100;
	check("Full disk", swapfile_creat(swapfile, 0) == -1
	      && errno == ENOSPC);
	mkdirs_left = -1;
	check("Nothing left behind", shell("test ! -e $S") == 0);
	check("Creating again", swapfile_creat(swapfile, 0) == 0);

	memset(name, 'x', sizeof(name));
	name[230] = '\0';
	check("Long name", swapfile_creat(name, 0) == -1
	      && errno == ENAMETOOLONG);
}

static void open_unreadable(void)
{
	char command[64];

	snprintf(command, sizeof(command), "chmod 0 $S/%lX", track_name);
	shell(command);
	sw_open(track_name, O_RDWR);
}

static int malloc_fails;

void *__real_malloc(size_t size);
void *__wrap_malloc(size_t size);

void *__wrap_malloc(size_t size)
{
	if (malloc_fails) {
		errno = ENOMEM;
		return NULL;
	}

	return __real_malloc(size);
}

/* This error happens while the new track is locked and not saved. Its list of
 * clusters has room for a few, then it needs memory. */
static void insert_too_often(void)
{
	swfd_t source = sw_open(track_name, O_RDONLY);
	swfd_t fd = sw_open(track_name + 1, O_RDWR|O_CREAT|O_EXCL);
	int i;

	malloc_fails = 1;
	for (i = 0; i < 10; i++) {
		sw_lseek(source, 0, SEEK_SET);
		sw_sendfile(fd, source, 1000 * SAMPLE_SIZE,
			    SWSENDFILE_INSERT);
	}
}

/* The error must end the process. The next one finds the reason until it has
 * repaired the swapfile. */
static void check_panic(const char *name, void (*func)(void),
			const char *expected, int expected_error)
{
	char text[64], *reason;
	int status, error = 0;
	pid_t pid;

	creat_project();
	fflush(stdout);
	pid = fork();
	if (pid == 0) {
		struct rlimit no_core = { 0, 0 };

		setrlimit(RLIMIT_CORE, &no_core);
		alarm(20);
		swapfile_open(swapfile, 0);
		func();
		_exit(0);
	}
	waitpid(pid, &status, 0);
	shell("chmod -R u+rw $S");
	snprintf(text, sizeof(text), "%s: ends GLAME", name);
	check(text, status != 0
	      && !(WIFSIGNALED(status) && WTERMSIG(status) == SIGALRM));

	snprintf(text, sizeof(text), "%s: refused", name);
	check_refused(text, EUCLEAN);
	reason = swapfile_panic_reason(swapfile, &error);
	snprintf(text, sizeof(text), "%s: reason", name);
	check(text, reason && strcmp(reason, expected) == 0
	      && error == expected_error);
	free(reason);

	gpsm_init(swapfile, 5);
	snprintf(text, sizeof(text), "%s: no reason after the repair", name);
	check(text, gpsm_root() && !swapfile_panic_reason(swapfile, &error));
	gpsm_close();
}

static void test_panic(void)
{
	int error;

	creat_project();
	lock_by_crashed();
	check("No reason after another crash",
	      !swapfile_panic_reason(swapfile, &error));
	check_panic("Unreadable file", open_unreadable,
		    "Cannot read file metadata", EACCES);
	check_panic("Error in an edit", insert_too_often,
		    "Cannot alloc ctree", ENOMEM);
}

static void run_tests(void)
{
	test_restart();
	test_recovered();
	test_refused();
	test_damaged();
	test_forbidden();
	test_many_clusters();
	test_other_files();
	test_failed_repair();
	test_failed_save();
	test_failed_creat();
	test_panic();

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
