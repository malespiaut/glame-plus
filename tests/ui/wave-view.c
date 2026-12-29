/* The wave view shows the tracks of a group, and zooms and scrolls them.
 *
 * The pictures that this compares with are in wave-view/. To replace them after
 * a wanted change, copy the new ones from build/tests/ui/wave-view-*.png. */

#include <math.h>
#include <string.h>
#include "clipboard.h"
#include "edit_net.h"
#include "glame_peaks.h"
#include "glame_ruler.h"
#include "glame_types.h"
#include "glame_wave_view.h"
#include "swapfile.h"
#include "ui_test.h"

#define RATE 44100
#define HOUR (3600L * RATE)
#define WIDTH 400
#define TRACK_HEIGHT 100
#define MIN_TRACK_HEIGHT 48	/* as in glame_wave_view.c */

typedef struct {
	gpsm_grp_t *group;
	GtkWidget *view;
	GtkWidget *wave;	/* the part of the view with the waves */
	GtkWidget *window;
	GtkAdjustment *scroll;
} fixture_t;

/* A picture of the waves, without the ruler, whose height depends on the
 * font. */
typedef struct {
	int width, height;
	guint32 *pixels;
} picture_t;


/*
 * Replaced functions
 */

static GdkModifierType modifiers;

GdkModifierType __wrap_gtk_event_controller_get_current_event_state(
	GtkEventController *controller)
{
	return modifiers;
}

static GdkScrollUnit unit = GDK_SCROLL_UNIT_WHEEL;

GdkScrollUnit __wrap_gtk_event_controller_scroll_get_unit(
	GtkEventControllerScroll *controller)
{
	return unit;
}

static double finger_x;

gboolean __wrap_gtk_gesture_get_bounding_box_center(GtkGesture *gesture,
						    double *x, double *y)
{
	*x = finger_x;
	*y = 50;

	return TRUE;
}

/* Hold back what glame_peaks_get() knows. */
static gboolean hide_peaks;

/* Since the last frame began, all peaks were known. */
static gboolean complete;

/* Tracks that were drawn */
static int drawn_tracks;

gboolean __real_glame_peaks_get(GlamePeaks *peaks, gint64 first, int n,
				int zoom, glame_peak_t *answer);

gboolean __wrap_glame_peaks_get(GlamePeaks *peaks, gint64 first, int n,
				int zoom, glame_peak_t *answer)
{
	gboolean known = __real_glame_peaks_get(peaks, first, n, zoom, answer);
	int i;

	for (i = 0; i < n && hide_peaks; i++) {
		answer[i].min = 1;
		answer[i].max = -1;
	}
	known = known && !hide_peaks;
	complete = complete && known;
	drawn_tracks++;

	return known;
}

/* Files that are open in the swapfile, by the tests or by a job. */
static int open_files;

swfd_t __real_sw_open(long name, int flags);
int __real_sw_close(swfd_t fd);

swfd_t __wrap_sw_open(long name, int flags)
{
	swfd_t fd = __real_sw_open(name, flags);

	if (fd != -1) {
		g_atomic_int_inc(&open_files);
	}

	return fd;
}

int __wrap_sw_close(swfd_t fd)
{
	g_atomic_int_add(&open_files, -1);

	return __real_sw_close(fd);
}

static gboolean is_closed(gpointer data)
{
	return g_atomic_int_get(&open_files) == 0;
}


/*
 * Tracks
 */

static void open_swapfile(void)
{
	static int count;
	char *path = g_strdup_printf("%s/swap%i", g_get_home_dir(), count++);

	g_assert_cmpint(swapfile_creat(path, 0), ==, 0);
	g_assert_cmpint(gpsm_init(path, 5), ==, 0);
	g_free(path);
}

static void append(gpsm_swfile_t *track, const SAMPLE *samples, long n)
{
	long length = gpsm_item_hsize(track);
	swfd_t fd = sw_open(gpsm_swfile_filename(track), O_RDWR);

	if (samples) {
		sw_lseek(fd, length * SAMPLE_SIZE, SEEK_SET);
		g_assert_cmpint(sw_write(fd, samples, n * SAMPLE_SIZE), ==,
				n * SAMPLE_SIZE);
	} else {
		/* Silence, without needing the disk space. */
		g_assert_cmpint(sw_ftruncate(fd, (length + n) * SAMPLE_SIZE),
				==, 0);
	}
	sw_close(fd);
	gpsm_notify_swapfile_insert(gpsm_swfile_filename(track), length, n);
}

static void cut_at(gpsm_swfile_t *track, long pos, long n)
{
	swfd_t fd = sw_open(gpsm_swfile_filename(track), O_RDWR);

	sw_lseek(fd, pos * SAMPLE_SIZE, SEEK_SET);
	g_assert_cmpint(sw_sendfile(SW_NOFILE, fd, n * SAMPLE_SIZE,
				    SWSENDFILE_CUT), ==, 0);
	sw_close(fd);
	gpsm_notify_swapfile_cut(gpsm_swfile_filename(track), pos, n);
}

static void cut(gpsm_swfile_t *track, long n)
{
	cut_at(track, 0, n);
}

static gpsm_swfile_t *add_track(fixture_t *fixture, long position,
				const SAMPLE *samples, long n)
{
	gpsm_swfile_t *track = gpsm_newswfile_with("track", RATE, 0.0);

	append(track, samples, n);
	g_assert_cmpint(gpsm_item_place(fixture->group, (gpsm_item_t *)track,
					position,
					gpsm_item_vsize(fixture->group)),
			==, 0);

	return track;
}

static SAMPLE *new_sine(long n, double period, double volume)
{
	SAMPLE *samples = g_new(SAMPLE, n);
	long i;

	for (i = 0; i < n; i++) {
		samples[i] = volume * sin(2 * G_PI * i / period);
	}

	return samples;
}


/*
 * The window
 */

static void init_fixture(fixture_t *fixture)
{
	open_swapfile();
	fixture->group = gpsm_newgrp("group");
}

static gboolean is_mapped(gpointer widget)
{
	return gtk_widget_get_mapped(widget);
}

static void frame_begins(GdkFrameClock *clock, gpointer data)
{
	complete = TRUE;
}

static void draw(fixture_t *fixture)
{
	ui_save_png(GTK_WINDOW(fixture->window), "wave-view.png");
}

/* Returns a toggle of a track, from left to right. */
static GtkWidget *get_toggle(fixture_t *fixture, int track, int i)
{
	GtkWidget *child = gtk_widget_get_first_child(fixture->view);

	while (!gtk_widget_has_css_class(child, "headers")) {
		child = gtk_widget_get_next_sibling(child);
	}
	child = gtk_widget_get_first_child(child);
	while (track--) {
		child = gtk_widget_get_next_sibling(child);
	}
	child = gtk_widget_get_first_child(child);
	while (i--) {
		child = gtk_widget_get_next_sibling(child);
	}

	return child;
}

/* Shows the group, with this size for the waves. */
static void show(fixture_t *fixture, GtkWindow *parent, int width, int height)
{
	GtkWidget *scrolled = gtk_scrolled_window_new();
	int ruler, headers;

	fixture->view = glame_wave_view_new(fixture->group);
	fixture->wave = gtk_widget_get_first_child(fixture->view);
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scrolled),
				      fixture->view);
	/* No scrollbars above the wave */
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrolled),
				       GTK_POLICY_EXTERNAL,
				       GTK_POLICY_EXTERNAL);
	fixture->scroll = gtk_scrollable_get_hadjustment(
		GTK_SCROLLABLE(fixture->view));

	fixture->window = gtk_window_new();
	gtk_window_set_decorated(GTK_WINDOW(fixture->window), FALSE);
	gtk_window_set_transient_for(GTK_WINDOW(fixture->window), parent);
	gtk_window_set_child(GTK_WINDOW(fixture->window), scrolled);
	gtk_widget_measure(fixture->view, GTK_ORIENTATION_VERTICAL, -1, &ruler,
			   NULL, NULL, NULL);
	gtk_widget_measure(gtk_widget_get_parent(get_toggle(fixture, 0, 0)),
			   GTK_ORIENTATION_HORIZONTAL, -1, &headers, NULL,
			   NULL, NULL);
	gtk_window_set_default_size(GTK_WINDOW(fixture->window),
				    headers + width,
				    ruler - MIN_TRACK_HEIGHT + height);
	gtk_window_present(GTK_WINDOW(fixture->window));
	ui_wait_until(is_mapped, fixture->view);
	g_signal_connect(gtk_widget_get_frame_clock(fixture->window),
			 "before-paint", G_CALLBACK(frame_begins), NULL);
	draw(fixture);
	g_assert_cmpint(gtk_widget_get_width(fixture->wave), ==, width);
}

