/* Opening, closing and repairing swapfiles.
 *
 * usage: open_swapfile -c SWAPFILE, see run-test.sh */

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

/* Leaves a closed swapfile with one track in one group. */
static void creat_project(void)
{
	static SAMPLE samples[1000];
	gpsm_grp_t *group;
	gpsm_swfile_t *track;
	swfd_t fd;

	swapfile_creat(swapfile, 0);
	gpsm_init(swapfile, 5);
	group = gpsm_newgrp("project");
	track = gpsm_newswfile("track");
	fd = sw_open(gpsm_swfile_filename(track), O_RDWR);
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

static void run_tests(void)
{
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
