/* The main window shows the project tree and follows its changes.
 *
 * Each test starts the application with an empty swapfile. */

#include "glame_swapfile_page.h"
#include "glame_tree.h"
#include "glame_window.h"
#include "gpsm.h"
#include "ui_test.h"

#define N_TRACKS 1000

static GlameTree *tree;
static GtkColumnView *view;
static GtkSelectionModel *rows;

static gpointer get_child(gpointer widget, GType type, const char *name)
{
	return gtk_widget_get_template_child(widget, type, name);
}

static gboolean is_open(gpointer page)
{
	return glame_swapfile_page_state(page) == GLAME_SWAPFILE_OPEN;
}

/* The first test creates the swapfile, the others find it. */
static void open_tree(GtkWindow *window)
{
	gpointer page = get_child(window, GLAME_TYPE_WINDOW, "swapfile_page");

	if (glame_swapfile_page_state(page) == GLAME_SWAPFILE_WELCOME) {
		gtk_widget_activate_action(page, "swapfile.create", NULL);
	}
	ui_wait_until(is_open, page);
	tree = get_child(window, GLAME_TYPE_WINDOW, "tree");
	view = get_child(tree, GLAME_TYPE_TREE, "view");
	rows = gtk_column_view_get_model(view);
}

static void clear_root(void)
{
	while (gpsm_grp_nritems(gpsm_root())) {
		gpsm_item_destroy(gpsm_grp_first(gpsm_root()));
	}
}

static gpsm_grp_t *add_group(gpsm_grp_t *parent, const char *label, long vpos)
{
	gpsm_grp_t *group = gpsm_newgrp(label);

	g_assert_cmpint(gpsm_item_place(parent, (gpsm_item_t *)group, 0, vpos),
			==, 0);

	return group;
}

static gpsm_item_t *add_track(gpsm_grp_t *parent, const char *label, long vpos)
{
	gpsm_item_t *track = (gpsm_item_t *)gpsm_newswfile(label);

	g_assert_cmpint(gpsm_item_place(parent, track, 0, vpos), ==, 0);

	return track;
}

static void set_samples(gpsm_item_t *track, int samplerate, long size)
{
	gpsm_swfile_set_samplerate((gpsm_swfile_t *)track, samplerate);
	gpsm_notify_swapfile_insert(gpsm_swfile_filename(track), 0, size);
}

static GtkTreeListRow *get_row(guint position)
{
	GtkTreeListRow *row = g_list_model_get_item(G_LIST_MODEL(rows),
						    position);

	g_assert_nonnull(row);
	/* The list keeps it. */
	g_object_unref(row);

	return row;
}

static void expand(guint position)
{
	gtk_tree_list_row_set_expanded(get_row(position), TRUE);
}

static void append_texts(GtkWidget *widget, GString *texts)
{
	GtkWidget *child;

	if (GTK_IS_LABEL(widget)) {
		if (texts->len && texts->str[texts->len - 1] != '\n') {
			g_string_append(texts, " | ");
		}
		g_string_append(texts, gtk_label_get_text(GTK_LABEL(widget)));
	}
	for (child = gtk_widget_get_first_child(widget); child;
	     child = gtk_widget_get_next_sibling(child)) {
		append_texts(child, texts);
	}
}

/* Compares what the widgets show, one line for each row or header. */
static void expect_shown(const char *expected)
{
	GtkWidget *list = gtk_widget_get_last_child(GTK_WIDGET(view));
	GString *texts = g_string_new(NULL);
	GtkWidget *child;

	/* The column titles come first, then the list. */
	while (!GTK_IS_LIST_BASE(list)) {
		list = gtk_widget_get_prev_sibling(list);
	}
	for (child = gtk_widget_get_first_child(list); child;
	     child = gtk_widget_get_next_sibling(child)) {
		append_texts(child, texts);
		g_string_append_c(texts, '\n');
	}
	g_assert_cmpstr(texts->str, ==, expected);
	g_string_free(texts, TRUE);
}

static void expect_page(const char *name)
{
	g_assert_cmpstr(gtk_stack_get_visible_child_name(
		GTK_STACK(adw_bin_get_child(ADW_BIN(tree)))), ==, name);
}

