/* The dialog that applies a filter, with a fake filter and a fake audio
 * output. */

#include <math.h>
#include <string.h>
#include "audio_io.h"
#include "filter.h"
#include "glame_apply.h"
#include "glame_swapfile_page.h"
#include "glame_wave_view.h"
#include "glame_wave_window.h"
#include "glame_window.h"
#include "gpsm.h"
#include "swapfile.h"
#include "ui_test.h"

#define RATE 44100
#define FRAMES 6000
#define TRACKS 2
#define START 1000
#define LENGTH 3000


/* Fake plugins.
 */

/* What the output got last */
static float heard;

static void set_heard(float value)
{
	__atomic_store(&heard, &value, __ATOMIC_SEQ_CST);
}

static float get_heard(void)
{
	float value;

	__atomic_load(&heard, &value, __ATOMIC_SEQ_CST);

	return value;
}

static int fake_out_f(filter_t *n)
{
	filter_port_t *in = filterportdb_get_port(filter_portdb(n),
						  PORTNAME_IN);
	filter_pipe_t *pipe;
	filter_buffer_t *buf;
	gboolean open;

	FILTER_AFTER_INIT;

	do {
		FILTER_CHECK_STOP;
		open = FALSE;
		filterport_foreach_pipe(in, pipe) {
			if ((buf = sbuf_get(pipe))) {
				if (sbuf_size(buf) > 0) {
					set_heard(sbuf_buf(buf)[0]);
				}
				open = TRUE;
				sbuf_unref(buf);
			}
		}
		g_usleep(1000);
	} while (open);

	FILTER_BEFORE_STOPCLEANUP;
	FILTER_BEFORE_CLEANUP;
	FILTER_RETURN;
}

/* What "Fake Effect" does after it has multiplied by "factor" */
enum { PASS, HALVE, FAIL, BLOCK };

static int fake_effect_f(filter_t *n)
{
	filter_pipe_t *in = filterport_get_pipe(
		filterportdb_get_port(filter_portdb(n), PORTNAME_IN));
	filter_pipe_t *out = filterport_get_pipe(
		filterportdb_get_port(filter_portdb(n), PORTNAME_OUT));
	filter_param_t *mode = filterparamdb_get_param(filter_paramdb(n),
						       "mode");
	filter_param_t *factor = filterparamdb_get_param(filter_paramdb(n),
							 "factor");
	filter_buffer_t *buf;
	int size, i;

	FILTER_AFTER_INIT;

	while ((buf = sbuf_get(in))) {
		FILTER_CHECK_STOP;
		buf = sbuf_make_private(buf);
		size = sbuf_size(buf);
		for (i = 0; i < size; i++) {
			sbuf_buf(buf)[i] *= filterparam_val_double(factor);
		}
		if (filterparam_val_long(mode) == HALVE) {
			buf = sbuf_realloc(buf, size / 2);
		}
		sbuf_queue(out, buf);
		if (filterparam_val_long(mode) == FAIL) {
			FILTER_ERROR_STOP("fake error");
		}
		while (filterparam_val_long(mode) == BLOCK) {
			FILTER_CHECK_STOP;
			g_usleep(1000);
		}
	}

	FILTER_BEFORE_STOPCLEANUP;
	sbuf_queue(out, NULL);
	FILTER_BEFORE_CLEANUP;
	FILTER_RETURN;
}

static void add_port(filter_t *filter, const char *name, int flag)
{
	filterportdb_add_port(filter_portdb(filter), name,
			      FILTER_PORTTYPE_SAMPLE, flag, FILTERPORT_END);
}

static void add_plugin(filter_t *filter, const char *name, const char *label)
{
	plugin_t *plugin = plugin_add(name);

	filter->f = fake_effect_f;
	filter_register(filter, plugin);
	plugin_set(plugin, PLUGIN_CATEGORY, "Volume");
	plugin_set(plugin, PLUGIN_LABEL, label);
	plugin_set(plugin, PLUGIN_DESCRIPTION, "Only for this <test>");
}

