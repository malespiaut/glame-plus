/* The export dialog writes files, and leaves old ones alone if it fails.
 *
 * Each test starts the application. The first one creates the swapfile. */

#include <glib/gstdio.h>
#include <string.h>
#include <unistd.h>
#include "export.h"
#include "glame_export.h"
#include "glame_swapfile_page.h"
#include "glame_tree.h"
#include "glame_window.h"
#include "glconfig.h"
#include "import.h"
#include "swapfile.h"
#include "ui_test.h"

#define RATE 8000
#define FRAMES 4000
#define LONG_FRAMES 20000000
#define OLD_TEXT "This file must survive."

static gpsm_grp_t *project;

static gpointer get_child(gpointer widget, GType type, const char *name)
{
	return gtk_widget_get_template_child(widget, type, name);
}

static gpointer get_row(gpointer dialog, const char *name)
{
	return get_child(dialog, GLAME_TYPE_EXPORT, name);
}

static char *home_path(const char *name)
{
	return g_build_filename(g_get_home_dir(), name, NULL);
}


/* The project.
 */

static gboolean is_open(gpointer page)
{
	return glame_swapfile_page_state(page) == GLAME_SWAPFILE_OPEN;
}

/* The tracks have different samples: a ramp up and a ramp down. */
static float sample_at(int track, long pos)
{
	float value = (float)(pos % FRAMES) / FRAMES - 0.5;

	return track == 0 ? value : -value;
}

static void add_track(gpsm_grp_t *group, int track, long frames)
{
	gpsm_swfile_t *swfile = gpsm_newswfile("track");
	SAMPLE *samples = g_new(SAMPLE, frames);
	swfd_t fd = sw_open(gpsm_swfile_filename(swfile), O_RDWR);
	long i;

	for (i = 0; i < frames; i++) {
		samples[i] = sample_at(track, i);
	}
	g_assert_cmpint(sw_write(fd, samples, frames * SAMPLE_SIZE), ==,
			frames * SAMPLE_SIZE);
	sw_close(fd);
	g_free(samples);
	gpsm_invalidate_swapfile(gpsm_swfile_filename(swfile));
	gpsm_swfile_set(swfile, RATE, track == 0 ? FILTER_PIPEPOS_LEFT
			: FILTER_PIPEPOS_RIGHT);
	gpsm_item_place(group, (gpsm_item_t *)swfile, 0, track);
}

/* Replaces what is in the swapfile. */
static void open_project(GtkWindow *window, long left, long right)
{
	gpointer page = get_child(window, GLAME_TYPE_WINDOW, "swapfile_page");

	if (glame_swapfile_page_state(page) == GLAME_SWAPFILE_WELCOME) {
		gtk_widget_activate_action(page, "swapfile.create", NULL);
	}
	ui_wait_until(is_open, page);
	while (gpsm_grp_nritems(gpsm_root())) {
		gpsm_item_destroy(gpsm_grp_first(gpsm_root()));
	}
	project = gpsm_newgrp("Song A/B");
	add_track(project, 0, left);
	add_track(project, 1, right);
	gpsm_item_place(gpsm_root(), (gpsm_item_t *)project, 0, 0);
}


/* The dialog.
 */

static gboolean is_closed(gpointer window)
{
	return !adw_application_window_get_visible_dialog(window);
}

static gpointer open_dialog(GtkWindow *window)
{
	GtkWidget *tree = get_child(window, GLAME_TYPE_WINDOW, "tree");
	GtkColumnView *view = get_child(tree, GLAME_TYPE_TREE, "view");
	AdwDialog *dialog;

	gtk_selection_model_select_item(gtk_column_view_get_model(view), 0,
					TRUE);
	gtk_widget_activate_action(GTK_WIDGET(window), "win.export", NULL);
	dialog = adw_application_window_get_visible_dialog(
		ADW_APPLICATION_WINDOW(window));
	g_assert_true(GLAME_IS_EXPORT(dialog));

	return dialog;
}

static const char *get_choice(gpointer dialog, const char *name)
{
	return gtk_string_object_get_string(
		adw_combo_row_get_selected_item(get_row(dialog, name)));
}

