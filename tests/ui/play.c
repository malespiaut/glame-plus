/* The wave editor plays and records, with a fake sound device. */

#include <libguile.h>
#include <string.h>
#include "audio_io.h"
#include "filter.h"
#include "glame_swapfile_page.h"
#include "glame_wave_view.h"
#include "glame_wave_window.h"
#include "glame_window.h"
#include "glconfig.h"
#include "gpsm.h"
#include "swapfile.h"
#include "ui_test.h"

#define RATE 44100
#define FRAMES 6000
#define MAX_FRAMES 20000
#define TRACKS 2
#define START 1000
#define LENGTH 3000
#define NO_LIMIT G_MAXINT

/* The columns of the toggles beside each track */
enum { ACTIVE, RECORD, MUTE, SOLO };


/* The fake device.
 */

/* What the output got, as the sum of left and right */
static float heard[MAX_FRAMES];

/* All atomic. At its limit, a filter waits until the network stops or the limit
 * changes. */
static int heard_length;
static int out_limit, in_limit;
static int out_active, in_active;
static int out_fails, in_fails;
static int xruns;

/* Different for each track and position, and exact as a float */
static float track_sample(int track, long pos)
{
	return (track + 1) * 0.125 + pos / 65536.0;
}

/* From the start of the recording on */
static float input_sample(long pos)
{
	return -0.5 - pos / 65536.0;
}

static int fake_out_f(filter_t *n)
{
	filter_port_t *in = filterportdb_get_port(filter_portdb(n),
						  PORTNAME_IN);
	filter_param_t *pos = filterparamdb_get_param(filter_paramdb(n),
						      FILTERPARAM_LABEL_POS);
	filter_pipe_t *pipe;
	filter_buffer_t *buf;
	int length = 0;
	int size, i;

	if (g_atomic_int_get(&out_fails)) {
		FILTER_ERROR_RETURN("No fake output.");
	}

	FILTER_AFTER_INIT;
	g_atomic_int_set(&out_active, TRUE);

	do {
		size = 0;
		while (length >= g_atomic_int_get(&out_limit)) {
			FILTER_CHECK_STOP;
			g_usleep(1000);
		}
		FILTER_CHECK_STOP;
		filterport_foreach_pipe(in, pipe) {
			if (!(buf = sbuf_get(pipe))) {
				continue;
			}
			size = sbuf_size(buf);
			for (i = 0; i < size && length + i < MAX_FRAMES; i++) {
				heard[length + i] += sbuf_buf(buf)[i];
			}
			sbuf_unref(buf);
		}
		length += size;
		filterparam_val_set_pos(pos, length);
		g_atomic_int_set(&heard_length, length);
	} while (size > 0);

	FILTER_BEFORE_STOPCLEANUP;
	FILTER_BEFORE_CLEANUP;
	g_atomic_int_set(&out_active, FALSE);
	FILTER_RETURN;
}

/* Rounds down like the ALSA plugin. */
static int fake_in_f(filter_t *n)
{
	filter_port_t *out = filterportdb_get_port(filter_portdb(n),
						   PORTNAME_OUT);
	filter_paramdb_t *params = filter_paramdb(n);
	const int rate = filterparam_val_long(
		filterparamdb_get_param(params, "rate"));
	const int duration = rate * filterparam_val_double(
		filterparamdb_get_param(params, "duration"));
	const int end = duration ? duration : NO_LIMIT;
	filter_pipe_t *pipe;
	filter_buffer_t *buf;
	int pos, size, i;

	if (g_atomic_int_get(&in_fails)) {
		FILTER_ERROR_RETURN("No fake input.");
	}
	filterparam_val_long(filterparamdb_get_param(params, "XRUNs"))
		= g_atomic_int_get(&xruns);

	FILTER_AFTER_INIT;
	g_atomic_int_set(&in_active, TRUE);

	for (pos = 0; pos < end; pos += size) {
		while (pos >= g_atomic_int_get(&in_limit)) {
			FILTER_CHECK_STOP;
			g_usleep(1000);
		}
		FILTER_CHECK_STOP;
		size = MIN(MIN(end, g_atomic_int_get(&in_limit)) - pos,
			   GLAME_WBUFSIZE);
		filterport_foreach_pipe(out, pipe) {
			buf = sbuf_make_private(sbuf_alloc(size, n));
			for (i = 0; i < size; i++) {
				sbuf_buf(buf)[i] = input_sample(pos + i);
			}
			sbuf_queue(pipe, buf);
		}
	}

	FILTER_BEFORE_STOPCLEANUP;
	filterport_foreach_pipe(out, pipe) {
		sbuf_queue(pipe, NULL);
	}
	FILTER_BEFORE_CLEANUP;
	g_atomic_int_set(&in_active, FALSE);
	FILTER_RETURN;
}

/* Forgets what the output has heard. */
static void set_limits(int out, int in)
{
	memset(heard, 0, sizeof(heard));
	g_atomic_int_set(&heard_length, 0);
	g_atomic_int_set(&out_limit, out);
	g_atomic_int_set(&in_limit, in);
}

