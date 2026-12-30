/* The import dialog shows files and imports them, while the window reacts.
 *
 * Each test starts the application. The first one creates the swapfile. The
 * linker replaces import_file() for the interface, see below. */

#include <unistd.h>
#include "glame_import.h"
#include "glame_swapfile_page.h"
#include "glame_tree.h"
#include "glame_window.h"
#include "glplugin.h"
#include "import.h"
#include "swapfile.h"
#include "ui_test.h"

#define RATE 8000
#define FRAMES 4000

static GtkWindow *window;
static GlameTree *tree;

static gpointer get_child(gpointer widget, GType type, const char *name)
{
	return gtk_widget_get_template_child(widget, type, name);
}


/*
 * An import that takes as long as the test needs
 */

/* While set, the import of long.wav stays at one half. Atomic. */
static int hold;

gpsm_grp_t *__real_import_file(const char *filename, int rate,
			       import_level_t level,
			       import_progress_t progress, void *data,
			       const char **message);
gpsm_grp_t *__wrap_import_file(const char *filename, int rate,
			       import_level_t level,
			       import_progress_t progress, void *data,
			       const char **message);

gpsm_grp_t *__wrap_import_file(const char *filename, int rate,
			       import_level_t level,
			       import_progress_t progress, void *data,
			       const char **message)
{
	while (g_str_has_suffix(filename, "long.wav")
	       && g_atomic_int_get(&hold)) {
		if (progress(0.5, data)) {
			*message = NULL;
			return NULL;
		}
		g_usleep(1000);
	}

	return __real_import_file(filename, rate, level, progress, data,
				  message);
}


/*
 * Files
 */

static void append_ints(GByteArray *bytes, int size, const guint32 *values,
			int count)
{
	int i;

	for (i = 0; i < count; i++) {
		guint32 value = GUINT32_TO_LE(values[i]);

		g_byte_array_append(bytes, (guint8 *)&value, size);
	}
}

/* A stereo WAV file with 16 bits. All samples of a channel are the same. The
 * header announces the number of frames, which may be more than there are. */
static void write_wav(const char *name, guint32 announced, int frames,
		      gint16 left, gint16 right)
{
	const guint32 size = 4 * announced;
	const gint16 frame[] = { GINT16_TO_LE(left), GINT16_TO_LE(right) };
	GByteArray *bytes = g_byte_array_new();

	g_byte_array_append(bytes, (const guint8 *)"RIFF", 4);
	append_ints(bytes, 4, (const guint32[]){ 36 + size }, 1);
	g_byte_array_append(bytes, (const guint8 *)"WAVEfmt ", 8);
	append_ints(bytes, 4, (const guint32[]){ 16 }, 1);
	append_ints(bytes, 2, (const guint32[]){ 1, 2 }, 2);
	append_ints(bytes, 4, (const guint32[]){ RATE, 4 * RATE }, 2);
	append_ints(bytes, 2, (const guint32[]){ 4, 16 }, 2);
	g_byte_array_append(bytes, (const guint8 *)"data", 4);
	append_ints(bytes, 4, &size, 1);
	while (frames-- > 0) {
		g_byte_array_append(bytes, (const guint8 *)frame, 4);
	}
	g_assert_true(g_file_set_contents(name, (char *)bytes->data,
					  bytes->len, NULL));
	g_byte_array_unref(bytes);
}

static int count_swapfiles(void)
{
	SWDIR *dir = sw_opendir();
	int count = 0;

	while (sw_readdir(dir) != -1) {
		count++;
	}
	sw_closedir(dir);

	return count;
}


/*
 * The window and the dialog
 */

static gboolean is_open(gpointer page)
{
	return glame_swapfile_page_state(page) == GLAME_SWAPFILE_OPEN;
}

/* Goes to the home directory of the test, where it writes its files. */
static void open_window(GtkWindow *new_window)
{
	gpointer page = get_child(new_window, GLAME_TYPE_WINDOW,
				  "swapfile_page");

	window = new_window;
	tree = get_child(window, GLAME_TYPE_WINDOW, "tree");
	g_assert_cmpint(chdir(g_get_home_dir()), ==, 0);
	if (glame_swapfile_page_state(page) == GLAME_SWAPFILE_WELCOME) {
		gtk_widget_activate_action(page, "swapfile.create", NULL);
	}
	ui_wait_until(is_open, page);
	while (gpsm_grp_nritems(gpsm_root())) {
		gpsm_item_destroy(gpsm_grp_first(gpsm_root()));
	}
}