static void finish(fixture_t *fixture)
{
	gtk_window_destroy(GTK_WINDOW(fixture->window));
	if (fixture->group) {
		gpsm_item_destroy((gpsm_item_t *)fixture->group);
	}
	/* A job may still be reading. */
	ui_wait_until(is_closed, NULL);
	gpsm_close();
}

static GlameWaveView *get_view(fixture_t *fixture)
{
	return GLAME_WAVE_VIEW(fixture->view);
}

static double get_zoom(fixture_t *fixture)
{
	return glame_wave_view_get_zoom(get_view(fixture));
}

static void set_zoom(fixture_t *fixture, double zoom)
{
	glame_wave_view_set_zoom(get_view(fixture), zoom);
}

static double to_sample(fixture_t *fixture, double x)
{
	return glame_wave_view_to_sample(get_view(fixture), x);
}

static double to_x(fixture_t *fixture, double sample)
{
	return glame_wave_view_to_x(get_view(fixture), sample);
}

static gboolean is_complete(gpointer data)
{
	fixture_t *fixture = data;

	draw(fixture);

	return complete;
}


/*
 * Pictures
 */

/* Shows the tracks in the window as they are now. */
static picture_t take_picture(fixture_t *fixture, int height)
{
	char *path = g_test_build_filename(G_TEST_BUILT, "wave-view.png", NULL);
	GdkTexture *texture;
	guint32 *pixels;
	picture_t picture;
	int width, all, y;

	draw(fixture);
	texture = gdk_texture_new_from_filename(path, NULL);
	g_assert_nonnull(texture);
	width = gdk_texture_get_width(texture);
	picture.width = gtk_widget_get_width(fixture->wave);
	picture.height = height;
	all = gdk_texture_get_height(texture);
	g_assert_cmpint(all, >, height);
	pixels = g_new(guint32, width * all);
	gdk_texture_download(texture, (guchar *)pixels, width * 4);
	picture.pixels = g_new(guint32, picture.width * height);
	for (y = 0; y < height; y++) {
		memcpy(picture.pixels + y * picture.width,
		       pixels + (all - height + y + 1) * width - picture.width,
		       picture.width * 4);
	}
	g_free(pixels);
	g_object_unref(texture);
	g_free(path);

	return picture;
}

static void save_picture(const picture_t *picture, const char *name)
{
	char *path = g_test_build_filename(G_TEST_BUILT, name, NULL);
	const gsize stride = picture->width * 4;
	GBytes *bytes = g_bytes_new(picture->pixels, stride * picture->height);
	GdkTexture *texture = gdk_memory_texture_new(
		picture->width, picture->height, GDK_MEMORY_DEFAULT, bytes,
		stride);

	g_assert_true(gdk_texture_save_to_png(texture, path));
	g_test_message("Saved %s", path);
	g_object_unref(texture);
	g_bytes_unref(bytes);
	g_free(path);
}

static int brightness(guint32 pixel)
{
	return pixel >> 8 & 0xff;	/* green */
}

/* A few pixels may differ, because versions of GTK may round differently. */
static void expect_picture(fixture_t *fixture, const char *name, int height)
{
	char *saved = g_strdup_printf("wave-view-%s.png", name);
	char *file = g_strdup_printf("%s.png", name);
	char *path = g_test_build_filename(G_TEST_DIST, "wave-view", file,
					   NULL);
	GError *error = NULL;
	GdkTexture *texture;
	picture_t picture;
	guint32 *expected;
	int i, size, different = 0;

	ui_wait_until(is_complete, fixture);
	picture = take_picture(fixture, height);
	save_picture(&picture, saved);

	texture = gdk_texture_new_from_filename(path, &error);
	g_assert_no_error(error);
	g_assert_cmpint(gdk_texture_get_width(texture), ==, picture.width);
	g_assert_cmpint(gdk_texture_get_height(texture), ==, picture.height);
	size = picture.width * picture.height;
	expected = g_new(guint32, size);
	gdk_texture_download(texture, (guchar *)expected, picture.width * 4);
	for (i = 0; i < size; i++) {
		different += abs(brightness(expected[i])
				 - brightness(picture.pixels[i])) > 32;
	}
	g_test_message("%s: %i of %i pixels differ", name, different, size);
	g_assert_cmpint(different, <=, size / 1000);

	g_free(expected);
	g_object_unref(texture);
	g_free(picture.pixels);
	g_free(path);
	g_free(file);
	g_free(saved);
}

/* Black and white, whatever the theme is. The font decides which times get a
 * line. */
static GtkCssProvider *use_plain_style(void)
{
	GtkCssProvider *provider = gtk_css_provider_new();

	gtk_css_provider_load_from_string(provider,
		"waveview { background: white; color: black;"
		" font: 10px monospace; }"
		"wavemarker { color: transparent; }");
	gtk_style_context_add_provider_for_display(gdk_display_get_default(),
		GTK_STYLE_PROVIDER(provider), GTK_STYLE_PROVIDER_PRIORITY_USER);

	return provider;
}

static void test_pictures(GtkWindow *window)
{
	const long n = 44100;
	GtkCssProvider *provider = use_plain_style();
	fixture_t fixture;
	SAMPLE *sine = new_sine(n, 100, 0.8), *steps = g_new(SAMPLE, n);
	long i;

	/* A sine that fades in, and below it a square wave, in the second
	 * half. */
	for (i = 0; i < n; i++) {
		sine[i] *= (double)i / n;
		steps[i] = (i + 47) / 50 % 2 ? 0.5 : -0.25;
	}
	init_fixture(&fixture);
	add_track(&fixture, 0, sine, n);
	add_track(&fixture, n / 2, steps, n / 2);
	show(&fixture, window, WIDTH, 2 * TRACK_HEIGHT);

	expect_picture(&fixture, "whole", 2 * TRACK_HEIGHT);
	set_zoom(&fixture, 3);
	expect_picture(&fixture, "middle", 2 * TRACK_HEIGHT);
	set_zoom(&fixture, 1.0 / 32);
	expect_picture(&fixture, "samples", 2 * TRACK_HEIGHT);

	gtk_style_context_remove_provider_for_display(
		gdk_display_get_default(), GTK_STYLE_PROVIDER(provider));
	g_object_unref(provider);
	finish(&fixture);
	g_free(sine);
	g_free(steps);
}

/* Whether the wave crosses the middle of the last track. The colours come from
 * the theme, so compare with a pixel next to the line. The marker is at 0. */
static gboolean has_wave(fixture_t *fixture)
{
	picture_t picture = take_picture(fixture, TRACK_HEIGHT);
	const guint32 *row = picture.pixels
		+ picture.width * (TRACK_HEIGHT / 2 - 5);
	int x, different = 0;

	for (x = 2; x < picture.width; x++) {
		different += abs(brightness(row[x]) - brightness(row[1])) > 64;
	}
	g_free(picture.pixels);

	return different > 20;
}

/* Zooming needs new peaks, which take a while. The wave must not blink. */
static void test_blink(GtkWindow *window)
{
	const long n = 100000;
	SAMPLE *sine = new_sine(n, 5000, 0.9);
	fixture_t fixture;

	/* The left edge stays empty. */
	init_fixture(&fixture);
	add_track(&fixture, 2000, sine, n);
	show(&fixture, window, WIDTH, TRACK_HEIGHT);
	ui_wait_until(is_complete, &fixture);
	g_assert_true(has_wave(&fixture));

	hide_peaks = TRUE;
	set_zoom(&fixture, get_zoom(&fixture) / 2);
	gtk_adjustment_set_value(fixture.scroll, 0);
	g_assert_true(has_wave(&fixture));
	/* Nothing to show there. */
	set_zoom(&fixture, 1);
	gtk_adjustment_set_value(fixture.scroll, 0);
	g_assert_false(has_wave(&fixture));
	hide_peaks = FALSE;

	finish(&fixture);
	g_free(sine);
}

