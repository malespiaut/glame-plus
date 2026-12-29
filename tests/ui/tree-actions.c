/* The operations of the context menu and the main menu of the project tree.
 *
 * The tests click on the menu items, so they also check that each menu has
 * them, and that they are only sensitive when they apply. */

#include "clipboard.h"
#include "filter.h"
#include "glame_swapfile_page.h"
#include "glame_tree.h"
#include "glame_window.h"
#include "gpsm.h"
#include "swapfile.h"
#include "ui_test.h"

typedef enum {
	CONTEXT_MENU,
	MAIN_MENU
} menu_t;

static GtkWindow *window;
static GlameTree *tree;
static GtkColumnView *view;
static GtkSelectionModel *rows;
static GtkMenuButton *menu_button;

/* The track that the tests link and copy. */
static gpsm_item_t *x;

static gpointer get_child(gpointer widget, GType type, const char *name)
{
	return gtk_widget_get_template_child(widget, type, name);
}

static gboolean is_open(gpointer page)
{
	return glame_swapfile_page_state(page) == GLAME_SWAPFILE_OPEN;
}

static void open_tree(GtkWindow *new_window)
{
	gpointer page = get_child(new_window, GLAME_TYPE_WINDOW,
				  "swapfile_page");

	if (glame_swapfile_page_state(page) == GLAME_SWAPFILE_WELCOME) {
		gtk_widget_activate_action(page, "swapfile.create", NULL);
	}
	ui_wait_until(is_open, page);
	window = new_window;
	tree = get_child(window, GLAME_TYPE_WINDOW, "tree");
	menu_button = get_child(window, GLAME_TYPE_WINDOW, "menu_button");
	view = get_child(tree, GLAME_TYPE_TREE, "view");
	rows = gtk_column_view_get_model(view);
}


/* The project tree as text. "=" marks links to the track x.
 */

static void append_items(gpsm_grp_t *group, GString *text)
{
	const char *separator = "";
	gpsm_item_t *item;

	gpsm_grp_foreach_item(group, item) {
		g_string_append_printf(text, "%s%s", separator,
				       gpsm_item_label(item));
		separator = " ";
		if (GPSM_ITEM_IS_GRP(item)) {
			g_string_append_c(text, '(');
			append_items((gpsm_grp_t *)item, text);
			g_string_append_c(text, ')');
		} else if (item != x && gpsm_swfile_filename(item)
			   == gpsm_swfile_filename(x)) {
			g_string_append_c(text, '=');
		}
	}
}

static void expect_tree(const char *expected)
{
	GString *text = g_string_new(NULL);

	append_items(gpsm_root(), text);
	g_assert_cmpstr(text->str, ==, expected);
	g_string_free(text, TRUE);
}

static gpsm_grp_t *add_group(gpsm_grp_t *parent, const char *label)
{
	gpsm_grp_t *group = gpsm_newgrp(label);

	g_assert_cmpint(gpsm_grp_append(parent, (gpsm_item_t *)group), ==, 0);

	return group;
}

static gpsm_item_t *add_track(gpsm_grp_t *parent, const char *label)
{
	gpsm_item_t *track = (gpsm_item_t *)gpsm_newswfile(label);
	swfd_t fd = sw_open(gpsm_swfile_filename(track), O_RDWR);

	sw_ftruncate(fd, 1000 * SAMPLE_SIZE);
	sw_close(fd);
	gpsm_invalidate_swapfile(gpsm_swfile_filename(track));
	g_assert_cmpint(gpsm_grp_append(parent, track), ==, 0);

	return track;
}

#define SONG_ROW 0
#define GROUP_ROW 1
#define TRACK_ROW 4
#define X_ROW 6
#define TREE "Song(band(a b) solo) Other(x)"

static void fill_tree(void)
{
	gpsm_grp_t *song, *band;

	while (gpsm_grp_nritems(gpsm_root())) {
		gpsm_item_destroy(gpsm_grp_first(gpsm_root()));
	}
	song = gpsm_add_project("Song");
	band = add_group(song, "band");
	add_track(band, "a");
	add_track(band, "b");
	add_track(song, "solo");
	x = add_track(gpsm_add_project("Other"), "x");
	gtk_tree_list_row_set_expanded(g_list_model_get_item(
		G_LIST_MODEL(rows), 1), TRUE);
	gtk_tree_list_row_set_expanded(g_list_model_get_item(
		G_LIST_MODEL(rows), 0), TRUE);
	gtk_tree_list_row_set_expanded(g_list_model_get_item(
		G_LIST_MODEL(rows), GROUP_ROW), TRUE);
	expect_tree(TREE);
}