static void test_contents(GtkWindow *window)
{
	AdwStyleManager *style = adw_style_manager_get_default();
	gpsm_grp_t *song, *stereo, *deleted;

	open_tree(window);
	expect_page("empty");
	ui_save_png(window, "tree-empty.png");

	/* The special groups come last, also if the engine has them first. */
	deleted = add_group(gpsm_root(), GPSM_GRP_DELETED_LABEL, 0);
	expect_page("tree");
	add_track(deleted, "old take", 0);
	song = add_group(gpsm_root(), "Song", 10);
	stereo = add_group(song, "Guitar", 0);
	set_samples(add_track(stereo, "left", 0), 44100, 66150);
	set_samples(add_track(stereo, "right", 1), 44100, 66150);
	set_samples(add_track(song, "Voice", 2), 48000, 480);
	add_group(gpsm_root(), "Empty", 20);
	add_group(gpsm_root(), GPSM_GRP_CLIPBOARD_LABEL,
		  GPSM_GRP_CLIPBOARD_VPOS);
	add_group(gpsm_root(), GPSM_GRP_UNRECOGNIZED_LABEL,
		  GPSM_GRP_UNRECOGNIZED_VPOS);
	/* Not special there. */
	add_group(song, GPSM_GRP_CLIPBOARD_LABEL, 3);

	ui_save_png(window, "tree-collapsed.png");
	expect_shown("Projects\n"
		     "Song | 66150 | 3 | – | –\n"
		     "Empty | 0 | 0 | – | –\n"
		     "Special Groups\n"
		     "[deleted] | 0 | 1 | 0.0 s | 44100 Hz\n"
		     "[clipboard] | 0 | 0 | – | –\n"
		     "[unrecognized tracks] | 0 | 0 | – | –\n");

	expand(2);
	expand(0);
	expand(1);
	gtk_selection_model_select_item(rows, 2, TRUE);
	ui_save_png(window, "tree-light.png");
	expect_shown("Projects\n"
		     "Song | 66150 | 3 | – | –\n"
		     "Guitar | 66150 | 2 | 1.5 s | 44100 Hz\n"
		     "left | 66150 | 1 | 1.5 s | 44100 Hz\n"
		     "right | 66150 | 1 | 1.5 s | 44100 Hz\n"
		     "Voice | 480 | 1 | 0.0 s | 48000 Hz\n"
		     "[clipboard] | 0 | 0 | – | –\n"
		     "Empty | 0 | 0 | – | –\n"
		     "Special Groups\n"
		     "[deleted] | 0 | 1 | 0.0 s | 44100 Hz\n"
		     "old take | 0 | 1 | 0.0 s | 44100 Hz\n"
		     "[clipboard] | 0 | 0 | – | –\n"
		     "[unrecognized tracks] | 0 | 0 | – | –\n");

	adw_style_manager_set_color_scheme(style, ADW_COLOR_SCHEME_FORCE_DARK);
	ui_save_png(window, "tree-dark.png");
	adw_style_manager_set_color_scheme(style, ADW_COLOR_SCHEME_DEFAULT);

	clear_root();
	expect_page("empty");
}

