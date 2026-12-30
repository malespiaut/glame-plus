/* The operations on the project tree that the main window offers.
 *
 * usage: tree-operations -c SWAPFILE, see run-test.sh */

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

static void add_text(char *text, gpsm_grp_t *grp)
{
	gpsm_item_t *item;

	gpsm_grp_foreach_item(grp, item) {
		sprintf(text + strlen(text), " %s@%li,%li",
			gpsm_item_label(item), gpsm_item_hposition(item),
			gpsm_item_vposition(item));
		if (GPSM_ITEM_IS_GRP(item)) {
			strcat(text, "(");
			add_text(text, (gpsm_grp_t *)item);
			strcat(text, " )");
		}
	}
}

/* Compares the names and positions in the tree, then clears it. */
static void check(const char *name, int result, const char *expected)
{
	char text[4096] = "";
	int passed;

	add_text(text, gpsm_root());
	passed = result && strcmp(text, expected) == 0;
	printf("%s %s.\n", name, passed ? "passed" : "failed");
	if (!passed) {
		fprintf(stderr, "result %i\n expected %s\n got      %s\n",
			result, expected, text);
	}
	while (gpsm_grp_nritems(gpsm_root())) {
		gpsm_item_destroy(gpsm_grp_first(gpsm_root()));
	}
}

static gpsm_grp_t *add_group(gpsm_grp_t *parent, const char *label,
			     long hpos, long vpos)
{
	gpsm_grp_t *grp = gpsm_newgrp(label);

	gpsm_item_place(parent, (gpsm_item_t *)grp, hpos, vpos);

	return grp;
}

static gpsm_item_t *add_track(gpsm_grp_t *parent, const char *label,
			      long hpos, long vpos, long size)
{
	gpsm_item_t *track = (gpsm_item_t *)gpsm_newswfile(label);
	swfd_t fd = sw_open(gpsm_swfile_filename(track), O_RDWR);

	sw_ftruncate(fd, size * SAMPLE_SIZE);
	sw_close(fd);
	gpsm_invalidate_swapfile(gpsm_swfile_filename(track));
	gpsm_item_place(parent, track, hpos, vpos);

	return track;
}

static int file_exists(long filename)
{
	swfd_t fd = sw_open(filename, O_RDONLY);

	if (fd == -1) {
		return 0;
	}
	sw_close(fd);

	return 1;
}

static void test_projects(void)
{
	gpsm_grp_t *first, *other;
	int result;

	add_group(gpsm_root(), GPSM_GRP_DELETED_LABEL, 0,
		  GPSM_GRP_DELETED_VPOS);
	first = gpsm_add_project("a");
	gpsm_add_project("b");
	gpsm_add_project("c");
	gpsm_grp_append(first, (gpsm_item_t *)gpsm_newswfile("1"));
	gpsm_grp_append(first, (gpsm_item_t *)gpsm_newswfile("2"));
	gpsm_add_project("d");
	check("Adding projects before the special groups", 1,
	      " a@0,0( 1@0,0 2@0,1 ) b@0,3( ) c@0,4( ) d@0,5( )"
	      " [deleted]@0,990002( )");

	/* Clips side by side, as after a merge. */
	add_track(gpsm_root(), "1", 0, 0, 5);
	add_track(gpsm_root(), "2", 5, 0, 5);
	add_track(gpsm_root(), "3", 0, 1, 5);
	result = gpsm_add_project("a") != NULL;
	check("Adding a project if the tracks overlap", result,
	      " 3@0,1 1@0,0 a@0,3( ) 2@5,0");

	other = add_group(gpsm_root(), "other", 0, 0);
	add_group(other, GPSM_GRP_DELETED_LABEL, 0, 0);
	check("Finding only special groups of the top level",
	      !gpsm_find_special(GPSM_GRP_DELETED_LABEL),
	      " other@0,0( [deleted]@0,0( ) )");
}

