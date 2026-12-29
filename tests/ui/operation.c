/* The operations of the wave editor and the project tree. The tests choose them
 * in the menus, and compare the samples. */

#include <math.h>
#include <string.h>
#include "audio_io.h"
#include "filter.h"
#include "glame_channel.h"
#include "glame_operation.h"
#include "glame_swapfile_page.h"
#include "glame_tree.h"
#include "glame_wave_view.h"
#include "glame_wave_window.h"
#include "glame_window.h"
#include "gpsm.h"
#include "gpsmop.h"
#include "swapfile.h"
#include "ui_test.h"

#define RATE 44100
#define FRAMES 300000		/* much more than what fits into the pipes */
#define TRACKS 2
#define START 50000
#define LENGTH 150000

/* The samples of the tracks */
static const float levels[TRACKS] = { 0.5, 0.25 };


/* Fake plugins.
 */

static float heard;		/* the last sample of the left output */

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
			if (!(buf = sbuf_get(pipe))) {
				continue;
			}
			if (sbuf_size(buf) > 0
			    && filterpipe_sample_hangle(pipe) < 0.0) {
				__atomic_store(&heard, sbuf_buf(buf),
					       __ATOMIC_SEQ_CST);
			}
			open = TRUE;
			sbuf_unref(buf);
		}
		/* Slower than the user of this test. */
		g_usleep(20000);
	} while (open);

	FILTER_BEFORE_STOPCLEANUP;
	FILTER_BEFORE_CLEANUP;
	FILTER_RETURN;
}

/* Keeps every second sample, which is right for half the samplerate. */
static int fake_resample_f(filter_t *n)
{
	filter_pipe_t *in = filterport_get_pipe(
		filterportdb_get_port(filter_portdb(n), PORTNAME_IN));
	filter_pipe_t *out = filterport_get_pipe(
		filterportdb_get_port(filter_portdb(n), PORTNAME_OUT));
	filter_buffer_t *buf;
	int i;

	FILTER_AFTER_INIT;

	while ((buf = sbuf_get(in))) {
		FILTER_CHECK_STOP;
		buf = sbuf_make_private(buf);
		for (i = 0; i < sbuf_size(buf) / 2; i++) {
			sbuf_buf(buf)[i] = sbuf_buf(buf)[2 * i];
		}
		sbuf_queue(out, sbuf_realloc(buf, sbuf_size(buf) / 2));
	}

	FILTER_BEFORE_STOPCLEANUP;
	sbuf_queue(out, NULL);
	FILTER_BEFORE_CLEANUP;
	FILTER_RETURN;
}

/* Applies the gain of the first band to everything. */
static int fake_equalizer_f(filter_t *n)
{
	filter_pipe_t *in = filterport_get_pipe(
		filterportdb_get_port(filter_portdb(n), "Input"));
	filter_pipe_t *out = filterport_get_pipe(
		filterportdb_get_port(filter_portdb(n), "Output"));
	filter_param_t *gain = filterparamdb_get_param(filter_paramdb(n),
						       "Band 1 gain (dB)");
	filter_buffer_t *buf;
	int i;

	FILTER_AFTER_INIT;

	while ((buf = sbuf_get(in))) {
		FILTER_CHECK_STOP;
		buf = sbuf_make_private(buf);
		for (i = 0; i < sbuf_size(buf); i++) {
			sbuf_buf(buf)[i] *= pow(10.0,
				filterparam_val_double(gain) / 20.0);
		}
		sbuf_queue(out, buf);
	}

	FILTER_BEFORE_STOPCLEANUP;
	sbuf_queue(out, NULL);
	FILTER_BEFORE_CLEANUP;
	FILTER_RETURN;
}

static filter_t *new_filter(const char *in, const char *out)
{
	filter_t *filter = filter_creat(NULL);

	filterportdb_add_port(filter_portdb(filter), in,
			      FILTER_PORTTYPE_SAMPLE, FILTER_PORTFLAG_INPUT,
			      FILTERPORT_END);
	filterportdb_add_port(filter_portdb(filter), out,
			      FILTER_PORTTYPE_SAMPLE, FILTER_PORTFLAG_OUTPUT,
			      FILTERPORT_END);

	return filter;
}

static void add_double(filter_t *filter, const char *label)
{
	filterparamdb_add_param_double(filter_paramdb(filter), label,
				       FILTER_PARAMTYPE_DOUBLE, 0.0,
				       FILTERPARAM_END);
}

static void add_resample(void)
{
	filter_t *filter = new_filter(PORTNAME_IN, PORTNAME_OUT);

	filterparamdb_add_param_long(filter_paramdb(filter), "frequency",
				     FILTER_PARAMTYPE_LONG, RATE,
				     FILTERPARAM_END);
	add_double(filter, "drift");
	filter->f = fake_resample_f;
	filter_register(filter, plugin_add("Resample"));
}

static gboolean fake_equalizer;

static void add_equalizer(void)
{
	static const char *const labels[] = {
		"Low-shelving gain (dB)", "Low-shelving frequency (Hz)",
		"Band 1 gain (dB)", "Band 1 frequency (Hz)",
		"Band 2 gain (dB)", "Band 2 frequency (Hz)",
		"Band 3 gain (dB)", "Band 3 frequency (Hz)",
		"High-shelving gain (dB)", "High-shelving frequency (Hz)"
	};
	filter_t *filter = new_filter("Input", "Output");
	guint i;

	for (i = 0; i < G_N_ELEMENTS(labels); i++) {
		add_double(filter, labels[i]);
	}
	filter->f = fake_equalizer_f;
	filter_register(filter, plugin_add("triplePara"));
	fake_equalizer = TRUE;
}

