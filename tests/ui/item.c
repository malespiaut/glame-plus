/* GlameItem and its lists follow the project tree. */

#include "glame_item.h"
#include "swapfile.h"
#include "ui_test.h"

/* A copy of a list, made only from what "items-changed" reports. */
typedef struct {
	GListModel *list;
	GPtrArray *copy;
	int changes;
	guint position, removed, added;	/* of the last change */
} mirror_t;

/* Opens a new, empty swapfile. */
static void open_swapfile(void)
{
	static int count;
	char *path = g_strdup_printf("%s/swap%i", g_get_home_dir(), count++);

	g_assert_cmpint(swapfile_creat(path, 0), ==, 0);
	g_assert_cmpint(gpsm_init(path, 5), ==, 0);
	g_free(path);
}

static gpsm_grp_t *add_group(gpsm_grp_t *parent, const char *label, long vpos)
{
	gpsm_grp_t *group = gpsm_newgrp(label);

	g_assert_cmpint(gpsm_item_place(parent, (gpsm_item_t *)group, 0, vpos),
			==, 0);

	return group;
}

static gpsm_item_t *new_track(const char *label)
{
	return (gpsm_item_t *)gpsm_newswfile(label);
}

static void place(gpsm_grp_t *group, gpsm_item_t *item, long vpos)
{
	g_assert_cmpint(gpsm_item_place(group, item, 0, vpos), ==, 0);
}

static GListModel *new_list(gpsm_grp_t *group)
{
	GlameItem *item = glame_item_get((gpsm_item_t *)group);
	GListModel *list = glame_item_get_children(item);

	/* The list must work without this reference. */
	g_object_unref(item);

	return list;
}

static void add_to_copy(mirror_t *mirror, guint position, guint count)
{
	guint i;

	for (i = position; i < position + count; i++) {
		g_ptr_array_insert(mirror->copy, i,
				   g_list_model_get_item(mirror->list, i));
	}
}

static void copy_change(GListModel *list, guint position, guint removed,
			guint added, mirror_t *mirror)
{
	mirror->changes++;
	mirror->position = position;
	mirror->removed = removed;
	mirror->added = added;

	g_assert_cmpuint(position + removed, <=, mirror->copy->len);
	if (removed) {
		g_ptr_array_remove_range(mirror->copy, position, removed);
	}
	add_to_copy(mirror, position, added);
}

static void init_mirror(mirror_t *mirror, gpsm_grp_t *group)
{
	mirror->list = new_list(group);
	mirror->copy = g_ptr_array_new_with_free_func(g_object_unref);
	mirror->changes = 0;
	add_to_copy(mirror, 0, g_list_model_get_n_items(mirror->list));
	g_signal_connect(mirror->list, "items-changed",
			 G_CALLBACK(copy_change), mirror);
}

static void free_mirror(mirror_t *mirror)
{
	g_signal_handlers_disconnect_by_data(mirror->list, mirror);
	g_object_unref(mirror->list);
	g_ptr_array_unref(mirror->copy);
}

/* The list, its copy and the group must have the same items. */
static void expect_items(mirror_t *mirror, gpsm_grp_t *group)
{
	GlameItem *item;
	gpsm_item_t *gpsm;
	guint i = 0;

	gpsm_grp_foreach_item(group, gpsm) {
		item = g_list_model_get_item(mirror->list, i);
		g_assert_nonnull(item);
		g_assert_true(glame_item_get_gpsm(item) == gpsm);
		g_assert_cmpuint(i, <, mirror->copy->len);
		g_assert_true(g_ptr_array_index(mirror->copy, i) == item);
		g_object_unref(item);
		i++;
	}
	g_assert_cmpuint(g_list_model_get_n_items(mirror->list), ==, i);
	g_assert_cmpuint(mirror->copy->len, ==, i);
}

/* Exactly one change since the last call, and it was this one. */
static void expect_change(mirror_t *mirror, guint position, guint removed,
			  guint added)
{
	g_assert_cmpint(mirror->changes, ==, 1);
	g_assert_cmpuint(mirror->position, ==, position);
	g_assert_cmpuint(mirror->removed, ==, removed);
	g_assert_cmpuint(mirror->added, ==, added);
	mirror->changes = 0;
}