/* Returns FALSE if the row does not offer it. */
static gboolean choose(gpointer dialog, const char *name, const char *text)
{
	AdwComboRow *row = get_row(dialog, name);
	GListModel *model = adw_combo_row_get_model(row);
	guint i;

	for (i = 0; i < g_list_model_get_n_items(model); i++) {
		GtkStringObject *item = g_list_model_get_item(model, i);
		gboolean found = g_str_equal(
			gtk_string_object_get_string(item), text);

		g_object_unref(item);
		if (found) {
			adw_combo_row_set_selected(row, i);
			return TRUE;
		}
	}

	return FALSE;
}

static gboolean is_shown(gpointer dialog, const char *name)
{
	return gtk_widget_get_visible(get_row(dialog, name));
}

static void set_tag(gpointer dialog, const char *name, const char *text)
{
	gtk_editable_set_text(get_row(dialog, name), text);
}

static const char *get_tag(gpointer dialog, const char *name)
{
	return gtk_editable_get_text(get_row(dialog, name));
}

static gboolean has_error(gpointer dialog)
{
	return adw_banner_get_revealed(get_row(dialog, "banner"));
}

static void expect_error(gpointer dialog, const char *reason)
{
	ui_wait_until(has_error, dialog);
	g_assert_nonnull(strstr(adw_banner_get_title(
		get_row(dialog, "banner")), reason));
	g_assert_true(gtk_widget_get_sensitive(get_row(dialog, "page")));
}

static void run(gpointer dialog, const char *name)
{
	char *path = home_path(name);

	glame_export_run(dialog, path);
	g_free(path);
}

static gboolean has_progress(gpointer dialog)
{
	return gtk_progress_bar_get_fraction(get_row(dialog, "progress"))
		> 0.0;
}

static gboolean is_idle(gpointer dialog)
{
	return !is_shown(dialog, "progress");
}

static void close_dialog(gpointer dialog)
{
	g_assert_true(adw_dialog_close(dialog));
}


/* Files.
 */

static void write_old(const char *name)
{
	char *path = home_path(name);

	g_assert_true(g_file_set_contents(path, OLD_TEXT, -1, NULL));
	g_free(path);
}

static void expect_old(const char *name)
{
	char *path = home_path(name);
	char *contents;

	g_assert_true(g_file_get_contents(path, &contents, NULL, NULL));
	g_assert_cmpstr(contents, ==, OLD_TEXT);
	g_free(contents);
	g_free(path);
}

static gboolean no_temporary_file(gpointer data)
{
	GDir *dir = g_dir_open(g_get_home_dir(), 0, NULL);
	const char *name;
	gboolean found = FALSE;

	while ((name = g_dir_read_name(dir))) {
		found |= g_str_has_suffix(name, ".tmp");
	}
	g_dir_close(dir);

	return !found;
}

/* The file must have these tracks from start on, with silence at the end of a
 * short one. */
static void expect_samples(const char *name, long start, long frames,
			   const long *sizes, int n_tracks)
{
	char *path = home_path(name);
	const char *message;
	gpsm_grp_t *group = import_file(path, 0, IMPORT_KEEP_LEVEL,
					NULL, NULL, &message);
	SAMPLE *samples = g_new(SAMPLE, frames);
	gpsm_item_t *item;
	int track = 0;
	long i;

	g_assert_nonnull(group);
	g_assert_cmpint(gpsm_grp_nritems(group), ==, n_tracks);
	gpsm_grp_foreach_item(group, item) {
		swfd_t fd = sw_open(gpsm_swfile_filename(item), O_RDONLY);

		g_assert_cmpint(gpsm_swfile_samplerate(item), ==, RATE);
		g_assert_cmpint(gpsm_item_hsize(item), ==, frames);
		sw_read(fd, samples, frames * SAMPLE_SIZE);
		sw_close(fd);
		for (i = 0; i < frames; i++) {
			float expected = start + i < sizes[track]
				? sample_at(track, start + i) : 0.0;

			g_assert_cmpfloat_with_epsilon(samples[i], expected,
						       0.0001);
		}
		track++;
	}
	gpsm_item_destroy((gpsm_item_t *)group);
	g_free(samples);
	g_free(path);
}

