/* The main window shows the project tree and follows its changes.
 *
 * Each test starts the application with an empty swapfile. */

#include "glame_item.h"
#include "glame_swapfile_page.h"
#include "glame_tree.h"
#include "glame_window.h"
#include "gpsm.h"
#include "swapfile.h"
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

/* Moving items. A real pointer is not possible here, so these functions emit the
 * signals of the event controllers.
 */

static gpointer get_controller(GType type)
{
	GListModel *controllers = gtk_widget_observe_controllers(
		GTK_WIDGET(view));
	gpointer found = NULL;
	guint i;

	for (i = 0; i < g_list_model_get_n_items(controllers) && !found; i++) {
		gpointer controller = g_list_model_get_item(controllers, i);

		if (G_TYPE_CHECK_INSTANCE_TYPE(controller, type)) {
			found = controller;
		}
		/* The view keeps it. */
		g_object_unref(controller);
	}
	g_object_unref(controllers);
	g_assert_nonnull(found);

	return found;
}

static gboolean shows_row(GtkWidget *widget, GtkTreeListRow *row)
{
	GtkWidget *child;

	if (GTK_IS_TREE_EXPANDER(widget)) {
		return gtk_tree_expander_get_list_row(
			GTK_TREE_EXPANDER(widget)) == row;
	}
	for (child = gtk_widget_get_first_child(widget); child;
	     child = gtk_widget_get_next_sibling(child)) {
		if (shows_row(child, row)) {
			return TRUE;
		}
	}

	return FALSE;
}

/* Returns the widget of a row, or the list itself for -1. */
static GtkWidget *row_widget(int position)
{
	GtkWidget *list = gtk_widget_get_last_child(GTK_WIDGET(view));
	GtkWidget *child;

	while (!GTK_IS_LIST_BASE(list)) {
		list = gtk_widget_get_prev_sibling(list);
	}
	if (position < 0) {
		return list;
	}
	for (child = gtk_widget_get_first_child(list);
	     child && !shows_row(child, get_row(position));
	     child = gtk_widget_get_next_sibling(child)) {
	}
	g_assert_nonnull(child);

	return child;
}

/* A point in the row, where part goes from 0.0 at the top to 1.0. */
static graphene_point_t row_point(int position, double part)
{
	GtkWidget *widget = row_widget(position);
	graphene_point_t point;

	g_assert_true(gtk_widget_compute_point(widget, GTK_WIDGET(view),
		&GRAPHENE_POINT_INIT(gtk_widget_get_width(widget) / 2,
				     gtk_widget_get_height(widget) * part),
		&point));

	return point;
}

static GdkContentProvider *start_drag(int position, double part)
{
	graphene_point_t point = row_point(position, part);
	GdkContentProvider *content = NULL;

	g_signal_emit_by_name(get_controller(GTK_TYPE_DRAG_SOURCE), "prepare",
			      (double)point.x, (double)point.y, &content);

	return content;
}

/* Drags one row to a point of another, and drops it there. Returns if that was
 * allowed. Before the drop, the row must have the CSS class, or no such class
 * if it is NULL. */
static gboolean drag_row(GtkWindow *window, guint from, int to, double part,
			 const char *css_class)
{
	static const char *classes[] = {
		"drop-before", "drop-into", "drop-after"
	};
	GtkDropTarget *drop = get_controller(GTK_TYPE_DROP_TARGET);
	GtkDragSource *source = get_controller(GTK_TYPE_DRAG_SOURCE);
	GValue value = G_VALUE_INIT;
	GdkContentProvider *content;
	GdkDragAction action = 0;
	graphene_point_t point;
	gboolean moved = FALSE;
	GtkWidget *widget;
	guint i;

	/* The rows need their positions. */
	ui_save_png(window, "tree-drag.png");
	content = start_drag(from, 0.5);
	g_assert_nonnull(content);
	g_value_init(&value, GLAME_TYPE_ITEM);
	g_assert_true(gdk_content_provider_get_value(content, &value, NULL));

	point = row_point(to, part);
	widget = row_widget(to);
	g_signal_emit_by_name(drop, "motion", (double)point.x,
			      (double)point.y, &action);
	for (i = 0; i < G_N_ELEMENTS(classes); i++) {
		g_assert_true(gtk_widget_has_css_class(widget, classes[i])
			      == (g_strcmp0(classes[i], css_class) == 0));
	}
	ui_save_png(window, css_class ? "tree-drag-allowed.png"
		    : "tree-drag-refused.png");

	g_signal_emit_by_name(drop, "drop", &value, (double)point.x,
			      (double)point.y, &moved);
	/* The pointer shows the same answer before. */
	g_assert_cmpint(action, ==, moved ? GDK_ACTION_MOVE : 0);
	g_signal_emit_by_name(source, "drag-end", NULL, FALSE);
	g_value_unset(&value);
	g_object_unref(content);

	return moved;
}