static void test_append(void)
{
	gpsm_grp_t *vbox, *hbox, *mixed;
	int result;

	vbox = add_group(gpsm_root(), "v", 0, 0);
	add_track(vbox, "1", 0, 0, 5);
	add_track(vbox, "2", 0, 1, 5);
	add_group(gpsm_root(), "below", 0, 2);
	result = gpsm_grp_append(vbox, (gpsm_item_t *)gpsm_newswfile("3")) == 0;
	check("Appending to a vbox", result,
	      " v@0,0( 1@0,0 2@0,1 3@0,2 ) below@0,3( )");

	hbox = add_group(gpsm_root(), "h", 0, 0);
	add_track(hbox, "1", 0, 0, 5);
	add_track(hbox, "2", 5, 0, 5);
	result = gpsm_grp_append(hbox, (gpsm_item_t *)gpsm_newswfile("3")) == 0;
	check("Appending to a hbox", result,
	      " h@0,0( 1@0,0 2@5,0 3@10,0 )");

	mixed = add_group(gpsm_root(), "m", 0, 0);
	add_track(mixed, "1", 0, 0, 5);
	add_track(mixed, "2", 5, 0, 5);
	add_track(mixed, "3", 0, 1, 5);
	result = !gpsm_grp_can_append(mixed)
		&& gpsm_grp_append(mixed, (gpsm_item_t *)vbox) == -1;
	check("Not appending to other groups", result,
	      " m@0,0( 3@0,1 1@0,0 2@5,0 )");
}

static void test_delete(void)
{
	gpsm_grp_t *grp, *inner;
	gpsm_item_t *item, *second;
	int result;

	grp = add_group(gpsm_root(), "v", 0, 0);
	add_track(grp, "1", 0, 0, 5);
	item = add_track(grp, "2", 0, 1, 5);
	add_track(grp, "3", 0, 2, 5);
	result = gpsm_item_delete(item) == 0;
	check("Deleting from a vbox", result,
	      " v@0,0( 1@0,0 3@0,1 ) [deleted]@0,989999( 2@0,0 )");

	grp = add_group(gpsm_root(), "h", 0, 0);
	add_track(grp, "1", 0, 0, 5);
	item = add_track(grp, "2", 5, 0, 5);
	add_track(grp, "3", 10, 0, 5);
	result = gpsm_item_delete(item) == 0;
	check("Deleting from a hbox", result,
	      " h@0,0( 1@0,0 3@10,0 ) [deleted]@0,990000( 2@0,0 )");

	/* The empty group fits into any layout, but p stays a hbox. */
	grp = add_group(gpsm_root(), "p", 0, 0);
	item = add_track(add_group(grp, "a", 0, 0), "1", 0, 0, 60);
	add_track(add_group(grp, "b", 60, 0), "2", 0, 0, 5);
	result = gpsm_item_delete(item) == 0;
	gpsm_close();
	result = result && gpsm_init(swapfile, 5) == 0;
	check("Deleting the last track of a group in a hbox", result,
	      " p@0,0( a@0,0( ) b@60,0( 2@0,0 ) ) [deleted]@0,990000( 1@0,0 )");

	/* Here p also gets empty, because the group below moves up. */
	grp = add_group(gpsm_root(), "p", 0, 0);
	inner = add_group(grp, "inner", 0, 0);
	item = add_track(add_group(inner, "a", 0, 0), "1", 0, 0, 60);
	add_group(inner, "empty", 0, 1);
	add_track(add_group(grp, "b", 60, 0), "2", 0, 0, 5);
	result = gpsm_item_delete(item) == 0;
	check("Deleting the last track of a deeper group", result,
	      " p@0,0( inner@0,0( a@0,0( ) empty@0,0( ) ) b@60,0( 2@0,0 ) )"
	      " [deleted]@0,990000( 1@0,0 )");

	grp = add_group(gpsm_root(), "p", 0, 0);
	item = add_track(add_group(grp, "a", 0, 0), "1", 0, 0, 60);
	add_track(add_group(grp, "b", 0, 1), "2", 0, 0, 5);
	add_group(gpsm_root(), "below", 0, 2);
	result = gpsm_item_delete(item) == 0;
	check("Moving up what is below the group", result,
	      " p@0,0( a@0,0( ) b@0,0( 2@0,0 ) ) below@0,1( )"
	      " [deleted]@0,989999( 1@0,0 )");

	/* The same in the other direction. */
	grp = add_group(gpsm_root(), "p", 0, 0);
	item = add_track(add_group(grp, "a", 0, 0), "1", 0, 0, 60);
	add_track(add_group(grp, "b", 0, 1), "2", 0, 0, 5);
	result = gpsm_hbox_cut(item) == 0;
	gpsm_item_destroy(item);
	check("Cutting the last clip of a group in a vbox", result,
	      " p@0,0( a@0,0( ) b@0,0( 2@0,0 ) )");

	/* [deleted] has to grow, and something is right below it. */
	item = (gpsm_item_t *)add_group(gpsm_root(), "a", 0, 0);
	add_track((gpsm_grp_t *)item, "1", 0, 0, 5);
	second = (gpsm_item_t *)add_group(gpsm_root(), "b", 0, 1);
	add_track((gpsm_grp_t *)second, "2", 0, 0, 5);
	add_track((gpsm_grp_t *)second, "3", 0, 1, 5);
	add_track(gpsm_root(), "below", 0, GPSM_GRP_DELETED_VPOS + 1, 5);
	result = gpsm_item_delete(item) == 0 && gpsm_item_delete(second) == 0;
	check("Deleting projects", result,
	      " [deleted]@0,989997( a@0,0( 1@0,0 ) b@0,1( 2@0,0 3@0,1 ) )"
	      " below@0,990001");

	add_track(gpsm_root(), "there", 0, GPSM_GRP_DELETED_VPOS, 5);
	item = add_track(gpsm_root(), "1", 0, 0, 5);
	result = gpsm_item_delete(item) == 0;
	check("Deleting if the usual place is taken", result,
	      " there@0,989999 [deleted]@0,990001( 1@0,0 )");

	/* [deleted] is neither a vbox nor a hbox, so its order stays. */
	grp = add_group(gpsm_root(), GPSM_GRP_DELETED_LABEL, 0, 0);
	add_track(grp, "1", 0, 0, 5);
	add_track(grp, "2", 5, 0, 5);
	add_track(grp, "3", 0, 1, 5);
	add_group(gpsm_root(), "below", 0, 2);
	grp = add_group(gpsm_root(), "h", 0, 3);
	item = add_track(grp, "4", 0, 0, 5);
	add_track(grp, "5", 5, 0, 5);
	result = gpsm_item_delete(item) == 0 && gpsm_grp_is_vbox(gpsm_root());
	check("Deleting if [deleted] is irregular", result,
	      " [deleted]@0,0( 3@0,1 1@0,0 2@5,0 4@0,2 )"
	      " below@0,3( ) h@0,4( 5@5,0 )");
}