static AdwDialog *get_dialog(void)
{
	return adw_application_window_get_visible_dialog(
		ADW_APPLICATION_WINDOW(window));
}

static gpointer dialog_child(const char *name)
{
	return get_child(get_dialog(), GLAME_TYPE_IMPORT, name);
}

static gboolean is_closed(gpointer data)
{
	return get_dialog() == NULL;
}

static gboolean is_idle(gpointer data)
{
	return !gtk_widget_get_visible(dialog_child("progress"));
}

static gboolean is_done(gpointer data)
{
	return is_closed(NULL) || is_idle(NULL);
}

static GListModel *file_list(const char *const *names)
{
	GListStore *files = g_list_store_new(G_TYPE_FILE);

	for (; *names; names++) {
		GFile *file = g_file_new_for_commandline_arg(*names);

		g_list_store_append(files, file);
		g_object_unref(file);
	}

	return G_LIST_MODEL(files);
}

/* Drops files on the tree, as a file manager does. */
static gboolean drop_files(const char *const *names)
{
	GListModel *controllers = gtk_widget_observe_controllers(
		GTK_WIDGET(tree));
	GListModel *files = file_list(names);
	GSList *list = NULL;
	GValue value = G_VALUE_INIT;
	gboolean accepted = FALSE;
	guint i;

	for (i = 0; i < g_list_model_get_n_items(files); i++) {
		list = g_slist_append(list, g_list_model_get_item(files, i));
	}
	g_value_init(&value, GDK_TYPE_FILE_LIST);
	g_value_take_boxed(&value, gdk_file_list_new_from_list(list));
	for (i = 0; i < g_list_model_get_n_items(controllers); i++) {
		GObject *controller = g_list_model_get_item(controllers, i);

		if (GTK_IS_DROP_TARGET(controller)) {
			g_signal_emit_by_name(controller, "drop", &value,
					      10.0, 10.0, &accepted);
		}
		g_object_unref(controller);
	}
	g_value_unset(&value);
	g_slist_free_full(list, g_object_unref);
	g_object_unref(files);
	g_object_unref(controllers);

	return accepted;
}

static void open_dialog(const char *const *names)
{
	g_assert_true(drop_files(names));
	g_assert_nonnull(get_dialog());
	ui_wait_until(is_idle, NULL);
}

#define OPEN_DIALOG(...) \
	open_dialog((const char *const []){ __VA_ARGS__, NULL })

static void activate(const char *action)
{
	g_assert_true(gtk_widget_activate_action(GTK_WIDGET(get_dialog()),
						 action, NULL));
}

static void append_rows(GtkWidget *widget, GString *text)
{
	GtkWidget *child;

	if (ADW_IS_ACTION_ROW(widget)) {
		g_string_append_printf(text, "%s: %s\n",
			adw_preferences_row_get_title(
				ADW_PREFERENCES_ROW(widget)),
			adw_action_row_get_subtitle(ADW_ACTION_ROW(widget)));
		return;
	}
	for (child = gtk_widget_get_first_child(widget); child;
	     child = gtk_widget_get_next_sibling(child)) {
		append_rows(child, text);
	}
}

static void expect_rows(const char *expected)
{
	GString *text = g_string_new(NULL);

	append_rows(dialog_child("files_group"), text);
	g_assert_cmpstr(text->str, ==, expected);
	g_string_free(text, TRUE);
}

static void expect_ready(gboolean ready)
{
	g_assert_cmpint(gtk_widget_is_sensitive(dialog_child("import_button")),
			==, ready);
	g_assert_cmpstr(gtk_button_get_label(dialog_child("cancel_button")),
			==, ready ? "_Cancel" : "_Close");
}


/*
 * The imported items
 */

/* The groups from top to bottom, separated by spaces. */
static void expect_groups(gpsm_grp_t *parent, const char *expected)
{
	GString *labels = g_string_new(NULL);
	gpsm_item_t *item;

	gpsm_grp_foreach_item(parent, item) {
		g_string_append_printf(labels, "%s%s", labels->len ? " " : "",
				       gpsm_item_label(item));
	}
	g_assert_cmpstr(labels->str, ==, expected);
	g_string_free(labels, TRUE);
}