static void expect_gone(GlameItem *item)
{
	char *label;
	long size, tracks;
	double duration, position;
	int samplerate;
	gboolean gone;

	g_assert_null(glame_item_get_gpsm(item));
	g_assert_null(glame_item_get_children(item));
	g_object_get(item, "label", &label, "size", &size, "tracks", &tracks,
		     "duration", &duration, "samplerate", &samplerate,
		     "position", &position, "gone", &gone, NULL);
	g_assert_cmpstr(label, ==, "");
	g_assert_cmpint(size, ==, 0);
	g_assert_cmpint(tracks, ==, 0);
	g_assert_cmpfloat(duration, ==, -1.0);
	g_assert_cmpint(samplerate, ==, -1);
	g_assert_cmpfloat(position, ==, 0.0);
	g_assert_true(gone);
	g_free(label);
}

static void count_notify(GObject *object, GParamSpec *pspec, int *count)
{
	(*count)++;
}


static void test_add(void)
{
	mirror_t mirror;
	gpsm_grp_t *group;

	open_swapfile();
	group = add_group(gpsm_root(), "group", 0);
	place(group, new_track("b"), 10);
	init_mirror(&mirror, group);
	expect_items(&mirror, group);

	place(group, new_track("d"), 30);
	expect_change(&mirror, 1, 0, 1);
	place(group, new_track("a"), 0);
	expect_change(&mirror, 0, 0, 1);
	place(group, new_track("c"), 20);
	expect_change(&mirror, 2, 0, 1);
	add_group(group, "e", 40);
	expect_change(&mirror, 4, 0, 1);
	expect_items(&mirror, group);

	/* Only the direct children count. */
	place((gpsm_grp_t *)glame_item_get_gpsm(g_ptr_array_index(mirror.copy,
								  4)),
	      new_track("f"), 0);
	g_assert_cmpint(mirror.changes, ==, 0);

	/* Moves the others, which stay in their order. */
	g_assert_cmpint(gpsm_vbox_insert(group, new_track("a2"), 0, 5), ==, 0);
	expect_change(&mirror, 1, 0, 1);
	expect_items(&mirror, group);

	free_mirror(&mirror);
	gpsm_close();
}

static void test_remove(void)
{
	mirror_t mirror;
	gpsm_grp_t *group;
	gpsm_item_t *tracks[3];
	int i;

	open_swapfile();
	group = add_group(gpsm_root(), "group", 0);
	for (i = 0; i < 3; i++) {
		tracks[i] = new_track("track");
		place(group, tracks[i], i);
	}
	init_mirror(&mirror, group);

	gpsm_item_remove(tracks[1]);
	expect_change(&mirror, 1, 1, 0);
	gpsm_item_destroy(tracks[2]);
	expect_change(&mirror, 1, 1, 0);
	expect_items(&mirror, group);
	g_assert_cmpint(gpsm_vbox_cut(tracks[0]), ==, 0);
	expect_change(&mirror, 0, 1, 0);
	expect_items(&mirror, group);

	gpsm_item_destroy(tracks[0]);
	gpsm_item_destroy(tracks[1]);
	free_mirror(&mirror);
	gpsm_close();
}