/* An operation that has no dialog. */
static enum { NEGATE, BLOCK, FAIL } fake_mode;

static int fake_operation(gpsm_item_t *item, long start, long length,
			  gpsmop_progress_t progress, void *data)
{
	static SAMPLE samples[FRAMES];
	gpsm_item_t *track;
	long i;

	gpsm_grp_foreach_item(item, track) {
		swfd_t fd = sw_open(gpsm_swfile_filename(track), O_RDWR);

		sw_lseek(fd, start * SAMPLE_SIZE, SEEK_SET);
		sw_read(fd, samples, length * SAMPLE_SIZE);
		for (i = 0; i < length; i++) {
			samples[i] = -samples[i];
		}
		sw_lseek(fd, start * SAMPLE_SIZE, SEEK_SET);
		sw_write(fd, samples, length * SAMPLE_SIZE);
		sw_close(fd);
		while (fake_mode == BLOCK && progress(0.5, data) == 0) {
			g_usleep(1000);
		}
	}

	return fake_mode == NEGATE ? 0 : -1;
}

static void add_plugins(void)
{
	plugin_t *plugin;

	aio_generic_register_output(plugin_get("audio_out"), "audio_out",
				    fake_out_f, "");
	if (plugin_get("fake_operation")) {
		return;
	}
	plugin = plugin_add("fake_operation");
	plugin_set(plugin, PLUGIN_LABEL, "Fake Operation");
	plugin_set(plugin, PLUGIN_GPSMOP, fake_operation);
	plugin_set(plugin_add("fake_without_label"), PLUGIN_GPSMOP,
		   fake_operation);
	/* Use the real ones if they are there. */
	if (!plugin_get("Resample")) {
		add_resample();
	}
	if (!plugin_get("triplePara")) {
		add_equalizer();
	}
}


/* The project.
 */

typedef enum {
	WAVE,			/* applies to the selection */
	TREE			/* applies to all */
} place_t;

static GtkWindow *main_window;
static GtkWindow *wave;
static gpsm_grp_t *project;

static gpointer get_child(gpointer widget, GType type, const char *name)
{
	return gtk_widget_get_template_child(widget, type, name);
}

static gboolean is_open(gpointer page)
{
	return glame_swapfile_page_state(page) == GLAME_SWAPFILE_OPEN;
}

static gboolean is_mapped(gpointer widget)
{
	return gtk_widget_get_mapped(widget);
}

static void settle(void)
{
	while (g_main_context_iteration(NULL, FALSE)) {
	}
}

static void add_track(gpsm_grp_t *group, float level, int rate)
{
	static SAMPLE samples[FRAMES];
	gpsm_swfile_t *swfile = gpsm_newswfile_with("track", rate,
		level == levels[0] ? FILTER_PIPEPOS_LEFT
				   : FILTER_PIPEPOS_RIGHT);
	swfd_t fd = sw_open(gpsm_swfile_filename(swfile), O_RDWR);
	long i;

	for (i = 0; i < FRAMES; i++) {
		samples[i] = level;
	}
	g_assert_cmpint(sw_write(fd, samples, sizeof(samples)), ==,
			sizeof(samples));
	sw_close(fd);
	gpsm_invalidate_swapfile(gpsm_swfile_filename(swfile));
	g_assert_cmpint(gpsm_grp_append(group, (gpsm_item_t *)swfile), ==, 0);
}

static GlameWaveView *get_view(void)
{
	return GLAME_WAVE_VIEW(gtk_scrolled_window_get_child(
		get_child(wave, GLAME_TYPE_WAVE_WINDOW, "scrolled")));
}

static void open_wave(gpointer item)
{
	glame_wave_window_open(GTK_WIDGET(main_window), item);
	wave = gtk_application_get_windows(GTK_APPLICATION(
		g_application_get_default()))->data;
	g_assert_true(GLAME_IS_WAVE_WINDOW(wave));
	ui_wait_until(is_mapped, wave);
	glame_wave_view_set_selection(get_view(), START, LENGTH);
	settle();
}

/* The first toggle of a track */
static void set_active(int track, gboolean active)
{
	GtkWidget *child = gtk_widget_get_first_child(GTK_WIDGET(get_view()));

	while (!gtk_widget_has_css_class(child, "headers")) {
		child = gtk_widget_get_next_sibling(child);
	}
	child = gtk_widget_get_first_child(child);
	while (track--) {
		child = gtk_widget_get_next_sibling(child);
	}
	gtk_toggle_button_set_active(
		GTK_TOGGLE_BUTTON(gtk_widget_get_first_child(child)), active);
}