/* Menus and dialogs.
 */

/* Finds a button by its text. The type of menu items is private, and their text
 * has no underscore. */
static GtkWidget *find_button(GtkWidget *widget, const char *text)
{
	const char *property = GTK_IS_BUTTON(widget) ? "label" : "text";
	GtkWidget *child, *found = NULL;
	char *own_text = NULL;

	if (GTK_IS_BUTTON(widget)
	    || g_str_equal(G_OBJECT_TYPE_NAME(widget), "GtkModelButton")) {
		g_object_get(widget, property, &own_text, NULL);
	}
	if (g_strcmp0(own_text, text) == 0) {
		found = widget;
	}
	g_free(own_text);
	for (child = gtk_widget_get_first_child(widget); child && !found;
	     child = gtk_widget_get_next_sibling(child)) {
		found = find_button(child, text);
	}

	return found;
}

static gboolean is_closed(gpointer popover)
{
	return !gtk_widget_get_visible(popover);
}

static gboolean is_visible(gpointer popover)
{
	return gtk_widget_get_mapped(popover);
}

/* The keyboard moves the focus with Ctrl and an arrow key. */
static void focus_row(guint position)
{
	gtk_column_view_scroll_to(view, position, NULL, GTK_LIST_SCROLL_FOCUS,
				  NULL);
	gtk_widget_grab_focus(GTK_WIDGET(view));
}

static GtkWidget *open_menu(menu_t menu, guint selected, guint focused)
{
	GtkWidget *popover;

	gtk_selection_model_select_item(rows, selected, TRUE);
	focus_row(focused);
	if (menu == CONTEXT_MENU) {
		gtk_widget_activate_action(gtk_window_get_focus(window),
					   "menu.popup", NULL);
		popover = gtk_widget_get_last_child(GTK_WIDGET(tree));
	} else {
		gtk_menu_button_popup(menu_button);
		popover = GTK_WIDGET(gtk_menu_button_get_popover(menu_button));
	}
	g_assert_true(GTK_IS_POPOVER_MENU(popover));
	ui_wait_until(is_visible, popover);

	return popover;
}

/* Clicks on a menu item. Returns FALSE if it is insensitive. */
static gboolean choose(GtkWidget *popover, const char *text)
{
	GtkWidget *button = find_button(popover, text);
	gboolean sensitive;

	if (!button) {
		g_error("There is no menu item %s", text);
	}
	sensitive = gtk_widget_get_sensitive(button);
	if (sensitive) {
		g_signal_emit_by_name(button, "clicked");
	} else {
		gtk_popover_popdown(GTK_POPOVER(popover));
	}
	ui_wait_until(is_closed, popover);

	return sensitive;
}

static AdwDialog *get_dialog(void)
{
	return adw_application_window_get_visible_dialog(
		ADW_APPLICATION_WINDOW(window));
}

static gboolean is_finalized(gpointer dialog)
{
	return !*(AdwDialog **)dialog;
}

/* Returns when the dialog is gone. That is after its answer was handled. */
static void click(const char *text)
{
	AdwDialog *dialog = get_dialog();
	GtkWidget *button = find_button(GTK_WIDGET(dialog), text);

	g_assert_nonnull(button);
	g_object_add_weak_pointer(G_OBJECT(dialog), (gpointer *)&dialog);
	g_signal_emit_by_name(button, "clicked");
	ui_wait_until(is_finalized, &dialog);
	g_assert_null(get_dialog());
}


/* The tree after each operation on the group band or on the track solo. NULL if
 * it does not apply. x is selected if the item is only the target. */