/* Selected and expanded rows stay so while other items change. */
static void test_changes(GtkWindow *window)
{
	gpsm_grp_t *first, *song, *guitar, *other;
	gpsm_item_t *left;
	GtkTreeListRow *selected;

	open_tree(window);
	song = add_group(gpsm_root(), "Song", 10);
	guitar = add_group(song, "Guitar", 0);
	left = add_track(guitar, "left", 0);
	other = add_group(gpsm_root(), "Other", 20);
	add_track(other, "track", 0);
	expand(0);
	expand(1);
	gtk_selection_model_select_item(rows, 2, TRUE);
	selected = get_row(2);

	/* Before, after, inside, and a change of all groups around it. */
	first = add_group(gpsm_root(), "First", 0);
	add_track(first, "new", 0);
	add_track(guitar, "right", 1);
	add_group(gpsm_root(), GPSM_GRP_DELETED_LABEL,
		  GPSM_GRP_DELETED_VPOS);
	set_samples(left, 8000, 4000);
	gpsm_item_set_label((gpsm_item_t *)guitar, "Bass");
	gpsm_item_destroy((gpsm_item_t *)other);

	g_assert_true(gtk_selection_model_is_selected(rows, 3));
	g_assert_true(get_row(3) == selected);
	ui_save_png(window, "tree-changed.png");
	expect_shown("Projects\n"
		     "First | 0 | 1 | 0.0 s | 44100 Hz\n"
		     "Song | 4000 | 2 | – | –\n"
		     "Bass | 4000 | 2 | – | –\n"
		     "left | 4000 | 1 | 0.5 s | 8000 Hz\n"
		     "right | 0 | 1 | 0.0 s | 44100 Hz\n"
		     "Special Groups\n"
		     "[deleted] | 0 | 0 | – | –\n");

	gpsm_item_destroy((gpsm_item_t *)first);
	g_assert_true(gtk_selection_model_is_selected(rows, 2));
	gpsm_item_destroy(left);
	g_assert_true(gtk_bitset_is_empty(
		gtk_selection_model_get_selection(rows)));
	clear_root();
}

/* Starts to rename the item in a row. Returns the text field, or NULL. */
static GtkWidget *start_rename(guint position)
{
	GtkRoot *root = gtk_widget_get_root(GTK_WIDGET(tree));
	GtkWidget *focus;

	gtk_selection_model_select_item(rows, position, TRUE);
	gtk_widget_activate_action(GTK_WIDGET(tree), "win.rename", NULL);
	focus = gtk_root_get_focus(root);

	return GTK_IS_TEXT(focus) ? focus : NULL;
}

static void press_escape(GtkWidget *text)
{
	GListModel *controllers = gtk_widget_observe_controllers(text);
	gboolean handled = FALSE;
	guint i;

	for (i = 0; i < g_list_model_get_n_items(controllers) && !handled;
	     i++) {
		GObject *controller = g_list_model_get_object(controllers, i);

		if (GTK_IS_EVENT_CONTROLLER_KEY(controller)) {
			g_signal_emit_by_name(controller, "key-pressed",
					      GDK_KEY_Escape, 0, 0, &handled);
		}
		g_object_unref(controller);
	}
	g_assert_true(handled);
	g_object_unref(controllers);
}

static void expect_renamed(GtkWidget *text, gpsm_item_t *item,
			   const char *label)
{
	GtkRoot *root = gtk_widget_get_root(GTK_WIDGET(tree));

	g_assert_false(gtk_widget_get_mapped(text));
	g_assert_cmpstr(gpsm_item_label(item), ==, label);
	/* The keyboard goes on from the same row. */
	g_assert_true(GTK_IS_TREE_EXPANDER(gtk_root_get_focus(root)));
}

