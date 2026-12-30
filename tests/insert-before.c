/* Moves items in the project tree with gpsm_insert_before().
 *
 * usage: insert-before -c SWAPFILE, see run-test.sh */

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "swapfile.h"
#include "glmid.h"
#include "gpsm.h"

#define FRAMES 100

static const char *swapfile;

/* The tree before each test:
 *
 *   song			vbox
 *     stereo			vbox
 *       left			starts at 50
 *       right
 *     voice
 *   takes			hbox
 *     take1
 *     take2
 *   mess			neither
 *     one, three		side by side
 *     two			below them
 *   empty
 */
static gpsm_grp_t *song, *stereo, *takes, *mess, *empty;
static gpsm_item_t *left, *right, *voice, *take1, *take2, *one;

static void check(const char *name, int success)
{
	printf("%s %s.\n", name, success ? "passed" : "failed");
}

static float sample(int pos)
{
	return 0.001 * pos;
}

static gpsm_item_t *add_track(gpsm_grp_t *grp, const char *label,
			      long hpos, long vpos)
{
	gpsm_swfile_t *track = gpsm_newswfile(label);
	float samples[FRAMES];
	swfd_t fd = sw_open(gpsm_swfile_filename(track), O_RDWR);
	int i;

	for (i = 0; i < FRAMES; i++) {
		samples[i] = sample(i);
	}
	sw_write(fd, samples, sizeof(samples));
	sw_close(fd);
	gpsm_invalidate_swapfile(gpsm_swfile_filename(track));
	if (gpsm_item_place(grp, (gpsm_item_t *)track, hpos, vpos) == -1) {
		printf("Placing %s failed.\n", label);
	}

	return (gpsm_item_t *)track;
}

static gpsm_grp_t *add_group(gpsm_grp_t *grp, const char *label, long vpos)
{
	gpsm_grp_t *group = gpsm_newgrp(label);

	if (gpsm_item_place(grp, (gpsm_item_t *)group, 0, vpos) == -1) {
		printf("Placing %s failed.\n", label);
	}

	return group;
}

static void make_tree(void)
{
	while (gpsm_grp_first(gpsm_root())) {
		gpsm_item_destroy(gpsm_grp_first(gpsm_root()));
	}
	song = add_group(gpsm_root(), "song", 0);
	stereo = add_group(song, "stereo", 0);
	right = add_track(stereo, "right", 0, 1);
	left = add_track(stereo, "left", 50, 0);
	voice = add_track(song, "voice", 0, 2);
	takes = add_group(gpsm_root(), "takes", 3);
	take1 = add_track(takes, "take1", 0, 0);
	take2 = add_track(takes, "take2", FRAMES, 0);
	mess = add_group(gpsm_root(), "mess", 4);
	one = add_track(mess, "one", 50, 0);
	add_track(mess, "three", 150, 0);
	add_track(mess, "two", 0, 1);
	empty = add_group(gpsm_root(), "empty", 6);
}

static void print_tree(gpsm_grp_t *grp, FILE *out)
{
	gpsm_item_t *item;

	gpsm_grp_foreach_item(grp, item) {
		fprintf(out, " %s@%li,%li", gpsm_item_label(item),
			gpsm_item_hposition(item), gpsm_item_vposition(item));
		if (GPSM_ITEM_IS_GRP(item)) {
			fputs(" (", out);
			print_tree((gpsm_grp_t *)item, out);
			fputs(" )", out);
		}
	}
}

/* Compares the items in grp and their positions. */
static int looks_like(gpsm_grp_t *grp, const char *expected)
{
	char *tree;
	size_t size;
	FILE *out = open_memstream(&tree, &size);
	int equal;

	print_tree(grp, out);
	fclose(out);
	equal = strcmp(tree, expected) == 0;
	if (!equal) {
		printf("expected:%s\ngot:     %s\n", expected, tree);
	}
	free(tree);

	return equal;
}

/* Is the whole tree the same after closing and opening the project? This frees
 * all items. */
static int survives_reopen(void)
{
	char *tree;
	size_t size;
	FILE *out = open_memstream(&tree, &size);
	int equal;

	print_tree(gpsm_root(), out);
	fclose(out);
	gpsm_close();
	gpsm_open(swapfile, 5, GPSM_NO_REPAIR);
	equal = looks_like(gpsm_root(), tree);
	free(tree);

	return equal;
}

static int has_samples(gpsm_item_t *track)
{
	float samples[FRAMES + 1];
	swfd_t fd = sw_open(gpsm_swfile_filename(track), O_RDONLY);
	int equal, i;

	equal = sw_read(fd, samples, sizeof(samples))
		== FRAMES * sizeof(float)
		&& gpsm_item_hsize(track) == FRAMES;
	sw_close(fd);
	for (i = 0; equal && i < FRAMES; i++) {
		equal = samples[i] == sample(i);
	}

	return equal;
}

/* Moves an item in a new tree. Then grp must contain what is expected. */
#define ALLOW(name, grp, item, before, expected) do { \
	make_tree(); \
	check(name, gpsm_can_insert_before(grp, (gpsm_item_t *)(item), \
					   (gpsm_item_t *)(before)) \
	      && gpsm_insert_before(grp, (gpsm_item_t *)(item), \
				    (gpsm_item_t *)(before)) == 0 \
	      && looks_like(grp, expected) \
	      && gpsm_grp_is_vbox(gpsm_root()) \
	      && has_samples(left) && has_samples(right) \
	      && has_samples(voice) && has_samples(take1) \
	      && has_samples(take2) \
	      && survives_reopen()); \
} while (0)