static void expect_track(gpsm_item_t *track, int rate, long frames,
			 double value)
{
	SAMPLE sample = 0.0;
	swfd_t fd;

	g_assert_cmpint(gpsm_swfile_samplerate(track), ==, rate);
	g_assert_cmpint(gpsm_item_hsize(track), ==, frames);
	fd = sw_open(gpsm_swfile_filename(track), O_RDONLY);
	sw_lseek(fd, frames / 2 * sizeof(sample), SEEK_SET);
	g_assert_cmpint(sw_read(fd, &sample, sizeof(sample)), ==, sizeof(sample));
	sw_close(fd);
	g_assert_cmpfloat_with_epsilon(sample, value, 0.01);
}

static void expect_tracks(gpsm_item_t *grp, int rate, long frames,
			  double left, double right)
{
	gpsm_item_t *first = gpsm_grp_first(grp);

	g_assert_cmpint(gpsm_grp_nritems(grp), ==, 2);
	expect_track(first, rate, frames, left);
	expect_track(gpsm_grp_next(grp, first), rate, frames, right);
}


/*
 * Tests
 */

static gboolean is_import_focused(void)
{
	GtkWidget *focus = gtk_window_get_focus(window);

	return GTK_IS_BUTTON(focus) && gtk_widget_get_mapped(focus)
		&& g_strcmp0(gtk_actionable_get_action_name(
			GTK_ACTIONABLE(focus)), "win.import") == 0;
}

static void press_tab(void)
{
	g_signal_emit_by_name(window, "move-focus", GTK_DIR_TAB_FORWARD);
}

static void test_one_file(GtkWindow *new_window)
{
	GtkWidget *focus;

	open_window(new_window);
	/* The page without projects shows the focus, from the start and after
	 * a round through the window. */
	g_assert_true(is_import_focused());
	ui_save_png(window, "import-none.png");
	press_tab();
	g_assert_false(is_import_focused());
	press_tab();
	g_assert_true(is_import_focused());
	write_wav("a & b.wav", FRAMES, FRAMES, 8192, -16384);
	OPEN_DIALOG("a & b.wav");
	expect_rows("a & b.wav: wave, 8000 Hz, 2 channels, 0.5 s\n");
	expect_ready(TRUE);
	ui_save_png(window, "import-one.png");

	/* One dialog at a time. */
	g_assert_false(drop_files((const char *const []){ "b", NULL }));

	activate("import.measure");
	g_assert_false(is_idle(NULL));
	ui_wait_until(is_idle, NULL);
	expect_rows("a & b.wav: wave, 8000 Hz, 2 channels, 0.5 s\n"
		    "RMS 0.5000, DC offset -0.5000\n");
	ui_save_png(window, "import-level.png");

	activate("import.start");
	ui_wait_until(is_closed, NULL);
	expect_groups(gpsm_root(), "a & b.wav");
	expect_tracks(gpsm_grp_first(gpsm_root()), RATE, FRAMES, 0.25, -0.5);
	ui_save_png(window, "import-done.png");

	/* The keyboard goes on from the new project. */
	focus = gtk_window_get_focus(window);
	g_assert_nonnull(focus);
	g_assert_true(gtk_widget_get_mapped(focus));
	g_assert_true(gtk_widget_is_ancestor(focus, GTK_WIDGET(tree)));

	/* And from the button again when the project is gone. */
	gpsm_item_destroy(gpsm_grp_first(gpsm_root()));
	g_assert_true(is_import_focused());
}

static void test_options(GtkWindow *new_window)
{
	gboolean have_resample = plugin_get("Resample") != NULL;
	gpsm_item_t *grp;

	open_window(new_window);
	write_wav("a.wav", FRAMES, FRAMES, 8192, -16384);
	OPEN_DIALOG("a.wav");
	adw_switch_row_set_active(dialog_child("normalize"), TRUE);
	g_assert_cmpint(gtk_widget_is_sensitive(dialog_child("resample")), ==,
			have_resample);
	if (have_resample) {
		adw_expander_row_set_enable_expansion(dialog_child("resample"),
						      TRUE);
		adw_spin_row_set_value(dialog_child("rate"), 2 * RATE);
	}
	ui_save_png(window, "import-options.png");
	activate("import.start");
	ui_wait_until(is_closed, NULL);

	grp = gpsm_grp_first(gpsm_root());
	if (!have_resample) {
		expect_tracks(grp, RATE, FRAMES, 0.5, -1.0);
		return;
	}
	/* The filter overshoots at the ends, so only the ratio is known. */
	g_assert_cmpint(gpsm_swfile_samplerate(gpsm_grp_first(grp)), ==,
			2 * RATE);
	g_assert_cmpint(gpsm_item_hsize(grp), ==, 2 * FRAMES);
}