static void add_plugins(void)
{
	filter_t *effect = filter_creat(NULL);

	aio_generic_register_output(plugin_get("audio_out"), "audio_out",
				    fake_out_f, "");
	if (plugin_get("fake_effect")) {
		filter_delete(effect);
		return;
	}
	add_port(effect, PORTNAME_IN, FILTER_PORTFLAG_INPUT);
	add_port(effect, PORTNAME_OUT, FILTER_PORTFLAG_OUTPUT);
	filterparamdb_add_param_long(filter_paramdb(effect), "mode",
				     FILTER_PARAMTYPE_LONG, PASS,
				     FILTERPARAM_END);
	filterparamdb_add_param_double(filter_paramdb(effect), "factor",
				       FILTER_PARAMTYPE_DOUBLE, 0.5,
				       FILTERPARAM_END);
	add_plugin(effect, "fake_effect", "Fake Effect");
	plugin_set(plugin_get("fake_effect"), PLUGIN_GUI_HELP_PATH,
		   "Fake Node");

	/* Only for two tracks */
	effect = filter_creat(NULL);
	add_port(effect, PORTNAME_IN, FILTER_PORTFLAG_INPUT);
	add_port(effect, "in2", FILTER_PORTFLAG_INPUT);
	add_port(effect, PORTNAME_OUT, FILTER_PORTFLAG_OUTPUT);
	add_port(effect, "out2", FILTER_PORTFLAG_OUTPUT);
	add_plugin(effect, "fake_stereo", "Fake Stereo");
}


/* The project.
 */

static GtkWindow *main_window;
static gpsm_grp_t *project;

static gpointer get_child(gpointer widget, GType type, const char *name)
{
	return gtk_widget_get_template_child(widget, type, name);
}

static gboolean is_open(gpointer page)
{
	return glame_swapfile_page_state(page) == GLAME_SWAPFILE_OPEN;
}

/* Exact as a float, also if halved */
static float sample_at(int track, long pos)
{
	return (track ? -1.0 : 1.0) * (pos % 512 + 1) / 1024;
}

static void add_track(gpsm_grp_t *group, int track)
{
	gpsm_swfile_t *swfile = gpsm_newswfile_with("track", RATE, 0.0);
	SAMPLE samples[FRAMES];
	swfd_t fd = sw_open(gpsm_swfile_filename(swfile), O_RDWR);
	long i;

	for (i = 0; i < FRAMES; i++) {
		samples[i] = sample_at(track, i);
	}
	g_assert_cmpint(sw_write(fd, samples, sizeof(samples)), ==,
			sizeof(samples));
	sw_close(fd);
	gpsm_invalidate_swapfile(gpsm_swfile_filename(swfile));
	g_assert_cmpint(gpsm_grp_append(group, (gpsm_item_t *)swfile), ==, 0);
}

/* The filter has changed its input to this many samples, from START on. The
 * wave has lost cut samples after that. */
static void expect_wave(long changed, long cut, double factor)
{
	SAMPLE samples[FRAMES];
	const long length = FRAMES - cut;
	gpsm_item_t *item;
	int track = 0;
	long i;

	gpsm_grp_foreach_item(project, item) {
		swfd_t fd = sw_open(gpsm_swfile_filename(item), O_RDONLY);

		g_assert_cmpint(gpsm_item_hsize(item), ==, length);
		g_assert_cmpint(sw_read(fd, samples, sizeof(samples)), ==,
				length * SAMPLE_SIZE);
		sw_close(fd);
		for (i = 0; i < length; i++) {
			const gboolean after = i >= START + changed;
			float expected = sample_at(track, after ? i + cut : i);

			if (i >= START && !after) {
				expected *= factor;
			}
			g_assert_cmpfloat(samples[i], ==, expected);
		}
		track++;
	}
}

static void expect_original(void)
{
	expect_wave(0, 0, 1.0);
	g_assert_false(gpsm_op_can_undo((gpsm_item_t *)project));
	g_assert_false(gpsm_op_can_redo((gpsm_item_t *)project));
}


/* Windows.
 */

