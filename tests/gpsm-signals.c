/* Groups tell when their common samplerate may have changed, and when they are
 * destroyed.
 *
 * usage: gpsm-signals -c SWAPFILE, see run-test.sh */

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <stdio.h>
#include <stdlib.h>
#include "swapfile.h"
#include "glmid.h"
#include "gpsm.h"

static const char *swapfile;

/* The samplerate that the project had at its last signal. */
static int seen_rate;

static void see_rate(glsig_handler_t *handler, long sig, va_list va)
{
	seen_rate = gpsm_group_common_samplerate(glsig_handler_private(handler));
}

/* The number of items that a group had when it said that it is destroyed. */
static int seen_items = -1;

static void see_items(glsig_handler_t *handler, long sig, va_list va)
{
	seen_items = gpsm_grp_nritems(glsig_handler_private(handler));
}

static void check(const char *name, int rate)
{
	printf("%s %s.\n", name, seen_rate == rate ? "passed" : "failed");
}

static void run_tests(void)
{
	gpsm_grp_t *project, *group;
	gpsm_swfile_t *track, *other;

	swapfile_creat(swapfile, 0);
	gpsm_init(swapfile, 5);
	project = gpsm_newgrp("project");
	group = gpsm_newgrp("group");
	track = gpsm_newswfile("track");
	other = gpsm_newswfile("other");
	gpsm_swfile_set_samplerate(track, 44100);
	gpsm_swfile_set_samplerate(other, 8000);
	gpsm_item_place(gpsm_root(), (gpsm_item_t *)project, 0, 0);
	gpsm_item_place(project, (gpsm_item_t *)group, 0, 0);
	/* Leaves a place where a track does not change the size of a group. */
	gpsm_item_place(group, (gpsm_item_t *)track, 0, 1);
	glsig_add_handler(gpsm_item_emitter(project), GPSM_SIG_ITEM_CHANGED,
			  see_rate, project);

	gpsm_swfile_set_samplerate(track, 48000);
	check("Setting the samplerate", 48000);
	gpsm_swfile_set(track, 96000, 0.0);
	check("Setting samplerate and position", 96000);
	gpsm_item_place(group, (gpsm_item_t *)other, 0, 0);
	check("Adding a track", -1);
	gpsm_item_remove((gpsm_item_t *)other);
	check("Removing a track", 96000);

	glsig_add_handler(gpsm_item_emitter(group), GPSM_SIG_ITEM_DESTROY,
			  see_items, group);
	gpsm_item_destroy((gpsm_item_t *)group);
	printf("Destroying the items of a group first %s.\n",
	       seen_items == 0 ? "passed" : "failed");

	gpsm_item_destroy((gpsm_item_t *)other);
	gpsm_close();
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