/* Replaces what is in the swapfile, with a window for the tracks. */
static void open_project(GtkWindow *window)
{
	gpointer page = get_child(window, GLAME_TYPE_WINDOW, "swapfile_page");
	int i;

	/* The menu of the tree gets them when it opens. */
	add_plugins();
	fake_mode = NEGATE;
	main_window = window;
	if (glame_swapfile_page_state(page) == GLAME_SWAPFILE_WELCOME) {
		gtk_widget_activate_action(page, "swapfile.create", NULL);
	}
	ui_wait_until(is_open, page);
	while (gpsm_grp_nritems(gpsm_root())) {
		gpsm_item_destroy(gpsm_grp_first(gpsm_root()));
	}
	project = gpsm_add_project("Song");
	for (i = 0; i < TRACKS; i++) {
		add_track(project, levels[i], RATE);
	}
	open_wave(project);
}

static long first_sample(place_t place)
{
	return place == WAVE ? START : 0;
}

static long nr_samples(place_t place)
{
	return place == WAVE ? LENGTH : FRAMES;
}

typedef double (*gain_t)(double part);

/* The audio has changed by gain(), which gets the part of the range before a
 * sample. */
static void expect_gain(place_t place, gain_t gain)
{
	static SAMPLE samples[FRAMES];
	gpsm_item_t *item;
	int track = 0;
	long i;

	gpsm_grp_foreach_item(project, item) {
		swfd_t fd = sw_open(gpsm_swfile_filename(item), O_RDONLY);

		g_assert_cmpint(gpsm_item_hsize(item), ==, FRAMES);
		g_assert_cmpint(sw_read(fd, samples, sizeof(samples)), ==,
				sizeof(samples));
		sw_close(fd);
		for (i = 0; i < FRAMES; i++) {
			long pos = i - first_sample(place);
			double expected = levels[track];

			if (pos >= 0 && pos < nr_samples(place)) {
				expected *= gain((double)pos
						 / nr_samples(place));
			}
			g_assert_cmpfloat_with_epsilon(samples[i], expected,
						       1e-5);
		}
		track++;
	}
}

static double same(double part)
{
	return 1.0;
}

static void expect_original(void)
{
	expect_gain(TREE, same);
	g_assert_false(gpsm_op_can_undo((gpsm_item_t *)project));
	g_assert_cmpint(gpsm_grp_nritems(gpsm_root()), ==, 1);
	g_assert_cmpint(gpsm_group_common_samplerate(project), ==, RATE);
}

/* There is just one step. */
static void undo(void)
{
	settle();
	gtk_widget_activate_action(GTK_WIDGET(wave), "wave.undo", NULL);
	expect_original();
}


/* Menus and dialogs.
 */

static GtkWidget *find_widget(GtkWidget *widget, const char *text)
{
	GtkWidget *child, *found = NULL;
	char *own_text = NULL;

	if (GTK_IS_BUTTON(widget)) {
		g_object_get(widget, "label", &own_text, NULL);
	} else if (g_str_equal(G_OBJECT_TYPE_NAME(widget), "GtkModelButton")) {
		g_object_get(widget, "text", &own_text, NULL);
	} else if (ADW_IS_PREFERENCES_ROW(widget)) {
		g_object_get(widget, "title", &own_text, NULL);
	}
	if (g_strcmp0(own_text, text) == 0) {
		found = widget;
	}
	g_free(own_text);
	for (child = gtk_widget_get_first_child(widget); child && !found;
	     child = gtk_widget_get_next_sibling(child)) {
		found = find_widget(child, text);
	}

	return found;
}

static GtkWidget *open_menu(place_t place)
{
	GtkWidget *owner, *popover;

	settle();
	if (place == WAVE) {
		owner = get_child(wave, GLAME_TYPE_WAVE_WINDOW, "content");
		gtk_widget_activate_action(GTK_WIDGET(wave), "menu.popup",
					   NULL);
	} else {
		GtkColumnView *view;

		owner = get_child(main_window, GLAME_TYPE_WINDOW, "tree");
		view = get_child(owner, GLAME_TYPE_TREE, "view");
		gtk_column_view_scroll_to(view, 0, NULL, GTK_LIST_SCROLL_FOCUS
					  | GTK_LIST_SCROLL_SELECT, NULL);
		gtk_widget_grab_focus(GTK_WIDGET(view));
		gtk_widget_activate_action(gtk_window_get_focus(main_window),
					   "menu.popup", NULL);
	}
	popover = gtk_widget_get_last_child(owner);
	g_assert_true(GTK_IS_POPOVER_MENU(popover));
	ui_wait_until(is_mapped, popover);

	return popover;
}

static gboolean is_closed(gpointer popover)
{
	return !gtk_widget_get_visible(popover);
}

static gboolean can_choose(place_t place, const char *text)
{
	GtkWidget *popover = open_menu(place);
	GtkWidget *item = find_widget(popover, text);
	gboolean sensitive = item && gtk_widget_get_sensitive(item);

	gtk_popover_popdown(GTK_POPOVER(popover));
	ui_wait_until(is_closed, popover);

	return sensitive;
}

static void choose(place_t place, const char *text)
{
	GtkWidget *popover = open_menu(place);
	GtkWidget *item = find_widget(popover, text);

	g_assert_nonnull(item);
	g_assert_true(gtk_widget_get_sensitive(item));
	g_signal_emit_by_name(item, "clicked");
	ui_wait_until(is_closed, popover);
}

static GtkWindow *get_window(place_t place)
{
	return place == WAVE ? wave : main_window;
}

static GtkWidget *get_dialog(place_t place)
{
	return GTK_WIDGET(adw_application_window_get_visible_dialog(
		ADW_APPLICATION_WINDOW(get_window(place))));
}