/* After an edit, the same buckets are read again. */
static void test_edits(GtkWindow *window)
{
	const long n = 100000;
	SAMPLE *sine = new_sine(n, 5000, 0.9);
	gpsm_swfile_t *track;
	fixture_t fixture;
	double zoom;

	/* The silence keeps the length, and so the zoom. The left edge stays
	 * empty. */
	init_fixture(&fixture);
	add_track(&fixture, 0, NULL, 2000 + n);
	track = add_track(&fixture, 2000, sine, n);
	show(&fixture, window, WIDTH, 2 * TRACK_HEIGHT);
	ui_wait_until(is_complete, &fixture);
	g_assert_true(has_wave(&fixture));
	zoom = get_zoom(&fixture);

	hide_peaks = TRUE;
	cut(track, 1000);
	g_assert_true(has_wave(&fixture));
	gpsm_notify_swapfile_change(gpsm_swfile_filename(track), 0, 10);
	g_assert_true(has_wave(&fixture));
	/* Nothing stays behind the new end. */
	cut(track, n - 2000);
	g_assert_false(has_wave(&fixture));
	g_assert_cmpfloat(get_zoom(&fixture), ==, zoom);
	hide_peaks = FALSE;

	finish(&fixture);
	g_free(sine);
}


/*
 * Positions
 */

static void expect_near(double value, double expected, double tolerance)
{
	g_assert_cmpfloat(fabs(value - expected), <=, tolerance);
}

/* A track that begins behind 2^32 samples, where 32 bits are not enough. */
static void test_positions(GtkWindow *window)
{
	const long start = 5000000000, n = 1000, length = start + n;
	SAMPLE *sine = new_sine(n, 100, 1.0);
	fixture_t fixture;
	int x;

	init_fixture(&fixture);
	add_track(&fixture, start, sine, n);
	show(&fixture, window, WIDTH, TRACK_HEIGHT);

	/* The whole length, which is also the limit. */
	expect_near(get_zoom(&fixture), (double)length / WIDTH, 1e-6);
	set_zoom(&fixture, G_MAXDOUBLE);
	expect_near(get_zoom(&fixture), (double)length / WIDTH, 1e-6);
	expect_near(to_sample(&fixture, 0), 0, 0);
	expect_near(to_sample(&fixture, WIDTH), length, 1e-3);
	expect_near(to_x(&fixture, length), WIDTH, 1e-6);
	for (x = 0; x <= WIDTH; x++) {
		expect_near(to_sample(&fixture, x),
			    (double)length / WIDTH * x, 1e-3);
		expect_near(to_x(&fixture, to_sample(&fixture, x)), x, 1e-6);
	}
	g_assert_cmpfloat(gtk_adjustment_get_upper(fixture.scroll), ==, WIDTH);

	/* Single samples, at the end. These numbers are exact. */
	set_zoom(&fixture, 0);
	g_assert_cmpfloat(get_zoom(&fixture), ==, 1.0 / 32);
	gtk_adjustment_set_value(fixture.scroll, G_MAXDOUBLE);
	expect_near(to_sample(&fixture, WIDTH), length, 0);
	expect_near(to_x(&fixture, length), WIDTH, 0);
	for (x = 0; x <= WIDTH; x++) {
		expect_near(to_sample(&fixture, x),
			    length - (WIDTH - x) / 32.0, 0);
		expect_near(to_x(&fixture, to_sample(&fixture, x)), x, 0);
	}
	expect_near(to_x(&fixture, length - 3), WIDTH - 3 * 32, 0);

	/* Zooming there */
	gtk_adjustment_set_value(fixture.scroll,
				 (length - 101.0) * 32 - WIDTH / 2);
	set_zoom(&fixture, 1.0 / 16);
	expect_near(to_sample(&fixture, WIDTH / 2), length - 101, 0);

	set_zoom(&fixture, 0);
	gtk_adjustment_set_value(fixture.scroll, 0);
	expect_near(to_sample(&fixture, 32), 1, 0);

	finish(&fixture);
	g_free(sine);
}

static GtkEventController *find_controller(GtkWidget *widget, GType type)
{
	GListModel *list = gtk_widget_observe_controllers(widget);
	GtkEventController *found = NULL;
	guint i;

	for (i = 0; i < g_list_model_get_n_items(list); i++) {
		GtkEventController *controller = g_list_model_get_item(list, i);

		if (G_TYPE_CHECK_INSTANCE_TYPE(controller, type)) {
			found = controller;
		}
		g_object_unref(controller);
	}
	g_object_unref(list);
	g_assert_nonnull(found);

	return found;
}

static gboolean scroll(fixture_t *fixture, GdkModifierType state, double dy)
{
	gboolean handled;

	modifiers = state;
	g_signal_emit_by_name(find_controller(fixture->wave,
					      GTK_TYPE_EVENT_CONTROLLER_SCROLL),
			      "scroll", 0.0, dy, &handled);
	modifiers = 0;

	return handled;
}

static void count_change(GlameWaveView *view, int *changes)
{
	(*changes)++;
}

static void test_changed(GtkWindow *window)
{
	fixture_t fixture;
	GlameWaveView *view;
	int changes = 0;

	init_fixture(&fixture);
	add_track(&fixture, 0, NULL, WIDTH * 1000);
	show(&fixture, window, WIDTH, TRACK_HEIGHT);
	view = GLAME_WAVE_VIEW(fixture.view);
	g_signal_connect(view, "changed", G_CALLBACK(count_change), &changes);
	glame_wave_view_set_marker(view, 10);
	g_assert_cmpint(changes, >, 0);
	changes = 0;
	glame_wave_view_set_selection(view, 10, 20);
	g_assert_cmpint(changes, >, 0);
	changes = 0;
	g_signal_emit_by_name(get_toggle(&fixture, 0, 0), "clicked");
	g_assert_cmpint(changes, >, 0);

	glame_wave_view_zoom_to(view, WIDTH * 100, WIDTH * 10);
	g_assert_cmpfloat(get_zoom(&fixture), ==, 10);
	expect_near(to_sample(&fixture, 0), WIDTH * 100, 1e-6);
	/* The end stays at the edge. */
	glame_wave_view_zoom_to(view, WIDTH * 999, WIDTH * 10);
	expect_near(to_sample(&fixture, WIDTH), WIDTH * 1000, 1e-6);
	glame_wave_view_zoom_to(view, 5, 1);
	g_assert_cmpfloat(get_zoom(&fixture), ==, GLAME_WAVE_VIEW_MIN_ZOOM);

	finish(&fixture);
}

static void test_zooming(GtkWindow *window)
{
	const double x = 100;
	fixture_t fixture;
	GtkEventController *pinch;
	double sample;

	init_fixture(&fixture);
	add_track(&fixture, 0, NULL, WIDTH * 1000);
	show(&fixture, window, WIDTH, TRACK_HEIGHT);
	g_signal_emit_by_name(find_controller(fixture.wave,
					      GTK_TYPE_EVENT_CONTROLLER_MOTION),
			      "motion", x, 50.0);

	/* Up zooms in, and the sample below the pointer stays. */
	g_assert_false(scroll(&fixture, 0, -2));
	g_assert_cmpfloat(get_zoom(&fixture), ==, 1000);
	sample = to_sample(&fixture, x);
	g_assert_true(scroll(&fixture, GDK_CONTROL_MASK, -2));
	expect_near(get_zoom(&fixture), 500, 1e-9);
	expect_near(to_sample(&fixture, x), sample, 1e-6);
	g_assert_true(scroll(&fixture, GDK_CONTROL_MASK, 1));
	g_assert_true(scroll(&fixture, GDK_CONTROL_MASK, -11));
	expect_near(get_zoom(&fixture), 500.0 / 32, 1e-9);
	expect_near(to_sample(&fixture, x), sample, 1e-6);
	scroll(&fixture, GDK_CONTROL_MASK, -1000);
	g_assert_cmpfloat(get_zoom(&fixture), ==, GLAME_WAVE_VIEW_MIN_ZOOM);
	unit = GDK_SCROLL_UNIT_SURFACE;
	scroll(&fixture, GDK_CONTROL_MASK, 200);
	unit = GDK_SCROLL_UNIT_WHEEL;
	g_assert_cmpfloat(get_zoom(&fixture), ==, 2 * GLAME_WAVE_VIEW_MIN_ZOOM);
	scroll(&fixture, GDK_CONTROL_MASK, 1000);
	g_assert_cmpfloat(get_zoom(&fixture), ==, 1000);
	g_assert_cmpfloat(to_sample(&fixture, 0), ==, 0);

	/* The sample stays between the fingers, also when both move. */
	pinch = find_controller(fixture.wave, GTK_TYPE_GESTURE_ZOOM);
	finger_x = 300;
	sample = to_sample(&fixture, finger_x);
	g_signal_emit_by_name(pinch, "begin", NULL);
	g_signal_emit_by_name(pinch, "scale-changed", 2.0);
	expect_near(get_zoom(&fixture), 500, 1e-9);
	expect_near(to_sample(&fixture, finger_x), sample, 1e-6);
	finger_x = 200;
	g_signal_emit_by_name(pinch, "scale-changed", 4.0);
	expect_near(get_zoom(&fixture), 250, 1e-9);
	expect_near(to_sample(&fixture, finger_x), sample, 1e-6);

	finish(&fixture);
}