static void settle(void)
{
	while (g_main_context_iteration(NULL, FALSE)) {
	}
}

static void activate(GtkWindow *window, const char *action)
{
	/* The window enables its actions later. */
	settle();
	gtk_widget_activate_action(GTK_WIDGET(window), action, NULL);
}

static gboolean is_mapped(gpointer widget)
{
	return gtk_widget_get_mapped(widget);
}

static GtkWindow *open_window(gpointer item)
{
	GtkWindow *window;

	glame_wave_window_open(GTK_WIDGET(main_window), item);
	window = gtk_application_get_windows(GTK_APPLICATION(
		g_application_get_default()))->data;
	g_assert_true(GLAME_IS_WAVE_WINDOW(window));
	ui_wait_until(is_mapped, window);
	glame_wave_view_set_selection(GLAME_WAVE_VIEW(
		gtk_scrolled_window_get_child(get_child(
			window, GLAME_TYPE_WAVE_WINDOW, "scrolled"))),
		START, LENGTH);

	return window;
}

/* Replaces what is in the swapfile. */
static GtkWindow *open_project(GtkWindow *window)
{
	gpointer page = get_child(window, GLAME_TYPE_WINDOW, "swapfile_page");
	int i;

	main_window = window;
	if (glame_swapfile_page_state(page) == GLAME_SWAPFILE_WELCOME) {
		gtk_widget_activate_action(page, "swapfile.create", NULL);
	}
	ui_wait_until(is_open, page);
	add_plugins();
	while (gpsm_grp_nritems(gpsm_root())) {
		gpsm_item_destroy(gpsm_grp_first(gpsm_root()));
	}
	project = gpsm_add_project("Song");
	for (i = 0; i < TRACKS; i++) {
		add_track(project, i);
	}

	return open_window(project);
}

static AdwDialog *get_dialog(gpointer window)
{
	return adw_application_window_get_visible_dialog(window);
}

static gboolean has_no_dialog(gpointer window)
{
	return !get_dialog(window);
}

static GtkWidget *open_dialog(GtkWindow *window)
{
	activate(window, "wave.apply-filter");
	g_assert_true(GLAME_IS_APPLY(get_dialog(window)));

	return GTK_WIDGET(get_dialog(window));
}

static gboolean can_edit(gpointer window)
{
	return glame_wave_window_can_run(window);
}


/* The dialog.
 */

static GtkWidget *find_button(GtkWidget *widget, const char *action)
{
	GtkWidget *child, *found = NULL;

	if (GTK_IS_BUTTON(widget)
	    && g_strcmp0(gtk_actionable_get_action_name(
				 GTK_ACTIONABLE(widget)), action) == 0) {
		return widget;
	}
	for (child = gtk_widget_get_first_child(widget); child && !found;
	     child = gtk_widget_get_next_sibling(child)) {
		found = find_button(child, action);
	}

	return found;
}

static gboolean is_enabled(GtkWidget *dialog, const char *action)
{
	return gtk_widget_is_sensitive(find_button(dialog, action));
}

static void click(GtkWidget *dialog, const char *action)
{
	g_assert_true(is_enabled(dialog, action));
	g_signal_emit_by_name(find_button(dialog, action), "clicked");
}

/* Finds a row by its title, or returns NULL. */
static GtkWidget *find_row(GtkWidget *widget, const char *title)
{
	GtkWidget *child, *found = NULL;

	if (ADW_IS_PREFERENCES_ROW(widget)
	    && g_str_equal(adw_preferences_row_get_title(
				   ADW_PREFERENCES_ROW(widget)), title)) {
		return widget;
	}
	for (child = gtk_widget_get_first_child(widget); child && !found;
	     child = gtk_widget_get_next_sibling(child)) {
		found = find_row(child, title);
	}

	return found;
}

static gboolean is_listed(GtkWidget *dialog, const char *title)
{
	GtkWidget *row = find_row(get_child(dialog, GLAME_TYPE_APPLY, "list"),
				  title);

	return row && gtk_widget_get_child_visible(row);
}