static void reset_device(void)
{
	aio_generic_register_output(plugin_get("audio_out"), "audio_out",
				    fake_out_f, "");
	aio_generic_register_input(plugin_get("audio_in"), "audio_in",
				   fake_in_f, "");
	set_limits(NO_LIMIT, NO_LIMIT);
	g_atomic_int_set(&out_fails, FALSE);
	g_atomic_int_set(&in_fails, FALSE);
	g_atomic_int_set(&xruns, 0);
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

static void add_track(gpsm_grp_t *group, int track)
{
	gpsm_swfile_t *swfile = gpsm_newswfile_with("track", RATE, 0.0);
	SAMPLE samples[FRAMES];
	swfd_t fd = sw_open(gpsm_swfile_filename(swfile), O_RDWR);
	long i;

	for (i = 0; i < FRAMES; i++) {
		samples[i] = track_sample(track, i);
	}
	g_assert_cmpint(sw_write(fd, samples, sizeof(samples)), ==,
			sizeof(samples));
	sw_close(fd);
	gpsm_invalidate_swapfile(gpsm_swfile_filename(swfile));
	g_assert_cmpint(gpsm_grp_append(group, (gpsm_item_t *)swfile), ==, 0);
}

/* The track has the input from start up to end. The recording began to listen
 * at sample number origin. */
static void expect_input(int track, long start, long end, long origin)
{
	gpsm_item_t *item = gpsm_grp_first(project);
	const long length = MAX(FRAMES, end);
	SAMPLE samples[MAX_FRAMES];
	swfd_t fd;
	long i;

	while (track--) {
		item = gpsm_grp_next(project, item);
	}
	g_assert_cmpint(gpsm_item_hsize(item), ==, length);
	fd = sw_open(gpsm_swfile_filename(item), O_RDONLY);
	g_assert_cmpint(sw_read(fd, samples, sizeof(samples)), ==,
			length * SAMPLE_SIZE);
	sw_close(fd);
	track = item == gpsm_grp_first(project) ? 0 : 1;
	for (i = 0; i < length; i++) {
		g_assert_cmpfloat(samples[i], ==, i >= start && i < end
				  ? input_sample(i - origin)
				  : track_sample(track, i));
	}
}

static void expect_original(void)
{
	int track;

	for (track = 0; track < TRACKS; track++) {
		expect_input(track, 0, 0, 0);
	}
}

static gboolean can_undo(void)
{
	return gpsm_op_can_undo((gpsm_item_t *)project);
}


/* The window.
 */

static void settle(void)
{
	while (g_main_context_iteration(NULL, FALSE)) {
	}
}

static gboolean is_mapped(gpointer widget)
{
	return gtk_widget_get_mapped(widget);
}

static GlameWaveView *get_view(gpointer window)
{
	return GLAME_WAVE_VIEW(gtk_scrolled_window_get_child(
		get_child(window, GLAME_TYPE_WAVE_WINDOW, "scrolled")));
}

static GtkWindow *open_window(gpointer item)
{
	GtkWindow *window;

	glame_wave_window_open(GTK_WIDGET(main_window), item);
	window = gtk_application_get_windows(GTK_APPLICATION(
		g_application_get_default()))->data;
	g_assert_true(GLAME_IS_WAVE_WINDOW(window));
	ui_wait_until(is_mapped, window);
	settle();

	return window;
}

static GtkWindow *open_project(GtkWindow *window)
{
	gpointer page = get_child(window, GLAME_TYPE_WINDOW, "swapfile_page");
	int i;

	main_window = window;
	if (glame_swapfile_page_state(page) == GLAME_SWAPFILE_WELCOME) {
		gtk_widget_activate_action(page, "swapfile.create", NULL);
	}
	ui_wait_until(is_open, page);
	reset_device();
	while (gpsm_grp_nritems(gpsm_root())) {
		gpsm_item_destroy(gpsm_grp_first(gpsm_root()));
	}
	project = gpsm_add_project("Song");
	for (i = 0; i < TRACKS; i++) {
		add_track(project, i);
	}

	return open_window(project);
}

static void set_toggle(gpointer window, int track, int column, gboolean active)
{
	GtkWidget *child = gtk_widget_get_first_child(
		GTK_WIDGET(get_view(window)));

	while (!gtk_widget_has_css_class(child, "headers")) {
		child = gtk_widget_get_next_sibling(child);
	}
	child = gtk_widget_get_first_child(child);
	while (track--) {
		child = gtk_widget_get_next_sibling(child);
	}
	child = gtk_widget_get_first_child(child);
	while (column--) {
		child = gtk_widget_get_next_sibling(child);
	}
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(child), active);
}

/* A button that is not part of the window shows if the action is enabled. */
static gboolean is_enabled(gpointer window, const char *action)
{
	GtkWidget *button = gtk_button_new();
	gboolean enabled;

	settle();
	gtk_actionable_set_action_name(GTK_ACTIONABLE(button), action);
	gtk_widget_set_parent(button, get_child(window, GLAME_TYPE_WAVE_WINDOW,
						"content"));
	enabled = gtk_widget_get_sensitive(button);
	gtk_widget_unparent(button);

	return enabled;
}

static void activate(gpointer window, const char *action)
{
	g_assert_true(is_enabled(window, action));
	gtk_widget_activate_action(window, action, NULL);
}

static void expect_button(gpointer window, const char *name,
			  const char *tooltip)
{
	GtkWidget *button = get_child(window, GLAME_TYPE_WAVE_WINDOW, name);

	settle();
	g_assert_cmpstr(gtk_widget_get_tooltip_text(button), ==, tooltip);
}

/* A split button has a button for the action and one for the menu. */
static void click(gpointer window, const char *name)
{
	settle();
	g_signal_emit_by_name(gtk_widget_get_first_child(
		get_child(window, GLAME_TYPE_WAVE_WINDOW, name)), "clicked");
}

static gint64 get_marker(gpointer window)
{
	return glame_wave_view_get_marker(get_view(window));
}

static void set_marker(gpointer window, gint64 marker)
{
	glame_wave_view_set_marker(get_view(window), marker);
}

static void select_range(gpointer window)
{
	glame_wave_view_set_selection(get_view(window), START, LENGTH);
}

static gboolean is_idle(gpointer window)
{
	return glame_wave_window_can_run(window);
}

static gint64 expected_marker;

static gboolean has_marker(gpointer window)
{
	return get_marker(window) == expected_marker;
}

static void wait_for_marker(gpointer window, gint64 marker)
{
	expected_marker = marker;
	ui_wait_until(has_marker, window);
}

static gboolean has_heard(gpointer length)
{
	return g_atomic_int_get(&heard_length) >= GPOINTER_TO_INT(length);
}

static void wait_for_sound(int length)
{
	ui_wait_until(has_heard, GINT_TO_POINTER(length));
}