/*
 * Changes
 */

static void test_changes(GtkWindow *window)
{
	fixture_t fixture;
	GtkAdjustment *vertical;
	gpsm_swfile_t *track;
	int i;

	init_fixture(&fixture);
	track = add_track(&fixture, 0, NULL, 1000 * WIDTH);
	show(&fixture, window, WIDTH, 2 * MIN_TRACK_HEIGHT);

	/* The whole length stays visible. */
	append(track, NULL, 1000 * WIDTH);
	draw(&fixture);
	g_assert_cmpfloat(get_zoom(&fixture), ==, 2000);
	gpsm_item_place(fixture.group, (gpsm_item_t *)track, 1000 * WIDTH, 0);
	draw(&fixture);
	g_assert_cmpfloat(get_zoom(&fixture), ==, 3000);

	/* But nothing moves if the user has chosen a part. */
	set_zoom(&fixture, 100);
	gtk_adjustment_set_value(fixture.scroll, 5000);
	append(track, NULL, 1000 * WIDTH);
	draw(&fixture);
	g_assert_cmpfloat(get_zoom(&fixture), ==, 100);
	g_assert_cmpfloat(to_sample(&fixture, 0), ==, 500000);
	g_assert_cmpfloat(gtk_adjustment_get_upper(fixture.scroll), ==,
			  40 * WIDTH);

	/* Too many tracks for the window */
	vertical = gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(fixture.view));
	g_assert_cmpfloat(gtk_adjustment_get_upper(vertical), ==,
			  gtk_adjustment_get_page_size(vertical));
	for (i = 0; i < 3; i++) {
		add_track(&fixture, 0, NULL, 100);
	}
	draw(&fixture);
	g_assert_cmpfloat(gtk_adjustment_get_upper(vertical), ==,
			  gtk_adjustment_get_page_size(vertical)
			  + 2 * MIN_TRACK_HEIGHT);
	gtk_adjustment_set_value(vertical, G_MAXDOUBLE);
	draw(&fixture);

	/* The rest is shorter than the view. */
	gpsm_item_destroy((gpsm_item_t *)track);
	draw(&fixture);
	g_assert_cmpfloat(to_sample(&fixture, 0), ==, 0);
	g_assert_cmpfloat(get_zoom(&fixture), ==, 100.0 / WIDTH);

	/* A group, which it cannot show, and nothing */
	gpsm_item_place(fixture.group, (gpsm_item_t *)gpsm_newgrp("inner"),
			0, 9);
	draw(&fixture);
	gpsm_item_destroy((gpsm_item_t *)fixture.group);
	fixture.group = NULL;
	draw(&fixture);

	finish(&fixture);
}


/*
 * The selection and the marker
 */

static void emit(fixture_t *fixture, GType type, const char *signal, double x)
{
	g_signal_emit_by_name(find_controller(fixture->wave, type), signal, x,
			      0.0);
}

static void press(fixture_t *fixture, double x, GdkModifierType state)
{
	modifiers = state;
	emit(fixture, GTK_TYPE_GESTURE_DRAG, "drag-begin", x);
	modifiers = 0;
}

/* The offset is from where the drag began. */
static void move(fixture_t *fixture, double offset)
{
	emit(fixture, GTK_TYPE_GESTURE_DRAG, "drag-update", offset);
}

static void release(fixture_t *fixture, double offset)
{
	emit(fixture, GTK_TYPE_GESTURE_DRAG, "drag-end", offset);
}

static void drag(fixture_t *fixture, double from, double to)
{
	press(fixture, from, 0);
	move(fixture, (to - from) / 2);
	move(fixture, to - from);
	release(fixture, to - from);
}

static void click(fixture_t *fixture, double x, GdkModifierType state)
{
	press(fixture, x, state);
	release(fixture, 0);
}

static void expect_selection(fixture_t *fixture, gint64 start, gint64 end)
{
	gint64 real_start;
	gint64 length = glame_wave_view_get_selection(get_view(fixture),
						      &real_start);

	g_assert_cmpint(real_start, ==, start);
	g_assert_cmpint(real_start + length, ==, end);
}

static void expect_marker(fixture_t *fixture, gint64 marker)
{
	g_assert_cmpint(glame_wave_view_get_marker(get_view(fixture)), ==,
			marker);
}

/* 1000 samples per pixel, all visible */
static void show_silence(fixture_t *fixture, GtkWindow *window)
{
	init_fixture(fixture);
	add_track(fixture, 0, NULL, WIDTH * 1000);
	show(fixture, window, WIDTH, TRACK_HEIGHT);
}

static void test_click(GtkWindow *window)
{
	fixture_t fixture;

	show_silence(&fixture, window);
	expect_marker(&fixture, 0);
	expect_selection(&fixture, 0, 0);
	click(&fixture, 100, 0);
	expect_marker(&fixture, 100000);
	expect_selection(&fixture, 0, 0);

	/* The hand is not steady, and the marker is where it was pressed. */
	press(&fixture, 200, 0);
	move(&fixture, 2);
	release(&fixture, 2);
	expect_marker(&fixture, 200000);
	expect_selection(&fixture, 0, 0);

	/* A click keeps the selection. */
	drag(&fixture, 50, 80);
	click(&fixture, 300, 0);
	expect_marker(&fixture, 300000);
	expect_selection(&fixture, 50000, 80000);

	/* Something else takes the pointer, such as scrolling on a touch
	 * screen, or a second finger. */
	press(&fixture, 10, 0);
	g_signal_emit_by_name(find_controller(fixture.wave,
					      GTK_TYPE_GESTURE_DRAG),
			      "cancel", NULL);
	release(&fixture, 0);
	press(&fixture, 10, 0);
	g_signal_emit_by_name(find_controller(fixture.wave,
					      GTK_TYPE_GESTURE_ZOOM),
			      "begin", NULL);
	move(&fixture, 50);
	release(&fixture, 50);
	expect_marker(&fixture, 300000);
	expect_selection(&fixture, 50000, 80000);

	finish(&fixture);
}

static void test_select(GtkWindow *window)
{
	fixture_t fixture;
	GtkCssProvider *provider = use_plain_style();
	picture_t picture;
	const guint32 *row;

	show_silence(&fixture, window);
	drag(&fixture, 100, 200);
	expect_selection(&fixture, 100000, 200000);
	expect_marker(&fixture, 0);

	/* It is visible. */
	picture = take_picture(&fixture, TRACK_HEIGHT);
	row = picture.pixels + picture.width * 10;
	g_assert_cmpint(row[99], ==, row[10]);
	g_assert_cmpint(row[100], !=, row[10]);
	g_assert_cmpint(row[199], ==, row[100]);
	g_assert_cmpint(row[200], ==, row[10]);
	g_free(picture.pixels);

	/* From right to left */
	drag(&fixture, 300, 50);
	expect_selection(&fixture, 50000, 300000);

	/* Past both ends, in one drag */
	press(&fixture, 150, 0);
	move(&fixture, -1000);
	expect_selection(&fixture, 0, 150000);
	move(&fixture, 1000);
	expect_selection(&fixture, 150000, WIDTH * 1000);
	release(&fixture, 1000);
	drag(&fixture, 390, -20);
	expect_selection(&fixture, 0, 390000);

	/* Back to where it began: nothing is selected. */
	press(&fixture, 150, 0);
	move(&fixture, 50);
	move(&fixture, 0);
	release(&fixture, 0);
	expect_selection(&fixture, 150000, 150000);

	/* Shift extends from the marker, on both sides, also by dragging. */
	click(&fixture, 200, 0);
	click(&fixture, 250, GDK_SHIFT_MASK);
	expect_selection(&fixture, 200000, 250000);
	click(&fixture, 20, GDK_SHIFT_MASK);
	expect_selection(&fixture, 20000, 200000);
	press(&fixture, 201, GDK_SHIFT_MASK);
	move(&fixture, 1);
	release(&fixture, 1);
	expect_selection(&fixture, 200000, 202000);
	expect_marker(&fixture, 200000);

	gtk_style_context_remove_provider_for_display(
		gdk_display_get_default(), GTK_STYLE_PROVIDER(provider));
	g_object_unref(provider);
	finish(&fixture);
}