static gboolean has_no_dialog(gpointer window)
{
	return !adw_application_window_get_visible_dialog(window);
}

static gboolean has_dialog(gpointer window)
{
	return !has_no_dialog(window);
}

static gboolean can_edit(gpointer window)
{
	return glame_wave_window_can_run(window);
}

/* Waits until nothing runs, and nothing is shown. */
static void wait_for_end(place_t place)
{
	ui_wait_until(has_no_dialog, get_window(place));
	ui_wait_until(can_edit, wave);
	settle();
}

static GtkWidget *open_dialog(place_t place, const char *text)
{
	GtkWidget *dialog;

	choose(place, text);
	dialog = get_dialog(place);
	g_assert_true(GLAME_IS_OPERATION(dialog));

	return dialog;
}

static gboolean is_enabled(GtkWidget *dialog, const char *button)
{
	return gtk_widget_is_sensitive(find_widget(dialog, button));
}

static void click(GtkWidget *dialog, const char *button)
{
	g_assert_true(is_enabled(dialog, button));
	g_signal_emit_by_name(find_widget(dialog, button), "clicked");
}

static void apply(place_t place)
{
	click(get_dialog(place), "_Apply");
	wait_for_end(place);
}

static void set_number(GtkWidget *dialog, const char *title, double value)
{
	adw_spin_row_set_value(ADW_SPIN_ROW(find_widget(dialog, title)),
			       value);
}

/* Without leaving the row. */
static void type_number(GtkWidget *dialog, const char *title, const char *text)
{
	gtk_editable_set_text(GTK_EDITABLE(find_widget(dialog, title)), text);
}

static double get_number(GtkWidget *dialog, const char *title)
{
	return adw_spin_row_get_value(ADW_SPIN_ROW(find_widget(dialog,
							       title)));
}

static void set_choice(GtkWidget *dialog, const char *title, guint nr)
{
	adw_combo_row_set_selected(ADW_COMBO_ROW(find_widget(dialog, title)),
				   nr);
}

static void expect_error(GtkWidget *dialog, const char *error)
{
	AdwBanner *banner = get_child(dialog, GLAME_TYPE_OPERATION, "banner");

	g_assert_true(adw_banner_get_revealed(banner));
	g_assert_cmpstr(adw_banner_get_title(banner), ==, error);
}

/* An alert, for operations without a dialog. */
static void expect_alert(place_t place, const char *error)
{
	GtkWidget *dialog;

	ui_wait_until(has_dialog, get_window(place));
	dialog = get_dialog(place);
	g_assert_cmpstr(adw_alert_dialog_get_heading(ADW_ALERT_DIALOG(dialog)),
			==, "Cannot Apply “Fake Operation”");
	g_assert_cmpstr(adw_alert_dialog_get_body(ADW_ALERT_DIALOG(dialog)),
			==, error);
	click(dialog, "_Close");
	wait_for_end(place);
}


/* Tests.
 */

static void test_menu(GtkWindow *window)
{
	static const char *const items[] = {
		"Fade In", "Fade Out", "Fake Operation", "Mixer…",
		"Normalize…", "Resample…", "fake_without_label"
	};
	guint i;

	open_project(window);
	for (i = 0; i < G_N_ELEMENTS(items); i++) {
		g_assert_true(can_choose(WAVE, items[i]));
		g_assert_true(can_choose(TREE, items[i]));
	}
	/* Something to apply it to is missing. */
	glame_wave_view_set_selection(get_view(), 0, 0);
	while (gpsm_grp_nritems(project)) {
		gpsm_item_destroy(gpsm_grp_first(project));
	}
	for (i = 0; i < G_N_ELEMENTS(items); i++) {
		g_assert_false(can_choose(WAVE, items[i]));
		g_assert_false(can_choose(TREE, items[i]));
	}
}

static double twice(double part)
{
	return 2.0;
}

static double half(double part)
{
	return 0.5;
}

static double fifth(double part)
{
	return 0.2;
}

static void test_normalize(GtkWindow *window)
{
	GtkWidget *dialog;
	place_t place;

	open_project(window);
	for (place = WAVE; place <= TREE; place++) {
		dialog = open_dialog(place, "Normalize…");
		g_assert_false(is_enabled(dialog, "Volume"));
		g_assert_false(is_enabled(dialog, "Frequency"));
		ui_save_png(get_window(place), place == WAVE
			    ? "normalize-wave.png" : "normalize-tree.png");
		apply(place);
		expect_gain(place, twice);
		undo();

		dialog = open_dialog(place, "Normalize…");
		set_choice(dialog, "Normalize To", 1);
		g_assert_true(is_enabled(dialog, "Volume"));
		g_assert_false(is_enabled(dialog, "Frequency"));
		set_number(dialog, "Volume", 0.25);
		apply(place);
		expect_gain(place, half);
		undo();

		/* The RMS value of a constant is the same. */
		dialog = open_dialog(place, "Normalize…");
		set_choice(dialog, "Normalize To", 2);
		g_assert_true(is_enabled(dialog, "Frequency"));
		set_number(dialog, "Frequency", 441);
		set_number(dialog, "Volume in Decibels", 20.0 * log10(0.25));
		apply(place);
		expect_gain(place, half);
		undo();
	}

	/* Only the active tracks count. */
	set_active(0, FALSE);
	open_dialog(WAVE, "Normalize…");
	apply(WAVE);
	set_active(0, TRUE);
	settle();
	g_assert_false(gpsm_op_can_undo(gpsm_grp_first(project)));
	g_assert_true(gpsm_op_can_undo(gpsm_grp_next(project,
		gpsm_grp_first(project))));
}

