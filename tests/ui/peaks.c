/* GlamePeaks gives the same extremes as looking at all samples, and reads no
 * more of them than it needs. */

#include <float.h>
#include <math.h>
#include "glame_peaks.h"
#include "glame_types.h"
#include "swapfile.h"
#include "ui_test.h"

#define HOUR (3600 * 44100L)

/* A track, and what the cache of its peaks should know. */
typedef struct {
	gpsm_swfile_t *track;
	GArray *samples;	/* a copy, of SAMPLE */
	GlamePeaks *peaks;
	gboolean changed;	/* since the last question */
} fixture_t;

typedef struct {
	fixture_t *fixture;
	gint64 first;
	int n, zoom;
	glame_peak_t *peaks;
} question_t;

/* All samples that were read. Atomic, because threads read them. */
static gint samples_read;

/* Hold it to make jobs wait before they read. */
static GMutex may_read;

ssize_t __real_sw_read(swfd_t fd, void *buf, size_t count);

ssize_t __wrap_sw_read(swfd_t fd, void *buf, size_t count)
{
	ssize_t res;

	g_mutex_lock(&may_read);
	res = __real_sw_read(fd, buf, count);
	g_mutex_unlock(&may_read);
	g_atomic_int_add(&samples_read, count / SAMPLE_SIZE);

	return res;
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

/* Returns how many samples were read since the last call. */
static int count_read(void)
{
	return g_atomic_int_exchange(&samples_read, 0);
}


/*
 * Tracks and changes
 */

static void open_swapfile(void)
{
	static int count;
	char *path = g_strdup_printf("%s/swap%i", g_get_home_dir(), count++);

	g_assert_cmpint(swapfile_creat(path, 0), ==, 0);
	g_assert_cmpint(gpsm_init(path, 5), ==, 0);
	g_free(path);
}

static void set_changed(GlamePeaks *peaks, gboolean *changed)
{
	*changed = TRUE;
}

static void watch(fixture_t *fixture)
{
	fixture->peaks = glame_peaks_new(fixture->track);
	fixture->changed = TRUE;
	g_signal_connect(fixture->peaks, "changed",
			 G_CALLBACK(set_changed), &fixture->changed);
}

/* The next noise. Tests set it to make few samples stand out. */
static double loudness = 1.0;

static SAMPLE *new_noise(int n)
{
	SAMPLE *noise = g_new(SAMPLE, n);
	int i;

	for (i = 0; i < n; i++) {
		noise[i] = loudness * g_test_rand_double_range(-1.0, 1.0);
	}

	return noise;
}

static long filename(fixture_t *fixture)
{
	return gpsm_swfile_filename(fixture->track);
}

static void write_noise(fixture_t *fixture, long pos, int n)
{
	SAMPLE *noise = new_noise(n);
	swfd_t fd = sw_open(filename(fixture), O_RDWR);

	sw_lseek(fd, pos * SAMPLE_SIZE, SEEK_SET);
	g_assert_cmpint(sw_write(fd, noise, n * SAMPLE_SIZE), ==,
			n * SAMPLE_SIZE);
	sw_close(fd);
	memcpy(&g_array_index(fixture->samples, SAMPLE, pos), noise,
	       n * SAMPLE_SIZE);
	g_free(noise);
}

static void change_noise(fixture_t *fixture, long pos, int n)
{
	write_noise(fixture, pos, n);
	gpsm_notify_swapfile_change(filename(fixture), pos, n);
}

static void cut_silently(fixture_t *fixture, long pos, int n)
{
	swfd_t fd = sw_open(filename(fixture), O_RDWR);

	sw_lseek(fd, pos * SAMPLE_SIZE, SEEK_SET);
	g_assert_cmpint(sw_sendfile(SW_NOFILE, fd, n * SAMPLE_SIZE,
				    SWSENDFILE_CUT), ==, 0);
	sw_close(fd);
	g_array_remove_range(fixture->samples, pos, n);
}

static void cut_samples(fixture_t *fixture, long pos, int n)
{
	cut_silently(fixture, pos, n);
	gpsm_notify_swapfile_cut(filename(fixture), pos, n);
}

static void insert_silently(fixture_t *fixture, long pos, int n)
{
	gpsm_swfile_t *other = gpsm_newswfile("noise");
	SAMPLE *noise = new_noise(n);
	swfd_t from = sw_open(gpsm_swfile_filename(other), O_RDWR);
	swfd_t to = sw_open(filename(fixture), O_RDWR);

	sw_write(from, noise, n * SAMPLE_SIZE);
	sw_lseek(from, 0, SEEK_SET);
	sw_lseek(to, pos * SAMPLE_SIZE, SEEK_SET);
	g_assert_cmpint(sw_sendfile(to, from, n * SAMPLE_SIZE,
				    SWSENDFILE_INSERT), ==, 0);
	sw_close(from);
	sw_close(to);
	gpsm_item_destroy((gpsm_item_t *)other);
	g_array_insert_vals(fixture->samples, pos, noise, n);
	g_free(noise);
}

static void insert_noise(fixture_t *fixture, long pos, int n)
{
	insert_silently(fixture, pos, n);
	gpsm_notify_swapfile_insert(filename(fixture), pos, n);
}

static void init_fixture(fixture_t *fixture, int n)
{
	open_swapfile();
	fixture->track = gpsm_newswfile("track");
	fixture->samples = g_array_new(FALSE, FALSE, SAMPLE_SIZE);
	watch(fixture);
	if (n > 0) {
		insert_noise(fixture, 0, n);
	}
}

static gboolean is_finalized(gpointer data)
{
	return *(gpointer *)data == NULL;
}

static void clear_fixture(fixture_t *fixture)
{
	gpointer peaks = fixture->peaks;

	g_object_add_weak_pointer(G_OBJECT(peaks), &peaks);
	g_object_unref(fixture->peaks);
	g_assert_true(is_finalized(&peaks));
	g_array_unref(fixture->samples);
	gpsm_item_destroy((gpsm_item_t *)fixture->track);
	/* A job may still be reading. */
	ui_wait_until(is_closed, NULL);
	gpsm_close();
}


/*
 * Questions
 */

/* Asks once, and then only after "changed". */
static gboolean is_answered(gpointer data)
{
	question_t *question = data;

	if (!question->fixture->changed) {
		return FALSE;
	}
	question->fixture->changed = FALSE;

	return glame_peaks_get(question->fixture->peaks, question->first,
			       question->n, question->zoom, question->peaks);
}

/* Returns the answer. Free it. */
static glame_peak_t *ask(fixture_t *fixture, gint64 first, int n, int zoom)
{
	question_t question = { fixture, first, n, zoom };

	question.peaks = g_new(glame_peak_t, n);
	fixture->changed = TRUE;
	ui_wait_until(is_answered, &question);

	return question.peaks;
}

static void expect_peaks(fixture_t *fixture, gint64 first, int n, int zoom)
{
	glame_peak_t *peaks = ask(fixture, first, n, zoom);
	gint64 pos = first * zoom, end;
	SAMPLE sample;
	float min, max;
	int i;

	for (i = 0; i < n; i++) {
		min = FLT_MAX;
		max = -FLT_MAX;
		end = MIN((first + i + 1) * zoom, fixture->samples->len);
		for (; pos < end; pos++) {
			sample = g_array_index(fixture->samples, SAMPLE, pos);
			min = MIN(sample, min);
			max = MAX(sample, max);
		}
		g_assert_cmpfloat(peaks[i].min, ==, min);
		g_assert_cmpfloat(peaks[i].max, ==, max);
	}
	g_free(peaks);
}

/* Small and large zoom levels are equally likely. */
static int random_zoom(int length)
{
	return exp(g_test_rand_double_range(0.0, log(length + 2.0)));
}

static void expect_random_peaks(fixture_t *fixture)
{
	int length = fixture->samples->len;
	int zoom = random_zoom(length);
	int buckets = length / zoom + 1;

	expect_peaks(fixture, g_test_rand_int_range(0, buckets),
		     g_test_rand_int_range(1, 2000), zoom);
}


/*
 * Tests
 */

static void test_ranges(void)
{
	fixture_t fixture;
	int i;

	init_fixture(&fixture, 1000000);
	for (i = 0; i < 200; i++) {
		expect_random_peaks(&fixture);
	}
	/* The whole track, and the end in the middle of a bucket. */
	expect_peaks(&fixture, 0, 1, 1000000);
	expect_peaks(&fixture, 0, 2, 999999);
	expect_peaks(&fixture, 0, 1, G_MAXINT);
	clear_fixture(&fixture);
}

static void change_at_random(fixture_t *fixture)
{
	int length = fixture->samples->len;
	int pos = g_test_rand_int_range(0, length);
	int n = random_zoom(MIN(length - pos, 100000));

	n = MIN(n, length - pos);
	switch (g_test_rand_int_range(0, 4)) {
	case 0:
		insert_noise(fixture, pos, n);
		break;
	case 1:
		/* Like a recording */
		insert_noise(fixture, length, n);
		break;
	case 2:
		cut_samples(fixture, pos, n);
		break;
	default:
		change_noise(fixture, pos, n);
	}
}

static void test_changes(void)
{
	fixture_t fixture;
	glame_peak_t peaks[2000];
	int i, zoom;

	init_fixture(&fixture, 1000000);
	for (i = 0; i < 300; i++) {
		zoom = 1 << g_test_rand_int_range(9, 16);
		if (g_test_rand_bit()) {
			/* The change comes in the middle of the work. */
			glame_peaks_get(fixture.peaks, 0, G_N_ELEMENTS(peaks),
					zoom, peaks);
		} else {
			expect_peaks(&fixture, 0, G_N_ELEMENTS(peaks), zoom);
		}
		change_at_random(&fixture);
		expect_peaks(&fixture, 0, G_N_ELEMENTS(peaks), zoom);
		expect_random_peaks(&fixture);
	}
	clear_fixture(&fixture);
}

/* Replacing samples cuts and inserts, but sends only one signal, for the range.
 * A job that reads in between sees everything behind it moved. */
static void test_replace(void)
{
	const int first = 512, n = 256, zoom = 1024;
	fixture_t fixture;
	glame_peak_t peaks[256];

	init_fixture(&fixture, 1000000);
	count_read();
	g_mutex_lock(&may_read);
	g_assert_false(glame_peaks_get(fixture.peaks, first, n, zoom, peaks));
	cut_silently(&fixture, 1000, 5000);
	g_mutex_unlock(&may_read);
	/* Without the main loop, which must not run during a change. */
	while (g_atomic_int_get(&samples_read) < n * zoom) {
		g_usleep(100);
	}
	insert_silently(&fixture, 1000, 5000);
	gpsm_notify_swapfile_change(filename(&fixture), 1000, 5000);

	expect_peaks(&fixture, first, n, zoom);
	/* From the blocks */
	expect_peaks(&fixture, first / 2, n / 2, 2 * zoom);
	clear_fixture(&fixture);
}

static void expect_borders(fixture_t *fixture)
{
	expect_peaks(fixture, 0, 600, 1024);
	expect_peaks(fixture, 0, 300, 2048);
}

/* One loud sample changes only the bucket that it is in. */
static void test_borders(void)
{
	const int borders[] = { 1024, 5 * 1024, 256 * 1024 };
	fixture_t fixture;
	guint i;
	int pos;

	init_fixture(&fixture, 600000);
	expect_borders(&fixture);
	loudness = 1000.0;
	for (i = 0; i < G_N_ELEMENTS(borders); i++) {
		for (pos = borders[i] - 2; pos <= borders[i] + 2; pos++) {
			insert_noise(&fixture, pos, 1);
			expect_borders(&fixture);
			cut_samples(&fixture, pos, 1);
			expect_borders(&fixture);
			change_noise(&fixture, pos, 1);
			expect_borders(&fixture);
		}
	}
	loudness = 1.0;
	clear_fixture(&fixture);
}

/* Never waits, and does not make up an answer. */
static void test_unknown(void)
{
	fixture_t fixture;
	glame_peak_t peaks[4];

	init_fixture(&fixture, 300);
	count_read();
	g_assert_false(glame_peaks_get(fixture.peaks, 0, 4, 100, peaks));
	g_assert_cmpfloat(peaks[0].min, >, peaks[0].max);
	expect_peaks(&fixture, 0, 4, 100);

	/* Everything behind the end is known to be empty. */
	g_assert_true(glame_peaks_get(fixture.peaks, 3, 4, 100, peaks));
	g_assert_cmpfloat(peaks[0].min, >, peaks[0].max);
	g_assert_true(glame_peaks_get(fixture.peaks, G_MAXINT64 / 2, 4,
				      G_MAXINT, peaks));

	cut_samples(&fixture, 0, 300);
	g_assert_true(glame_peaks_get(fixture.peaks, 0, 4, 100, peaks));
	g_assert_cmpfloat(peaks[0].min, >, peaks[0].max);
	clear_fixture(&fixture);
}

static void test_nan(void)
{
	fixture_t fixture;
	SAMPLE nan = NAN;
	swfd_t fd;

	init_fixture(&fixture, 5000);
	fd = sw_open(filename(&fixture), O_RDWR);
	sw_lseek(fd, 1000 * SAMPLE_SIZE, SEEK_SET);
	sw_write(fd, &nan, SAMPLE_SIZE);
	sw_close(fd);
	g_array_index(fixture.samples, SAMPLE, 1000) = nan;
	gpsm_notify_swapfile_change(filename(&fixture), 1000, 1);

	expect_peaks(&fixture, 0, 1, 5000);
	expect_peaks(&fixture, 990, 20, 1);
	clear_fixture(&fixture);
}

/* Appends silence, without needing the disk space. */
static void add_silence(fixture_t *fixture, long n)
{
	long length = gpsm_item_hsize(fixture->track);
	swfd_t fd = sw_open(filename(fixture), O_RDWR);

	g_assert_cmpint(sw_ftruncate(fd, (length + n) * SAMPLE_SIZE), ==, 0);
	sw_close(fd);
	gpsm_notify_swapfile_insert(filename(fixture), length, n);
}

static void test_hour(void)
{
	const int width = 1000, zoom = HOUR / width;
	const long click = HOUR / 2;
	fixture_t fixture;
	SAMPLE one = 1.0;
	glame_peak_t *peaks;
	swfd_t fd;

	init_fixture(&fixture, 0);
	add_silence(&fixture, HOUR);
	fd = sw_open(filename(&fixture), O_RDWR);
	sw_lseek(fd, click * SAMPLE_SIZE, SEEK_SET);
	sw_write(fd, &one, SAMPLE_SIZE);
	sw_close(fd);
	gpsm_notify_swapfile_change(filename(&fixture), click, 1);

	/* One screen, with 0.6 seconds for 50 pixels. There may be up to 255
	 * more buckets on each side. */
	count_read();
	peaks = ask(&fixture, click / 512 - width / 2, width, 512);
	g_assert_cmpfloat(peaks[width / 2].max, ==, 1.0);
	g_assert_cmpfloat(peaks[width / 2 - 1].max, ==, 0.0);
	g_free(peaks);
	g_assert_cmpint(count_read(), <=, (width + 510) * 512);

	/* Scrolling back and forth reads only what is new. */
	g_free(ask(&fixture, click / 512, width, 512));
	g_assert_cmpint(count_read(), <=, (width / 2 + 255) * 512);
	g_free(ask(&fixture, click / 512 - width / 2, width, 512));
	g_assert_cmpint(count_read(), ==, 0);

	/* The whole track has to be read once. */
	peaks = ask(&fixture, 0, width, zoom);
	g_assert_cmpfloat(peaks[click / zoom].max, ==, 1.0);
	g_free(peaks);
	g_assert_cmpint(count_read(), <=, HOUR + HOUR / 50);

	/* But not for another zoom, or after a change at the start. */
	g_free(ask(&fixture, 0, width / 2, 2 * zoom));
	g_assert_cmpint(count_read(), <=, HOUR / 50);
	fd = sw_open(filename(&fixture), O_RDWR);
	sw_sendfile(SW_NOFILE, fd, SAMPLE_SIZE, SWSENDFILE_CUT);
	sw_close(fd);
	gpsm_notify_swapfile_cut(filename(&fixture), 0, 1);
	peaks = ask(&fixture, 0, width, zoom);
	g_assert_cmpfloat(peaks[(click - 1) / zoom].max, ==, 1.0);
	g_free(peaks);
	g_assert_cmpint(count_read(), <=, HOUR / 50);

	/* A second hour is too much for the memory limit. The cache starts
	 * again, with larger blocks. */
	add_silence(&fixture, HOUR);
	peaks = ask(&fixture, 0, width, 2 * zoom);
	g_assert_cmpfloat(peaks[(click - 1) / (2 * zoom)].max, ==, 1.0);
	g_free(peaks);
	g_assert_cmpint(count_read(), <=, 2 * HOUR + HOUR / 50);
	g_free(ask(&fixture, 0, width / 2, 4 * zoom));
	g_assert_cmpint(count_read(), <=, HOUR / 50);

	clear_fixture(&fixture);
}

static gpointer change_in_thread(gpointer data)
{
	int i;

	for (i = 0; i < 200; i++) {
		change_noise(data, i * 1000, 5000);
	}

	return NULL;
}

/* Networks write to tracks in threads of their own. */
static void test_thread(void)
{
	fixture_t fixture;
	GThread *thread;
	int i;

	init_fixture(&fixture, 300000);
	thread = g_thread_new("changes", change_in_thread, &fixture);
	for (i = 1; i < 50; i++) {
		g_free(ask(&fixture, 0, 300, i * 20));
	}
	g_thread_join(thread);
	/* The last signals arrive. */
	while (g_main_context_iteration(NULL, FALSE)) {
	}
	expect_peaks(&fixture, 0, 1000, 300);
	expect_peaks(&fixture, 0, 5000, 60);
	clear_fixture(&fixture);
}

static void test_links(void)
{
	fixture_t fixture, link;

	init_fixture(&fixture, 100000);
	link = fixture;
	link.track = gpsm_swfile_link(fixture.track);
	watch(&link);
	expect_peaks(&link, 0, 100, 1000);
	cut_samples(&fixture, 5000, 5000);
	change_noise(&fixture, 50000, 1);
	expect_peaks(&fixture, 0, 100, 1000);
	expect_peaks(&link, 0, 100, 1000);
	g_object_unref(link.peaks);
	gpsm_item_destroy((gpsm_item_t *)link.track);
	clear_fixture(&fixture);
}

/* The track goes away while a job reads it, and then the cache. */
static void test_destroy(void)
{
	fixture_t fixture;
	glame_peak_t peak;

	init_fixture(&fixture, 1000000);
	g_assert_false(glame_peaks_get(fixture.peaks, 0, 1, 1000000, &peak));
	fixture.changed = FALSE;
	gpsm_item_destroy((gpsm_item_t *)fixture.track);
	g_assert_true(fixture.changed);
	g_assert_true(glame_peaks_get(fixture.peaks, 0, 1, 1000000, &peak));
	g_assert_cmpfloat(peak.min, >, peak.max);

	g_object_unref(fixture.peaks);
	fixture.track = gpsm_newswfile("track");
	watch(&fixture);
	add_silence(&fixture, 1000000);
	g_assert_false(glame_peaks_get(fixture.peaks, 0, 1, 1000000, &peak));
	clear_fixture(&fixture);
}

static void drop_peaks(GlamePeaks *peaks, GlamePeaks **last)
{
	g_clear_object(last);
}

/* A handler drops the last reference. */
static void test_drop_in_handler(void)
{
	fixture_t fixture;
	glame_peak_t peak;

	init_fixture(&fixture, 1000);
	g_signal_connect(fixture.peaks, "changed", G_CALLBACK(drop_peaks),
			 &fixture.peaks);
	g_assert_false(glame_peaks_get(fixture.peaks, 0, 1, 1000, &peak));
	ui_wait_until(is_finalized, &fixture.peaks);

	watch(&fixture);
	g_signal_connect(fixture.peaks, "changed", G_CALLBACK(drop_peaks),
			 &fixture.peaks);
	change_noise(&fixture, 0, 10);
	g_assert_null(fixture.peaks);

	watch(&fixture);
	clear_fixture(&fixture);
}

void add_tests(void)
{
	g_test_add_func("/peaks/ranges", test_ranges);
	g_test_add_func("/peaks/changes", test_changes);
	g_test_add_func("/peaks/replace", test_replace);
	g_test_add_func("/peaks/borders", test_borders);
	g_test_add_func("/peaks/unknown", test_unknown);
	g_test_add_func("/peaks/nan", test_nan);
	g_test_add_func("/peaks/hour", test_hour);
	g_test_add_func("/peaks/thread", test_thread);
	g_test_add_func("/peaks/links", test_links);
	g_test_add_func("/peaks/destroy", test_destroy);
	g_test_add_func("/peaks/drop-in-handler", test_drop_in_handler);
}