static gboolean has_grab_cursor(fixture_t *fixture, double x)
{
	GdkCursor *cursor;

	emit(fixture, GTK_TYPE_EVENT_CONTROLLER_MOTION, "motion", x);
	cursor = gtk_widget_get_cursor(fixture->wave);

	return cursor && g_strcmp0(gdk_cursor_get_name(cursor), "ew-resize")
		== 0;
}

static void test_edges(GtkWindow *window)
{
	fixture_t fixture;

	show_silence(&fixture, window);
	click(&fixture, 50, 0);
	drag(&fixture, 100, 200);
	g_assert_true(has_grab_cursor(&fixture, 50));
	g_assert_true(has_grab_cursor(&fixture, 97));
	g_assert_true(has_grab_cursor(&fixture, 203));
	g_assert_false(has_grab_cursor(&fixture, 96));
	g_assert_false(has_grab_cursor(&fixture, 150));
	g_assert_false(has_grab_cursor(&fixture, 204));

	/* Either edge, also across the other one */
	drag(&fixture, 201, 300);
	expect_selection(&fixture, 100000, 300000);
	drag(&fixture, 99, 120);
	expect_selection(&fixture, 120000, 300000);
	drag(&fixture, 120, 350);
	expect_selection(&fixture, 300000, 350000);

	/* Ctrl moves the edge that is nearer. */
	click(&fixture, 340, GDK_CONTROL_MASK);
	expect_selection(&fixture, 300000, 340000);
	click(&fixture, 200, GDK_CONTROL_MASK);
	expect_selection(&fixture, 200000, 340000);

	/* The pointer keeps its shape far from the edge. */
	press(&fixture, 340, 0);
	move(&fixture, 100);
	g_assert_true(has_grab_cursor(&fixture, 440));
	move(&fixture, 0);
	release(&fixture, 0);
	g_assert_false(has_grab_cursor(&fixture, 440));
	expect_selection(&fixture, 200000, 340000);

	/* The marker, which is first if both are there, but not with Ctrl */
	drag(&fixture, 52, 200);
	expect_marker(&fixture, 200000);
	press(&fixture, 200, 0);
	move(&fixture, 1000);
	expect_marker(&fixture, WIDTH * 1000);
	move(&fixture, 10);
	release(&fixture, 10);
	expect_marker(&fixture, 210000);
	expect_selection(&fixture, 200000, 340000);
	click(&fixture, 200, 0);
	press(&fixture, 200, GDK_CONTROL_MASK);
	move(&fixture, -20);
	release(&fixture, -20);
	expect_marker(&fixture, 200000);
	expect_selection(&fixture, 180000, 340000);

	finish(&fixture);
}

typedef struct {
	GtkAdjustment *scroll;
	double from;
} scrolling_t;

static gboolean is_right_of(gpointer data)
{
	scrolling_t *scrolling = data;

	return gtk_adjustment_get_value(scrolling->scroll) > scrolling->from;
}

static gboolean is_at_start(gpointer data)
{
	return gtk_adjustment_get_value(data) == 0;
}

/* The pointer stays where it is outside, and the view moves on. */
static void test_drag_scroll(GtkWindow *window)
{
	fixture_t fixture;
	scrolling_t scrolling;
	double end;

	show_silence(&fixture, window);
	set_zoom(&fixture, 100);
	gtk_adjustment_set_value(fixture.scroll, 1000);
	scrolling = (scrolling_t) { fixture.scroll, 1050 };

	press(&fixture, 200, 0);
	move(&fixture, 400);
	ui_wait_until(is_right_of, &scrolling);
	end = round(to_sample(&fixture, WIDTH));
	expect_selection(&fixture, 120000, end);
	/* Inside, it stops. */
	move(&fixture, 100);
	scrolling.from = gtk_adjustment_get_value(fixture.scroll);
	draw(&fixture);
	g_assert_cmpfloat(gtk_adjustment_get_value(fixture.scroll), ==,
			  scrolling.from);
	move(&fixture, -400);
	ui_wait_until(is_at_start, fixture.scroll);
	expect_selection(&fixture, 0, 120000);
	release(&fixture, -400);

	/* The outermost pixel is enough. */
	gtk_adjustment_set_value(fixture.scroll, 100);
	press(&fixture, 200, 0);
	move(&fixture, -200);
	ui_wait_until(is_at_start, fixture.scroll);
	release(&fixture, -200);

	/* The marker, up to the end */
	click(&fixture, 10, 0);
	press(&fixture, 10, 0);
	move(&fixture, 5000);
	scrolling.from = WIDTH * 9 - 1;
	ui_wait_until(is_right_of, &scrolling);
	release(&fixture, 5000);
	expect_marker(&fixture, WIDTH * 1000);

	/* Not after the end of the drag */
	gtk_adjustment_set_value(fixture.scroll, 500);
	draw(&fixture);
	g_assert_cmpfloat(gtk_adjustment_get_value(fixture.scroll), ==, 500);

	/* The view may go away during a drag. */
	press(&fixture, 200, 0);
	move(&fixture, 400);
	finish(&fixture);
}

static void test_keys(GtkWindow *window)
{
	const GdkModifierType both = GDK_CONTROL_MASK | GDK_SHIFT_MASK;
	fixture_t fixture;

	show_silence(&fixture, window);
	ui_press_key(fixture.view, GDK_KEY_Right, GDK_CONTROL_MASK);
	ui_press_key(fixture.view, GDK_KEY_Right, GDK_CONTROL_MASK);
	expect_marker(&fixture, 20000);
	ui_press_key(fixture.view, GDK_KEY_KP_Left, GDK_CONTROL_MASK);
	expect_marker(&fixture, 10000);
	ui_press_key(fixture.view, GDK_KEY_Left, GDK_CONTROL_MASK);
	ui_press_key(fixture.view, GDK_KEY_Left, GDK_CONTROL_MASK);
	expect_marker(&fixture, 0);
	ui_press_key(fixture.view, GDK_KEY_End, GDK_CONTROL_MASK);
	expect_marker(&fixture, WIDTH * 1000);
	ui_press_key(fixture.view, GDK_KEY_Home, GDK_CONTROL_MASK);
	expect_marker(&fixture, 0);
	expect_selection(&fixture, 0, 0);

	/* From the marker to both sides, then the other edge */
	click(&fixture, 100, 0);
	ui_press_key(fixture.view, GDK_KEY_Right, GDK_SHIFT_MASK);
	expect_selection(&fixture, 100000, 110000);
	ui_press_key(fixture.view, GDK_KEY_Left, GDK_SHIFT_MASK);
	ui_press_key(fixture.view, GDK_KEY_Left, GDK_SHIFT_MASK);
	expect_selection(&fixture, 90000, 100000);
	ui_press_key(fixture.view, GDK_KEY_Right, both);
	expect_selection(&fixture, 90000, 110000);
	ui_press_key(fixture.view, GDK_KEY_End, both);
	ui_press_key(fixture.view, GDK_KEY_Home, GDK_SHIFT_MASK);
	expect_selection(&fixture, 0, WIDTH * 1000);
	expect_marker(&fixture, 100000);

	/* Single samples, and the view follows. */
	set_zoom(&fixture, 0);
	ui_press_key(fixture.view, GDK_KEY_Home, GDK_CONTROL_MASK);
	expect_near(to_sample(&fixture, 0), 0, 0);
	ui_press_key(fixture.view, GDK_KEY_Right, GDK_CONTROL_MASK);
	expect_marker(&fixture, 1);
	glame_wave_view_set_marker(get_view(&fixture), 5000);
	ui_press_key(fixture.view, GDK_KEY_Right, GDK_CONTROL_MASK);
	expect_marker(&fixture, 5001);
	expect_near(to_x(&fixture, 5001), WIDTH / 2, 1e-6);

	finish(&fixture);
}

static void insert(gpsm_swfile_t *track, long pos, long n)
{
	SAMPLE *silence = g_new0(SAMPLE, n);
	swfd_t from, to = sw_open(gpsm_swfile_filename(track), O_RDWR);
	gpsm_swfile_t *source = gpsm_newswfile_with("source", RATE, 0.0);

	append(source, silence, n);
	from = sw_open(gpsm_swfile_filename(source), O_RDONLY);
	sw_lseek(to, pos * SAMPLE_SIZE, SEEK_SET);
	g_assert_cmpint(sw_sendfile(to, from, n * SAMPLE_SIZE,
				    SWSENDFILE_INSERT), ==, 0);
	sw_close(from);
	sw_close(to);
	gpsm_item_destroy((gpsm_item_t *)source);
	gpsm_notify_swapfile_insert(gpsm_swfile_filename(track), pos, n);
	g_free(silence);
}