static void test_replace(void)
{
	gpsm_grp_t *grp, *inner;
	gpsm_item_t *item;
	gpsm_swfile_t *link;
	long filename;
	int result;

	grp = add_group(gpsm_root(), "p", 0, 0);
	add_track(grp, "1", 0, 0, 5);
	item = add_track(grp, "2", 3, 1, 5);
	add_track(grp, "3", 0, 2, 5);
	result = gpsm_item_group(item) == 0;
	check("Grouping", result,
	      " p@0,0( 1@0,0 2@3,1( 2@0,0 ) 3@0,2 )");

	/* The empty group does not take a row, and stays above 4. */
	grp = add_group(gpsm_root(), "p", 0, 0);
	add_track(grp, "1", 0, 0, 0);
	inner = add_group(grp, "inner", 0, 1);
	add_track(inner, "2", 0, 0, 0);
	add_track(inner, "3", 0, 1, 0);
	add_group(inner, "empty", 0, 2);
	add_track(grp, "4", 0, 3, 0);
	result = gpsm_grp_merge(inner) == 0 && gpsm_grp_is_vbox(grp);
	check("Merging a vbox", result,
	      " p@0,0( 1@0,0 2@0,1 3@0,2 empty@0,3( ) 4@0,3 )");

	grp = add_group(gpsm_root(), "p", 0, 0);
	add_track(grp, "1", 0, 0, 5);
	inner = add_group(grp, "inner", 5, 0);
	add_track(inner, "2", 0, 0, 5);
	add_track(inner, "3", 5, 0, 5);
	result = gpsm_grp_merge(inner) == 0;
	check("Merging a hbox", result, " p@0,0( 1@0,0 2@5,0 3@10,0 )");

	grp = add_group(gpsm_root(), "p", 0, 0);
	inner = add_group(grp, "inner", 3, 0);
	add_track(inner, "2", 4, 0, 5);
	add_track(add_group(inner, "deep", 0, 1), "3", 0, 0, 5);
	add_track(grp, "4", 3, 2, 5);
	result = gpsm_grp_flatten(inner) == 0;
	inner = (gpsm_grp_t *)gpsm_grp_first(grp);
	result = result && gpsm_item_hsize(gpsm_grp_first(inner)) == 9;
	check("Flattening", result,
	      " p@0,0( Flattened COW copy of inner@3,0("
	      " Track 0@0,0 Track 1@0,1 ) 4@3,2 )");

	grp = add_group(gpsm_root(), "p", 0, 0);
	item = add_track(grp, "1", 3, 0, 5);
	add_track(grp, "2", 3, 1, 5);
	gpsm_swfile_set((gpsm_swfile_t *)item, 8000, -1.0);
	filename = gpsm_swfile_filename(item);
	result = gpsm_swfile_reset((gpsm_swfile_t *)item) == 0
		&& !file_exists(filename);
	item = gpsm_grp_first(grp);
	result = result && gpsm_item_hsize(item) == 0
		&& gpsm_swfile_samplerate(item) == 8000
		&& gpsm_swfile_position(item) == -1.0;
	check("Resetting a track", result, " p@0,0( 1@3,0 2@3,1 )");

	item = add_track(gpsm_root(), "1", 0, 0, 5);
	link = gpsm_swfile_link((gpsm_swfile_t *)item);
	gpsm_item_place(gpsm_root(), (gpsm_item_t *)link, 0, 1);
	result = gpsm_swfile_reset((gpsm_swfile_t *)item) == 0
		&& gpsm_item_hsize(link) == 5
		&& file_exists(gpsm_swfile_filename(link));
	check("Keeping the audio of a link", result, " 1@0,0 1@0,1");

	result = gpsm_item_delete((gpsm_item_t *)gpsm_root()) == -1
		&& gpsm_item_group((gpsm_item_t *)gpsm_root()) == -1
		&& gpsm_grp_merge(gpsm_root()) == -1
		&& gpsm_grp_flatten(gpsm_root()) == -1;
	check("Refusing the root group", result, "");
}