static void test_move(void)
{
	mirror_t from, to;
	gpsm_grp_t *group, *other;
	gpsm_item_t *track;
	GlameItem *item, *found;
	gboolean gone;

	open_swapfile();
	group = add_group(gpsm_root(), "group", 0);
	other = add_group(gpsm_root(), "other", 100);
	track = new_track("track");
	place(group, new_track("a"), 0);
	place(group, track, 1);
	place(group, new_track("b"), 2);
	place(other, new_track("c"), 0);
	init_mirror(&from, group);
	init_mirror(&to, other);
	item = glame_item_get(track);

	place(other, track, 1);
	expect_change(&from, 1, 1, 0);
	expect_change(&to, 1, 0, 1);
	expect_items(&from, group);
	expect_items(&to, other);

	/* It is still the same object. */
	found = g_list_model_get_item(to.list, 1);
	g_assert_true(found == item);
	g_object_get(item, "gone", &gone, NULL);
	g_assert_false(gone);
	g_object_unref(found);

	/* A move inside of a group removes and adds. */
	place(other, track, 5);
	place(other, new_track("d"), 1);
	to.changes = 0;
	place(other, track, 8);
	g_assert_cmpint(to.changes, ==, 2);
	expect_items(&to, other);

	g_object_unref(item);
	free_mirror(&from);
	free_mirror(&to);
	gpsm_close();
}

/* Many random changes of two groups. */
static void test_random(void)
{
	mirror_t mirrors[2];
	gpsm_grp_t *groups[2];
	gpsm_item_t *tracks[12];
	int i, changes = 0;

	open_swapfile();
	for (i = 0; i < 2; i++) {
		groups[i] = add_group(gpsm_root(), "group", 100*i);
		init_mirror(&mirrors[i], groups[i]);
	}
	for (i = 0; i < 12; i++) {
		tracks[i] = new_track("track");
	}

	for (i = 0; i < 1000; i++) {
		gpsm_item_t **track = &tracks[g_test_rand_int_range(0, 12)];
		gpsm_grp_t *group = groups[g_test_rand_int_range(0, 2)];
		long vpos = g_test_rand_int_range(0, 20);

		switch (g_test_rand_int_range(0, 8)) {
		case 0:
			gpsm_item_remove(*track);
			break;
		case 1:
			gpsm_item_destroy(*track);
			*track = new_track("new");
			break;
		case 2:
			gpsm_vbox_insert(group, *track, 0, vpos);
			break;
		default:
			gpsm_item_place(group, *track, 0, vpos);
		}
		expect_items(&mirrors[0], groups[0]);
		expect_items(&mirrors[1], groups[1]);
	}
	for (i = 0; i < 2; i++) {
		changes += mirrors[i].changes;
		free_mirror(&mirrors[i]);
	}
	g_assert_cmpint(changes, >, 100);

	for (i = 0; i < 12; i++) {
		gpsm_item_destroy(tracks[i]);
	}
	gpsm_close();
}

static void test_rename(void)
{
	mirror_t mirror;
	gpsm_grp_t *group;
	gpsm_item_t *track;
	GlameItem *item;
	char *label;
	int notified = 0;

	open_swapfile();
	group = add_group(gpsm_root(), "group", 0);
	track = new_track("old");
	place(group, track, 0);
	init_mirror(&mirror, group);
	item = glame_item_get(track);
	g_signal_connect(item, "notify::label", G_CALLBACK(count_notify),
			 &notified);

	gpsm_item_set_label(track, "new");
	g_assert_cmpint(notified, ==, 1);
	g_object_get(item, "label", &label, NULL);
	g_assert_cmpstr(label, ==, "new");
	/* The rows stay. */
	g_assert_cmpint(mirror.changes, ==, 0);

	g_free(label);
	g_object_unref(item);
	free_mirror(&mirror);
	gpsm_close();
}

static void expect_audio(GlameItem *item, long expected_size,
			 long expected_tracks, double expected_duration,
			 int expected_samplerate)
{
	long size, tracks;
	double duration;
	int samplerate;

	g_object_get(item, "size", &size, "tracks", &tracks,
		     "duration", &duration, "samplerate", &samplerate, NULL);
	g_assert_cmpint(size, ==, expected_size);
	g_assert_cmpint(tracks, ==, expected_tracks);
	g_assert_cmpfloat(duration, ==, expected_duration);
	g_assert_cmpint(samplerate, ==, expected_samplerate);
}