/* The sample at this place in the group */
static SAMPLE read_sample(gpsm_swfile_t *track, gint64 pos)
{
	swfd_t fd = sw_open(gpsm_swfile_filename(track), O_RDONLY);
	SAMPLE sample;

	sw_lseek(fd, (pos - gpsm_item_hposition(track)) * SAMPLE_SIZE,
		 SEEK_SET);
	g_assert_cmpint(sw_read(fd, &sample, SAMPLE_SIZE), ==, SAMPLE_SIZE);
	sw_close(fd);

	return sample;
}

/* The selection has the samples from 2000 up to 3000, and the marker is at
 * 2500. */
static void expect_audio(fixture_t *fixture, gpsm_swfile_t *track)
{
	GlameWaveView *view = get_view(fixture);
	gint64 start;
	gint64 length = glame_wave_view_get_selection(view, &start);

	g_assert_cmpint(length, ==, 1000);
	g_assert_cmpfloat(read_sample(track, start), ==, 2000);
	g_assert_cmpfloat(read_sample(track, start + length - 1), ==, 2999);
	g_assert_cmpfloat(read_sample(track, glame_wave_view_get_marker(view)),
			  ==, 2500);
}

static void test_follow_audio(GtkWindow *window)
{
	const long n = 10000, start = 500;
	SAMPLE *samples = g_new(SAMPLE, n);
	fixture_t fixture;
	gpsm_swfile_t *tracks[2];
	long i;

	/* Each sample is different. */
	for (i = 0; i < n; i++) {
		samples[i] = i;
	}
	init_fixture(&fixture);
	for (i = 0; i < 2; i++) {
		tracks[i] = add_track(&fixture, start, samples, n);
	}
	show(&fixture, window, WIDTH, 2 * TRACK_HEIGHT);
	glame_wave_view_set_selection(get_view(&fixture), start + 2000, 1000);
	glame_wave_view_set_marker(get_view(&fixture), start + 2500);
	expect_audio(&fixture, tracks[0]);

	/* An edit changes both tracks, but moves the selection once. */
	for (i = 0; i < 2; i++) {
		insert(tracks[i], 0, 300);
	}
	expect_selection(&fixture, start + 2300, start + 3300);
	expect_audio(&fixture, tracks[0]);
	expect_audio(&fixture, tracks[1]);
	for (i = 0; i < 2; i++) {
		cut_at(tracks[i], 100, 500);
	}
	expect_audio(&fixture, tracks[0]);
	expect_audio(&fixture, tracks[1]);
	draw(&fixture);
	expect_audio(&fixture, tracks[0]);

	/* Right at the edges of the selection, and behind it */
	insert(tracks[0], 1800, 10);
	expect_audio(&fixture, tracks[0]);
	insert(tracks[0], 2810, 10);
	expect_audio(&fixture, tracks[0]);
	cut_at(tracks[0], 2810, 10);
	expect_audio(&fixture, tracks[0]);
	cut_at(tracks[0], 1800, 10);
	expect_audio(&fixture, tracks[0]);
	append(tracks[0], samples, 10);
	expect_audio(&fixture, tracks[0]);

	/* Inside, the selection grows and shrinks. */
	insert(tracks[0], 2000, 10);
	expect_selection(&fixture, start + 1800, start + 2810);
	cut_at(tracks[0], 1700, 200);
	expect_selection(&fixture, start + 1700, start + 2610);
	expect_marker(&fixture, start + 2110);
	cut_at(tracks[0], 1000, 2000);
	expect_selection(&fixture, start + 1000, start + 1000);
	expect_marker(&fixture, start + 1000);

	/* An empty selection stays empty. */
	insert(tracks[0], 1000, 10);
	expect_selection(&fixture, start + 1010, start + 1010);

	/* Edits during a drag. */
	set_zoom(&fixture, 10);
	gtk_adjustment_set_value(fixture.scroll, 0);
	press(&fixture, 200, 0);
	move(&fixture, 50);
	expect_selection(&fixture, 2000, 2500);
	insert(tracks[0], 0, 100);
	expect_selection(&fixture, 2100, 2600);
	move(&fixture, 70);
	expect_selection(&fixture, 2100, 2700);
	release(&fixture, 70);

	finish(&fixture);
	g_free(samples);
}

typedef enum {
	EDIT_PASTE,
	EDIT_DELETE
} edit_t;

/* The first track or the second one is short. The other one has the audio that
 * is selected. */
static void edit_unequal(GtkWindow *window, int short_track, long length,
			 edit_t edit, long pos)
{
	const long n = 5000;
	SAMPLE *samples = g_new(SAMPLE, n);
	fixture_t fixture;
	gpsm_swfile_t *tracks[2];
	gpsm_item_t *group;
	long i;

	for (i = 0; i < n; i++) {
		samples[i] = i;
	}
	init_fixture(&fixture);
	for (i = 0; i < 2; i++) {
		tracks[i] = add_track(&fixture, 0, samples,
				      i == short_track ? length : n);
	}
	show(&fixture, window, WIDTH, 2 * TRACK_HEIGHT);
	glame_wave_view_set_marker(get_view(&fixture), 2500);
	glame_wave_view_set_selection(get_view(&fixture), 2000, 1000);

	group = (gpsm_item_t *)fixture.group;
	if (edit == EDIT_PASTE) {
		g_assert_cmpint(clipboard_copy(group, 0, 200), ==, 0);
		g_assert_cmpint(clipboard_paste(group, pos), ==, 0);
		expect_selection(&fixture, 2200, 3200);
	} else {
		g_assert_cmpint(clipboard_delete(group, pos, 200), ==, 0);
		expect_selection(&fixture, 1800, 2800);
	}
	expect_audio(&fixture, tracks[!short_track]);

	clipboard_empty();
	finish(&fixture);
	g_free(samples);
}

static void test_unequal_tracks(GtkWindow *window)
{
	int i;

	for (i = 0; i < 2; i++) {
		/* Behind the end of the short track, and across it */
		edit_unequal(window, i, 1000, EDIT_PASTE, 1500);
		edit_unequal(window, i, 1000, EDIT_DELETE, 900);
		/* During the paste, the short track grows over the
		 * selection. */
		edit_unequal(window, i, 2950, EDIT_PASTE, 500);
		edit_unequal(window, i, 2950, EDIT_DELETE, 500);
	}
}

/* The marker and the start of a drag can be in another track than the
 * selection. */
static void test_separate_tracks(GtkWindow *window)
{
	fixture_t fixture;
	gpsm_swfile_t *tracks[2];

	init_fixture(&fixture);
	tracks[0] = add_track(&fixture, 0, NULL, 1000);
	tracks[1] = add_track(&fixture, 0, NULL, 4000);
	show(&fixture, window, WIDTH, 2 * TRACK_HEIGHT);
	glame_wave_view_set_selection(get_view(&fixture), 100, 200);
	ui_press_key(fixture.view, GDK_KEY_End, GDK_CONTROL_MASK);

	insert(tracks[1], 2000, 1000);
	expect_marker(&fixture, 5000);
	cut_at(tracks[1], 2000, 1000);
	expect_marker(&fixture, 4000);
	expect_selection(&fixture, 100, 300);
	cut_at(tracks[0], 0, 50);
	expect_marker(&fixture, 4000);
	expect_selection(&fixture, 50, 250);
	glame_wave_view_set_marker(get_view(&fixture), 100);
	cut_at(tracks[0], 0, 50);
	expect_marker(&fixture, 50);
	expect_selection(&fixture, 0, 200);

	/* An edit between the press and the drag, and one during it */
	draw(&fixture);
	press(&fixture, 300, 0);
	cut_at(tracks[1], 2000, 100);
	move(&fixture, 50);
	expect_selection(&fixture, 2900,
			 llround(to_sample(&fixture, 350)));
	cut_at(tracks[1], 2000, 100);
	move(&fixture, 60);
	expect_selection(&fixture, 2800,
			 llround(to_sample(&fixture, 360)));
	release(&fixture, 60);

	/* Another track takes over. */
	glame_wave_view_set_selection(get_view(&fixture), 100, 200);
	gpsm_item_destroy((gpsm_item_t *)tracks[0]);
	insert(tracks[1], 0, 100);
	expect_selection(&fixture, 200, 400);

	finish(&fixture);
}