static void search(GtkWidget *dialog, const char *text)
{
	gtk_editable_set_text(get_child(dialog, GLAME_TYPE_APPLY, "search"),
			      text);
}

static void set_number(GtkWidget *dialog, const char *title, double value)
{
	adw_spin_row_set_value(ADW_SPIN_ROW(find_row(dialog, title)), value);
}

static void set_switch(GtkWidget *dialog, const char *name, gboolean active)
{
	adw_switch_row_set_active(get_child(dialog, GLAME_TYPE_APPLY, name),
				  active);
}

static const char *visible_page(GtkWidget *dialog)
{
	return adw_navigation_page_get_title(
		adw_navigation_view_get_visible_page(
			get_child(dialog, GLAME_TYPE_APPLY, "view")));
}

/* Opens the dialog and chooses the fake effect. */
static GtkWidget *open_effect(GtkWindow *window, int mode)
{
	GtkWidget *dialog = open_dialog(window);

	search(dialog, "fake eff");
	g_signal_emit_by_name(get_child(dialog, GLAME_TYPE_APPLY, "search"),
			      "activate");
	g_assert_cmpstr(visible_page(dialog), ==, "Fake Effect");
	set_number(dialog, "mode", mode);

	return dialog;
}

static gboolean is_idle(gpointer dialog)
{
	return is_enabled(dialog, "apply.apply");
}

static void expect_error(GtkWidget *dialog, const char *error)
{
	AdwBanner *banner = get_child(dialog, GLAME_TYPE_APPLY, "banner");

	g_assert_true(adw_banner_get_revealed(banner));
	if (!g_str_has_prefix(adw_banner_get_title(banner), error)) {
		g_error("Unexpected: %s", adw_banner_get_title(banner));
	}
}

static float expected_sound;

static gboolean is_heard(gpointer data)
{
	return fabsf(fabsf(get_heard()) - expected_sound) < 1e-6;
}

/* The output gets the sum of both tracks, which is silence. So the test hears
 * only one. */
static void expect_sound(float value)
{
	expected_sound = value;
	ui_wait_until(is_heard, NULL);
}

/* Closes the dialog with a button, and waits until nothing runs. */
static void cancel(GtkWindow *window)
{
	click(GTK_WIDGET(get_dialog(window)), "apply.cancel");
	ui_wait_until(has_no_dialog, window);
	ui_wait_until(can_edit, window);
}


/* Tests.
 */

static void test_list(GtkWindow *window)
{
	GtkWidget *dialog, *entry;
	GtkWindow *track;

	window = open_project(window);
	dialog = open_dialog(window);
	g_assert_true(is_listed(dialog, "Fake Effect"));
	g_assert_true(is_listed(dialog, "Fake Stereo"));
	g_assert_false(is_listed(dialog, "ping"));
	g_assert_true(ui_has_label(dialog, "Volume"));
	g_assert_false(ui_has_label(dialog, "Routing"));
	ui_save_png(window, "apply-list.png");

	/* A word of the name, the category or the description */
	search(dialog, "ster");
	g_assert_false(is_listed(dialog, "Fake Effect"));
	g_assert_true(is_listed(dialog, "Fake Stereo"));
	search(dialog, "VOLUME test");
	g_assert_true(is_listed(dialog, "Fake Effect"));
	g_assert_true(is_listed(dialog, "Fake Stereo"));
	ui_save_png(window, "apply-search.png");
	search(dialog, "nothing");
	g_assert_false(is_listed(dialog, "Fake Effect"));
	g_signal_emit_by_name(get_child(dialog, GLAME_TYPE_APPLY, "search"),
			      "activate");
	g_assert_cmpstr(visible_page(dialog), ==, "Apply Filter");
	/* The empty list does not take the focus. */
	entry = get_child(dialog, GLAME_TYPE_APPLY, "search");
	gtk_widget_grab_focus(entry);
	gtk_widget_child_focus(dialog, GTK_DIR_TAB_FORWARD);
	g_assert_true(gtk_widget_is_ancestor(gtk_window_get_focus(window),
					     entry));
	adw_dialog_close(ADW_DIALOG(dialog));
	ui_wait_until(has_no_dialog, window);

	/* With one track */
	track = open_window(gpsm_grp_first(project));
	dialog = open_dialog(track);
	g_assert_true(is_listed(dialog, "Fake Effect"));
	g_assert_false(is_listed(dialog, "Fake Stereo"));
	adw_dialog_close(ADW_DIALOG(dialog));
	ui_wait_until(has_no_dialog, track);
	expect_original();
}