static void test_properties(void)
{
	gpsm_grp_t *project, *group;
	gpsm_item_t *track, *other;
	GlameItem *track_item, *project_item;
	double position;
	int notified = 0;

	open_swapfile();
	project = add_group(gpsm_root(), "project", 0);
	group = add_group(project, "group", 0);
	project_item = glame_item_get((gpsm_item_t *)project);
	expect_audio(project_item, 0, 0, -1.0, -1);

	track = new_track("track");
	place(group, track, 0);
	track_item = glame_item_get(track);
	gpsm_swfile_set((gpsm_swfile_t *)track, 8000, 0.5);
	gpsm_notify_swapfile_insert(gpsm_swfile_filename(track), 0, 4000);
	expect_audio(track_item, 4000, 1, 0.5, 8000);
	expect_audio(project_item, 4000, 1, 0.5, 8000);
	g_object_get(track_item, "position", &position, NULL);
	g_assert_cmpfloat(position, ==, 0.5);
	g_object_get(project_item, "position", &position, NULL);
	g_assert_cmpfloat(position, ==, 0.0);

	/* The project hears of changes two levels below it. */
	g_signal_connect(project_item, "notify::duration",
			 G_CALLBACK(count_notify), &notified);
	gpsm_swfile_set_samplerate((gpsm_swfile_t *)track, 16000);
	g_assert_cmpint(notified, >, 0);
	expect_audio(project_item, 4000, 1, 0.25, 16000);

	notified = 0;
	other = new_track("other");
	gpsm_swfile_set_samplerate((gpsm_swfile_t *)other, 8000);
	place(group, other, 1);
	g_assert_cmpint(notified, >, 0);
	expect_audio(project_item, 4000, 2, -1.0, -1);

	g_object_unref(track_item);
	g_object_unref(project_item);
	gpsm_close();
}

static void test_destroy(void)
{
	mirror_t mirror;
	gpsm_grp_t *project, *group;
	gpsm_item_t *track;
	GlameItem *track_item, *group_item, *project_item;
	int notified = 0;

	open_swapfile();
	project = add_group(gpsm_root(), "project", 0);
	group = add_group(project, "group", 0);
	track = new_track("track");
	place(group, track, 0);
	place(group, new_track("other"), 1);
	track_item = glame_item_get(track);
	group_item = glame_item_get((gpsm_item_t *)group);
	project_item = glame_item_get((gpsm_item_t *)project);
	init_mirror(&mirror, group);
	g_signal_connect(track_item, "notify::gone", G_CALLBACK(count_notify),
			 &notified);

	/* With everything in it. */
	gpsm_item_destroy((gpsm_item_t *)group);
	g_assert_cmpint(notified, ==, 1);
	expect_gone(track_item);
	expect_gone(group_item);
	g_assert_cmpint(mirror.changes, ==, 2);
	g_assert_cmpuint(mirror.position, ==, 0);
	g_assert_cmpuint(mirror.copy->len, ==, 0);
	g_assert_cmpuint(g_list_model_get_n_items(mirror.list), ==, 0);
	free_mirror(&mirror);
	expect_audio(project_item, 0, 0, -1.0, -1);

	/* Closing gpsm destroys the rest. */
	gpsm_close();
	expect_gone(project_item);

	g_object_unref(track_item);
	g_object_unref(group_item);
	g_object_unref(project_item);
}

/* New items at the address of a destroyed one get their own objects. */
static void test_reused_address(void)
{
	gpsm_item_t *track;
	GlameItem *old, *new;
	gboolean gone;
	int i;

	open_swapfile();
	for (i = 0; i < 100; i++) {
		track = new_track("old");
		old = glame_item_get(track);
		gpsm_item_destroy(track);
		track = new_track("new");
		new = glame_item_get(track);
		g_assert_true(old != new);
		expect_gone(old);
		g_object_get(new, "gone", &gone, NULL);
		g_assert_false(gone);
		g_object_unref(old);
		g_object_unref(new);
		gpsm_item_destroy(track);
	}
	gpsm_close();
}