/* These bits are the tracks. */
static void expect_sound(int start, int length, int tracks)
{
	float expected;
	int track, i;

	g_assert_cmpint(g_atomic_int_get(&heard_length), >=, length);
	for (i = 0; i < length; i++) {
		expected = 0.0;
		for (track = 0; track < TRACKS; track++) {
			if (tracks & 1 << track) {
				expected += track_sample(track, start + i);
			}
		}
		g_assert_cmpfloat_with_epsilon(heard[i], expected, 1e-5);
	}
}

static AdwDialog *get_dialog(gpointer window)
{
	return adw_application_window_get_visible_dialog(window);
}

static gboolean has_no_dialog(gpointer window)
{
	return !get_dialog(window);
}

static void expect_message(gpointer window, const char *heading,
			   const char *start)
{
	AdwDialog *dialog = get_dialog(window);
	const char *body;

	g_assert_true(ADW_IS_ALERT_DIALOG(dialog));
	g_assert_cmpstr(adw_alert_dialog_get_heading(ADW_ALERT_DIALOG(dialog)),
			==, heading);
	body = adw_alert_dialog_get_body(ADW_ALERT_DIALOG(dialog));
	if (!g_str_has_prefix(body, start)) {
		g_error("Unexpected: %s", body);
	}
	adw_dialog_close(dialog);
	ui_wait_until(has_no_dialog, window);
}


/* Playback.
 */

static void test_play(GtkWindow *window)
{
	GtkWindow *other;

	window = open_project(window);
	other = open_window(gpsm_grp_first(project));
	set_marker(window, 500);
	g_assert_false(is_enabled(window, "wave.play-selection"));
	g_assert_false(is_enabled(window, "wave.stop"));

	/* The marker follows, and returns. */
	select_range(window);
	set_limits(1, NO_LIMIT);
	activate(window, "wave.play-selection");
	wait_for_sound(1);
	wait_for_marker(window, START + g_atomic_int_get(&heard_length));
	expect_button(window, "play", "Stop");
	expect_button(window, "record", "Record");
	g_assert_false(is_enabled(window, "wave.record"));
	expect_button(other, "play", "Stop");
	g_assert_false(is_enabled(window, "wave.delete"));
	g_assert_false(is_enabled(other, "wave.delete"));
	g_assert_false(is_enabled(window, "wave.play-all"));
	g_assert_false(adw_toolbar_view_get_reveal_bottom_bars(
		get_child(window, GLAME_TYPE_WAVE_WINDOW, "toolbar_view")));
	ui_save_png(window, "play.png");
	g_atomic_int_set(&out_limit, NO_LIMIT);
	ui_wait_until(is_idle, window);
	g_assert_cmpint(heard_length, ==, LENGTH);
	expect_sound(START, LENGTH, 3);
	g_assert_cmpint(get_marker(window), ==, 500);
	expect_button(window, "play", "Play");
	g_assert_true(is_enabled(window, "wave.delete"));

	set_limits(NO_LIMIT, NO_LIMIT);
	activate(window, "wave.play-all");
	ui_wait_until(is_idle, window);
	g_assert_cmpint(heard_length, ==, FRAMES);
	expect_sound(0, FRAMES, 3);
	g_assert_cmpint(get_marker(window), ==, 500);

	/* Here the marker stays. */
	set_limits(NO_LIMIT, NO_LIMIT);
	activate(window, "wave.play-marker");
	ui_wait_until(is_idle, window);
	g_assert_cmpint(heard_length, ==, FRAMES - 500);
	expect_sound(500, FRAMES - 500, 3);
	g_assert_cmpint(get_marker(window), ==, FRAMES);
	g_assert_false(is_enabled(window, "wave.play-marker"));
	g_assert_true(is_enabled(window, "wave.play"));
	activate(window, "wave.select-none");
	g_assert_false(is_enabled(window, "wave.play"));
	g_assert_null(get_dialog(window));
	expect_original();
	g_assert_false(can_undo());
}

static void test_stop(GtkWindow *window)
{
	GtkWidget *button;
	GtkWindow *other;
	gint64 end;

	window = open_project(window);
	other = open_window(project);

	/* The button plays from the marker, as nothing is selected. */
	set_marker(window, START);
	set_limits(1, NO_LIMIT);
	click(window, "play");
	wait_for_sound(1);
	end = START + g_atomic_int_get(&heard_length);
	wait_for_marker(window, end);
	click(window, "play");
	ui_wait_until(is_idle, window);
	g_assert_false(g_atomic_int_get(&out_active));
	g_assert_cmpint(get_marker(window), ==, end);
	g_assert_null(get_dialog(window));

	/* A button that was disabled does not take the focus with it. */
	button = gtk_widget_get_first_child(
		get_child(window, GLAME_TYPE_WAVE_WINDOW, "play"));
	gtk_widget_grab_focus(button);
	set_limits(1, NO_LIMIT);
	click(window, "play");
	settle();
	g_assert_true(gtk_window_get_focus(window) == button);
	g_atomic_int_set(&out_limit, NO_LIMIT);
	ui_wait_until(is_idle, window);
	g_assert_false(is_enabled(window, "wave.play"));
	g_assert_true(gtk_window_get_focus(window)
		      == GTK_WIDGET(get_view(window)));
	set_marker(window, end);

	/* Now it plays the selection. Any window can stop it. */
	select_range(window);
	set_limits(1, NO_LIMIT);
	click(window, "play");
	wait_for_sound(1);
	expect_sound(START, 1, 3);
	activate(other, "wave.stop");
	ui_wait_until(is_idle, window);
	g_assert_false(g_atomic_int_get(&out_active));
	g_assert_cmpint(get_marker(window), ==, end);
}

static void expect_loop(GtkWindow *window, int start, int length)
{
	int i;

	wait_for_sound(3 * length);
	for (i = 0; i < 3 * length; i++) {
		const int pos = start + i % length;

		g_assert_cmpfloat_with_epsilon(
			heard[i], track_sample(0, pos) + track_sample(1, pos),
			1e-5);
	}
	wait_for_marker(window, start
			+ g_atomic_int_get(&heard_length) % length);
	activate(window, "wave.stop");
	ui_wait_until(is_idle, window);
}