static void write_samples(gpsm_item_t *track)
{
	float samples[] = { 0.1, -0.2, 0.3 };
	swfd_t fd = sw_open(gpsm_swfile_filename(track), O_RDWR);

	g_assert_cmpint(sw_write(fd, samples, sizeof(samples)), ==,
			sizeof(samples));
	sw_close(fd);
	gpsm_invalidate_swapfile(gpsm_swfile_filename(track));
}

static void expect_samples(gpsm_item_t *track)
{
	float expected[] = { 0.1, -0.2, 0.3 }, samples[4];
	swfd_t fd = sw_open(gpsm_swfile_filename(track), O_RDONLY);
	gssize size = sw_read(fd, samples, sizeof(samples));

	sw_close(fd);
	g_assert_cmpmem(samples, size, expected, sizeof(expected));
	g_assert_cmpint(gpsm_item_hsize(track), ==, 3);
}

/* The labels in the group, with those of its groups in brackets. */
static void append_labels(gpsm_grp_t *group, GString *labels)
{
	gpsm_item_t *item;

	gpsm_grp_foreach_item(group, item) {
		g_string_append_printf(labels, " %s", gpsm_item_label(item));
		if (GPSM_ITEM_IS_GRP(item)) {
			g_string_append(labels, " (");
			append_labels((gpsm_grp_t *)item, labels);
			g_string_append(labels, " )");
		}
	}
}

static void expect_tree(const char *expected)
{
	GString *labels = g_string_new(NULL);

	append_labels(gpsm_root(), labels);
	g_assert_cmpstr(labels->str, ==, expected);
	g_string_free(labels, TRUE);
}

/* Shows these rows, and returns the track "left":
 * 0 Song, 1 Guitar, 2 left, 3 right, 4 Voice, 5 Other, 6 [deleted] */
static gpsm_item_t *make_tree(void)
{
	gpsm_grp_t *song, *guitar;
	gpsm_item_t *left;

	clear_root();
	song = add_group(gpsm_root(), "Song", 0);
	guitar = add_group(song, "Guitar", 0);
	left = add_track(guitar, "left", 0);
	write_samples(left);
	add_track(guitar, "right", 1);
	add_track(song, "Voice", 2);
	add_group(gpsm_root(), "Other", 3);
	add_group(gpsm_root(), GPSM_GRP_DELETED_LABEL,
		  GPSM_GRP_DELETED_VPOS);
	expand(0);
	expand(1);

	return left;
}

static const char *whole_tree =
	" Song ( Guitar ( left right ) Voice ) Other ( ) [deleted] ( )";

/* Shows the rows 0 Song, 1 [deleted], 2 Other. */
static void make_nested_special(void)
{
	clear_root();
	add_group(add_group(gpsm_root(), "Song", 0), GPSM_GRP_DELETED_LABEL,
		  0);
	add_group(gpsm_root(), "Other", 1);
	expand(0);
}

static const char *nested_special = " Song ( [deleted] ( ) ) Other ( )";