/* One item has one object as long as somebody references it. */
static void test_identity(void)
{
	gpsm_grp_t *group;
	gpsm_item_t *track;
	GlameItem *item, *same;
	GListModel *list, *same_list;

	open_swapfile();
	group = add_group(gpsm_root(), "group", 0);
	track = new_track("track");
	place(group, track, 0);

	item = glame_item_get(track);
	g_assert_null(glame_item_get_children(item));
	list = new_list(group);
	same_list = new_list(group);
	g_assert_true(list == same_list);
	same = g_list_model_get_item(list, 0);
	g_assert_true(same == item);
	g_object_unref(same);
	g_object_unref(same_list);
	g_object_unref(list);

	/* Nothing may stay behind. */
	g_object_add_weak_pointer(G_OBJECT(item), (gpointer *)&item);
	g_object_unref(item);
	g_assert_null(item);
	item = glame_item_get((gpsm_item_t *)group);
	g_object_add_weak_pointer(G_OBJECT(item), (gpointer *)&item);
	g_object_unref(item);
	g_assert_null(item);
	gpsm_item_set_label(track, "unseen");
	gpsm_item_destroy((gpsm_item_t *)group);
	gpsm_close();
}

static void drop_item(GObject *object, GParamSpec *pspec, GlameItem **item)
{
	g_clear_object(item);
}

static void drop_list(GListModel *model, guint position, guint removed,
		      guint added, GListModel **list)
{
	g_clear_object(list);
}

/* A handler may drop the last reference to what called it. */
static void test_drop_in_handler(void)
{
	gpsm_grp_t *group;
	gpsm_item_t *track;
	GlameItem *item;
	GListModel *list;

	open_swapfile();
	group = add_group(gpsm_root(), "group", 0);
	track = new_track("track");

	list = new_list(group);
	g_signal_connect(list, "items-changed", G_CALLBACK(drop_list), &list);
	place(group, track, 0);
	g_assert_null(list);

	item = glame_item_get(track);
	g_signal_connect(item, "notify::label", G_CALLBACK(drop_item), &item);
	gpsm_item_set_label(track, "new");
	g_assert_null(item);

	list = new_list(group);
	g_signal_connect(list, "items-changed", G_CALLBACK(drop_list), &list);
	item = glame_item_get(track);
	g_signal_connect(item, "notify::gone", G_CALLBACK(drop_item), &item);
	gpsm_item_destroy((gpsm_item_t *)group);
	g_assert_null(list);
	g_assert_null(item);
	gpsm_close();
}

static void make_list(GObject *object, GParamSpec *pspec, mirror_t *mirror)
{
	if (!mirror->list) {
		init_mirror(mirror, (gpsm_grp_t *)glame_item_get_gpsm(
			GLAME_ITEM(object)));
	}
}

/* The group changes its size before it reports a new item, so a list made then
 * has the item already. */
static void test_list_while_adding(void)
{
	mirror_t mirror = { NULL };
	gpsm_grp_t *group;
	GlameItem *item;

	open_swapfile();
	group = add_group(gpsm_root(), "group", 0);
	item = glame_item_get((gpsm_item_t *)group);
	g_signal_connect(item, "notify::tracks", G_CALLBACK(make_list),
			 &mirror);
	place(group, new_track("track"), 0);
	g_assert_nonnull(mirror.list);
	g_assert_cmpint(mirror.changes, ==, 0);
	expect_items(&mirror, group);

	free_mirror(&mirror);
	g_object_unref(item);
	gpsm_close();
}

typedef struct {
	gpsm_item_t *gpsm;
	GlameItem *found;
} search_t;

static void find_item(GObject *object, GParamSpec *pspec, search_t *search)
{
	search->found = glame_item_get(search->gpsm);
}