static void test_loop(GtkWindow *window)
{
	window = open_project(window);
	set_limits(3 * LENGTH, NO_LIMIT);
	select_range(window);
	gtk_widget_activate_action(GTK_WIDGET(window), "win.loop", NULL);
	g_assert_true(gtk_toggle_button_get_active(
		get_child(window, GLAME_TYPE_WAVE_WINDOW, "loop")));
	activate(window, "wave.play-selection");
	expect_loop(window, START, LENGTH);

	/* A recording does not loop. */
	set_toggle(window, 0, RECORD, TRUE);
	set_limits(NO_LIMIT, NO_LIMIT);
	set_marker(window, START);
	activate(window, "wave.record-selection");
	ui_wait_until(is_idle, window);
	expect_input(0, START, START + LENGTH, START);
}

static void press(gpointer window, guint key, GdkModifierType modifiers)
{
	settle();
	ui_press_key(get_child(window, GLAME_TYPE_WAVE_WINDOW, "toolbar_view"),
		     key, modifiers);
}

static void test_keys(GtkWindow *window)
{
	window = open_project(window);
	set_marker(window, 500);

	/* From the marker. Any of the keys stops. */
	set_limits(1, NO_LIMIT);
	press(window, GDK_KEY_space, 0);
	wait_for_sound(1);
	expect_sound(500, 1, 3);
	press(window, GDK_KEY_space, 0);
	ui_wait_until(is_idle, window);

	/* Without a selection, everything */
	set_limits(NO_LIMIT, NO_LIMIT);
	press(window, GDK_KEY_space, GDK_CONTROL_MASK);
	ui_wait_until(is_idle, window);
	g_assert_cmpint(heard_length, ==, FRAMES);
	select_range(window);
	set_limits(NO_LIMIT, NO_LIMIT);
	press(window, GDK_KEY_space, GDK_CONTROL_MASK);
	ui_wait_until(is_idle, window);
	g_assert_cmpint(heard_length, ==, LENGTH);
	set_limits(3 * LENGTH, NO_LIMIT);
	press(window, GDK_KEY_space, GDK_SHIFT_MASK);
	expect_loop(window, START, LENGTH);

	/* From the marker to the end of the selection */
	set_marker(window, START + 200);
	set_limits(NO_LIMIT, NO_LIMIT);
	press(window, GDK_KEY_space, GDK_CONTROL_MASK | GDK_SHIFT_MASK);
	ui_wait_until(is_idle, window);
	expect_sound(START + 200, LENGTH - 200, 3);

	press(window, GDK_KEY_r, 0);
	expect_message(window, "Cannot Record", "Turn on “Record”");
}

/* Finds what the user sees with this label or tooltip. */
static GtkWidget *find_visible(gpointer widget, const char *text)
{
	const char *label = GTK_IS_LABEL(widget)
		? gtk_label_get_text(widget)
		: gtk_widget_get_tooltip_text(widget);
	GtkWidget *found = NULL;
	GtkWidget *child;

	if (!gtk_widget_get_mapped(widget)) {
		return NULL;
	}
	if (g_strcmp0(label, text) == 0) {
		return widget;
	}
	for (child = gtk_widget_get_first_child(widget); child && !found;
	     child = gtk_widget_get_next_sibling(child)) {
		found = find_visible(child, text);
	}

	return found;
}

/* Does all that a click does, which can include to take the focus. */
static void click_button(GtkWidget *button)
{
	const double x = gtk_widget_get_width(button) / 2.0;
	const double y = gtk_widget_get_height(button) / 2.0;
	GListModel *controllers = gtk_widget_observe_controllers(button);
	GtkEventController *click = NULL;
	guint i;

	for (i = 0; !click; i++) {
		click = g_list_model_get_item(controllers, i);
		g_assert_nonnull(click);
		if (!GTK_IS_GESTURE_CLICK(click)) {
			g_clear_object(&click);
		}
	}
	g_signal_emit_by_name(click, "pressed", 1, x, y);
	g_signal_emit_by_name(click, "released", 1, x, y);
	g_object_unref(click);
	g_object_unref(controllers);
	settle();
}

static gboolean is_in_menu(gpointer window)
{
	GtkWidget *focus = gtk_window_get_focus(window);

	return focus && gtk_widget_get_ancestor(focus, GTK_TYPE_POPOVER);
}

static gboolean is_not_in_menu(gpointer window)
{
	return !is_in_menu(window);
}

/* The button that opens the menu */
static GtkWidget *find_arrow(gpointer window, const char *tooltip)
{
	GtkWidget *button = find_visible(window, tooltip);

	while (!GTK_IS_TOGGLE_BUTTON(button)) {
		button = gtk_widget_get_first_child(button);
	}

	return button;
}

static void close_menu(gpointer window)
{
	gtk_popover_popdown(GTK_POPOVER(gtk_widget_get_ancestor(
		gtk_window_get_focus(window), GTK_TYPE_POPOVER)));
	ui_wait_until(is_not_in_menu, window);
	settle();
}

static void expect_wave_focus(gpointer window)
{
	g_assert_true(gtk_window_get_focus(window)
		      == GTK_WIDGET(get_view(window)));
}

static void expect_space_plays(gpointer window)
{
	expect_wave_focus(window);
	set_marker(window, 500);
	set_limits(1, NO_LIMIT);
	ui_type_key(window, GDK_KEY_space, 0);
	wait_for_sound(1);
	expect_sound(500, 1, 3);
	ui_type_key(window, GDK_KEY_space, 0);
	ui_wait_until(is_idle, window);
	settle();
}