static void apply(GtkWindow *window, int mode, gboolean keep_length)
{
	GtkWidget *dialog = open_effect(window, mode);

	set_switch(dialog, "keep_length", keep_length);
	click(dialog, "apply.apply");
	ui_wait_until(has_no_dialog, window);
	settle();
	g_assert_true(can_edit(window));
}

/* There is just one step. */
static void undo(GtkWindow *window)
{
	activate(window, "wave.undo");
	expect_wave(0, 0, 1.0);
	g_assert_false(gpsm_op_can_undo((gpsm_item_t *)project));
}

static void test_apply(GtkWindow *window)
{
	window = open_project(window);

	/* The default is to keep the length. */
	g_assert_true(adw_switch_row_get_active(get_child(
		open_dialog(window), GLAME_TYPE_APPLY, "keep_length")));
	adw_dialog_close(get_dialog(window));
	ui_wait_until(has_no_dialog, window);

	apply(window, PASS, TRUE);
	expect_wave(LENGTH, 0, 0.5);
	undo(window);
	apply(window, HALVE, TRUE);
	expect_wave(LENGTH / 2, 0, 0.5);
	undo(window);
	activate(window, "wave.redo");
	expect_wave(LENGTH / 2, 0, 0.5);
	undo(window);
}

static void test_change_length(GtkWindow *window)
{
	window = open_project(window);
	apply(window, HALVE, FALSE);
	expect_wave(LENGTH / 2, LENGTH / 2, 0.5);
	undo(window);
}

static void test_preview(GtkWindow *window)
{
	GtkWidget *dialog;
	GtkWindow *track;
	int i;

	window = open_project(window);
	track = open_window(gpsm_grp_first(project));
	dialog = open_effect(track, PASS);
	ui_save_png(track, "apply-filter.png");

	/* Without the loop, it ends. */
	click(dialog, "apply.preview");
	ui_wait_until(is_idle, dialog);

	/* The network gets each change. Each loop starts with a sample of the
	 * same value, but buffers in between do not. */
	set_switch(dialog, "loop", TRUE);
	set_number(dialog, "factor", 0.0);
	click(dialog, "apply.preview");
	expect_sound(0.0);
	set_number(dialog, "factor", 1000.0);
	while (fabsf(get_heard()) < 0.5) {
		g_main_context_iteration(NULL, FALSE);
		g_usleep(1000);
	}
	set_number(dialog, "factor", 0.0);
	expect_sound(0.0);

	/* Meanwhile, nobody can edit. */
	g_assert_false(is_enabled(dialog, "apply.apply"));
	g_assert_false(can_edit(window));
	activate(window, "wave.delete");
	expect_original();
	ui_save_png(track, "apply-preview.png");

	/* The same button stops it. */
	click(dialog, "apply.preview");
	ui_wait_until(is_idle, dialog);
	ui_wait_until(can_edit, window);

	/* Cancel closes the dialog at any time. */
	for (i = 0; i < 5; i++) {
		click(dialog, "apply.preview");
		if (i % 2) {
			g_usleep(20000);
		}
		cancel(track);
		expect_original();
		dialog = open_effect(track, PASS);
		set_switch(dialog, "loop", TRUE);
	}

	/* The way back to the list also stops it. */
	click(dialog, "apply.preview");
	adw_navigation_view_pop(get_child(dialog, GLAME_TYPE_APPLY, "view"));
	ui_wait_until(can_edit, track);
	search(dialog, "stereo");
	g_assert_false(is_listed(dialog, "Fake Effect"));
	search(dialog, "fake");
	g_signal_emit_by_name(get_child(dialog, GLAME_TYPE_APPLY, "search"),
			      "activate");
	g_assert_true(is_idle(dialog));
	cancel(track);
	expect_original();
}