static const struct {
	const char *text;
	const char *group;
	const char *track;
	gboolean from_x;
	const char *confirm;
} cases[] = {
	{ "Add Group", "Song(band(a b Unnamed group()) solo) Other(x)", NULL },
	{ "Add Mono Track", "Song(band(a b Unnamed track) solo) Other(x)",
	  NULL },
	{ "Add Stereo Track",
	  "Song(band(a b Unnamed stereo track(left right)) solo) Other(x)",
	  NULL },
	{ "Add Clipboard", "Song(band(a b clipboard(track)) solo) Other(x)",
	  NULL },
	{ "Link Selected Here", "Song(band(a b x=) solo) Other(x)", NULL,
	  TRUE },
	{ "Copy Selected Here", "Song(band(a b x) solo) Other(x)", NULL,
	  TRUE },
	{ "Merge with Parent", "Song(a b solo) Other(x)", NULL },
	{ "Flatten", "Song(Flattened COW copy of band(Track 0 Track 1) solo)"
	  " Other(x)", NULL },
	{ "Group", NULL, "Song(band(a b) solo(solo)) Other(x)" },
	{ "Delete", "Song(solo) Other(x) [deleted](band(a b))",
	  "Song(band(a b)) Other(x) [deleted](solo)" },
	{ "Track Reset…", NULL, TREE, FALSE, "_Reset" },
};

static void test_menu(menu_t menu, guint position)
{
	GtkWidget *popover;
	const char *expected;
	guint i;

	for (i = 0; i < G_N_ELEMENTS(cases); i++) {
		g_test_message("%s, menu %i, row %u", cases[i].text, menu,
			       position);
		expected = position == GROUP_ROW ? cases[i].group
			: cases[i].track;
		fill_tree();
		popover = open_menu(menu, cases[i].from_x ? X_ROW : position,
				    position);
		g_assert_cmpint(choose(popover, cases[i].text), ==,
				expected != NULL);
		if (expected && cases[i].confirm) {
			expect_tree(TREE);
			click(cases[i].confirm);
		}
		g_assert_null(get_dialog());
		expect_tree(expected ? expected : TREE);
	}
}

static void test_operations(GtkWindow *new_window)
{
	gpsm_item_t *clip;

	open_tree(new_window);
	clip = add_track(gpsm_root(), "clip");
	g_assert_cmpint(clipboard_copy(clip, 0, 1000), ==, 0);
	test_menu(CONTEXT_MENU, GROUP_ROW);
	test_menu(CONTEXT_MENU, TRACK_ROW);
	test_menu(MAIN_MENU, GROUP_ROW);
	test_menu(MAIN_MENU, TRACK_ROW);

	/* Nothing to add from. */
	clipboard_empty();
	fill_tree();
	g_assert_false(choose(open_menu(CONTEXT_MENU, GROUP_ROW, GROUP_ROW),
			      "Add Clipboard"));
	/* The keyboard goes on from the same row. */
	g_assert_true(GTK_IS_TREE_EXPANDER(gtk_window_get_focus(window)));
	g_assert_false(choose(open_menu(CONTEXT_MENU, GROUP_ROW, GROUP_ROW),
			      "Link Selected Here"));
	/* A group into one that is in it. */
	g_assert_true(choose(open_menu(CONTEXT_MENU, SONG_ROW, GROUP_ROW),
			     "Copy Selected Here"));
	expect_tree("Song(band(a b Song(band(a b) solo)) solo) Other(x)");
}

static void test_stereo(GtkWindow *new_window)
{
	gpsm_swfile_t *left, *right;

	open_tree(new_window);
	fill_tree();
	g_assert_true(choose(open_menu(CONTEXT_MENU, X_ROW, GROUP_ROW),
			     "Add Stereo Track"));
	left = gpsm_find_swfile_label(gpsm_root(), NULL, "left");
	right = gpsm_find_swfile_label(gpsm_root(), NULL, "right");
	g_assert_true(gpsm_swfile_position(left)
		      == (float)FILTER_PIPEPOS_LEFT);
	g_assert_true(gpsm_swfile_position(right)
		      == (float)FILTER_PIPEPOS_RIGHT);
}

static void fill_track(gpsm_item_t *track, float value)
{
	swfd_t fd = sw_open(gpsm_swfile_filename(track), O_RDWR);
	SAMPLE samples[1000];
	guint i;

	for (i = 0; i < G_N_ELEMENTS(samples); i++) {
		samples[i] = value;
	}
	g_assert_cmpint(sw_write(fd, samples, sizeof(samples)), ==,
			sizeof(samples));
	sw_close(fd);
}

static void expect_audio(gpsm_item_t *track, float value)
{
	swfd_t fd = sw_open(gpsm_swfile_filename(track), O_RDONLY);
	SAMPLE samples[1000];
	guint i;

	g_assert_cmpint(sw_read(fd, samples, sizeof(samples)), ==,
			sizeof(samples));
	sw_close(fd);
	for (i = 0; i < G_N_ELEMENTS(samples); i++) {
		g_assert_cmpfloat(samples[i], ==, value);
	}
}