/* A click in the title bar leaves the focus, and so the keys, to the wave. */
static void test_click_focus(GtkWindow *window)
{
	static const char *buttons[] = {
		"Zoom In", "Zoom Out", "View All", "Undo", "Redo"
	};
	static const char *menus[] = {
		"What to Play", "Where to Record", "Main Menu"
	};
	GtkWidget *loop;
	guint i;

	window = open_project(window);
	loop = get_child(window, GLAME_TYPE_WAVE_WINDOW, "loop");
	click_button(loop);
	g_assert_true(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(loop)));
	expect_space_plays(window);
	g_assert_true(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(loop)));
	click_button(loop);

	/* The marker and not the selection */
	select_range(window);
	settle();
	for (i = 0; i < 2; i++) {
		click_button(gtk_widget_get_first_child(
			get_child(window, GLAME_TYPE_WAVE_WINDOW, "play")));
	}
	ui_wait_until(is_idle, window);
	expect_space_plays(window);

	/* Undo keeps something to undo, and Redo something to redo. */
	for (i = 0; i < 3; i++) {
		glame_wave_view_set_selection(get_view(window), 5000 - i, 1);
		activate(window, "wave.delete");
	}
	activate(window, "wave.undo");
	settle();
	for (i = 0; i < G_N_ELEMENTS(buttons); i++) {
		click_button(find_visible(window, buttons[i]));
		expect_wave_focus(window);
		g_assert_cmpint(gpsm_item_hsize(project), ==, FRAMES
				- (g_str_equal(buttons[i], "Undo") ? 1 : 2));
	}
	click_button(find_visible(window, "Undo"));
	expect_space_plays(window);
	g_assert_cmpint(gpsm_item_hsize(project), ==, FRAMES - 1);

	for (i = 0; i < G_N_ELEMENTS(menus); i++) {
		click_button(find_arrow(window, menus[i]));
		ui_wait_until(is_in_menu, window);
		close_menu(window);
		expect_space_plays(window);
	}
	set_limits(1, NO_LIMIT);
	click_button(find_arrow(window, "What to Play"));
	ui_wait_until(is_in_menu, window);
	g_signal_emit_by_name(gtk_widget_get_parent(
		find_visible(window, "Play All")), "clicked");
	wait_for_sound(1);
	ui_type_key(window, GDK_KEY_space, 0);
	ui_wait_until(is_idle, window);
	expect_wave_focus(window);
}

static gboolean is_active(gpointer button)
{
	return gtk_toggle_button_get_active(button);
}

/* The space bar switches the toggle of a track that has the focus. */
static void test_toggle_keys(GtkWindow *window)
{
	GtkWidget *toggle;

	window = open_project(window);
	toggle = find_visible(window, "Mute");
	gtk_widget_grab_focus(toggle);
	ui_type_key(window, GDK_KEY_space, 0);
	ui_wait_until(is_active, toggle);
	g_assert_true(is_idle(window));

	/* The other keys still belong to the wave. */
	select_range(window);
	set_limits(NO_LIMIT, NO_LIMIT);
	ui_type_key(window, GDK_KEY_space, GDK_CONTROL_MASK);
	ui_wait_until(is_idle, window);
	g_assert_cmpint(heard_length, ==, LENGTH);
}

/* With the keyboard, the space bar belongs to the button. */
static void test_tab_focus(GtkWindow *window)
{
	GtkWidget *loop, *arrow;

	window = open_project(window);
	loop = get_child(window, GLAME_TYPE_WAVE_WINDOW, "loop");
	arrow = find_arrow(window, "Where to Record");
	while (gtk_window_get_focus(window) != arrow) {
		g_assert_true(gtk_widget_child_focus(GTK_WIDGET(window),
						     GTK_DIR_TAB_FORWARD));
	}
	ui_type_key(window, GDK_KEY_space, 0);
	ui_wait_until(is_in_menu, window);
	close_menu(window);
	g_assert_true(gtk_window_get_focus(window) == arrow);

	gtk_widget_child_focus(GTK_WIDGET(window), GTK_DIR_TAB_FORWARD);
	g_assert_true(gtk_window_get_focus(window) == loop);
	ui_type_key(window, GDK_KEY_space, 0);
	ui_wait_until(is_active, loop);
	g_assert_true(is_idle(window));
}

static void test_mute(GtkWindow *window)
{
	window = open_project(window);
	set_toggle(window, 0, MUTE, TRUE);
	activate(window, "wave.play-all");
	ui_wait_until(is_idle, window);
	expect_sound(0, FRAMES, 2);

	set_toggle(window, 1, MUTE, TRUE);
	activate(window, "wave.play-all");
	expect_message(window, "Cannot Play the Wave", "All tracks are muted.");

	set_limits(NO_LIMIT, NO_LIMIT);
	set_toggle(window, 0, SOLO, TRUE);
	activate(window, "wave.play-all");
	ui_wait_until(is_idle, window);
	expect_sound(0, FRAMES, 1);
}

/* Only the preference decides if the view scrolls. */
static void test_scroll(GtkWindow *window)
{
	GlameWaveView *view;
	int scroll;

	window = open_project(window);
	view = get_view(window);
	glame_wave_view_zoom_to(view, 0, 500);
	settle();
	for (scroll = 0; scroll < 2; scroll++) {
		glame_config_set_long("waveedit/scroll", scroll);
		set_marker(window, 0);
		set_limits(1, NO_LIMIT);
		activate(window, "wave.play-marker");
		wait_for_sound(1);
		wait_for_marker(window, g_atomic_int_get(&heard_length));
		if (scroll) {
			g_assert_cmpfloat(glame_wave_view_to_sample(view, 0),
					  >, 100);
		} else {
			g_assert_cmpfloat(glame_wave_view_to_sample(view, 0),
					  ==, 0);
		}
		activate(window, "wave.stop");
		ui_wait_until(is_idle, window);
	}

	/* If all of it is visible, there is no reason to scroll. */
	glame_wave_view_zoom_to(view, 0, 5000);
	settle();
	glame_wave_view_set_selection(view, 0, 4500);
	set_limits(3000, NO_LIMIT);
	activate(window, "wave.play-selection");
	wait_for_sound(3000);
	wait_for_marker(window, g_atomic_int_get(&heard_length));
	g_assert_cmpfloat(glame_wave_view_to_sample(view, 0), ==, 0);
	activate(window, "wave.stop");
	ui_wait_until(is_idle, window);
}