static void test_cancel_apply(GtkWindow *window)
{
	GtkWidget *dialog;

	window = open_project(window);
	dialog = open_effect(window, BLOCK);
	click(dialog, "apply.apply");
	g_assert_false(is_enabled(dialog, "apply.apply"));
	g_assert_false(is_enabled(dialog, "apply.preview"));
	g_assert_false(gtk_widget_is_sensitive(find_row(dialog, "factor")));
	cancel(window);
	expect_original();

	/* Maybe the filter has just finished. */
	dialog = open_effect(window, PASS);
	click(dialog, "apply.apply");
	g_usleep(100000);
	cancel(window);
	expect_original();

	/* The window goes with the dialog. */
	click(open_effect(window, BLOCK), "apply.apply");
	gtk_window_destroy(window);
	window = open_window(project);
	ui_wait_until(can_edit, window);
	expect_original();
}

static void test_failure(GtkWindow *window)
{
	GtkWidget *dialog;

	window = open_project(window);
	dialog = open_effect(window, FAIL);
	click(dialog, "apply.apply");
	ui_wait_until(is_idle, dialog);
	/* The copy for either track, or both */
	expect_error(dialog, "The filter failed: effect");
	g_assert_true(can_edit(window));
	expect_original();
	ui_save_png(window, "apply-failed.png");

	click(dialog, "apply.preview");
	ui_wait_until(is_idle, dialog);
	expect_error(dialog, "The filter failed: effect");

	/* The user can change the parameters and try again. */
	set_number(dialog, "mode", PASS);
	click(dialog, "apply.apply");
	g_assert_false(adw_banner_get_revealed(
		get_child(dialog, GLAME_TYPE_APPLY, "banner")));
	ui_wait_until(has_no_dialog, window);
	expect_wave(LENGTH, 0, 0.5);
	undo(window);
}

static void test_no_output(GtkWindow *window)
{
	GtkWidget *dialog;

	window = open_project(window);
	plugin_set(plugin_get("audio_out"), PLUGIN_FILTER, NULL);
	dialog = open_effect(window, PASS);
	click(dialog, "apply.preview");
	expect_error(dialog, "There is no sound system for playback. Choose "
			     "one in the preferences, on the page “Audio”.");
	g_assert_true(is_idle(dialog));
	cancel(window);
}

/* Another window starts something while the dialog is open. */
static void test_busy(GtkWindow *window)
{
	GtkWindow *other;
	GtkWidget *dialog, *other_dialog;

	window = open_project(window);
	other = open_window(project);
	dialog = open_effect(window, PASS);
	other_dialog = open_effect(other, BLOCK);
	click(other_dialog, "apply.apply");
	click(dialog, "apply.apply");
	expect_error(dialog, "Another window works on this wave. Try again "
			     "when it has finished.");
	cancel(other);
	click(dialog, "apply.apply");
	ui_wait_until(has_no_dialog, window);
	expect_wave(LENGTH, 0, 0.5);
}

static gboolean is_finalized(gpointer object)
{
	return !*(gpointer *)object;
}

/* A preview has nothing to lose, but a changed wave has. */
static void test_unsaved(GtkWindow *window)
{
	GtkApplication *app = GTK_APPLICATION(g_application_get_default());
	gpsm_grp_t *group = gpsm_newgrp("File");
	GtkWidget *dialog;
	AdwDialog *question;

	gtk_window_close(open_project(window));
	add_track(group, 0);
	window = open_window(group);
	dialog = open_effect(window, PASS);
	set_switch(dialog, "loop", TRUE);
	click(dialog, "apply.preview");
	g_assert_true(glame_wave_window_close_all(app));

	window = open_window(group);
	gpsm_item_destroy((gpsm_item_t *)group);
	ui_wait_until(can_edit, window);
	apply(window, PASS, TRUE);
	g_assert_false(glame_wave_window_close_all(app));
	question = get_dialog(window);
	g_assert_true(ADW_IS_ALERT_DIALOG(question));
	g_object_add_weak_pointer(G_OBJECT(window), (gpointer *)&window);
	/* In the order of libadwaita. The answer destroys the window. */
	g_object_ref(question);
	adw_dialog_force_close(question);
	g_signal_emit_by_name(question, "response::discard", "discard");
	g_object_unref(question);
	ui_wait_until(is_finalized, &window);
}