/* A row takes over the text only when it leaves the focus. */
static void test_typing(GtkWindow *window)
{
	GtkWidget *dialog;
	place_t place;

	open_project(window);
	for (place = WAVE; place <= TREE; place++) {
		dialog = open_dialog(place, "Normalize…");
		set_choice(dialog, "Normalize To", 1);
		type_number(dialog, "Volume", "0.25");
		g_assert_cmpfloat(get_number(dialog, "Volume"), ==, 1.0);
		apply(place);
		expect_gain(place, half);
		undo();

		dialog = open_dialog(place, "Normalize…");
		set_choice(dialog, "Normalize To", 1);
		type_number(dialog, "Volume in Decibels", "-20");
		apply(place);
		expect_gain(place, fifth);
		undo();
	}
}

static void expect_level(GtkWidget *dialog, double factor, double decibels)
{
	g_assert_cmpfloat_with_epsilon(get_number(dialog, "Volume"), factor,
				       0.6e-5);
	g_assert_cmpfloat_with_epsilon(
		get_number(dialog, "Volume in Decibels"), decibels, 0.6e-2);
}

static void test_linked_values(GtkWindow *window)
{
	GtkWidget *dialog;

	open_project(window);
	dialog = open_dialog(WAVE, "Normalize…");
	set_choice(dialog, "Normalize To", 1);
	expect_level(dialog, 1.0, 0.0);
	set_number(dialog, "Volume", 0.5);
	expect_level(dialog, 0.5, -6.0206);
	set_number(dialog, "Volume in Decibels", -20.0);
	expect_level(dialog, 0.1, -20.0);
	set_number(dialog, "Volume in Decibels", -100.0);
	expect_level(dialog, 0.00001, -100.0);
	set_number(dialog, "Volume", 1.0);
	expect_level(dialog, 1.0, 0.0);

	/* The row rounds the value when it leaves the focus. The volume that
	 * the user has chosen does not change. */
	set_number(dialog, "Volume", 0.3);
	set_number(dialog, "Volume in Decibels", -10.46);
	expect_level(dialog, 0.3, -10.46);
	g_assert_cmpfloat(get_number(dialog, "Volume"), ==, 0.3);
	ui_save_png(wave, "normalize-level.png");
	click(dialog, "_Cancel");
	wait_for_end(WAVE);
	expect_original();
}

static gboolean is_measured(gpointer dialog)
{
	return *adw_action_row_get_subtitle(ADW_ACTION_ROW(
		find_widget(dialog, "Loudness Now"))) != '\0';
}

static void test_analyze(GtkWindow *window)
{
	GtkWidget *dialog;

	open_project(window);
	dialog = open_dialog(WAVE, "Normalize…");
	click(dialog, "A_nalyze");
	ui_wait_until(is_measured, dialog);
	g_assert_cmpstr(adw_action_row_get_subtitle(ADW_ACTION_ROW(
				find_widget(dialog, "Loudness Now"))), ==,
			"track: 0.50000 (-6.02 dB)\n"
			"track: 0.25000 (-12.04 dB)\n"
			"Loudest: track");
	ui_save_png(wave, "normalize-analyze.png");
	/* It was for another mode. */
	set_choice(dialog, "Normalize To", 2);
	g_assert_false(is_measured(dialog));

	/* It is for the frequency that the user is still typing. */
	type_number(dialog, "Frequency", "441");
	click(dialog, "A_nalyze");
	g_assert_cmpfloat(get_number(dialog, "Frequency"), ==, 441);
	ui_wait_until(is_measured, dialog);
	click(dialog, "_Cancel");
	wait_for_end(WAVE);
	expect_original();
}

static double fade_in(double part)
{
	return part;
}

static double fade_out(double part)
{
	return 1.0 - part;
}

static double negate(double part)
{
	return -1.0;
}

static void test_direct(GtkWindow *window)
{
	static const struct {
		const char *text;
		gain_t gain;
	} cases[] = {
		{ "Fade In", fade_in },
		{ "Fade Out", fade_out },
		{ "Fake Operation", negate }
	};
	place_t place;
	guint i;

	open_project(window);
	for (place = WAVE; place <= TREE; place++) {
		for (i = 0; i < G_N_ELEMENTS(cases); i++) {
			choose(place, cases[i].text);
			wait_for_end(place);
			expect_gain(place, cases[i].gain);
			undo();
		}
	}
}


/* The mixer.
 */

static void set_scale(GtkWidget *channel, const char *title, double value)
{
	GtkWidget *row = find_widget(channel, title);
	GtkWidget *widget = row;

	/* The suffix is deep inside of the row. */
	while (!GTK_IS_SCALE(widget)) {
		GtkWidget *next = gtk_widget_get_first_child(widget);

		while (!next) {
			next = gtk_widget_get_next_sibling(widget);
			widget = gtk_widget_get_parent(widget);
			g_assert_nonnull(widget);
		}
		widget = next;
	}
	g_assert_true(gtk_widget_is_ancestor(widget, row));
	gtk_range_set_value(GTK_RANGE(widget), value);
}