/* Some files are broken. The others are imported, and the dialog tells what is
 * wrong with these. */
static void test_broken(GtkWindow *new_window)
{
	open_window(new_window);
	write_wav("one.wav", FRAMES, FRAMES, 0, 0);
	write_wav("gone.wav", FRAMES, FRAMES, 0, 0);
	write_wav("two.wav", FRAMES, FRAMES, 0, 0);
	g_assert_true(g_file_set_contents("text.txt", "Not audio", -1, NULL));
	OPEN_DIALOG("one.wav", "text.txt", "missing.wav", "gone.wav",
		    "http://example.org/far.wav", "two.wav");
	expect_ready(TRUE);
	/* It breaks between the information and the import. */
	g_assert_cmpint(unlink("gone.wav"), ==, 0);
	activate("import.start");
	ui_wait_until(is_done, NULL);
	g_assert_nonnull(get_dialog());
	ui_save_png(window, "import-broken.png");
	expect_rows("one.wav: wave, 8000 Hz, 2 channels, 0.5 s\n"
		    "text.txt: Unknown or unsupported file format\n"
		    "missing.wav: No such file or directory\n"
		    "gone.wav: wave, 8000 Hz, 2 channels, 0.5 s\n"
		    "No such file or directory\n"
		    "http://example.org/far.wav: "
		    "Only files on this computer can be imported\n"
		    "two.wav: wave, 8000 Hz, 2 channels, 0.5 s\n");
	expect_ready(FALSE);
	expect_groups(gpsm_root(), "one.wav two.wav");
	activate("import.cancel");
	ui_wait_until(is_closed, NULL);
}

static void test_unsupported(GtkWindow *new_window)
{
	open_window(new_window);
	g_assert_true(g_file_set_contents("text.txt", "Not audio", -1, NULL));
	OPEN_DIALOG("text.txt");
	expect_rows("text.txt: Unknown or unsupported file format\n");
	expect_ready(FALSE);
	ui_save_png(window, "import-unsupported.png");
	activate("import.cancel");
	ui_wait_until(is_closed, NULL);
	expect_groups(gpsm_root(), "");
}

/* A part of the file is missing. */
static void test_damaged(GtkWindow *new_window)
{
	open_window(new_window);
	write_wav("cut.wav", 2 * FRAMES, FRAMES, 0, 0);
	OPEN_DIALOG("cut.wav");
	activate("import.start");
	ui_wait_until(is_done, NULL);
	g_assert_nonnull(get_dialog());
	ui_save_png(window, "import-damaged.png");
	expect_rows("cut.wav: wave, 8000 Hz, 2 channels, 1.0 s\n"
		    "The file is damaged or incomplete, "
		    "some audio is missing\n");
	expect_groups(gpsm_root(), "cut.wav");
	activate("import.cancel");
	ui_wait_until(is_closed, NULL);
}

static gboolean one_imported(gpointer data)
{
	return gpsm_grp_nritems(gpsm_root()) == 1;
}

static void test_cancel(GtkWindow *new_window)
{
	int files;

	open_window(new_window);
	write_wav("short.wav", FRAMES, FRAMES, 0, 0);
	write_wav("long.wav", FRAMES, FRAMES, 8192, 8192);
	OPEN_DIALOG("short.wav", "long.wav", "short.wav");
	files = count_swapfiles();

	/* The first file stays, the others are not imported. */
	g_atomic_int_set(&hold, 1);
	activate("import.start");
	ui_wait_until(one_imported, NULL);
	activate("import.cancel");
	g_assert_nonnull(get_dialog());
	ui_wait_until(is_done, NULL);
	g_assert_nonnull(get_dialog());
	ui_save_png(window, "import-cancelled.png");
	expect_groups(gpsm_root(), "short.wav");
	g_assert_cmpint(count_swapfiles(), ==, files + 2);

	/* The other work can be cancelled too, and both be started again. */
	activate("import.measure");
	activate("import.cancel");
	ui_wait_until(is_idle, NULL);
	g_atomic_int_set(&hold, 0);
	expect_ready(TRUE);
	activate("import.start");
	ui_wait_until(is_closed, NULL);
	expect_groups(gpsm_root(), "short.wav long.wav short.wav");
}