static void test_shorter(GtkWindow *window)
{
	fixture_t fixture;
	gpsm_swfile_t *track;

	init_fixture(&fixture);
	add_track(&fixture, 0, NULL, 1000);
	track = add_track(&fixture, 0, NULL, 5000);
	show(&fixture, window, WIDTH, 2 * TRACK_HEIGHT);

	/* Limited to the length */
	glame_wave_view_set_marker(get_view(&fixture), 6000);
	expect_marker(&fixture, 5000);
	glame_wave_view_set_marker(get_view(&fixture), -1);
	expect_marker(&fixture, 0);
	glame_wave_view_set_selection(get_view(&fixture), 500, 6000);
	expect_selection(&fixture, 500, 5000);

	glame_wave_view_set_marker(get_view(&fixture), 4000);
	gpsm_item_destroy((gpsm_item_t *)track);
	expect_marker(&fixture, 1000);
	expect_selection(&fixture, 500, 1000);
	draw(&fixture);

	/* A new recording does not take the marker along. */
	glame_wave_view_set_selection(get_view(&fixture), 0, 0);
	track = (gpsm_swfile_t *)gpsm_grp_first(fixture.group);
	append(track, NULL, 1000);
	expect_marker(&fixture, 1000);
	expect_selection(&fixture, 0, 0);

	/* Nothing left */
	gpsm_item_destroy((gpsm_item_t *)fixture.group);
	fixture.group = NULL;
	draw(&fixture);
	expect_marker(&fixture, 0);
	drag(&fixture, 10, 50);
	expect_selection(&fixture, 0, 0);

	finish(&fixture);
}

/* As during playback */
static void test_follow_marker(GtkWindow *window)
{
	GlameWaveView *view;
	fixture_t fixture;

	show_silence(&fixture, window);
	view = get_view(&fixture);
	set_zoom(&fixture, 100);
	gtk_adjustment_set_value(fixture.scroll, 0);

	/* It moves up to the middle, then the wave does, up to the end. */
	glame_wave_view_follow_marker(view, 10000);
	g_assert_cmpfloat(gtk_adjustment_get_value(fixture.scroll), ==, 0);
	glame_wave_view_follow_marker(view, 30000);
	g_assert_cmpfloat(to_x(&fixture, 30000), ==, WIDTH / 2);
	glame_wave_view_follow_marker(view, 31000);
	g_assert_cmpfloat(to_x(&fixture, 31000), ==, WIDTH / 2);
	glame_wave_view_follow_marker(view, WIDTH * 1000);
	g_assert_cmpfloat(to_x(&fixture, WIDTH * 1000), ==, WIDTH);

	/* A loop begins again. */
	glame_wave_view_follow_marker(view, 50000);
	g_assert_cmpfloat(to_x(&fixture, 50000), ==, WIDTH / 2);
	glame_wave_view_follow_marker(view, 49000);
	g_assert_cmpfloat(to_x(&fixture, 50000), ==, WIDTH / 2);

	/* This does not scroll. */
	glame_wave_view_set_marker(view, 0);
	g_assert_cmpfloat(to_x(&fixture, 50000), ==, WIDTH / 2);

	finish(&fixture);
}

/* The columns that differ between two pictures */
static int count_changes(const picture_t *old, const picture_t *new)
{
	int x, y, columns = 0;

	for (x = 0; x < old->width; x++) {
		for (y = 0; y < old->height; y++) {
			if (old->pixels[y * old->width + x]
			    != new->pixels[y * old->width + x]) {
				columns++;
				break;
			}
		}
	}

	return columns;
}

static void test_marker_redraw(GtkWindow *window)
{
	const long n = WIDTH * 1000;
	SAMPLE *sine = new_sine(n, 5000, 0.9);
	fixture_t fixture;
	picture_t pictures[2];
	int i;

	init_fixture(&fixture);
	add_track(&fixture, 0, sine, n);
	show(&fixture, window, WIDTH, TRACK_HEIGHT);
	set_zoom(&fixture, 7.3);
	gtk_adjustment_set_value(fixture.scroll, 1000.1);
	ui_wait_until(is_complete, &fixture);
	glame_wave_view_set_marker(get_view(&fixture),
				   to_sample(&fixture, 100));
	pictures[0] = take_picture(&fixture, TRACK_HEIGHT);

	/* The waves keep their picture, though the window draws a frame. */
	drawn_tracks = 0;
	for (i = 101; i <= 150; i++) {
		glame_wave_view_follow_marker(get_view(&fixture),
					      to_sample(&fixture, i));
		draw(&fixture);
	}
	g_assert_cmpint(drawn_tracks, ==, 0);
	pictures[1] = take_picture(&fixture, TRACK_HEIGHT);
	g_assert_cmpint(count_changes(&pictures[0], &pictures[1]), ==, 2);

	/* So the count means something. */
	gtk_adjustment_set_value(fixture.scroll, 1500);
	draw(&fixture);
	g_assert_cmpint(drawn_tracks, >, 0);

	for (i = 0; i < 2; i++) {
		g_free(pictures[i].pixels);
	}
	finish(&fixture);
	g_free(sine);
}

static void test_times(GtkWindow *window)
{
	fixture_t fixture;
	GlameWaveView *view;
	gpsm_swfile_t *track;

	init_fixture(&fixture);
	track = add_track(&fixture, 0, NULL, 100 * RATE);
	show(&fixture, window, WIDTH, TRACK_HEIGHT);
	view = get_view(&fixture);
	g_assert_true(ui_has_label(fixture.view, "Marker: 0:00.000"));
	g_assert_true(ui_has_label(fixture.view, "Selection: none"));

	glame_wave_view_set_marker(view, 65.25 * RATE);
	glame_wave_view_set_selection(view, 1.5 * RATE, 60 * RATE);
	g_assert_true(ui_has_label(fixture.view, "Marker: 1:05.250"));
	g_assert_true(ui_has_label(fixture.view,
				"Selection: 0:01.500 \u2013 1:01.500"));
	cut(track, RATE);
	g_assert_true(ui_has_label(fixture.view, "Marker: 1:04.250"));
	g_assert_true(ui_has_label(fixture.view,
				"Selection: 0:00.500 \u2013 1:00.500"));
	gpsm_swfile_set_samplerate(track, 2 * RATE);
	g_assert_true(ui_has_label(fixture.view, "Marker: 0:32.125"));

	gpsm_item_destroy((gpsm_item_t *)track);
	g_assert_true(ui_has_label(fixture.view, "Marker: \u2013"));

	finish(&fixture);
}


/*
 * The toggles
 */

static void toggle(fixture_t *fixture, int track, int i)
{
	g_signal_emit_by_name(get_toggle(fixture, track, i), "clicked");
}

/* The colour in a corner of the track, where the wave is not */
static guint32 get_colour(const picture_t *picture, int track, int x)
{
	return picture->pixels[(track * TRACK_HEIGHT + 10) * picture->width
		+ x];
}

static void test_toggles(GtkWindow *window)
{
	fixture_t fixture;
	GlameWaveView *view;
	gpsm_swfile_t *tracks[2];
	picture_t picture;
	int i;

	init_fixture(&fixture);
	for (i = 0; i < 2; i++) {
		tracks[i] = add_track(&fixture, 0, NULL, 1000 * WIDTH);
	}
	show(&fixture, window, WIDTH, 2 * TRACK_HEIGHT);
	view = get_view(&fixture);

	for (i = 0; i < 2; i++) {
		g_assert_true(glame_wave_view_is_active(view, i));
		g_assert_cmpint(glame_wave_view_get_flags(view, i), ==, 0);
		g_assert_cmpstr(gtk_widget_get_tooltip_text(
					get_toggle(&fixture, i, 0)), ==,
				"Active");
	}
	toggle(&fixture, 1, 1);
	g_assert_cmpint(glame_wave_view_get_flags(view, 0), ==, 0);
	g_assert_cmpint(glame_wave_view_get_flags(view, 1), ==, TRACK_RECORD);
	toggle(&fixture, 1, 3);
	g_assert_cmpint(glame_wave_view_get_flags(view, 1), ==,
			TRACK_RECORD | TRACK_SOLO);
	toggle(&fixture, 1, 1);
	toggle(&fixture, 1, 3);
	toggle(&fixture, 1, 2);
	g_assert_cmpint(glame_wave_view_get_flags(view, 1), ==, TRACK_MUTE);
	g_assert_true(glame_wave_view_is_active(view, 1));

	/* Only active tracks show the selection. */
	glame_wave_view_set_selection(view, 100000, 100000);
	toggle(&fixture, 0, 0);
	g_assert_false(glame_wave_view_is_active(view, 0));
	picture = take_picture(&fixture, 2 * TRACK_HEIGHT);
	g_assert_cmpint(get_colour(&picture, 0, 150), ==,
			get_colour(&picture, 0, 50));
	g_assert_cmpint(get_colour(&picture, 1, 150), !=,
			get_colour(&picture, 1, 50));
	g_free(picture.pixels);

	/* And it stays with their audio. */
	cut(tracks[0], 1000);
	expect_selection(&fixture, 100000, 200000);
	cut(tracks[1], 1000);
	expect_selection(&fixture, 99000, 199000);
	toggle(&fixture, 1, 0);
	cut(tracks[1], 1000);
	expect_selection(&fixture, 99000, 199000);
	cut(tracks[0], 1000);
	expect_selection(&fixture, 98000, 198000);

	/* The other track keeps its state. */
	gpsm_item_destroy((gpsm_item_t *)tracks[0]);
	draw(&fixture);
	g_assert_false(glame_wave_view_is_active(view, 0));
	g_assert_cmpint(glame_wave_view_get_flags(view, 0), ==, TRACK_MUTE);

	finish(&fixture);
}