static gpsm_item_t *append_track(gpsm_grp_t *grp, float value)
{
	gpsm_item_t *track = (gpsm_item_t *)gpsm_newswfile("t");
	swfd_t fd = sw_open(gpsm_swfile_filename(track), O_RDWR);
	SAMPLE sample = value;

	sw_write(fd, &sample, SAMPLE_SIZE);
	sw_close(fd);
	gpsm_invalidate_swapfile(gpsm_swfile_filename(track));
	gpsm_grp_append(grp, track);

	return track;
}

/* Are these the first samples of the tracks in grp? */
static int has_audio(gpsm_item_t *grp, const float *values, int nr)
{
	gpsm_item_t *item;
	int i = 0;

	gpsm_grp_foreach_item(grp, item) {
		swfd_t fd = sw_open(gpsm_swfile_filename(item), O_RDONLY);
		SAMPLE sample = 0.0;

		sw_read(fd, &sample, SAMPLE_SIZE);
		sw_close(fd);
		if (i == nr || sample != values[i++]) {
			return 0;
		}
	}

	return i == nr;
}

/* Flattening deletes the original, so each track must get its own row. */
static void test_flatten_audio(void)
{
	static const float values[] = { 0.1, 0.2, 0.4, 0.3 };
	gpsm_grp_t *song, *band, *grp;
	gpsm_item_t *track;
	int result;

	song = gpsm_add_project("song");
	band = gpsm_newgrp("band");
	gpsm_grp_append(song, (gpsm_item_t *)band);
	append_track(band, values[0]);
	append_track(band, values[1]);
	append_track(song, values[3]);
	grp = gpsm_newgrp("new");
	gpsm_grp_append(band, (gpsm_item_t *)grp);
	append_track(grp, values[2]);
	result = gpsm_grp_can_append(song) && gpsm_grp_flatten(song) == 0
		&& has_audio(gpsm_grp_first(gpsm_root()), values, 4);
	check("Flattening after a deeper group has grown", result,
	      " Flattened COW copy of song@0,0( Track 0@0,0 Track 1@0,1"
	      " Track 2@0,2 Track 3@0,3 )");

	song = gpsm_add_project("song");
	append_track(song, values[0]);
	grp = gpsm_newgrp("a");
	gpsm_grp_append(song, (gpsm_item_t *)grp);
	gpsm_grp_append(song, (gpsm_item_t *)gpsm_newgrp("b"));
	append_track(gpsm_find_grp_label(song, NULL, "a"), values[2]);
	gpsm_close();
	result = gpsm_init(swapfile, 5) == 0;
	song = (gpsm_grp_t *)gpsm_grp_first(gpsm_root());
	append_track(gpsm_find_grp_label(song, NULL, "b"), values[1]);
	result = result && gpsm_grp_can_append(song)
		&& gpsm_grp_flatten(song) == 0
		&& has_audio(gpsm_grp_first(gpsm_root()), values, 3);
	check("Flattening after a restart with an empty group", result,
	      " Flattened COW copy of song@0,0( Track 0@0,0 Track 1@0,1"
	      " Track 2@0,2 )");

	/* A clip that got longer in the wave editor covers the next one. */
	song = add_group(gpsm_root(), "song", 0, 0);
	track = add_track(add_group(song, "a", 0, 0), "1", 0, 0, 5);
	add_track(add_group(song, "b", 5, 0), "2", 0, 0, 5);
	gpsm_notify_swapfile_insert(gpsm_swfile_filename(track), 5, 1);
	result = gpsm_grp_flatten(song) == -1;
	check("Not flattening tracks that overlap", result,
	      " song@0,0( a@0,0( 1@0,0 ) b@5,0( 2@0,0 ) )");
}