static gboolean count_tick(gpointer ticks)
{
	return ++*(int *)ticks < 10 ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
}

static gboolean ten_ticks(gpointer ticks)
{
	return *(int *)ticks == 10;
}

static gboolean is_moving(gpointer progress)
{
	return gtk_progress_bar_get_fraction(progress) > 0.0;
}

/* The window goes on drawing during a long import. */
static void test_responsive(GtkWindow *new_window)
{
	int ticks = 0;

	open_window(new_window);
	write_wav("long.wav", FRAMES, FRAMES, 8192, 8192);
	OPEN_DIALOG("long.wav");
	adw_switch_row_set_active(dialog_child("normalize"), TRUE);
	g_atomic_int_set(&hold, 1);
	activate("import.start");
	g_timeout_add(5, count_tick, &ticks);
	ui_wait_until(ten_ticks, &ticks);
	ui_wait_until(is_moving, dialog_child("progress"));
	/* This waits until the window is drawn. */
	ui_save_png(window, "import-running.png");
	g_assert_nonnull(get_dialog());
	g_assert_false(is_idle(NULL));
	expect_groups(gpsm_root(), "");
	g_atomic_int_set(&hold, 0);
	ui_wait_until(is_closed, NULL);
	expect_tracks(gpsm_grp_first(gpsm_root()), RATE, FRAMES, 1.0, 1.0);
}

/* Closing the window during an import cancels it, and closes only the dialog
 * the next time. */
static void test_close_window(GtkWindow *new_window)
{
	open_window(new_window);
	write_wav("long.wav", FRAMES, FRAMES, 8192, 8192);
	OPEN_DIALOG("long.wav");
	g_atomic_int_set(&hold, 1);
	activate("import.start");
	gtk_window_close(window);
	g_assert_nonnull(get_dialog());
	ui_wait_until(is_done, NULL);
	g_assert_nonnull(get_dialog());
	expect_groups(gpsm_root(), "");
	gtk_window_close(window);
	ui_wait_until(is_closed, NULL);
}

/* The dialog goes away with everything during an import. */
static void test_drop_dialog(GtkWindow *new_window)
{
	open_window(new_window);
	OPEN_DIALOG("long.wav");
	g_atomic_int_set(&hold, 1);
	activate("import.start");
	adw_dialog_force_close(get_dialog());
	g_assert_null(get_dialog());
}

/* GLAME would find the tracks of the import before in the swapfile. */
static void test_nothing_left(GtkWindow *new_window)
{
	gpointer page = get_child(new_window, GLAME_TYPE_WINDOW,
				  "swapfile_page");

	g_atomic_int_set(&hold, 0);
	ui_wait_until(is_open, page);
	expect_groups(gpsm_root(), "");
}

static void expand(GtkSelectionModel *rows, guint position)
{
	GtkTreeListRow *row = g_list_model_get_item(G_LIST_MODEL(rows),
						    position);

	gtk_tree_list_row_set_expanded(row, TRUE);
	g_object_unref(row);
}