static double get_top(fixture_t *fixture, int track)
{
	graphene_rect_t bounds;

	draw(fixture);
	g_assert_true(gtk_widget_compute_bounds(
		gtk_widget_get_parent(get_toggle(fixture, track, 0)),
		fixture->wave, &bounds));

	return bounds.origin.y;
}

/* The toggles scroll with their tracks, and come into view with the focus. */
static void test_toggle_focus(GtkWindow *window)
{
	fixture_t fixture;
	GtkAdjustment *vertical;
	double top;
	int i;

	init_fixture(&fixture);
	for (i = 0; i < 6; i++) {
		add_track(&fixture, 0, NULL, 1000);
	}
	show(&fixture, window, WIDTH, 2 * MIN_TRACK_HEIGHT);
	vertical = gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(fixture.view));

	top = get_top(&fixture, 0);
	expect_near(get_top(&fixture, 3), top + 3 * MIN_TRACK_HEIGHT, 0.01);
	gtk_adjustment_set_value(vertical, 30);
	expect_near(get_top(&fixture, 0), top - 30, 0.01);

	gtk_widget_grab_focus(get_toggle(&fixture, 4, 2));
	expect_near(get_top(&fixture, 4), top + MIN_TRACK_HEIGHT, 0.01);
	gtk_widget_grab_focus(get_toggle(&fixture, 2, 0));
	expect_near(get_top(&fixture, 2), top, 0.01);

	finish(&fixture);
}


/*
 * The ruler
 */

static void expect_label(double seconds, int digits, gint64 index,
			 const char *expected)
{
	glame_ruler_step_t step = { seconds, digits, 1 };
	char *label = glame_ruler_label(&step, index);

	g_assert_cmpstr(label, ==, expected);
	g_free(label);
}

static void test_labels(GtkWindow *window)
{
	expect_label(1, 0, 0, "0:00");
	expect_label(5, 0, 13, "1:05");
	expect_label(1800, 0, 3, "1:30:00");
	expect_label(86400, 0, 5, "120:00:00");
	expect_label(0.05, 2, 1199, "0:59.95");
	expect_label(0.05, 2, 1200, "1:00.00");
	expect_label(0.1, 1, 36003, "1:00:00.3");
	expect_label(0.000001, 6, 3600000001, "1:00:00.000001");
}

/* From less than a sample up to a day in one pixel. */
static void test_steps(GtkWindow *window)
{
	const double digit = 7;
	const double end = 100 * 3600;
	double scale, pixels;
	char *label, *next;
	glame_ruler_step_t step;

	for (scale = 1e7; scale > 1e-5; scale /= 1.1) {
		step = glame_ruler_fit(scale, end, digit);
		pixels = step.seconds * scale;
		label = glame_ruler_label(&step, ceil(end / step.seconds));
		next = glame_ruler_label(&step, ceil(end / step.seconds) + 1);
		g_assert_cmpstr(label, !=, next);
		g_assert_cmpfloat(pixels, >, strlen(label) * digit);
		g_assert_cmpfloat(pixels, <, 50 * digit);
		/* Ticks do not touch each other. */
		g_assert_cmpfloat(pixels / step.parts, >=, 5);
		g_free(label);
		g_free(next);
	}
}


/*
 * Speed
 */

/* The time from the begin to the end of each frame. */
typedef struct {
	gint64 start, total, longest;
	int count;
} frames_t;

static void begin_frame(GdkFrameClock *clock, frames_t *frames)
{
	frames->start = g_get_monotonic_time();
}

static void end_frame(GdkFrameClock *clock, frames_t *frames)
{
	gint64 time = g_get_monotonic_time() - frames->start;

	frames->total += time;
	frames->longest = MAX(frames->longest, time);
	frames->count++;
}

static gboolean scroll_on(GtkWidget *view, GdkFrameClock *clock, gpointer data)
{
	GtkAdjustment *scroll = data;

	gtk_adjustment_set_value(scroll,
				 gtk_adjustment_get_value(scroll) + 20);

	return G_SOURCE_CONTINUE;
}

static gboolean has_scrolled(gpointer data)
{
	return ((frames_t *)data)->count >= 60;
}

/* Prints how long the frames take. There is no limit for that, because other
 * programs may run meanwhile. Noise is the slowest to draw. */
static void test_hour(GtkWindow *window)
{
	const double zooms[] = { 0.25, 0.9, 1.5, 100, 700 };
	const long n = 1 << 21;
	SAMPLE *noise = g_new(SAMPLE, n);
	GdkFrameClock *clock;
	fixture_t fixture;
	frames_t frames;
	gpsm_swfile_t *track;
	guint i, tick;
	long j;

	for (j = 0; j < n; j++) {
		noise[j] = g_test_rand_double_range(-1.0, 1.0);
	}
	init_fixture(&fixture);
	for (i = 0; i < 2; i++) {
		track = add_track(&fixture, 0, noise, n);
		append(track, NULL, HOUR - n);
	}
	show(&fixture, window, 1100, 600);
	ui_wait_until(is_complete, &fixture);

	clock = gtk_widget_get_frame_clock(fixture.window);
	g_signal_connect(clock, "before-paint", G_CALLBACK(begin_frame),
			 &frames);
	g_signal_connect(clock, "after-paint", G_CALLBACK(end_frame), &frames);
	for (i = 0; i < G_N_ELEMENTS(zooms); i++) {
		set_zoom(&fixture, zooms[i]);
		gtk_adjustment_set_value(fixture.scroll, 0);
		frames = (frames_t) { g_get_monotonic_time() };
		tick = gtk_widget_add_tick_callback(fixture.view, scroll_on,
						    fixture.scroll, NULL);
		ui_wait_until(has_scrolled, &frames);
		gtk_widget_remove_tick_callback(fixture.view, tick);
		g_test_message("%g samples per pixel: %.1f ms for a frame, at"
			       " most %.1f ms", zooms[i],
			       frames.total / 1000.0 / frames.count,
			       frames.longest / 1000.0);
	}
	g_signal_handlers_disconnect_by_data(clock, &frames);

	finish(&fixture);
	g_free(noise);
}

void add_tests(void)
{
	ui_add_test("/wave-view/pictures", test_pictures);
	ui_add_test("/wave-view/blink", test_blink);
	ui_add_test("/wave-view/edits", test_edits);
	ui_add_test("/wave-view/positions", test_positions);
	ui_add_test("/wave-view/zooming", test_zooming);
	ui_add_test("/wave-view/changed", test_changed);
	ui_add_test("/wave-view/changes", test_changes);
	ui_add_test("/wave-view/click", test_click);
	ui_add_test("/wave-view/select", test_select);
	ui_add_test("/wave-view/edges", test_edges);
	ui_add_test("/wave-view/drag-scroll", test_drag_scroll);
	ui_add_test("/wave-view/keys", test_keys);
	ui_add_test("/wave-view/follow-audio", test_follow_audio);
	ui_add_test("/wave-view/unequal-tracks", test_unequal_tracks);
	ui_add_test("/wave-view/separate-tracks", test_separate_tracks);
	ui_add_test("/wave-view/shorter", test_shorter);
	ui_add_test("/wave-view/follow-marker", test_follow_marker);
	ui_add_test("/wave-view/marker-redraw", test_marker_redraw);
	ui_add_test("/wave-view/times", test_times);
	ui_add_test("/wave-view/toggles", test_toggles);
	ui_add_test("/wave-view/toggle-focus", test_toggle_focus);
	ui_add_test("/wave-view/labels", test_labels);
	ui_add_test("/wave-view/steps", test_steps);
	ui_add_test("/wave-view/hour", test_hour);
}