/* Recording.
 */

/* There is just one step. */
static void expect_one_step(gpointer window, int track, long start, long end,
			    long origin)
{
	expect_input(track, start, end, origin);
	expect_input(!track, 0, 0, 0);
	activate(window, "wave.undo");
	expect_original();
	g_assert_false(can_undo());
	activate(window, "wave.redo");
	expect_input(track, start, end, origin);
	activate(window, "wave.undo");
	expect_original();
}

/* The recorded track has grown to START + 7000, but no view knows it yet. */
static gboolean has_all_input(gpointer data)
{
	gpsm_item_t *track = gpsm_grp_next(project, gpsm_grp_first(project));
	swfd_t fd = sw_open(gpsm_swfile_filename(track), O_RDONLY);
	struct sw_stat stat;

	g_assert_cmpint(sw_fstat(fd, &stat), ==, 0);
	sw_close(fd);

	return stat.size == (START + 7000) * SAMPLE_SIZE;
}

static void test_record_marker(GtkWindow *window)
{
	window = open_project(window);
	set_toggle(window, 1, RECORD, TRUE);
	set_toggle(window, 1, MUTE, TRUE);
	/* The first track is only heard. Its end does not end the recording. */
	set_marker(window, START);
	set_limits(NO_LIMIT, 7000);
	click(window, "record");
	expect_button(window, "record", "Stop");
	expect_button(window, "play", "Stop");
	wait_for_sound(FRAMES - START);
	ui_save_png(window, "play-record.png");
	ui_wait_until(has_all_input, NULL);
	click(window, "record");
	ui_wait_until(is_idle, window);
	expect_button(window, "record", "Record");
	expect_sound(START, FRAMES - START, 1);
	expect_one_step(window, 1, START, START + 7000, START);

	/* The marker stays at the end of the recording. */
	set_toggle(window, 0, MUTE, TRUE);
	set_marker(window, START);
	set_limits(NO_LIMIT, 500);
	activate(window, "wave.record-marker");
	wait_for_marker(window, START + 500);
	activate(window, "wave.stop");
	ui_wait_until(is_idle, window);
	g_assert_cmpint(get_marker(window), ==, START + 500);

	/* Undo does not need active tracks. */
	set_toggle(window, 0, ACTIVE, FALSE);
	expect_one_step(window, 1, START, START + 500, START);
}

static void test_record_selection(GtkWindow *window)
{
	const int before = 400;
	int i;

	window = open_project(window);
	set_toggle(window, 0, RECORD, TRUE);
	select_range(window);
	set_marker(window, FRAMES);
	activate(window, "wave.record-selection");
	ui_wait_until(is_idle, window);
	g_assert_cmpint(get_marker(window), ==, FRAMES);
	expect_one_step(window, 0, START, START + LENGTH, START);

	/* It plays from the marker on, and records only the selection. */
	set_marker(window, START - before);
	set_limits(NO_LIMIT, NO_LIMIT);
	click(window, "record");
	ui_wait_until(is_idle, window);
	g_assert_cmpint(get_marker(window), ==, START - before);
	for (i = 0; i < before; i++) {
		/* The recorded track plays what it had, and the input. */
		g_assert_cmpfloat_with_epsilon(
			heard[i], track_sample(0, START - before + i)
			+ track_sample(1, START - before + i)
			+ input_sample(i), 1e-5);
	}
	expect_one_step(window, 0, START, START + LENGTH, START - before);
}

/* The tests above, from Scheme code. */
static void run_script(const char *code)
{
	g_assert_true(scm_is_eq(scm_c_eval_string(code), SCM_UNSPECIFIED));
}

static void test_script_play(GtkWindow *window)
{
	window = open_project(window);
	set_marker(window, 500);
	run_script("(waveedit-play 1000 4000 1000 #t #f #f #f)");
	g_assert_false(is_idle(window));
	ui_wait_until(is_idle, window);
	g_assert_cmpint(heard_length, ==, LENGTH);
	expect_sound(START, LENGTH, 3);
	g_assert_cmpint(get_marker(window), ==, 500);

	/* The marker stays. */
	set_limits(NO_LIMIT, NO_LIMIT);
	run_script("(waveedit-play 1000 4000 1000 #f #f #f #f)");
	ui_wait_until(is_idle, window);
	g_assert_cmpint(get_marker(window), ==, START + LENGTH);

	/* In default-accels, -1 can be the marker. This plays up to the end. */
	set_limits(NO_LIMIT, NO_LIMIT);
	run_script("(waveedit-play -1 1000000 -1 #t #f #t #f)");
	ui_wait_until(is_idle, window);
	g_assert_cmpint(heard_length, ==, FRAMES);
	expect_sound(0, FRAMES, 3);

	/* A second call stops it. */
	set_limits(1, NO_LIMIT);
	run_script("(waveedit-play 0 4000 0 #t #f #f #f)");
	wait_for_sound(1);
	run_script("(waveedit-play 0 4000 0 #t #f #f #f)");
	ui_wait_until(is_idle, window);
	g_assert_false(g_atomic_int_get(&out_active));

	set_limits(3 * LENGTH, NO_LIMIT);
	run_script("(waveedit-play 1000 4000 1000 #t #t #f #f)");
	expect_loop(window, START, LENGTH);
	/* The toggle counts, too. */
	set_limits(3 * LENGTH, NO_LIMIT);
	gtk_widget_activate_action(GTK_WIDGET(window), "win.loop", NULL);
	run_script("(waveedit-play 1000 4000 1000 #t #f #f #f)");
	expect_loop(window, START, LENGTH);

	/* There is nothing to play. */
	run_script("(waveedit-play 4000 4000 4000 #t #f #f #f)");
	run_script("(waveedit-play 4000 1000 4000 #t #f #f #f)");
	run_script("(waveedit-play 6000 7000 6000 #t #f #f #f)");
	g_assert_true(is_idle(window));
	g_assert_null(get_dialog(window));
	expect_original();
	g_assert_false(can_undo());
}