static void set_toggle(GtkWidget *channel, const char *label, gboolean active)
{
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(
		find_widget(channel, label)), active);
}

static GtkWidget *find_channel(GtkWidget *widget, int *nr)
{
	GtkWidget *child, *found = NULL;

	if (GLAME_IS_CHANNEL(widget) && (*nr)-- == 0) {
		return widget;
	}
	for (child = gtk_widget_get_first_child(widget); child && !found;
	     child = gtk_widget_get_next_sibling(child)) {
		found = find_channel(child, nr);
	}

	return found;
}

static GtkWidget *get_channel(GtkWidget *dialog, int nr)
{
	return find_channel(dialog, &nr);
}

/* The new group has one or two tracks with these samples. */
static void expect_mix(place_t place, int tracks, double first, double second)
{
	gpsm_grp_t *group = NULL;
	gpsm_item_t *item;
	SAMPLE sample;
	int i = 0;

	g_assert_cmpint(gpsm_grp_nritems(gpsm_root()), ==, 2);
	gpsm_grp_foreach_item(gpsm_root(), item) {
		group = (gpsm_grp_t *)item;
	}
	g_assert_cmpstr(gpsm_item_label(group), ==, "Mixed: Song");
	g_assert_cmpint(gpsm_grp_nritems(group), ==, tracks);
	gpsm_grp_foreach_item(group, item) {
		swfd_t fd = sw_open(gpsm_swfile_filename(item), O_RDONLY);

		g_assert_cmpint(gpsm_item_hsize(item), ==, nr_samples(place));
		sw_lseek(fd, nr_samples(place) / 2 * SAMPLE_SIZE, SEEK_SET);
		sw_read(fd, &sample, SAMPLE_SIZE);
		sw_close(fd);
		g_assert_cmpfloat_with_epsilon(sample, i++ ? second : first,
					       1e-4);
	}
	gpsm_item_destroy((gpsm_item_t *)group);
	settle();
	expect_original();
}

static void test_mixer(GtkWindow *window)
{
	const double tenth = 0.1;
	GtkWidget *dialog, *first, *second;
	place_t place;

	open_project(window);
	for (place = WAVE; place <= TREE; place++) {
		/* The tracks are left and right. */
		dialog = open_dialog(place, "Mixer…");
		ui_save_png(get_window(place), place == WAVE
			    ? "mixer-wave.png" : "mixer-tree.png");
		apply(place);
		expect_mix(place, 2, 0.5, 0.25);

		dialog = open_dialog(place, "Mixer…");
		first = get_channel(dialog, 0);
		second = get_channel(dialog, 1);
		set_choice(dialog, "New Tracks", 1);
		set_scale(first, "Level", -20.0);
		set_scale(first, "Stereo Position", FILTER_PIPEPOS_CENTRE);
		set_scale(second, "Stereo Position", FILTER_PIPEPOS_CENTRE);
		apply(place);
		expect_mix(place, 1, 0.5 * tenth + 0.25, 0.0);

		dialog = open_dialog(place, "Mixer…");
		set_toggle(get_channel(dialog, 0), "Mute", TRUE);
		apply(place);
		expect_mix(place, 2, 0.0, 0.25);

		/* Solo wins over mute. */
		dialog = open_dialog(place, "Mixer…");
		set_toggle(get_channel(dialog, 0), "Mute", TRUE);
		set_toggle(get_channel(dialog, 0), "Solo", TRUE);
		apply(place);
		expect_mix(place, 2, 0.5, 0.0);

		dialog = open_dialog(place, "Mixer…");
		first = get_channel(dialog, 0);
		set_scale(first, "Level", -20.0);
		set_scale(first, "Low Gain", -20.0);
		set_toggle(first, "Mute", TRUE);
		click(first, "Reset");
		apply(place);
		expect_mix(place, 2, 0.5, 0.25);

		if (fake_equalizer) {
			dialog = open_dialog(place, "Mixer…");
			set_scale(get_channel(dialog, 1), "Low Gain", -20.0);
			apply(place);
			expect_mix(place, 2, 0.5, 0.25 * tenth);
		}
	}
}

/* The tree can show the name of a mix, even if it is long and not ASCII. */
static void test_long_name(GtkWindow *window)
{
	GString *name = g_string_new("x");
	gpsm_item_t *item, *mix = NULL;
	int i;

	for (i = 0; i < 200; i++) {
		g_string_append(name, "é");
	}
	open_project(window);
	gpsm_item_set_label((gpsm_item_t *)project, name->str);
	open_dialog(TREE, "Mixer…");
	apply(TREE);

	gpsm_grp_foreach_item(gpsm_root(), item) {
		mix = item;
	}
	g_string_prepend(name, "Mixed: ");
	g_assert_cmpstr(gpsm_item_label(mix), ==, name->str);
	g_string_free(name, TRUE);
}

static float expected_sound;

static gboolean is_heard(gpointer data)
{
	float value;

	__atomic_load(&heard, &value, __ATOMIC_SEQ_CST);

	return fabsf(value - expected_sound) < 1e-4;
}

static void expect_sound(float value)
{
	expected_sound = value;
	ui_wait_until(is_heard, NULL);
}

static gboolean is_idle(gpointer dialog)
{
	return is_enabled(dialog, "_Apply");
}