/* Help.
 */

static char *launched;
static gboolean can_launch;

void __wrap_gtk_file_launcher_launch(GtkFileLauncher *launcher,
				     GtkWindow *parent,
				     GCancellable *cancellable,
				     GAsyncReadyCallback callback,
				     gpointer data);
gboolean __wrap_gtk_file_launcher_launch_finish(GtkFileLauncher *launcher,
						GAsyncResult *result,
						GError **error);

void __wrap_gtk_file_launcher_launch(GtkFileLauncher *launcher,
				     GtkWindow *parent,
				     GCancellable *cancellable,
				     GAsyncReadyCallback callback,
				     gpointer data)
{
	GTask *task = g_task_new(launcher, cancellable, callback, data);

	g_free(launched);
	launched = g_file_get_path(gtk_file_launcher_get_file(launcher));
	if (can_launch) {
		g_task_return_boolean(task, TRUE);
	} else {
		g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_FAILED,
					"No application");
	}
	g_object_unref(task);
}

gboolean __wrap_gtk_file_launcher_launch_finish(GtkFileLauncher *launcher,
						GAsyncResult *result,
						GError **error)
{
	return g_task_propagate_boolean(G_TASK(result), error);
}

static void test_help(GtkWindow *window)
{
	GtkWidget *dialog;
	AdwDialog *alert;

	window = open_project(window);
	dialog = open_effect(window, PASS);
	can_launch = TRUE;
	click(dialog, "apply.help");
	settle();
	g_assert_true(g_str_has_suffix(launched, "/Fake-Node.html"));
	g_assert_true(adw_application_window_get_visible_dialog(
		ADW_APPLICATION_WINDOW(window)) == ADW_DIALOG(dialog));

	/* The same with the key. */
	g_clear_pointer(&launched, g_free);
	can_launch = FALSE;
	ui_press_key(dialog, GDK_KEY_F1, 0);
	settle();
	g_assert_true(g_str_has_suffix(launched, "/Fake-Node.html"));
	alert = adw_application_window_get_visible_dialog(
		ADW_APPLICATION_WINDOW(window));
	g_assert_cmpstr(adw_alert_dialog_get_body(ADW_ALERT_DIALOG(alert)),
			==, "No application");
	ui_save_png(window, "apply-no-help.png");
	adw_dialog_force_close(alert);
	settle();

	/* The list has its own page. */
	can_launch = TRUE;
	adw_navigation_view_pop(get_child(dialog, GLAME_TYPE_APPLY, "view"));
	ui_press_key(dialog, GDK_KEY_F1, 0);
	settle();
	g_assert_true(g_str_has_suffix(launched,
				       "/The-Apply-Filter-Dialog.html"));

	/* This filter has no help. */
	search(dialog, "fake stereo");
	g_signal_emit_by_name(get_child(dialog, GLAME_TYPE_APPLY, "search"),
			      "activate");
	g_assert_false(gtk_widget_get_visible(find_button(dialog,
							  "apply.help")));
	cancel(window);
	g_clear_pointer(&launched, g_free);
}

void add_tests(void)
{
	ui_add_test("/apply/list", test_list);
	ui_add_test("/apply/apply", test_apply);
	ui_add_test("/apply/change-length", test_change_length);
	ui_add_test("/apply/preview", test_preview);
	ui_add_test("/apply/cancel-apply", test_cancel_apply);
	ui_add_test("/apply/failure", test_failure);
	ui_add_test("/apply/no-output", test_no_output);
	ui_add_test("/apply/busy", test_busy);
	ui_add_test("/apply/unsaved", test_unsaved);
	ui_add_test("/apply/help", test_help);
}