static gboolean file_has(const char *name, const char *text)
{
	char *path = home_path(name);
	char *contents;
	gsize length;
	gboolean found;

	g_assert_true(g_file_get_contents(path, &contents, &length, NULL));
	found = memmem(contents, length, text, strlen(text)) != NULL;
	g_free(contents);
	g_free(path);

	return found;
}


/* The tests.
 */

static void test_wav(GtkWindow *window)
{
	static const long sizes[] = { FRAMES, FRAMES };
	gpointer dialog;

	open_project(window, FRAMES, FRAMES);
	dialog = open_dialog(window);
	g_assert_cmpstr(get_choice(dialog, "type"), ==, "wave (.wav)");
	g_assert_cmpstr(get_choice(dialog, "format"), ==, "16 bit signed");
	g_assert_false(is_shown(dialog, "tag_group"));
	ui_save_png(window, "export-wav.png");

	run(dialog, "song.wav");
	g_assert_false(gtk_widget_get_sensitive(get_row(dialog, "page")));
	g_assert_true(is_shown(dialog, "progress"));
	ui_wait_until(is_closed, window);
	expect_samples("song.wav", 0, FRAMES, sizes, 2);
}

/* Every type that the engine has, with every choice of the rows. */
static void test_choices(GtkWindow *window)
{
	const export_type_t *type;
	const export_compression_t *compression;
	gpointer dialog;
	int i, j;

	open_project(window, FRAMES, FRAMES);
	dialog = open_dialog(window);
	for (type = export_types(); type->name; type++) {
		char *text = g_strdup_printf("%s (.%s)", type->name,
					     type->extension);

		g_assert_true(choose(dialog, "type", text));
		g_free(text);
		g_assert_cmpint(is_shown(dialog, "format"), ==,
				type->nr_compressions > 0);
		g_assert_cmpint(is_shown(dialog, "tag_group"), ==,
				type->nr_compressions == 0);
		for (i = 0; i < type->nr_compressions; i++) {
			compression = &type->compressions[i];
			g_assert_true(choose(dialog, "compression",
					     compression->name));
			for (j = 0; export_formats[j].name; j++) {
				unsigned int bit = 1 << j;

				g_assert_cmpint(choose(dialog, "format",
						export_formats[j].name), ==,
					(compression->formats & bit) != 0);
				if (compression->formats & bit) {
					g_assert_cmpint(choose(dialog,
						"render", "Stereo"), ==,
						(compression->stereo_formats
						 & bit) != 0);
				}
			}
		}
	}
	close_dialog(dialog);
}

static void test_ogg(GtkWindow *window)
{
	gpointer dialog;

	open_project(window, FRAMES, FRAMES);
	dialog = open_dialog(window);
	if (!choose(dialog, "type", "ogg vorbis (.ogg)")) {
		close_dialog(dialog);
		g_test_skip("GLAME was built without Ogg Vorbis");
		return;
	}
	g_assert_cmpstr(get_tag(dialog, "tag_title"), ==, "Song A/B");
	g_assert_true(choose(dialog, "render", "Mono"));
	set_tag(dialog, "tag_artist", "J\303\274rgen \"X\"");
	set_tag(dialog, "tag_track", "7");
	ui_save_png(window, "export-ogg.png");

	/* An export that ends replaces the file. */
	write_old("song.ogg");
	run(dialog, "song.ogg");
	ui_wait_until(is_closed, window);
	g_assert_true(file_has("song.ogg", "OggS"));
	g_assert_true(file_has("song.ogg", "TITLE=Song A/B"));
	g_assert_true(file_has("song.ogg", "ARTIST=J\303\274rgen \"X\""));
	g_assert_true(file_has("song.ogg", "TRACK=7"));

	/* From the file, as after a restart. */
	glame_config_load();
	dialog = open_dialog(window);
	g_assert_cmpstr(get_choice(dialog, "type"), ==, "ogg vorbis (.ogg)");
	g_assert_cmpstr(get_choice(dialog, "render"), ==, "Mono");
	g_assert_cmpstr(get_tag(dialog, "tag_artist"), ==,
			"J\303\274rgen \"X\"");
	g_assert_cmpstr(get_tag(dialog, "tag_track"), ==, "");
	close_dialog(dialog);
}