/* Flatten deletes the original, so it must keep the audio of each track. */
static void test_flatten(GtkWindow *new_window)
{
	static const char *labels[] = { "a", "b", "x", "solo" };
	gpsm_item_t *track;
	guint i;

	open_tree(new_window);
	fill_tree();
	for (i = 0; i < G_N_ELEMENTS(labels); i++) {
		fill_track((gpsm_item_t *)gpsm_find_swfile_label(
			gpsm_root(), NULL, labels[i]), i + 1);
	}
	g_assert_true(choose(open_menu(CONTEXT_MENU, GROUP_ROW, GROUP_ROW),
			     "Add Group"));
	/* The new group is where solo was. */
	g_assert_true(choose(open_menu(CONTEXT_MENU, X_ROW + 1, TRACK_ROW),
			     "Copy Selected Here"));
	expect_tree("Song(band(a b Unnamed group(x)) solo) Other(x)");
	g_assert_true(gtk_widget_get_sensitive(find_button(
		open_menu(CONTEXT_MENU, SONG_ROW, SONG_ROW), "Add Group")));
	g_assert_true(choose(gtk_widget_get_last_child(GTK_WIDGET(tree)),
			     "Flatten"));
	expect_tree("Flattened COW copy of Song(Track 0 Track 1 Track 2"
		    " Track 3) Other(x)");
	track = gpsm_grp_first(gpsm_grp_first(gpsm_root()));
	for (i = 0; i < G_N_ELEMENTS(labels); i++) {
		expect_audio(track, i + 1);
		track = gpsm_grp_next(gpsm_item_parent(track), track);
	}

	/* A track that covers the next one. */
	fill_tree();
	track = (gpsm_item_t *)gpsm_find_swfile_label(gpsm_root(), NULL, "b");
	track->hposition = 999;
	track->vposition = 0;
	g_assert_true(choose(open_menu(CONTEXT_MENU, GROUP_ROW, GROUP_ROW),
			     "Flatten"));
	ui_save_png(window, "tree-flatten-overlap.png");
	click("_Close");
	expect_tree(TREE);
}

static void right_click(double x_pos, double y_pos)
{
	GListModel *controllers = gtk_widget_observe_controllers(
		GTK_WIDGET(view));
	guint i;

	for (i = 0; i < g_list_model_get_n_items(controllers); i++) {
		gpointer controller = g_list_model_get_item(controllers, i);

		if (GTK_IS_GESTURE_CLICK(controller)
		    && gtk_gesture_single_get_button(controller) == 3) {
			g_signal_emit_by_name(controller, "pressed", 1,
					      x_pos, y_pos);
		}
		g_object_unref(controller);
	}
	g_object_unref(controllers);
}

/* A right click works on its row, and does not select it. */
static void test_right_click(GtkWindow *new_window)
{
	GtkWidget *row;
	graphene_point_t point;

	open_tree(new_window);
	fill_tree();
	gtk_selection_model_select_item(rows, X_ROW, TRUE);
	focus_row(TRACK_ROW);
	/* Creates the widgets, and gives them a place. */
	ui_save_png(window, "tree-actions.png");
	row = gtk_window_get_focus(window);
	g_assert_true(gtk_widget_compute_point(row, GTK_WIDGET(view),
		&GRAPHENE_POINT_INIT(1, gtk_widget_get_height(row) / 2),
		&point));
	focus_row(X_ROW);

	/* Below the last row there is no item. */
	right_click(point.x, gtk_widget_get_height(GTK_WIDGET(view)) - 5);
	g_assert_false(GTK_IS_POPOVER(gtk_widget_get_last_child(
		GTK_WIDGET(tree))));

	right_click(point.x, point.y);
	g_assert_true(gtk_selection_model_is_selected(rows, X_ROW));
	g_assert_true(choose(gtk_widget_get_last_child(GTK_WIDGET(tree)),
			     "Delete"));
	expect_tree("Song(band(a b)) Other(x) [deleted](solo)");
}

static gboolean time_is_over(gpointer over)
{
	return *(gboolean *)over;
}

static void set_over(gpointer over)
{
	*(gboolean *)over = TRUE;
}

/* Lets the window draw several frames. */
static void draw_frames(void)
{
	gboolean over = FALSE;

	g_timeout_add_once(300, set_over, &over);
	ui_wait_until(time_is_over, &over);
}