static void test_drag(GtkWindow *window)
{
	static const struct {
		guint from;
		int to;
		double part;
		const char *css_class, *tree;
	} allowed[] = {
		/* Into groups. */
		{ 2, 5, 0.5, "drop-into",
		  " Song ( Guitar ( right ) Voice ) Other ( left )"
		  " [deleted] ( )" },
		{ 2, 0, 0.5, "drop-into",
		  " Song ( Guitar ( right ) Voice left ) Other ( )"
		  " [deleted] ( )" },
		{ 1, 5, 0.5, "drop-into",
		  " Song ( Voice ) Other ( Guitar ( left right ) )"
		  " [deleted] ( )" },
		{ 0, 5, 0.5, "drop-into",
		  " Other ( Song ( Guitar ( left right ) Voice ) )"
		  " [deleted] ( )" },
		/* The special groups have no place beside them. */
		{ 2, 6, 0.1, "drop-into",
		  " Song ( Guitar ( right ) Voice ) Other ( )"
		  " [deleted] ( left )" },
		/* Between rows. */
		{ 2, 4, 0.4, "drop-before",
		  " Song ( Guitar ( right ) left Voice ) Other ( )"
		  " [deleted] ( )" },
		{ 2, 3, 0.6, "drop-after",
		  " Song ( Guitar ( right left ) Voice ) Other ( )"
		  " [deleted] ( )" },
		{ 3, 2, 0.4, "drop-before",
		  " Song ( Guitar ( right left ) Voice ) Other ( )"
		  " [deleted] ( )" },
		{ 5, 0, 0.1, "drop-before",
		  " Other ( ) Song ( Guitar ( left right ) Voice )"
		  " [deleted] ( )" },
		{ 0, 5, 0.9, "drop-after",
		  " Other ( ) Song ( Guitar ( left right ) Voice )"
		  " [deleted] ( )" },
		/* Between an expanded group and its first child. */
		{ 4, 1, 0.9, "drop-after",
		  " Song ( Guitar ( Voice left right ) ) Other ( )"
		  " [deleted] ( )" },
		/* Below all rows. */
		{ 2, -1, 0.95, "drop-into",
		  " Song ( Guitar ( right ) Voice ) Other ( ) left"
		  " [deleted] ( )" },
	};
	static const struct {
		guint from;
		int to;
		double part;
	} refused[] = {
		/* Into itself or its children. */
		{ 0, 0, 0.5 }, { 0, 1, 0.5 }, { 0, 4, 0.4 }, { 1, 3, 0.6 },
		/* Where it already is. */
		{ 2, 2, 0.4 }, { 2, 2, 0.6 }, { 2, 3, 0.4 }, { 3, 1, 0.5 },
		{ 5, -1, 0.95 },
	};
	GdkContentProvider *content;
	GdkDragAction action = 0;
	graphene_point_t point;
	GtkDropTarget *drop;
	gpsm_item_t *left;
	gpsm_grp_t *other;
	guint i;

	open_tree(window);
	for (i = 0; i < G_N_ELEMENTS(allowed); i++) {
		left = make_tree();
		g_assert_true(drag_row(window, allowed[i].from, allowed[i].to,
				       allowed[i].part, allowed[i].css_class));
		expect_tree(allowed[i].tree);
		expect_samples(left);
	}
	/* The moved item stays selected. */
	g_assert_cmpstr(gpsm_item_label(left), ==, "left");
	g_assert_true(gtk_selection_model_is_selected(rows, 5));

	make_tree();
	for (i = 0; i < G_N_ELEMENTS(refused); i++) {
		g_assert_false(drag_row(window, refused[i].from, refused[i].to,
					refused[i].part, NULL));
		expect_tree(whole_tree);
	}
	/* The engine finds this one by its name. */
	g_assert_null(start_drag(6, 0.5));
	/* Below all rows. */
	g_assert_null(start_drag(-1, 0.95));

	/* The mark goes away with the pointer. */
	content = start_drag(2, 0.5);
	point = row_point(5, 0.5);
	drop = get_controller(GTK_TYPE_DROP_TARGET);
	g_signal_emit_by_name(drop, "motion", (double)point.x,
			      (double)point.y, &action);
	g_assert_true(gtk_widget_has_css_class(row_widget(5), "drop-into"));
	g_signal_emit_by_name(drop, "leave");
	g_assert_false(gtk_widget_has_css_class(row_widget(5), "drop-into"));
	g_signal_emit_by_name(get_controller(GTK_TYPE_DRAG_SOURCE),
			      "drag-end", NULL, FALSE);
	g_object_unref(content);

	/* Two side by side above another, so gpsm cannot insert there. */
	other = gpsm_find_grp_label(gpsm_root(), NULL, "Other");
	g_assert_cmpint(gpsm_item_place(other,
		(gpsm_item_t *)gpsm_newswfile("late"), 2, 0), ==, 0);
	g_assert_cmpint(gpsm_item_place(other,
		(gpsm_item_t *)gpsm_newswfile("later"), 3, 0), ==, 0);
	write_samples(add_track(other, "low", 1));
	g_assert_false(gpsm_grp_is_vbox(other) || gpsm_grp_is_hbox(other));
	g_assert_false(drag_row(window, 2, 5, 0.5, NULL));

	/* The engine also finds a special group inside of a project. */
	make_nested_special();
	g_assert_false(drag_row(window, 1, 2, 0.5, NULL));
	expect_tree(nested_special);

	clear_root();
}