static void test_mp3(GtkWindow *window)
{
	gpointer dialog;

	open_project(window, FRAMES, FRAMES);
	glame_config_set_long("export/mp3_bitrate", 13);
	glame_config_set_long("export/mp3_mode", 3);
	dialog = open_dialog(window);
	if (!choose(dialog, "type", "mp3 (.mp3)")) {
		close_dialog(dialog);
		g_test_skip("GLAME was built without MP3");
		return;
	}
	g_assert_false(is_shown(dialog, "render"));
	ui_save_png(window, "export-mp3.png");
	run(dialog, "song.mp3");
	ui_wait_until(is_closed, window);
	g_assert_true(file_has("song.mp3", "TAGSong A/B"));
}

static void test_cancel(GtkWindow *window)
{
	gpointer dialog;

	open_project(window, LONG_FRAMES, LONG_FRAMES);
	write_old("old.wav");
	dialog = open_dialog(window);
	choose(dialog, "type", "wave (.wav)");
	choose(dialog, "render", "Stereo");

	run(dialog, "old.wav");
	ui_wait_until(has_progress, dialog);
	gtk_widget_activate_action(dialog, "export.cancel", NULL);
	ui_wait_until(is_idle, dialog);
	expect_old("old.wav");
	g_assert_true(no_temporary_file(NULL));
	g_assert_false(is_closed(window));
	g_assert_false(has_error(dialog));

	/* Closing the dialog cancels, too. */
	run(dialog, "old.wav");
	ui_wait_until(has_progress, dialog);
	close_dialog(dialog);
	ui_wait_until(no_temporary_file, NULL);
	expect_old("old.wav");

	/* This one may end. */
	dialog = open_dialog(window);
	run(dialog, "long.wav");
	ui_wait_until(has_progress, dialog);
	ui_save_png(window, "export-progress.png");
	ui_wait_until(is_closed, window);
}

/* Everything is written, but the main loop does not know yet. */
static void test_cancel_late(GtkWindow *window)
{
	gpointer dialog;

	open_project(window, FRAMES, FRAMES);
	write_old("old.wav");
	dialog = open_dialog(window);
	run(dialog, "old.wav");
	g_usleep(G_USEC_PER_SEC / 2);
	gtk_widget_activate_action(dialog, "export.cancel", NULL);
	ui_wait_until(is_idle, dialog);
	expect_old("old.wav");
	g_assert_true(no_temporary_file(NULL));
	close_dialog(dialog);
}

static void test_errors(GtkWindow *window)
{
	char *locked = home_path("locked");
	gpointer dialog;

	open_project(window, FRAMES, FRAMES);
	dialog = open_dialog(window);
	g_assert_cmpint(g_mkdir(locked, 0500), ==, 0);

	/* Root may write anywhere but in /proc. */
	if (getuid() == 0) {
		glame_export_run(dialog, "/proc/song.wav");
		expect_error(dialog, "Cannot export");
	} else {
		run(dialog, "locked/song.wav");
		expect_error(dialog, g_strerror(EACCES));
	}
	ui_save_png(window, "export-error.png");

	/* The next try hides the error, and can work. */
	run(dialog, "after-error.wav");
	g_assert_false(has_error(dialog));
	ui_wait_until(is_closed, window);

	dialog = open_dialog(window);
	gpsm_item_destroy((gpsm_item_t *)project);
	run(dialog, "gone.wav");
	expect_error(dialog, "gone");
	close_dialog(dialog);
	g_free(locked);
}