/* The keys for the menu and its item may both come before a frame is drawn. The
 * keyboard then goes on from the row that takes the place of the old one. */
static void test_before_frame(GtkWindow *new_window)
{
	static const char *removing[] = {
		"Delete", "Merge with Parent", "Flatten"
	};
	GlameItem *focused;
	guint i;

	open_tree(new_window);
	for (i = 0; i < G_N_ELEMENTS(removing); i++) {
		g_test_message("%s", removing[i]);
		fill_tree();
		draw_frames();
		g_assert_true(choose(open_menu(CONTEXT_MENU, GROUP_ROW,
					       GROUP_ROW), removing[i]));
		draw_frames();
		g_assert_true(GTK_IS_TREE_EXPANDER(
			gtk_window_get_focus(window)));
		focused = glame_tree_get_focused(tree);
		g_assert_cmpstr(gpsm_item_label(glame_item_get_gpsm(focused)),
				==, "solo");
		g_object_unref(focused);
	}

	/* No row is left. */
	while (gpsm_grp_nritems(gpsm_root())) {
		gpsm_item_destroy(gpsm_grp_first(gpsm_root()));
	}
	draw_frames();
	g_assert_false(GTK_IS_TREE_EXPANDER(gtk_window_get_focus(window)));
}

/* An operation between cut and paste may move the item, or free it. */
static void test_cut(GtkWindow *new_window)
{
	open_tree(new_window);
	fill_tree();
	gtk_selection_model_select_item(rows, TRACK_ROW, TRUE);
	glame_tree_cut(tree);
	g_assert_true(choose(open_menu(CONTEXT_MENU, TRACK_ROW, TRACK_ROW),
			     "Delete"));
	expect_tree("Song(band(a b)) Other(x) [deleted](solo)");
	gtk_selection_model_select_item(rows, SONG_ROW, TRUE);
	glame_tree_paste(tree, GLAME_PLACE_INTO);
	expect_tree("Song(band(a b) solo) Other(x) [deleted]()");

	fill_tree();
	gtk_selection_model_select_item(rows, GROUP_ROW + 1, TRUE);
	glame_tree_cut(tree);
	g_assert_true(choose(open_menu(CONTEXT_MENU, GROUP_ROW, GROUP_ROW),
			     "Flatten"));
	gtk_selection_model_select_item(rows, SONG_ROW, TRUE);
	glame_tree_paste(tree, GLAME_PLACE_INTO);
	expect_tree("Song(Flattened COW copy of band(Track 0 Track 1) solo)"
		    " Other(x)");
}

/* What the main menu has for the whole swapfile. */
static void test_swapfile(GtkWindow *new_window)
{
	static const char *not_special[] = {
		"Properties…", "Flatten"
	};
	GtkWidget *popover;
	gpsm_item_t *track;
	long filename;
	swfd_t fd;
	guint i;

	open_tree(new_window);
	fill_tree();
	g_assert_false(choose(open_menu(MAIN_MENU, X_ROW, X_ROW),
			      "Empty [deleted]…"));
	g_assert_true(choose(open_menu(MAIN_MENU, X_ROW, X_ROW), "Sync"));

	track = (gpsm_item_t *)gpsm_find_swfile_label(gpsm_root(), NULL, "a");
	filename = gpsm_swfile_filename(track);
	g_assert_true(choose(open_menu(MAIN_MENU, GROUP_ROW, GROUP_ROW),
			     "Delete"));
	g_assert_true(choose(open_menu(MAIN_MENU, X_ROW - 3, X_ROW - 3),
			     "New Project"));
	expect_tree("Song(solo) Other(x) New project() [deleted](band(a b))");

	/* [deleted] is the last row. */
	i = g_list_model_get_n_items(G_LIST_MODEL(rows)) - 1;
	popover = open_menu(CONTEXT_MENU, X_ROW - 3, i);
	g_assert_false(gtk_widget_get_sensitive(find_button(popover,
							    not_special[0])));
	g_assert_false(choose(popover, not_special[1]));
	/* A copy would also have its name. */
	g_assert_false(choose(open_menu(CONTEXT_MENU, i, 0),
			      "Copy Selected Here"));

	/* What is in it is deleted already. */
	gtk_tree_list_row_set_expanded(g_list_model_get_item(
		G_LIST_MODEL(rows), i), TRUE);
	g_assert_false(choose(open_menu(CONTEXT_MENU, i + 1, i + 1),
			      "Delete"));

	g_assert_true(choose(open_menu(CONTEXT_MENU, i, i), "Delete"));
	click("_Cancel");
	expect_tree("Song(solo) Other(x) New project() [deleted](band(a b))");
	g_assert_true(choose(open_menu(MAIN_MENU, i, i), "Empty [deleted]…"));
	ui_save_png(window, "tree-empty-deleted.png");
	click("_Empty");
	expect_tree("Song(solo) Other(x) New project()");
	fd = sw_open(filename, O_RDONLY);
	g_assert_cmpint(fd, ==, -1);
}