static void press(guint position, const char *action)
{
	gtk_selection_model_select_item(rows, position, TRUE);
	gtk_widget_activate_action(GTK_WIDGET(tree), action, NULL);
}

static void test_paste(GtkWindow *window)
{
	static const struct {
		guint from, to;
		const char *action, *tree;
	} allowed[] = {
		{ 2, 5, "win.paste-into",
		  " Song ( Guitar ( right ) Voice ) Other ( left )"
		  " [deleted] ( )" },
		{ 2, 6, "win.paste-into",
		  " Song ( Guitar ( right ) Voice ) Other ( )"
		  " [deleted] ( left )" },
		/* For a track, after it. */
		{ 2, 4, "win.paste-into",
		  " Song ( Guitar ( right ) Voice left ) Other ( )"
		  " [deleted] ( )" },
		{ 5, 0, "win.paste-before",
		  " Other ( ) Song ( Guitar ( left right ) Voice )"
		  " [deleted] ( )" },
		/* After the group, although it is expanded. */
		{ 4, 0, "win.paste-after",
		  " Song ( Guitar ( left right ) ) Voice Other ( )"
		  " [deleted] ( )" },
	};
	static const struct {
		guint from, to;
		const char *action;
	} refused[] = {
		{ 0, 1, "win.paste-into" }, { 0, 0, "win.paste-into" },
		{ 2, 3, "win.paste-before" }, { 2, 6, "win.paste-before" },
		{ 2, 6, "win.paste-after" }, { 6, 0, "win.paste-into" },
	};
	gpsm_item_t *left;
	guint i;

	open_tree(window);
	make_tree();
	/* Nothing is selected or cut yet. */
	gtk_widget_activate_action(GTK_WIDGET(tree), "win.cut", NULL);
	press(5, "win.paste-into");
	expect_tree(whole_tree);

	for (i = 0; i < G_N_ELEMENTS(refused); i++) {
		/* What was cut before may be pasted, so cut only this. */
		make_tree();
		press(refused[i].from, "win.cut");
		press(refused[i].to, refused[i].action);
		expect_tree(whole_tree);
	}

	for (i = 0; i < G_N_ELEMENTS(allowed); i++) {
		left = make_tree();
		press(allowed[i].from, "win.cut");
		expect_tree(whole_tree);
		press(allowed[i].to, allowed[i].action);
		expect_tree(allowed[i].tree);
		expect_samples(left);
		/* Only once. */
		press(0, "win.paste-into");
		expect_tree(allowed[i].tree);
	}

	/* The engine finds this one by its name. */
	make_nested_special();
	press(1, "win.cut");
	press(2, "win.paste-into");
	expect_tree(nested_special);

	/* The item goes away meanwhile. */
	left = make_tree();
	press(2, "win.cut");
	gpsm_item_destroy(left);
	press(4, "win.paste-into");
	expect_tree(" Song ( Guitar ( right ) Voice ) Other ( )"
		    " [deleted] ( )");
	clear_root();
}