static void test_script_record(GtkWindow *window)
{
	window = open_project(window);
	run_script("(waveedit-play 1000 4000 1000 #t #f #f #t)");
	expect_message(window, "Cannot Record", "Turn on “Record”");

	set_toggle(window, 1, RECORD, TRUE);
	run_script("(waveedit-play 1000 4000 1000 #t #f #f #t)");
	ui_wait_until(is_idle, window);
	g_assert_cmpint(get_marker(window), ==, 0);
	expect_one_step(window, 1, START, START + LENGTH, START);

	/* It listens from 600 on, but records from 1000 on. */
	run_script("(waveedit-play 600 4000 1000 #t #f #f #t)");
	ui_wait_until(is_idle, window);
	expect_one_step(window, 1, START, START + LENGTH, 600);

	/* Until the second call */
	set_toggle(window, 1, MUTE, TRUE);
	set_limits(NO_LIMIT, 7000);
	run_script("(waveedit-play 1000 6000 1000 #f #f #t #t)");
	ui_wait_until(has_all_input, NULL);
	run_script("(waveedit-play 0 1 0 #f #f #t #t)");
	ui_wait_until(is_idle, window);
	expect_one_step(window, 1, START, START + 7000, START);

	/* Recording cannot start there. */
	run_script("(waveedit-play 1000 4000 999 #t #f #f #t)");
	run_script("(waveedit-play 1000 4000 4000 #t #f #f #t)");
	run_script("(waveedit-play 1000 4000 999 #t #f #t #t)");
	g_assert_true(is_idle(window));
	g_assert_null(get_dialog(window));
	expect_original();
	g_assert_false(can_undo());
}

/* A script puts a group between the two tracks. The toggles of the last row
 * still belong to the second track, which gpsm-grp-items has first. */
static void test_script_group(GtkWindow *window)
{
	window = open_project(window);
	run_script("(let ((all (waveedit-gpsm-grp)) (nested (gpsm-newgrp \"n\")))"
		   " (for-each (lambda (track i) (gpsm-item-place nested"
		   " (gpsm-swfile-cow track) 100 i))"
		   " (gpsm-grp-items all) '(0 1))"
		   " (gpsm-item-place all (car (gpsm-grp-items all)) 0 9)"
		   " (gpsm-item-place all nested 0 2))");
	settle();
	run_script("(waveedit-play 1000 4000 1000 #t #f #f #f)");
	ui_wait_until(is_idle, window);
	expect_sound(START, LENGTH, 3);

	/* Not up to the end of the group */
	set_limits(NO_LIMIT, NO_LIMIT);
	run_script("(waveedit-play 0 1000000 0 #t #f #f #f)");
	ui_wait_until(is_idle, window);
	g_assert_cmpint(heard_length, ==, FRAMES);

	set_limits(NO_LIMIT, NO_LIMIT);
	set_toggle(window, 2, MUTE, TRUE);
	run_script("(waveedit-play 1000 4000 1000 #t #f #f #f)");
	ui_wait_until(is_idle, window);
	expect_sound(START, LENGTH, 1);

	/* The toggles of the group do nothing. */
	set_toggle(window, 1, RECORD, TRUE);
	run_script("(waveedit-play 1000 4000 1000 #t #f #f #t)");
	expect_message(window, "Cannot Record", "Turn on “Record”");

	/* Undo does not need active tracks. */
	set_toggle(window, 2, RECORD, TRUE);
	set_toggle(window, 0, ACTIVE, FALSE);
	set_toggle(window, 2, ACTIVE, FALSE);
	run_script("(waveedit-play 1000 4000 1000 #t #f #f #t)");
	ui_wait_until(is_idle, window);
	expect_one_step(window, 1, START, START + LENGTH, START);

	/* Without the tracks, there is nothing to play. */
	run_script("(for-each (lambda (item) (if (gpsm-swfile? item)"
		   " (gpsm-item-destroy item)))"
		   " (gpsm-grp-items (waveedit-gpsm-grp)))");
	run_script("(waveedit-play 0 1000 0 #t #f #f #f)");
	g_assert_true(is_idle(window));
	g_assert_null(get_dialog(window));
}

static void test_no_track(GtkWindow *window)
{
	window = open_project(window);
	activate(window, "wave.record");
	expect_message(window, "Cannot Record", "Turn on “Record”");
	expect_original();
	g_assert_false(can_undo());
}

static void test_xruns(GtkWindow *window)
{
	window = open_project(window);
	set_toggle(window, 0, RECORD, TRUE);
	select_range(window);
	g_atomic_int_set(&xruns, 3);
	activate(window, "wave.record-selection");
	ui_wait_until(is_idle, window);
	expect_message(window, "The Recording Has Gaps",
		       "Overruns of the sound device: 3\n");
}


/* Problems.
 */

static void test_no_plugins(GtkWindow *window)
{
	window = open_project(window);
	set_toggle(window, 0, RECORD, TRUE);
	plugin_set(plugin_get("audio_in"), PLUGIN_FILTER, NULL);
	activate(window, "wave.record-marker");
	expect_message(window, "Cannot Record", "There is no sound system for "
		       "recording. Choose one in the preferences, on the page "
		       "“Audio”.");
	plugin_set(plugin_get("audio_out"), PLUGIN_FILTER, NULL);
	activate(window, "wave.play-all");
	expect_message(window, "Cannot Play the Wave", "There is no sound "
		       "system for playback. Choose one in the preferences, on "
		       "the page “Audio”.");
	g_assert_true(is_idle(window));
	g_assert_false(can_undo());
}