static void test_rename(GtkWindow *window)
{
	static const char *refused[] = {
		"", "  ", GPSM_GRP_DELETED_LABEL
	};
	GtkApplication *app = gtk_window_get_application(window);
	char **keys = gtk_application_get_accels_for_action(app, "win.rename");
	gpsm_item_t *song, *track, *deleted;
	GtkWidget *text;
	guint i;

	open_tree(window);
	g_assert_cmpstrv(keys, ((const char *[]){ "F2", NULL }));
	g_strfreev(keys);
	song = (gpsm_item_t *)add_group(gpsm_root(), "Song", 0);
	track = add_track((gpsm_grp_t *)song, "track", 0);
	deleted = (gpsm_item_t *)add_group(gpsm_root(), GPSM_GRP_DELETED_LABEL,
					   GPSM_GRP_DELETED_VPOS);
	expand(0);

	/* Nothing is selected yet. */
	gtk_widget_activate_action(GTK_WIDGET(tree), "win.rename", NULL);

	text = start_rename(0);
	g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(text)), ==, "Song");
	gtk_editable_set_text(GTK_EDITABLE(text), " Ärger ");
	/* An engine signal does not disturb the user. */
	set_samples(track, 8000, 4000);
	g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(text)), ==,
			" Ärger ");
	ui_save_png(window, "tree-rename.png");
	g_signal_emit_by_name(text, "activate");
	expect_renamed(text, song, "Ärger");
	ui_save_png(window, "tree-renamed.png");
	expect_shown("Projects\n"
		     "Ärger | 4000 | 1 | 0.5 s | 8000 Hz\n"
		     "track | 4000 | 1 | 0.5 s | 8000 Hz\n"
		     "Special Groups\n"
		     "[deleted] | 0 | 0 | – | –\n");

	for (i = 0; i < G_N_ELEMENTS(refused); i++) {
		text = start_rename(1);
		gtk_editable_set_text(GTK_EDITABLE(text), refused[i]);
		g_signal_emit_by_name(text, "activate");
		expect_renamed(text, track, "track");
	}

	text = start_rename(1);
	gtk_editable_set_text(GTK_EDITABLE(text), "cancelled");
	press_escape(text);
	expect_renamed(text, track, "track");

	/* The focus leaves. */
	text = start_rename(1);
	gtk_editable_set_text(GTK_EDITABLE(text), "voice");
	gtk_window_set_focus(window, NULL);
	g_assert_false(gtk_widget_get_mapped(text));
	g_assert_cmpstr(gpsm_item_label(track), ==, "voice");

	/* The engine finds this one by its name. */
	g_assert_null(start_rename(2));
	g_assert_cmpstr(gpsm_item_label(deleted), ==, GPSM_GRP_DELETED_LABEL);

	/* The item goes away meanwhile. */
	text = start_rename(1);
	gtk_editable_set_text(GTK_EDITABLE(text), "gone");
	gpsm_item_destroy(track);
	ui_save_png(window, "tree-gone.png");
	expect_shown("Projects\n"
		     "Ärger | 0 | 0 | – | –\n"
		     "Special Groups\n"
		     "[deleted] | 0 | 0 | – | –\n");
	clear_root();
}

/* Leaves a large project for the next test. */
static void test_many(GtkWindow *window)
{
	gpsm_grp_t *group;
	gpsm_item_t *last = NULL;
	GtkWidget *text;
	char label[32];
	int i;

	open_tree(window);
	group = add_group(gpsm_root(), "Project", 0);
	expand(0);
	for (i = 0; i < N_TRACKS; i++) {
		g_snprintf(label, sizeof(label), "track %i", i);
		last = add_track(group, label, i);
	}
	g_assert_cmpuint(g_list_model_get_n_items(G_LIST_MODEL(rows)), ==,
			 N_TRACKS + 1);

	/* The last row has no widgets yet. */
	ui_save_png(window, "tree-many.png");
	text = start_rename(N_TRACKS);
	g_assert_nonnull(text);
	gtk_editable_set_text(GTK_EDITABLE(text), "last");
	g_signal_emit_by_name(text, "activate");
	expect_renamed(text, last, "last");
}

static gint64 start;

/* Runs before the application starts. */
static void start_clock(void)
{
	start = g_get_monotonic_time();
}

static void test_open_many(GtkWindow *window)
{
	gint64 opened, expanded, saved;

	open_tree(window);
	opened = g_get_monotonic_time();
	expand(0);
	expanded = g_get_monotonic_time();
	ui_save_png(window, "tree-many.png");
	saved = g_get_monotonic_time();
	g_test_message("%i tracks: %.1f ms to start and open, "
		       "%.1f ms to expand the project, "
		       "%.1f ms to draw and save a picture", N_TRACKS,
		       (opened - start) / 1000.0, (expanded - opened) / 1000.0,
		       (saved - expanded) / 1000.0);
	g_assert_cmpuint(g_list_model_get_n_items(G_LIST_MODEL(rows)), ==,
			 N_TRACKS + 1);
}

void add_tests(void)
{
	ui_add_test("/tree/contents", test_contents);
	ui_add_test("/tree/changes", test_changes);
	ui_add_test("/tree/rename", test_rename);
	ui_add_test("/tree/many", test_many);
	g_test_add_func("/tree/open-many-prepare", start_clock);
	ui_add_test("/tree/open-many", test_open_many);
}