/* Each menu, with its sections, has every access key only once. */
static void expect_unique_keys(GMenuModel *menu, GString *keys)
{
	int i;

	for (i = 0; i < g_menu_model_get_n_items(menu); i++) {
		GMenuModel *section = g_menu_model_get_item_link(menu, i,
			G_MENU_LINK_SECTION);
		GMenuModel *submenu = g_menu_model_get_item_link(menu, i,
			G_MENU_LINK_SUBMENU);
		const char *key;
		char *label;

		if (section) {
			expect_unique_keys(section, keys);
			g_object_unref(section);
			continue;
		}
		g_assert_true(g_menu_model_get_item_attribute(menu, i,
			G_MENU_ATTRIBUTE_LABEL, "s", &label));
		key = strchr(label, '_');
		g_assert_nonnull(key);
		g_test_message("%s", label);
		g_assert_null(strchr(keys->str, g_ascii_tolower(key[1])));
		g_string_append_c(keys, g_ascii_tolower(key[1]));
		g_free(label);
		if (submenu) {
			GString *own = g_string_new(NULL);

			expect_unique_keys(submenu, own);
			g_string_free(own, TRUE);
			g_object_unref(submenu);
		}
	}
}

static void test_access_keys(GtkWindow *new_window)
{
	GString *keys = g_string_new(NULL);

	open_tree(new_window);
	expect_unique_keys(gtk_menu_button_get_menu_model(menu_button), keys);
	g_assert_cmpuint(keys->len, >, 0);
	g_string_free(keys, TRUE);
}

static void test_reset(GtkWindow *new_window)
{
	gpsm_item_t *track;

	open_tree(new_window);
	fill_tree();
	g_assert_true(choose(open_menu(CONTEXT_MENU, TRACK_ROW, TRACK_ROW),
			     "Track Reset…"));
	ui_save_png(window, "tree-reset.png");
	click("_Cancel");
	track = (gpsm_item_t *)gpsm_find_swfile_label(gpsm_root(), NULL,
						      "solo");
	g_assert_cmpint(gpsm_item_hsize(track), ==, 1000);

	g_assert_true(choose(open_menu(CONTEXT_MENU, TRACK_ROW, TRACK_ROW),
			     "Track Reset…"));
	click("_Reset");
	track = (gpsm_item_t *)gpsm_find_swfile_label(gpsm_root(), NULL,
						      "solo");
	g_assert_cmpint(gpsm_item_hsize(track), ==, 0);

	/* The track goes away while GLAME asks. */
	g_assert_true(choose(open_menu(CONTEXT_MENU, TRACK_ROW, TRACK_ROW),
			     "Track Reset…"));
	gpsm_item_destroy(track);
	click("_Reset");
	expect_tree("Song(band(a b)) Other(x)");
}

static gboolean is_low(gpointer widget)
{
	return gtk_widget_get_height(widget) < 400;
}

/* Does what Enter does in the dialog, and waits until that was handled. */
static void press_enter(void)
{
	AdwDialog *dialog = get_dialog();

	g_object_add_weak_pointer(G_OBJECT(dialog), (gpointer *)&dialog);
	g_assert_true(gtk_widget_activate(gtk_window_get_focus(window)));
	ui_wait_until(is_finalized, &dialog);
}