static void test_preview(GtkWindow *window)
{
	GtkWidget *dialog, *first;

	open_project(window);
	dialog = open_dialog(TREE, "Mixer…");
	first = get_channel(dialog, 0);
	click(dialog, "_Preview");
	expect_sound(0.5);
	g_assert_false(is_enabled(dialog, "_Apply"));
	g_assert_false(can_edit(wave));
	set_scale(first, "Level", -20.0);
	expect_sound(0.05);
	if (fake_equalizer) {
		set_scale(first, "Low Gain", 20.0);
		expect_sound(0.5);
	}
	set_toggle(first, "Mute", TRUE);
	expect_sound(0.0);
	ui_save_png(main_window, "mixer-preview.png");

	/* The same button stops it, and it can start again. */
	click(dialog, "_Stop");
	ui_wait_until(is_idle, dialog);
	click(first, "Reset");
	click(dialog, "_Preview");
	expect_sound(0.5);
	click(dialog, "_Cancel");
	wait_for_end(TREE);
	expect_original();

	/* The end of the selection ends it. */
	glame_wave_view_set_selection(get_view(), START, 1000);
	dialog = open_dialog(WAVE, "Mixer…");
	click(dialog, "_Preview");
	ui_wait_until(is_idle, dialog);

	plugin_set(plugin_get("audio_out"), PLUGIN_FILTER, NULL);
	click(dialog, "_Preview");
	expect_error(dialog, "Cannot play. Maybe there is no sound system for "
			     "playback. Choose one in the preferences, on the "
			     "page “Audio”.");
	click(dialog, "_Cancel");
	wait_for_end(WAVE);
	expect_original();
}

static void test_resample(GtkWindow *window)
{
	gpsm_grp_t *nested;
	gpsm_item_t *item;
	GtkWidget *dialog;
	SAMPLE sample;
	place_t place;
	int i;

	open_project(window);
	for (place = WAVE; place <= TREE; place++) {
		/* All tracks, or the window would show different rates. */
		set_active(0, FALSE);
		dialog = open_dialog(place, "Resample…");
		g_assert_cmpfloat(get_number(dialog, "Sample Rate"), ==, RATE);
		ui_save_png(get_window(place), place == WAVE
			    ? "resample-wave.png" : "resample-tree.png");
		set_number(dialog, "Sample Rate", RATE / 2);
		apply(place);
		set_active(0, TRUE);
		i = 0;
		gpsm_grp_foreach_item(project, item) {
			swfd_t fd = sw_open(gpsm_swfile_filename(item),
					    O_RDONLY);

			g_assert_cmpint(gpsm_swfile_samplerate(item), ==,
					RATE / 2);
			g_assert_cmpint(gpsm_item_hsize(item), ==, FRAMES / 2);
			sw_lseek(fd, FRAMES / 4 * SAMPLE_SIZE, SEEK_SET);
			sw_read(fd, &sample, SAMPLE_SIZE);
			sw_close(fd);
			g_assert_cmpfloat_with_epsilon(sample, levels[i++],
						       0.01);
		}
		undo();
		glame_wave_view_set_selection(get_view(), START, LENGTH);

		dialog = open_dialog(place, "Resample…");
		type_number(dialog, "Sample Rate", "22050");
		apply(place);
		g_assert_cmpint(gpsm_group_common_samplerate(project), ==,
				22050);
		undo();
		glame_wave_view_set_selection(get_view(), START, LENGTH);

		/* Nothing to do. */
		open_dialog(place, "Resample…");
		apply(place);
		expect_original();
	}

	/* A group that a script adds is not a track. */
	nested = gpsm_newgrp("nested");
	add_track(nested, levels[0], RATE);
	g_assert_cmpint(gpsm_item_place(
		glame_wave_window_get_tracks(GLAME_WAVE_WINDOW(wave)),
		(gpsm_item_t *)nested, 0, TRACKS), ==, 0);
	dialog = open_dialog(WAVE, "Resample…");
	set_number(dialog, "Sample Rate", RATE / 2);
	apply(WAVE);
	g_assert_cmpint(gpsm_group_common_samplerate(project), ==, RATE / 2);
	g_assert_cmpint(gpsm_group_common_samplerate(nested), ==, RATE);
	undo();
}

/* The wave editor shows the progress itself, the tree in a dialog. */
static void test_cancel(GtkWindow *window)
{
	static const char *const dialogs[] = {
		"Normalize…", "Mixer…", "Resample…"
	};
	GtkWidget *dialog;
	place_t place;
	guint i, delay;

	open_project(window);
	fake_mode = BLOCK;
	choose(WAVE, "Fake Operation");
	settle();
	g_assert_false(can_edit(wave));
	g_assert_null(get_dialog(WAVE));
	gtk_widget_activate_action(GTK_WIDGET(wave), "wave.cancel", NULL);
	wait_for_end(WAVE);
	expect_original();

	choose(TREE, "Fake Operation");
	ui_wait_until(has_dialog, main_window);
	g_assert_false(can_edit(wave));
	g_assert_false(can_choose(WAVE, "Fake Operation"));
	ui_save_png(main_window, "operation-progress.png");
	click(get_dialog(TREE), "_Cancel");
	wait_for_end(TREE);
	expect_original();

	/* At any time. Maybe the work has just finished. */
	for (place = WAVE; place <= TREE; place++) {
		for (i = 0; i < G_N_ELEMENTS(dialogs); i++) {
			for (delay = 0; delay < 100000; delay += 20000) {
				dialog = open_dialog(place, dialogs[i]);
				if (i == 2) {
					set_number(dialog, "Sample Rate",
						   RATE / 2);
				}
				click(dialog, "_Apply");
				g_usleep(delay);
				click(dialog, "_Cancel");
				wait_for_end(place);
				expect_original();
			}
		}
	}

	/* The job goes with the window. */
	choose(WAVE, "Fake Operation");
	gtk_window_destroy(wave);
	open_wave(project);
	ui_wait_until(can_edit, wave);
	expect_original();
}

