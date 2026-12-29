/* The wave view shows the tracks of a group, and zooms and scrolls them.
 *
 * The pictures that this compares with are in wave-view/. To replace them after
 * a wanted change, copy the new ones from build/tests/ui/wave-view-*.png. */

#include <math.h>
#include <string.h>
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
	GtkWidget *window;
	GtkAdjustment *scroll;
} fixture_t;

/* A picture without the ruler, whose height depends on the font. */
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

static void cut(gpsm_swfile_t *track, long n)
{
	swfd_t fd = sw_open(gpsm_swfile_filename(track), O_RDWR);

	g_assert_cmpint(sw_sendfile(SW_NOFILE, fd, n * SAMPLE_SIZE,
				    SWSENDFILE_CUT), ==, 0);
	sw_close(fd);
	gpsm_notify_swapfile_cut(gpsm_swfile_filename(track), 0, n);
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

/* Shows the group, with this height for the tracks. */
static void show(fixture_t *fixture, GtkWindow *parent, int width, int height)
{
	GtkWidget *scrolled = gtk_scrolled_window_new();
	int ruler;

	fixture->view = glame_wave_view_new(fixture->group);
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
	gtk_window_set_default_size(GTK_WINDOW(fixture->window), width,
				    ruler - MIN_TRACK_HEIGHT + height);
	gtk_window_present(GTK_WINDOW(fixture->window));
	ui_wait_until(is_mapped, fixture->view);
	g_signal_connect(gtk_widget_get_frame_clock(fixture->window),
			 "before-paint", G_CALLBACK(frame_begins), NULL);
	draw(fixture);
	g_assert_cmpint(gtk_widget_get_width(fixture->view), ==, width);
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
	int all;

	draw(fixture);
	texture = gdk_texture_new_from_filename(path, NULL);
	g_assert_nonnull(texture);
	picture.width = gdk_texture_get_width(texture);
	picture.height = height;
	all = gdk_texture_get_height(texture);
	g_assert_cmpint(all, >, height);
	pixels = g_new(guint32, picture.width * all);
	gdk_texture_download(texture, (guchar *)pixels, picture.width * 4);
	picture.pixels = g_memdup2(pixels + picture.width * (all - height),
				   picture.width * height * 4);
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
		" font: 10px monospace; }");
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
 * the theme, so compare with the pixel next to the line. */
static gboolean has_wave(fixture_t *fixture)
{
	picture_t picture = take_picture(fixture, TRACK_HEIGHT);
	const guint32 *row = picture.pixels
		+ picture.width * (TRACK_HEIGHT / 2 - 5);
	int x, different = 0;

	for (x = 1; x < picture.width; x++) {
		different += abs(brightness(row[x]) - brightness(row[0])) > 64;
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
	g_signal_emit_by_name(find_controller(fixture->view,
					      GTK_TYPE_EVENT_CONTROLLER_SCROLL),
			      "scroll", 0.0, dy, &handled);
	modifiers = 0;

	return handled;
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
	g_signal_emit_by_name(find_controller(fixture.view,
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
	pinch = find_controller(fixture.view, GTK_TYPE_GESTURE_ZOOM);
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
	show(&fixture, window, 1200, 600);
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
	ui_add_test("/wave-view/changes", test_changes);
	ui_add_test("/wave-view/labels", test_labels);
	ui_add_test("/wave-view/steps", test_steps);
	ui_add_test("/wave-view/hour", test_hour);
}