/* An empty group takes no row, so it is where the next item is. */
static void test_copy(void)
{
	gpsm_grp_t *grp, *inner, *copy, *link;
	gpsm_item_t *track, *copied, *linked;
	int result;

	grp = gpsm_newgrp("p");
	inner = gpsm_newgrp("a");
	gpsm_grp_append(grp, (gpsm_item_t *)inner);
	gpsm_grp_append(grp, (gpsm_item_t *)gpsm_newgrp("empty"));
	track = add_track(gpsm_root(), "1", 0, 0, 5);
	gpsm_grp_append(inner, track);
	copy = gpsm_grp_cow(grp);
	link = gpsm_grp_link(grp);
	gpsm_item_place(gpsm_root(), (gpsm_item_t *)grp, 0, 0);
	gpsm_grp_append(gpsm_root(), (gpsm_item_t *)copy);
	gpsm_grp_append(gpsm_root(), (gpsm_item_t *)link);
	copied = (gpsm_item_t *)gpsm_find_swfile_label(copy, NULL, "1");
	linked = (gpsm_item_t *)gpsm_find_swfile_label(link, NULL, "1");
	result = copied && gpsm_item_hsize(copied) == 5
		&& gpsm_swfile_filename(copied) != gpsm_swfile_filename(track)
		&& linked && gpsm_item_hsize(linked) == 5
		&& gpsm_swfile_filename(linked) == gpsm_swfile_filename(track);
	check("Copying and linking a group with an empty group", result,
	      " p@0,0( empty@0,0( ) a@0,0( 1@0,0 ) )"
	      " p@0,1( empty@0,0( ) a@0,0( 1@0,0 ) )"
	      " p@0,2( empty@0,0( ) a@0,0( 1@0,0 ) )");
}

static void test_samplerate(void)
{
	gpsm_grp_t *project, *outer, *inner;
	gpsm_item_t *track, *other;
	int result;

	project = add_group(gpsm_root(), "p", 0, 0);
	add_group(project, "empty", 0, 0);
	result = gpsm_group_common_samplerate(project) == -1;
	track = add_track(project, "1", 0, 1, 5);
	outer = add_group(project, "a", 0, 2);
	add_group(outer, "empty", 0, 0);
	inner = add_group(outer, "b", 0, 1);
	add_track(inner, "2", 0, 0, 5);
	other = add_track(inner, "3", 0, 1, 5);
	result = result && gpsm_group_common_samplerate(project) == 44100;

	/* The groups with different samplerates come after a track. */
	gpsm_swfile_set_samplerate((gpsm_swfile_t *)other, 8000);
	result = result && gpsm_group_common_samplerate(inner) == -1
		&& gpsm_group_common_samplerate(outer) == -1
		&& gpsm_group_common_samplerate(project) == -1;

	/* Now they come before it. */
	gpsm_item_remove(track);
	gpsm_item_place(project, track, 0, 5);
	result = result && gpsm_group_common_samplerate(project) == -1;
	check("Finding the common samplerate of nested groups", result,
	      " p@0,0( empty@0,0( ) a@0,2( empty@0,0( )"
	      " b@0,1( 2@0,0 3@0,1 ) ) 1@0,5 )");
}

static void run_tests(void)
{
	swapfile_creat(swapfile, 0);
	gpsm_init(swapfile, 5);
	test_projects();
	test_append();
	test_delete();
	test_replace();
	test_flatten_audio();
	test_copy();
	test_samplerate();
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