#define REFUSE(name, grp, item, before) do { \
	check(name, !gpsm_can_insert_before((gpsm_grp_t *)(grp), \
					    (gpsm_item_t *)(item), before) \
	      && gpsm_insert_before((gpsm_grp_t *)(grp), \
				    (gpsm_item_t *)(item), before) == -1 \
	      && looks_like(gpsm_root(), \
		" song@0,0 ( stereo@0,0 ( left@50,0 right@0,1 ) voice@0,2 )" \
		" takes@0,3 ( take1@0,0 take2@100,0 )" \
		" mess@0,4 ( two@0,1 one@50,0 three@150,0 ) empty@0,6 ( )")); \
} while (0)

static void run_tests(void)
{
	gpsm_item_t *far;

	swapfile_creat(swapfile, 0);
	gpsm_init(swapfile, 5);

	ALLOW("Into an empty group", empty, voice, NULL, " voice@0,0");
	ALLOW("To the end of a vbox", song, right, NULL,
	      " stereo@0,0 ( left@50,0 ) voice@0,1 right@0,2");
	ALLOW("To the start of a vbox", stereo, voice, left,
	      " voice@0,0 left@50,1 right@0,2");
	ALLOW("To the middle of a vbox", stereo, voice, right,
	      " left@50,0 voice@0,1 right@0,2");
	ALLOW("Down in a vbox", stereo, left, NULL, " right@0,0 left@50,1");
	ALLOW("Up in a vbox", stereo, right, left, " right@0,0 left@50,1");
	ALLOW("In front of itself", stereo, left, left,
	      " left@50,0 right@0,1");
	ALLOW("Out of a hbox", stereo, take2, NULL,
	      " left@50,0 right@0,1 take2@0,2");
	ALLOW("To the end of a hbox", takes, voice, NULL,
	      " take1@0,0 take2@100,0 voice@200,0");
	ALLOW("To the middle of a hbox", takes, left, take2,
	      " take1@0,0 left@100,0 take2@200,0");
	ALLOW("Up in a hbox", takes, take2, take1, " take2@0,0 take1@100,0");
	ALLOW("Down in a hbox", takes, take1, NULL, " take2@0,0 take1@100,0");
	ALLOW("A group into a group", song, takes, voice,
	      " stereo@0,0 ( left@50,0 right@0,1 )"
	      " takes@0,2 ( take1@0,0 take2@100,0 ) voice@0,3");
	ALLOW("A group further up", gpsm_root(), stereo, song,
	      " stereo@0,0 ( left@50,0 right@0,1 ) song@0,2 ( voice@0,0 )"
	      " takes@0,3 ( take1@0,0 take2@100,0 )"
	      " mess@0,4 ( two@0,1 one@50,0 three@150,0 ) empty@0,6 ( )");
	ALLOW("Out of an irregular group", empty, one, NULL, " one@50,0");

	/* Like a special group, which has a reserved position. */
	make_tree();
	far = (gpsm_item_t *)add_group(gpsm_root(), "far", 1000);
	check("In front of a group further down",
	      gpsm_insert_before(gpsm_root(), voice, far) == 0
	      && looks_like(gpsm_root(),
		" song@0,0 ( stereo@0,0 ( left@50,0 right@0,1 ) )"
		" takes@0,2 ( take1@0,0 take2@100,0 )"
		" mess@0,3 ( two@0,1 one@50,0 three@150,0 ) empty@0,5 ( ) voice@0,5"
		" far@0,1000 ( )")
	      && survives_reopen());

	/* Empty groups can share a position with what is behind them. */
	make_tree();
	add_group(gpsm_root(), "last", 7);
	gpsm_insert_before(gpsm_root(), (gpsm_item_t *)empty, NULL);
	gpsm_insert_before(gpsm_root(), (gpsm_item_t *)takes,
			   (gpsm_item_t *)empty);
	check("Behind an empty group", gpsm_grp_next(gpsm_root(), takes)
	      == (gpsm_item_t *)empty);

	/* That includes one that a move made empty. */
	make_tree();
	gpsm_insert_before(song, right, NULL);
	gpsm_insert_before(song, left, NULL);
	check("Out of a group that is then empty", looks_like(song,
		" stereo@0,0 ( ) voice@0,0 right@0,1 left@50,2")
	      && gpsm_insert_before(gpsm_root(), (gpsm_item_t *)takes,
				    (gpsm_item_t *)song) == 0
	      && survives_reopen() && gpsm_grp_is_vbox(gpsm_root()));

	make_tree();
	REFUSE("Into itself", song, song, NULL);
	REFUSE("Into its child", stereo, song, NULL);
	REFUSE("In front of its child", song, song, voice);
	REFUSE("Into an irregular group", mess, voice, NULL);
	REFUSE("Into a track", left, voice, NULL);
	REFUSE("In front of an item elsewhere", song, take1, left);
	REFUSE("The root", song, gpsm_root(), NULL);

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