static void test_group(GtkWindow *new_window)
{
	const char *names[] = { "a.wav", NULL };
	gpsm_grp_t *group, *other;
	GtkSelectionModel *rows;
	GListModel *files;
	GlameItem *target;

	open_window(new_window);
	rows = gtk_column_view_get_model(get_child(tree, GLAME_TYPE_TREE,
						   "view"));
	write_wav("a.wav", FRAMES, FRAMES, 0, 0);
	files = file_list(names);
	group = gpsm_newgrp("group");
	gpsm_item_place(gpsm_root(), (gpsm_item_t *)group, 0, 0);
	other = gpsm_newgrp(GPSM_GRP_DELETED_LABEL);
	gpsm_item_place(gpsm_root(), (gpsm_item_t *)other, 0,
			GPSM_GRP_DELETED_VPOS);

	g_assert_null(glame_tree_get_group(tree));
	gtk_selection_model_select_item(rows, 1, TRUE);
	g_assert_null(glame_tree_get_group(tree));
	gtk_selection_model_select_item(rows, 0, TRUE);
	target = glame_tree_get_group(tree);
	g_assert_true(glame_item_get_gpsm(target) == (gpsm_item_t *)group);

	/* Twice, at the end of the group. */
	adw_dialog_present(ADW_DIALOG(glame_import_new(files, target)),
			   GTK_WIDGET(window));
	ui_wait_until(is_idle, NULL);
	activate("import.start");
	ui_wait_until(is_closed, NULL);
	adw_dialog_present(ADW_DIALOG(glame_import_new(files, target)),
			   GTK_WIDGET(window));
	ui_wait_until(is_idle, NULL);
	activate("import.start");
	ui_wait_until(is_closed, NULL);
	expect_groups(group, "a.wav a.wav");
	expect_groups(gpsm_root(), "group " GPSM_GRP_DELETED_LABEL);

	/* A track is not a group. */
	expand(rows, 0);
	expand(rows, 1);
	gtk_selection_model_select_item(rows, 2, TRUE);
	g_assert_null(glame_tree_get_group(tree));

	/* The console deletes the group meanwhile. */
	adw_dialog_present(ADW_DIALOG(glame_import_new(files, target)),
			   GTK_WIDGET(window));
	ui_wait_until(is_idle, NULL);
	activate("import.start");
	gpsm_item_destroy((gpsm_item_t *)group);
	ui_wait_until(is_done, NULL);
	expect_rows("a.wav: wave, 8000 Hz, 2 channels, 0.5 s\n"
		    "The group for the import is gone\n");
	activate("import.cancel");
	ui_wait_until(is_closed, NULL);
	g_object_unref(target);
	g_object_unref(files);
}

/* The items in the root group with their rows, from top to bottom. */
static void expect_root(const char *expected)
{
	GString *text = g_string_new(NULL);
	gpsm_item_t *item;

	gpsm_grp_foreach_item(gpsm_root(), item) {
		g_string_append_printf(text, "%s%s@%li", text->len ? " " : "",
				       gpsm_item_label(item),
				       gpsm_item_vposition(item));
	}
	g_assert_cmpstr(text->str, ==, expected);
	g_string_free(text, TRUE);
}

/* Adds a group with this number of tracks to the root group. */
static gpsm_grp_t *add_group(const char *label, long vpos, int tracks)
{
	gpsm_grp_t *grp = gpsm_newgrp(label);
	int i;

	for (i = 0; i < tracks; i++) {
		g_assert_cmpint(gpsm_item_place(grp,
			(gpsm_item_t *)gpsm_newswfile("track"), 0, i), ==, 0);
	}
	g_assert_cmpint(gpsm_item_place(gpsm_root(), (gpsm_item_t *)grp, 0,
					vpos), ==, 0);

	return grp;
}

static void import_two(void)
{
	OPEN_DIALOG("b.wav", "c.wav");
	activate("import.start");
	ui_wait_until(is_closed, NULL);
}

static void move_first(gpsm_grp_t *grp)
{
	g_assert_cmpint(gpsm_item_place(grp, gpsm_grp_first(gpsm_root()), 0,
					gpsm_item_vsize(grp)), ==, 0);
}

/* New projects come above the special groups, which can still grow. */
static void test_special_groups(GtkWindow *new_window)
{
	gpsm_grp_t *deleted, *unrecognized;

	open_window(new_window);
	write_wav("b.wav", FRAMES, FRAMES, 0, 0);
	write_wav("c.wav", FRAMES, FRAMES, 0, 0);
	add_group("a", 0, 2);
	add_group("empty", 2, 0);
	deleted = add_group(GPSM_GRP_DELETED_LABEL, GPSM_GRP_DELETED_VPOS, 1);
	unrecognized = add_group(GPSM_GRP_UNRECOGNIZED_LABEL,
				 GPSM_GRP_UNRECOGNIZED_VPOS, 1);
	import_two();
	ui_save_png(window, "import-special.png");
	expect_root("a@0 empty@2 b.wav@3 c.wav@5 [deleted]@990000 "
			    "[unrecognized tracks]@1000000");
	move_first(deleted);
	move_first(unrecognized);
	expect_root("b.wav@3 c.wav@5 [deleted]@990000 "
			    "[unrecognized tracks]@1000000");

	/* An empty one also stays where it is. */
	gpsm_item_destroy((gpsm_item_t *)unrecognized);
	gpsm_item_destroy((gpsm_item_t *)deleted);
	deleted = add_group(GPSM_GRP_DELETED_LABEL, GPSM_GRP_DELETED_VPOS, 0);
	import_two();
	expect_root("b.wav@3 c.wav@5 b.wav@7 c.wav@9 "
			    "[deleted]@990000");

	/* One that is in the way moves down, even if it is empty. */
	gpsm_item_place(gpsm_root(), (gpsm_item_t *)deleted, 0, 11);
	import_two();
	expect_root("b.wav@3 c.wav@5 b.wav@7 c.wav@9 b.wav@11 "
			    "c.wav@13 [deleted]@15");
	move_first(deleted);
}