/* A handler may ask for a group that is about to go. */
static void test_get_while_destroying(void)
{
	search_t search;
	gpsm_grp_t *group;
	gpsm_item_t *track;
	GlameItem *item;

	open_swapfile();

	/* Nobody has the group, but the other track is still in it. */
	group = add_group(gpsm_root(), "group", 0);
	track = new_track("track");
	place(group, track, 0);
	place(group, new_track("other"), 1);
	search.gpsm = (gpsm_item_t *)group;
	item = glame_item_get(track);
	g_signal_connect(item, "notify::gone", G_CALLBACK(find_item), &search);
	gpsm_item_destroy((gpsm_item_t *)group);
	expect_gone(search.found);
	g_object_unref(search.found);
	g_object_unref(item);

	/* From the group itself, which must not get a second object. */
	group = add_group(gpsm_root(), "group", 0);
	search.gpsm = (gpsm_item_t *)group;
	item = glame_item_get(search.gpsm);
	g_signal_connect(item, "notify::gone", G_CALLBACK(find_item), &search);
	gpsm_item_destroy((gpsm_item_t *)group);
	g_assert_true(search.found == item);
	expect_gone(search.found);
	g_object_unref(search.found);
	g_object_unref(item);

	gpsm_close();
}

static GListModel *create_children(gpointer item, gpointer data)
{
	return glame_item_get_children(item);
}

/* Compares the rows with labels like "group track other". */
static void expect_rows(GtkTreeListModel *tree, const char *expected)
{
	GString *found = g_string_new(NULL);
	guint i;

	for (i = 0; i < g_list_model_get_n_items(G_LIST_MODEL(tree)); i++) {
		GlameItem *item = g_list_model_get_item(G_LIST_MODEL(tree), i);
		char *label;

		g_object_get(item, "label", &label, NULL);
		g_string_append_printf(found, "%s%s", i ? " " : "", label);
		g_free(label);
		g_object_unref(item);
	}
	g_assert_cmpstr(found->str, ==, expected);
	g_string_free(found, TRUE);
}

/* The selection and the tree of GTK follow the same changes. */
static void test_tree(void)
{
	gpsm_grp_t *group, *other;
	gpsm_item_t *track;
	GtkTreeListModel *tree;
	GtkSingleSelection *selection;
	GlameItem *item;

	open_swapfile();
	group = add_group(gpsm_root(), "group", 0);
	track = new_track("track");
	place(group, track, 0);
	tree = gtk_tree_list_model_new(new_list(gpsm_root()), TRUE, TRUE,
				       create_children, NULL, NULL);
	selection = gtk_single_selection_new(
		G_LIST_MODEL(g_object_ref(tree)));
	expect_rows(tree, "group track");
	gtk_single_selection_set_selected(selection, 1);
	item = glame_item_get(track);

	place(group, new_track("before"), 5);
	place(group, track, 10);
	gtk_single_selection_set_selected(selection, 2);
	expect_rows(tree, "group before track");

	/* Changes elsewhere keep the selected item. */
	other = add_group(gpsm_root(), "other", 100);
	place(other, new_track("a"), 0);
	gpsm_item_set_label((gpsm_item_t *)group, "renamed");
	gpsm_item_destroy(gpsm_grp_first(group));
	expect_rows(tree, "renamed track other a");
	g_assert_true(gtk_single_selection_get_selected_item(selection)
		      == item);

	place(other, track, 1);
	expect_rows(tree, "renamed other a track");
	gpsm_item_destroy((gpsm_item_t *)other);
	expect_rows(tree, "renamed");
	expect_gone(item);

	g_object_unref(item);
	gpsm_close();
	expect_rows(tree, "");
	g_object_unref(selection);
	g_object_unref(tree);
}

void add_tests(void)
{
	g_test_add_func("/item/add", test_add);
	g_test_add_func("/item/remove", test_remove);
	g_test_add_func("/item/move", test_move);
	g_test_add_func("/item/random", test_random);
	g_test_add_func("/item/rename", test_rename);
	g_test_add_func("/item/properties", test_properties);
	g_test_add_func("/item/destroy", test_destroy);
	g_test_add_func("/item/reused-address", test_reused_address);
	g_test_add_func("/item/identity", test_identity);
	g_test_add_func("/item/drop-in-handler", test_drop_in_handler);
	g_test_add_func("/item/list-while-adding", test_list_while_adding);
	g_test_add_func("/item/get-while-destroying",
			test_get_while_destroying);
	g_test_add_func("/item/tree", test_tree);
}