/* Runs what the window does for a key that the focused widget leaves to it. */
static void press_key(GtkWindow *window, guint key, GdkModifierType modifiers)
{
	GListModel *controllers = gtk_widget_observe_controllers(
		GTK_WIDGET(window));
	GtkShortcutTrigger *trigger = gtk_keyval_trigger_new(key, modifiers);
	guint i, j, n_found = 0;

	for (i = 0; i < g_list_model_get_n_items(controllers); i++) {
		GListModel *shortcuts = g_list_model_get_item(controllers, i);

		for (j = 0; GTK_IS_SHORTCUT_CONTROLLER(shortcuts)
		     && j < g_list_model_get_n_items(shortcuts); j++) {
			GtkShortcut *shortcut = g_list_model_get_item(
				shortcuts, j);

			if (gtk_shortcut_trigger_equal(trigger,
				gtk_shortcut_get_trigger(shortcut))) {
				gtk_shortcut_action_activate(
					gtk_shortcut_get_action(shortcut), 0,
					GTK_WIDGET(window), NULL);
				n_found++;
			}
			g_object_unref(shortcut);
		}
		g_object_unref(shortcuts);
	}
	g_assert_cmpuint(n_found, ==, 1);
	g_object_unref(trigger);
	g_object_unref(controllers);
}

static gboolean no_dialog(gpointer window)
{
	return !adw_application_window_get_visible_dialog(window);
}

static void test_keys(GtkWindow *window)
{
	static const struct {
		guint key;
		GdkModifierType modifiers;
		const char *tree;
	} pastes[] = {
		{ GDK_KEY_v, GDK_CONTROL_MASK,
		  " Song ( Guitar ( right ) Voice left ) Other ( )"
		  " [deleted] ( )" },
		{ GDK_KEY_v, GDK_CONTROL_MASK | GDK_SHIFT_MASK,
		  " left Song ( Guitar ( right ) Voice ) Other ( )"
		  " [deleted] ( )" },
		{ GDK_KEY_v, GDK_CONTROL_MASK | GDK_ALT_MASK,
		  " Song ( Guitar ( right ) Voice ) left Other ( )"
		  " [deleted] ( )" },
	};
	AdwDialog *dialog;
	GtkWidget *text;
	guint i;

	open_tree(window);
	for (i = 0; i < G_N_ELEMENTS(pastes); i++) {
		make_tree();
		gtk_selection_model_select_item(rows, 2, TRUE);
		press_key(window, GDK_KEY_x, GDK_CONTROL_MASK);

		/* The keys do not disturb the user in a text field. */
		text = start_rename(0);
		gtk_editable_set_text(GTK_EDITABLE(text), "New");
		press_key(window, pastes[i].key, pastes[i].modifiers);
		expect_tree(whole_tree);
		g_assert_true(gtk_window_get_focus(window) == text);
		g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(text)), ==,
				"New");
		press_escape(text);

		/* Nor behind a dialog. */
		dialog = adw_dialog_new();
		adw_dialog_present(dialog, GTK_WIDGET(window));
		press_key(window, pastes[i].key, pastes[i].modifiers);
		expect_tree(whole_tree);
		adw_dialog_force_close(dialog);
		ui_wait_until(no_dialog, window);

		gtk_selection_model_select_item(rows, 0, TRUE);
		press_key(window, pastes[i].key, pastes[i].modifiers);
		expect_tree(pastes[i].tree);
	}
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
	ui_add_test("/tree/drag", test_drag);
	ui_add_test("/tree/paste", test_paste);
	ui_add_test("/tree/keys", test_keys);
	ui_add_test("/tree/many", test_many);
	g_test_add_func("/tree/open-many-prepare", start_clock);
	ui_add_test("/tree/open-many", test_open_many);
}