static void test_failure(GtkWindow *window)
{
	const char *nothing = "Nothing was changed. Maybe there is no space "
			      "left on the disk.";
	const char *busy = "Something else works on these tracks. Try again "
			   "when it has finished.";
	GtkWidget *dialog;
	place_t place;
	filter_t *resample;

	open_project(window);
	fake_mode = FAIL;
	for (place = WAVE; place <= TREE; place++) {
		choose(place, "Fake Operation");
		expect_alert(place, nothing);
		expect_original();
	}

	/* A job of the wave editor uses the tracks. */
	fake_mode = BLOCK;
	choose(WAVE, "Fake Operation");
	choose(TREE, "Fake Operation");
	ui_wait_until(has_dialog, main_window);
	g_assert_cmpstr(adw_alert_dialog_get_body(
		ADW_ALERT_DIALOG(get_dialog(TREE))), ==, busy);
	click(get_dialog(TREE), "_Close");
	ui_wait_until(has_no_dialog, main_window);
	dialog = open_dialog(TREE, "Normalize…");
	click(dialog, "_Apply");
	expect_error(dialog, busy);
	gtk_widget_activate_action(GTK_WIDGET(wave), "wave.cancel", NULL);
	ui_wait_until(can_edit, wave);
	expect_original();
	apply(TREE);
	expect_gain(TREE, twice);
	undo();

	resample = plugin_query(plugin_get("Resample"), PLUGIN_FILTER);
	plugin_set(plugin_get("Resample"), PLUGIN_FILTER, NULL);
	dialog = open_dialog(TREE, "Resample…");
	expect_error(dialog, "The plugin Resample is missing, it needs FFTW 2");
	ui_save_png(main_window, "resample-missing.png");
	g_assert_false(is_enabled(dialog, "_Apply"));
	click(dialog, "_Cancel");
	wait_for_end(TREE);
	plugin_set(plugin_get("Resample"), PLUGIN_FILTER, resample);

	add_track(project, 0.5, RATE / 2);
	dialog = open_dialog(TREE, "Mixer…");
	expect_error(dialog, "The tracks have different sample rates. "
			     "Resample them first.");
	g_assert_false(is_enabled(dialog, "_Apply"));
	g_assert_false(is_enabled(dialog, "_Preview"));
	click(dialog, "_Cancel");
	wait_for_end(TREE);
}

/* The operation ends with the window, and the application quits. */
static void test_quit(GtkWindow *window)
{
	open_project(window);
	fake_mode = BLOCK;
	choose(TREE, "Fake Operation");
}

static gboolean is_finalized(gpointer object)
{
	return !*(gpointer *)object;
}

/* A mix has nothing to lose, but changed tracks have. */
static void test_unsaved(GtkWindow *window)
{
	GtkApplication *app = GTK_APPLICATION(g_application_get_default());
	gpsm_grp_t *group;
	AdwDialog *question;

	open_project(window);
	group = gpsm_newgrp("File");
	gtk_window_close(wave);
	add_track(group, levels[0], RATE);
	open_wave(group);
	open_dialog(WAVE, "Mixer…");
	apply(WAVE);
	g_assert_true(glame_wave_window_close_all(app));

	open_wave(group);
	gpsm_item_destroy((gpsm_item_t *)group);
	open_dialog(WAVE, "Normalize…");
	apply(WAVE);
	g_assert_false(glame_wave_window_close_all(app));
	question = ADW_DIALOG(get_dialog(WAVE));
	g_assert_true(ADW_IS_ALERT_DIALOG(question));
	g_object_add_weak_pointer(G_OBJECT(wave), (gpointer *)&wave);
	g_object_ref(question);
	adw_dialog_force_close(question);
	g_signal_emit_by_name(question, "response::discard", "discard");
	g_object_unref(question);
	ui_wait_until(is_finalized, &wave);
}

void add_tests(void)
{
	ui_add_test("/operation/menu", test_menu);
	ui_add_test("/operation/normalize", test_normalize);
	ui_add_test("/operation/typing", test_typing);
	ui_add_test("/operation/linked-values", test_linked_values);
	ui_add_test("/operation/analyze", test_analyze);
	ui_add_test("/operation/direct", test_direct);
	ui_add_test("/operation/mixer", test_mixer);
	ui_add_test("/operation/long-name", test_long_name);
	ui_add_test("/operation/preview", test_preview);
	ui_add_test("/operation/resample", test_resample);
	ui_add_test("/operation/cancel", test_cancel);
	ui_add_test("/operation/failure", test_failure);
	ui_add_test("/operation/quit", test_quit);
	ui_add_test("/operation/unsaved", test_unsaved);
}