/* What is below a group makes room, also if that is no vbox or hbox. */
static void test_irregular_group(GtkWindow *new_window)
{
	const char *names[] = { "b.wav", NULL };
	const long hpos[] = { 0, 2 * FRAMES, 0 }, vpos[] = { 0, 0, 1 };
	gpsm_grp_t *grp;
	GlameItem *target;
	GListModel *files;
	int i;

	open_window(new_window);
	write_wav("b.wav", FRAMES, FRAMES, 0, 0);
	grp = add_group("irregular", 0, 0);
	for (i = 0; i < 3; i++) {
		gpsm_item_t *track = (gpsm_item_t *)gpsm_newswfile("track");

		gpsm_notify_swapfile_insert(gpsm_swfile_filename(track), 0,
					    2 * FRAMES);
		g_assert_cmpint(gpsm_item_place(grp, track, hpos[i], vpos[i]),
				==, 0);
	}
	g_assert_false(gpsm_grp_can_append(grp));
	add_group("below", 2, 1);

	gtk_selection_model_select_item(gtk_column_view_get_model(
		get_child(tree, GLAME_TYPE_TREE, "view")), 0, TRUE);
	target = glame_tree_get_group(tree);
	files = file_list(names);
	adw_dialog_present(ADW_DIALOG(glame_import_new(files, target)),
			   GTK_WIDGET(window));
	ui_wait_until(is_idle, NULL);
	activate("import.start");
	ui_wait_until(is_closed, NULL);
	g_assert_cmpint(gpsm_grp_nritems(grp), ==, 4);
	expect_root("irregular@0 below@4");
	g_object_unref(target);
	g_object_unref(files);
}

static GtkWindow *get_chooser(void)
{
	GListModel *toplevels = gtk_window_get_toplevels();
	GtkWindow *chooser = NULL;
	guint i;

	for (i = 0; i < g_list_model_get_n_items(toplevels); i++) {
		GtkWindow *toplevel = g_list_model_get_item(toplevels, i);

		if (g_str_equal(G_OBJECT_TYPE_NAME(toplevel),
				"GtkFileChooserDialog")) {
			chooser = toplevel;
		}
		g_object_unref(toplevel);
	}

	return chooser;
}

static gboolean no_chooser(gpointer data)
{
	return get_chooser() == NULL;
}

/* The menu entry asks for files. */
static void test_choose(GtkWindow *new_window)
{
	open_window(new_window);
	gtk_widget_activate_action(GTK_WIDGET(tree), "win.import-into-group",
				   NULL);
	g_assert_null(get_chooser());
	gtk_widget_activate_action(GTK_WIDGET(tree), "win.import", NULL);
	g_assert_nonnull(get_chooser());
	gtk_window_close(get_chooser());
	ui_wait_until(no_chooser, NULL);
	g_assert_null(get_dialog());
}

void add_tests(void)
{
	ui_add_test("/import/one-file", test_one_file);
	ui_add_test("/import/options", test_options);
	ui_add_test("/import/broken", test_broken);
	ui_add_test("/import/unsupported", test_unsupported);
	ui_add_test("/import/damaged", test_damaged);
	ui_add_test("/import/cancel", test_cancel);
	ui_add_test("/import/responsive", test_responsive);
	ui_add_test("/import/group", test_group);
	ui_add_test("/import/special-groups", test_special_groups);
	ui_add_test("/import/irregular-group", test_irregular_group);
	ui_add_test("/import/choose", test_choose);
	ui_add_test("/import/close-window", test_close_window);
	ui_add_test("/import/drop-dialog", test_drop_dialog);
	ui_add_test("/import/nothing-left", test_nothing_left);
}