/* The second track ends before the selection does. */
static void test_selection(GtkWindow *window)
{
	static const long sizes[] = { FRAMES, 1500 };
	GlameItem *item;
	gpointer dialog;

	open_project(window, sizes[0], sizes[1]);
	item = glame_item_get((gpsm_item_t *)project);
	dialog = g_object_ref_sink(glame_export_new(item, 1000, 2000));
	adw_dialog_present(dialog, GTK_WIDGET(window));
	g_assert_cmpstr(adw_dialog_get_title(dialog), ==, "Export Selection");
	choose(dialog, "type", "wave (.wav)");
	choose(dialog, "render", "Original");
	run(dialog, "selection.wav");
	ui_wait_until(is_closed, window);
	g_assert_cmpfloat(gtk_progress_bar_get_fraction(
		get_row(dialog, "progress")), ==, 1.0);
	expect_samples("selection.wav", 1000, 2000, sizes, 2);
	g_object_unref(dialog);

	/* After the end of the second one. */
	dialog = glame_export_new(item, 2000, 1000);
	adw_dialog_present(dialog, GTK_WIDGET(window));
	run(dialog, "selection.wav");
	ui_wait_until(is_closed, window);
	expect_samples("selection.wav", 2000, 1000, sizes, 2);
	g_object_unref(item);
}

static GtkWidget *find_text(GtkWidget *widget)
{
	GtkWidget *child, *found = NULL;

	if (GTK_IS_TEXT(widget) && gtk_widget_get_mapped(widget)) {
		return widget;
	}
	for (child = gtk_widget_get_first_child(widget); child && !found;
	     child = gtk_widget_get_next_sibling(child)) {
		found = find_text(child);
	}

	return found;
}

/* Finds the name field of the file dialog, a window of its own. */
static gboolean find_name(gpointer data)
{
	GListModel *windows = gtk_window_get_toplevels();
	GtkWidget **name = data;
	guint i;

	*name = NULL;
	for (i = 0; i < g_list_model_get_n_items(windows); i++) {
		GtkWidget *window = g_list_model_get_item(windows, i);

		if (g_str_equal(G_OBJECT_TYPE_NAME(window),
				"GtkFileChooserDialog")) {
			*name = find_text(window);
		}
		g_object_unref(window);
	}

	return *name != NULL;
}

static gboolean no_file_dialog(gpointer data)
{
	GtkWidget *name;

	return !find_name(&name);
}

static GtkWidget *open_file_dialog(gpointer dialog)
{
	GtkWidget *name;

	gtk_widget_activate_action(dialog, "export.save", NULL);
	ui_wait_until(find_name, &name);

	return name;
}

/* The type decides the extension of the name in the file dialog. */
static void test_file(GtkWindow *window)
{
	static const long sizes[] = { FRAMES, FRAMES };
	gpointer dialog;
	GtkWidget *name;

	open_project(window, FRAMES, FRAMES);
	glame_config_set_string("export/folder", g_get_home_dir());
	dialog = open_dialog(window);
	if (choose(dialog, "type", "mp3 (.mp3)")) {
		name = open_file_dialog(dialog);
		g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(name)), ==,
				"Song A-B.mp3");
		gtk_window_close(GTK_WINDOW(gtk_widget_get_root(name)));
		ui_wait_until(no_file_dialog, NULL);
	}

	choose(dialog, "type", "wave (.wav)");
	choose(dialog, "render", "Original");
	name = open_file_dialog(dialog);
	g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(name)), ==,
			"Song A-B.wav");
	ui_save_png(GTK_WINDOW(gtk_widget_get_root(name)), "export-file.png");
	gtk_widget_activate_default(name);
	ui_wait_until(is_closed, window);
	expect_samples("Song A-B.wav", 0, FRAMES, sizes, 2);
}

void add_tests(void)
{
	ui_add_test("/export/wav", test_wav);
	ui_add_test("/export/choices", test_choices);
	ui_add_test("/export/selection", test_selection);
	ui_add_test("/export/ogg", test_ogg);
	ui_add_test("/export/mp3", test_mp3);
	ui_add_test("/export/cancel", test_cancel);
	ui_add_test("/export/cancel-late", test_cancel_late);
	ui_add_test("/export/errors", test_errors);
	ui_add_test("/export/file", test_file);
}