/* libadwaita picks another focus there, but Enter must still cancel. */
static void test_low_window(GtkWindow *new_window)
{
	open_tree(new_window);
	fill_tree();
	gtk_window_set_default_size(window, 800, 340);
	ui_wait_until(is_low, window);

	g_assert_true(choose(open_menu(CONTEXT_MENU, TRACK_ROW, TRACK_ROW),
			     "Track Reset…"));
	ui_save_png(window, "tree-reset-low.png");
	press_enter();
	g_assert_cmpint(gpsm_item_hsize(gpsm_find_swfile_label(
		gpsm_root(), NULL, "solo")), ==, 1000);

	g_assert_true(choose(open_menu(CONTEXT_MENU, TRACK_ROW, TRACK_ROW),
			     "Delete"));
	g_assert_true(choose(open_menu(MAIN_MENU, X_ROW - 1, X_ROW - 1),
			     "Empty [deleted]…"));
	ui_save_png(window, "tree-empty-deleted-low.png");
	press_enter();
	expect_tree("Song(band(a b)) Other(x) [deleted](solo)");
}

static gpointer get_field(const char *name)
{
	return get_child(get_dialog(), G_OBJECT_TYPE(get_dialog()), name);
}

static void open_properties(guint position)
{
	g_assert_true(choose(open_menu(CONTEXT_MENU, X_ROW, position),
			     "Properties…"));
}

static void expect_track(gpsm_item_t *track, const char *label,
			 int samplerate, float position)
{
	g_assert_cmpstr(gpsm_item_label(track), ==, label);
	g_assert_cmpint(gpsm_swfile_samplerate(track), ==, samplerate);
	g_assert_cmpfloat(gpsm_swfile_position(track), ==, position);
}

static void test_properties(GtkWindow *new_window)
{
	static const char *refused[] = { "", " ", GPSM_GRP_DELETED_LABEL };
	gpsm_item_t *track;
	guint i;

	open_tree(new_window);
	fill_tree();
	open_properties(GROUP_ROW);
	g_assert_false(gtk_widget_get_visible(get_field("samplerate")));
	g_assert_false(gtk_widget_get_visible(get_field("position_row")));
	ui_save_png(window, "properties-group.png");
	for (i = 0; i < G_N_ELEMENTS(refused); i++) {
		gtk_editable_set_text(get_field("name"), refused[i]);
		g_assert_false(gtk_widget_get_sensitive(get_field("apply")));
	}
	gtk_editable_set_text(get_field("name"), " brass ");
	click("_Apply");
	expect_tree("Song(brass(a b) solo) Other(x)");

	/* Values that the widgets do not show exactly stay as they are. */
	track = (gpsm_item_t *)gpsm_find_swfile_label(gpsm_root(), NULL,
						      "solo");
	gpsm_swfile_set((gpsm_swfile_t *)track, 1000000, -1.57f);
	open_properties(TRACK_ROW);
	g_assert_cmpfloat(adw_spin_row_get_value(get_field("samplerate")), ==,
			  1000000);
	ui_save_png(window, "properties-track.png");
	click("_Apply");
	expect_track(track, "solo", 1000000, -1.57f);

	open_properties(TRACK_ROW);
	gtk_range_set_value(get_field("position"), FILTER_PIPEPOS_RIGHT);
	click("_Apply");
	expect_track(track, "solo", 1000000, FILTER_PIPEPOS_RIGHT);

	open_properties(TRACK_ROW);
	gtk_editable_set_text(get_field("name"), "voice");
	/* The user has typed it, but not left the field. */
	gtk_editable_set_text(get_field("samplerate"), "8000");
	click("_Apply");
	expect_track(track, "voice", 8000, FILTER_PIPEPOS_RIGHT);

	open_properties(TRACK_ROW);
	gtk_editable_set_text(get_field("name"), "other");
	click("_Cancel");
	expect_track(track, "voice", 8000, FILTER_PIPEPOS_RIGHT);

	open_properties(TRACK_ROW);
	gpsm_item_destroy(track);
	click("_Apply");
	expect_tree("Song(brass(a b)) Other(x)");
}

void add_tests(void)
{
	ui_add_test("/tree-actions/operations", test_operations);
	ui_add_test("/tree-actions/stereo", test_stereo);
	ui_add_test("/tree-actions/flatten", test_flatten);
	ui_add_test("/tree-actions/right-click", test_right_click);
	ui_add_test("/tree-actions/before-frame", test_before_frame);
	ui_add_test("/tree-actions/swapfile", test_swapfile);
	ui_add_test("/tree-actions/cut", test_cut);
	ui_add_test("/tree-actions/access-keys", test_access_keys);
	ui_add_test("/tree-actions/reset", test_reset);
	ui_add_test("/tree-actions/low-window", test_low_window);
	ui_add_test("/tree-actions/properties", test_properties);
}