static void test_device_errors(GtkWindow *window)
{
	window = open_project(window);
	set_marker(window, START);
	g_atomic_int_set(&out_fails, TRUE);
	activate(window, "wave.play-marker");
	ui_wait_until(is_idle, window);
	ui_save_png(window, "play-error.png");
	expect_message(window, "Cannot Play the Wave", "audio-out: No fake "
		       "output.\n\nYou can choose the sound system and its "
		       "device in the preferences, on the page “Audio”.");
	g_assert_cmpint(get_marker(window), ==, START);

	g_atomic_int_set(&in_fails, TRUE);
	set_toggle(window, 0, RECORD, TRUE);
	set_toggle(window, 0, MUTE, TRUE);
	set_toggle(window, 1, MUTE, TRUE);
	activate(window, "wave.record-marker");
	ui_wait_until(is_idle, window);
	expect_message(window, "Cannot Record", "audio_in: No fake input.\n");
	expect_original();
	g_assert_false(can_undo());

	/* It works again as soon as the device does. */
	g_atomic_int_set(&in_fails, FALSE);
	select_range(window);
	activate(window, "wave.record-selection");
	ui_wait_until(is_idle, window);
	expect_one_step(window, 0, START, START + LENGTH, START);
}


/* Closing.
 */

static gboolean is_silent(gpointer data)
{
	return !g_atomic_int_get(&out_active) && !g_atomic_int_get(&in_active);
}

static gboolean is_recording(gpointer data)
{
	return g_atomic_int_get(&in_active);
}

static void test_close(GtkWindow *window)
{
	GtkWindow *other;

	window = open_project(window);
	other = open_window(project);
	gtk_toggle_button_set_active(
		get_child(window, GLAME_TYPE_WAVE_WINDOW, "loop"), TRUE);
	/* It would play until the end of the test. */
	activate(window, "wave.play-all");
	wait_for_sound(2 * FRAMES);
	gtk_window_close(window);
	ui_wait_until(is_silent, NULL);
	ui_wait_until(is_idle, other);
	expect_button(other, "play", "Play");

	/* The project keeps what was recorded. */
	set_toggle(other, 0, RECORD, TRUE);
	set_toggle(other, 0, MUTE, TRUE);
	set_toggle(other, 1, MUTE, TRUE);
	set_limits(NO_LIMIT, 500);
	set_marker(other, START);
	activate(other, "wave.record-marker");
	wait_for_marker(other, START + 500);
	gtk_window_close(other);
	ui_wait_until(is_silent, NULL);
	window = open_window(project);
	ui_wait_until(is_idle, window);
	expect_one_step(window, 0, START, START + 500, START);

	/* The main window closes all. The application ends only after that. */
	gtk_toggle_button_set_active(
		get_child(window, GLAME_TYPE_WAVE_WINDOW, "loop"), TRUE);
	set_limits(NO_LIMIT, NO_LIMIT);
	activate(window, "wave.play-all");
	wait_for_sound(1);
}

static void test_was_silent(GtkWindow *window)
{
	g_assert_true(is_silent(NULL));
}

static void answer(gpointer window, const char *response)
{
	AdwDialog *dialog = get_dialog(window);

	g_assert_true(ADW_IS_ALERT_DIALOG(dialog));
	/* In the order of libadwaita. The answer may destroy the window. */
	g_object_ref(dialog);
	adw_dialog_force_close(dialog);
	g_signal_emit(dialog, g_signal_lookup("response",
					      ADW_TYPE_ALERT_DIALOG),
		      g_quark_from_string(response), response);
	g_object_unref(dialog);
	settle();
}

/* A recording that no project has is lost with the last window. */
static void test_unsaved(GtkWindow *window)
{
	gpsm_grp_t *group = gpsm_newgrp("New wave");
	GtkWindow *closing = NULL;
	GtkWindow *other;

	gtk_window_close(open_project(window));
	gpsm_grp_append(group, (gpsm_item_t *)gpsm_newswfile_with("a", RATE,
								  0.0));
	window = open_window(group);
	other = open_window(group);
	gpsm_item_destroy((gpsm_item_t *)group);
	g_assert_false(is_enabled(window, "wave.play"));

	/* Nothing was recorded. */
	set_toggle(window, 0, RECORD, TRUE);
	g_atomic_int_set(&in_fails, TRUE);
	activate(window, "wave.record");
	ui_wait_until(is_idle, window);
	expect_message(window, "Cannot Record", "audio_in: No fake input.");
	g_set_weak_pointer(&closing, window);
	gtk_window_close(window);
	settle();
	g_assert_null(closing);

	/* It asks while the recording runs, which goes on. */
	window = other;
	set_toggle(window, 0, RECORD, TRUE);
	g_atomic_int_set(&in_fails, FALSE);
	set_limits(NO_LIMIT, 5000);
	activate(window, "wave.record");
	ui_wait_until(is_recording, NULL);
	gtk_window_close(window);
	answer(window, "cancel");
	wait_for_sound(5000);
	activate(window, "wave.stop");
	ui_wait_until(is_idle, window);
	g_assert_cmpint(get_marker(window), >, 0);
	gtk_window_close(window);
	answer(window, "discard");
	g_assert_null(gtk_application_get_windows(GTK_APPLICATION(
		g_application_get_default()))->next);
}

void add_tests(void)
{
	ui_add_test("/play/play", test_play);
	ui_add_test("/play/stop", test_stop);
	ui_add_test("/play/loop", test_loop);
	ui_add_test("/play/keys", test_keys);
	ui_add_test("/play/toggle-keys", test_toggle_keys);
	ui_add_test("/play/click-focus", test_click_focus);
	ui_add_test("/play/tab-focus", test_tab_focus);
	ui_add_test("/play/mute", test_mute);
	ui_add_test("/play/scroll", test_scroll);
	ui_add_test("/play/record-marker", test_record_marker);
	ui_add_test("/play/record-selection", test_record_selection);
	ui_add_test("/play/script-play", test_script_play);
	ui_add_test("/play/script-record", test_script_record);
	ui_add_test("/play/script-group", test_script_group);
	ui_add_test("/play/no-track", test_no_track);
	ui_add_test("/play/xruns", test_xruns);
	ui_add_test("/play/no-plugins", test_no_plugins);
	ui_add_test("/play/device-errors", test_device_errors);
	ui_add_test("/play/close", test_close);
	ui_add_test("/play/was-silent", test_was_silent);
	ui_add_test("/play/unsaved", test_unsaved);
}
