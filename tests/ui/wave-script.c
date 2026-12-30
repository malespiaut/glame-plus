/* Scheme code controls the wave editor. waveedit-play is also in play.c, which
 * has a fake sound device. */

#include <libguile.h>
#include "glame_export.h"
#include "glame_swapfile_page.h"
#include "glame_wave_view.h"
#include "glame_wave_window.h"
#include "glame_window.h"
#include "gpsm.h"
#include "swapfile.h"
#include "ui_test.h"

#define RATE 44100
#define FRAMES 100000
#define START 1000
#define LENGTH 500

static GtkWindow *main_window;
static gpsm_grp_t *project;


/* Scheme.
 */

/* Returns what the code evaluates to, as text, or the key of its error. */
static char *evaluate(const char *code)
{
	char *caught = g_strdup_printf(
		"(catch #t (lambda () (object->string %s))"
		" (lambda (key . args) (symbol->string key)))", code);
	char *guile = scm_to_utf8_string(scm_c_eval_string(caught));
	char *result = g_strdup(guile);

	free(guile);
	g_free(caught);

	return result;
}

static void expect(const char *code, const char *expected)
{
	char *result = evaluate(code);

	if (g_strcmp0(result, expected) != 0) {
		g_error("%s: %s, expected %s", code, result, expected);
	}
	g_free(result);
}

static void run(const char *code)
{
	expect(code, "#<unspecified>");
}

static void define(const char *name, const char *code)
{
	scm_c_define(name, scm_c_eval_string(code));
}


/* The project and the windows.
 */

static gpointer get_child(gpointer widget, GType type, const char *name)
{
	return gtk_widget_get_template_child(widget, type, name);
}

static gboolean is_open(gpointer page)
{
	return glame_swapfile_page_state(page) == GLAME_SWAPFILE_OPEN;
}

/* Exact as a float */
static float sample_at(long pos)
{
	return (pos % 1024) / 1024.0;
}

static void add_track(void)
{
	gpsm_swfile_t *swfile = gpsm_newswfile_with("track", RATE, 0.0);
	SAMPLE *samples = g_new(SAMPLE, FRAMES);
	swfd_t fd = sw_open(gpsm_swfile_filename(swfile), O_RDWR);
	long i;

	for (i = 0; i < FRAMES; i++) {
		samples[i] = sample_at(i);
	}
	g_assert_cmpint(sw_write(fd, samples, FRAMES * SAMPLE_SIZE), ==,
			FRAMES * SAMPLE_SIZE);
	sw_close(fd);
	g_free(samples);
	gpsm_invalidate_swapfile(gpsm_swfile_filename(swfile));
	g_assert_cmpint(gpsm_grp_append(project, (gpsm_item_t *)swfile), ==, 0);
}

static void open_project(GtkWindow *window)
{
	gpointer page = get_child(window, GLAME_TYPE_WINDOW, "swapfile_page");

	main_window = window;
	if (glame_swapfile_page_state(page) == GLAME_SWAPFILE_WELCOME) {
		gtk_widget_activate_action(page, "swapfile.create", NULL);
	}
	ui_wait_until(is_open, page);
	while (gpsm_grp_nritems(gpsm_root())) {
		gpsm_item_destroy(gpsm_grp_first(gpsm_root()));
	}
	project = gpsm_add_project("Song");
	add_track();
	add_track();
	define("project", "(car (gpsm-grp-items (gpsm-root)))");
}

static void settle(void)
{
	while (g_main_context_iteration(NULL, FALSE)) {
	}
}

static gboolean has_width(gpointer window)
{
	return gtk_widget_get_mapped(window) && gtk_adjustment_get_page_size(
		gtk_scrollable_get_hadjustment(GTK_SCROLLABLE(
			glame_wave_window_get_view(window)))) > 0;
}

/* Opens the item that the code evaluates to. */
static GlameWaveWindow *open_window(const char *item)
{
	GlameWaveWindow *old = glame_wave_window_get_active();
	GlameWaveWindow *window;
	char *code = g_strdup_printf("(waveedit-new %s)", item);

	run(code);
	g_free(code);
	window = glame_wave_window_get_active();
	g_assert_nonnull(window);
	g_assert_true(window != old);
	ui_wait_until(has_width, window);
	settle();

	return window;
}

static AdwDialog *get_dialog(gpointer window)
{
	return adw_application_window_get_visible_dialog(window);
}

static gboolean has_no_dialog(gpointer window)
{
	return !get_dialog(window);
}

static void close_dialog(gpointer window)
{
	g_assert_nonnull(get_dialog(window));
	adw_dialog_close(get_dialog(window));
	ui_wait_until(has_no_dialog, window);
}


/* No window, and wrong arguments.
 */

#define PLAY "(waveedit-play 0 10 0 #f #f #f #f)"

/* With valid arguments, and what they return without a window: the same as in
 * the old GUI. */
static const struct {
	const char *code, *result;
} calls[] = {
	{ "(waveedit-gpsm-grp)", "#f" },
	{ "(waveedit-get-marker)", "#<unspecified>" },
	{ "(waveedit-set-marker! 5)", "#<unspecified>" },
	{ "(waveedit-get-selection)", "#<unspecified>" },
	{ "(waveedit-set-selection! '(1 . 5))", "#<unspecified>" },
	{ "(waveedit-get-zoom)", "#<unspecified>" },
	{ "(waveedit-set-zoom! 2.5)", "#<unspecified>" },
	{ "(waveedit-get-scroll)", "#<unspecified>" },
	{ "(waveedit-set-scroll-position! 5)", "#<unspecified>" },
	{ PLAY, "#<unspecified>" },
	{ "(waveedit-cut)", "#f" },
	{ "(waveedit-copy)", "#f" },
	{ "(waveedit-paste)", "#f" },
	{ "(waveedit-delete)", "#f" },
	{ "(waveedit-undo)", "#f" },
	{ "(waveedit-redo)", "#f" },
	{ "(waveedit-export-selection)", "#f" },
};

static const char *wrong_types[] = {
	"(waveedit-new #f)",
	"(waveedit-new 5)",
	"(waveedit-set-marker! 1.5)",
	"(waveedit-set-marker! \"1\")",
	"(waveedit-set-marker! #f)",
	"(waveedit-set-selection! 5)",
	"(waveedit-set-selection! '())",
	"(waveedit-set-selection! '(1 2))",
	"(waveedit-set-selection! '(1.5 . 2))",
	"(waveedit-set-selection! '(1 . #f))",
	"(waveedit-set-zoom! 'x)",
	"(waveedit-set-zoom! 1+2i)",
	"(waveedit-set-zoom! +nan.0)",
	"(waveedit-set-scroll-position! 0.5)",
	"(waveedit-set-scroll-position! '(1))",
	"(waveedit-play #f 10 0 #f #f #f #f)",
	"(waveedit-play 0 1.5 0 #f #f #f #f)",
	"(waveedit-play 0 10 'x #f #f #f #f)",
	"(waveedit-play 0 10 0 1 #f #f #f)",
	"(waveedit-play 0 10 0 #f '() #f #f)",
	"(waveedit-play 0 10 0 #f #f 0 #f)",
	"(waveedit-play 0 10 0 #f #f #f \"\")",
};

static const char *too_large[] = {
	"(waveedit-set-marker! (expt 2 60))",
	"(waveedit-set-marker! (expt 10 100))",
	"(waveedit-set-selection! (cons 1 (expt 2 63)))",
	"(waveedit-set-selection! (cons (- (expt 2 63)) 1))",
	"(waveedit-set-scroll-position! (expt 2 64))",
	"(waveedit-play 0 (expt 2 64) 0 #f #f #f #f)",
};

/* One argument too many for each, and none for those that need some. */
static const char *wrong_numbers[] = {
	"(waveedit-new)", "(waveedit-new project 1)",
	"(waveedit-gpsm-grp 1)",
	"(waveedit-get-marker 1)",
	"(waveedit-set-marker!)", "(waveedit-set-marker! 1 2)",
	"(waveedit-get-selection 1)",
	"(waveedit-set-selection!)", "(waveedit-set-selection! 1 2)",
	"(waveedit-get-zoom 1)",
	"(waveedit-set-zoom!)", "(waveedit-set-zoom! 1 2)",
	"(waveedit-get-scroll 1)",
	"(waveedit-set-scroll-position!)",
	"(waveedit-set-scroll-position! 1 2)",
	"(waveedit-play)", "(waveedit-play 0 10 0 #f #f #f)",
	"(waveedit-play 0 10 0 #f #f #f #f #f)",
	"(waveedit-cut 1)",
	"(waveedit-copy 1)",
	"(waveedit-paste 1)",
	"(waveedit-delete 1)",
	"(waveedit-undo 1)",
	"(waveedit-redo 1)",
	"(waveedit-export-selection 1)",
};

static void expect_wrong_arguments(void)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS(wrong_types); i++) {
		expect(wrong_types[i], "wrong-type-arg");
	}
	for (i = 0; i < G_N_ELEMENTS(too_large); i++) {
		expect(too_large[i], "out-of-range");
	}
	for (i = 0; i < G_N_ELEMENTS(wrong_numbers); i++) {
		expect(wrong_numbers[i], "wrong-number-of-args");
	}
}

static void expect_no_window(void)
{
	guint i;

	g_assert_null(glame_wave_window_get_active());
	for (i = 0; i < G_N_ELEMENTS(calls); i++) {
		expect(calls[i].code, calls[i].result);
	}
	g_assert_null(get_dialog(main_window));
	expect_wrong_arguments();
}

static void test_no_window(GtkWindow *window)
{
	/* ~/.glame.scm and the console use this module. */
	expect("(defined? 'waveedit-new (resolve-module '(guile-user)))", "#t");

	/* Also without a swapfile */
	main_window = window;
	define("project", "#f");
	expect_no_window();
	open_project(window);
	expect_no_window();

	/* The closed one does not count. */
	gtk_window_close(GTK_WINDOW(open_window("project")));
	expect_no_window();
}

static void test_wrong_arguments(GtkWindow *window)
{
	open_project(window);
	open_window("project");
	run("(waveedit-set-marker! 42)");
	run("(waveedit-set-selection! '(10 . 20))");
	expect_wrong_arguments();
	expect("(waveedit-get-marker)", "42");
	expect("(waveedit-get-selection)", "(10 . 20)");
	g_assert_null(get_dialog(glame_wave_window_get_active()));
	g_assert_cmpint(gpsm_item_hsize(project), ==, FRAMES);
	g_assert_false(gpsm_op_can_undo((gpsm_item_t *)project));
}


/* Windows.
 */

static void test_new(GtkWindow *window)
{
	GlameWaveWindow *group, *track;

	open_project(window);
	group = open_window("project");
	expect("(gpsm-item-label (waveedit-gpsm-grp))", "\"Song\"");
	expect("(gpsm-item-hsize (waveedit-gpsm-grp))", "100000");
	expect("(length (gpsm-grp-items (waveedit-gpsm-grp)))", "2");

	/* The new window is the active one. */
	track = open_window("(car (gpsm-grp-items project))");
	expect("(length (gpsm-grp-items (waveedit-gpsm-grp)))", "1");
	run("(waveedit-set-marker! 5)");
	gtk_window_close(GTK_WINDOW(track));
	expect("(length (gpsm-grp-items (waveedit-gpsm-grp)))", "2");
	expect("(waveedit-get-marker)", "0");

	/* Says why it cannot open this one. */
	define("empty", "(gpsm-newgrp \"empty\")");
	run("(waveedit-new empty)");
	g_assert_true(glame_wave_window_get_active() == group);
	close_dialog(group);
	expect("(begin (gpsm-item-destroy empty) (waveedit-new empty))",
	       "glame-error");
	gtk_window_close(GTK_WINDOW(group));
}

static gboolean is_first(gpointer window)
{
	return (gpointer)glame_wave_window_get_active() == window;
}

/* The one that the user used last, also while another window has the focus, for
 * example the console. */
static void test_active(GtkWindow *window)
{
	GlameWaveWindow *first, *second;

	open_project(window);
	first = open_window("project");
	run("(waveedit-set-marker! 1)");
	second = open_window("project");
	run("(waveedit-set-marker! 2)");
	gtk_window_present(GTK_WINDOW(first));
	ui_wait_until(is_first, first);
	expect("(waveedit-get-marker)", "1");
	gtk_window_present(GTK_WINDOW(second));
	ui_wait_until(is_first, second);
	gtk_window_present(main_window);
	settle();
	expect("(waveedit-get-marker)", "2");
}

/* The group ends with the window, and the other way round. */
static void test_group(GtkWindow *window)
{
	GlameWaveWindow *wave;

	open_project(window);
	wave = open_window("project");
	define("grp", "(waveedit-gpsm-grp)");
	define("track", "(car (gpsm-grp-items grp))");
	expect("(equal? grp (waveedit-gpsm-grp))", "#t");
	gtk_window_close(GTK_WINDOW(wave));
	expect("(gpsm-item-hsize grp)", "glame-error");
	expect("(gpsm-item-hsize track)", "glame-error");
	expect("(gpsm-item-hsize project)", "100000");

	open_window("project");
	run("(gpsm-item-destroy (waveedit-gpsm-grp))");
	expect_no_window();
	settle();

	/* Also with a dialog, without tracks and after an edit in the same
	 * command. */
	wave = open_window("project");
	run("(waveedit-set-selection! '(1 . 5))");
	run("(waveedit-export-selection)");
	g_assert_nonnull(get_dialog(wave));
	run("(gpsm-item-destroy (waveedit-gpsm-grp))");
	expect_no_window();
	settle();
	open_window("project");
	run("(begin (waveedit-set-selection! '(1 . 5)) (waveedit-cut)"
	    " (for-each gpsm-item-destroy"
	    " (gpsm-grp-items (waveedit-gpsm-grp)))"
	    " (waveedit-set-marker! 5) (waveedit-undo) " PLAY
	    " (gpsm-item-destroy (waveedit-gpsm-grp)))");
	expect_no_window();
	settle();
	g_assert_cmpint(gpsm_item_hsize(project), ==, FRAMES - 5);
}


/* The view.
 */

static void test_positions(GtkWindow *window)
{
	GlameWaveView *view;
	gint64 start;

	open_project(window);
	view = glame_wave_window_get_view(open_window("project"));
	expect("(waveedit-get-marker)", "0");
	expect("(waveedit-get-selection)", "(0 . 0)");

	run("(waveedit-set-marker! 1234)");
	g_assert_cmpint(glame_wave_view_get_marker(view), ==, 1234);
	expect("(waveedit-get-marker)", "1234");
	run("(waveedit-set-marker! 100001)");
	expect("(waveedit-get-marker)", "100000");
	/* This was no marker. */
	run("(waveedit-set-marker! -1)");
	expect("(waveedit-get-marker)", "0");

	run("(waveedit-set-selection! '(1000 . 500))");
	g_assert_cmpint(glame_wave_view_get_selection(view, &start), ==, 500);
	g_assert_cmpint(start, ==, 1000);
	expect("(waveedit-get-selection)", "(1000 . 500)");
	run("(waveedit-set-selection! '(99990 . 500))");
	expect("(waveedit-get-selection)", "(99990 . 10)");
	run("(waveedit-set-selection! '(1000 . -500))");
	expect("(cdr (waveedit-get-selection))", "0");
	run("(waveedit-set-selection! '(1000 . 500))");
	run("(waveedit-set-selection! '(0 . 0))");
	expect("(waveedit-get-selection)", "(0 . 0)");
}

static void test_zoom(GtkWindow *window)
{
	GlameWaveView *view;
	double all;

	open_project(window);
	view = glame_wave_window_get_view(open_window("project"));
	all = glame_wave_view_get_zoom(view);
	run("(waveedit-set-zoom! 20)");
	g_assert_cmpfloat(glame_wave_view_get_zoom(view), ==, 20);
	expect("(waveedit-get-zoom)", "20.0");
	run("(waveedit-set-zoom! 5/2)");
	expect("(waveedit-get-zoom)", "2.5");
	/* From default-accels */
	run("(waveedit-set-zoom! (* (waveedit-get-zoom) 0.75))");
	expect("(waveedit-get-zoom)", "1.875");

	/* The limits */
	run("(waveedit-set-zoom! +inf.0)");
	g_assert_cmpfloat(glame_wave_view_get_zoom(view), ==, all);
	run("(waveedit-set-zoom! -1)");
	expect("(waveedit-get-zoom)", "0.03125");

	/* Before the new window has a size */
	run("(begin (waveedit-new project) (waveedit-set-zoom! 20)"
	    " (waveedit-set-scroll-position! 40000))");
	ui_wait_until(has_width, glame_wave_window_get_active());
	expect("(waveedit-get-zoom)", "20.0");
	expect("(cadddr (waveedit-get-scroll))", "40000");
}

static void test_scroll(GtkWindow *window)
{
	const char *left = "(let* ((pos (waveedit-get-scroll))"
		" (newpos (- (cadddr pos) (caddr pos))))"
		" (waveedit-set-scroll-position! (if (< newpos 0) 0 newpos)))";
	const char *right = "(let* ((pos (waveedit-get-scroll))"
		" (newpos (+ (cadddr pos) (caddr pos))))"
		" (waveedit-set-scroll-position!"
		" (if (> newpos (- (caddr (cddr pos)) (car pos)))"
		" (- (caddr (cddr pos)) (car pos)) newpos)))";
	GlameWaveView *view;
	int i;

	open_project(window);
	view = glame_wave_window_get_view(open_window("project"));
	/* Everything is visible. */
	expect("(let ((pos (waveedit-get-scroll)))"
	       " (list (car pos) (list-tail pos 3)))", "(100000 (0 100000 0))");

	/* The page size, two steps, the position, the length and 0 */
	run("(waveedit-set-zoom! 16)");
	run("(waveedit-set-scroll-position! 32000)");
	g_assert_cmpfloat(glame_wave_view_to_sample(view, 0), ==, 32000);
	expect("(list-tail (waveedit-get-scroll) 3)", "(32000 100000 0)");
	expect("(let ((pos (waveedit-get-scroll)))"
	       " (< 0 (caddr pos) (cadr pos) (car pos) 100000))", "#t");
	g_assert_cmpfloat_with_epsilon(
		glame_wave_view_to_x(view, 32000 + scm_to_double(
			scm_c_eval_string("(car (waveedit-get-scroll))"))),
		gtk_adjustment_get_page_size(gtk_scrollable_get_hadjustment(
			GTK_SCROLLABLE(view))), 1);

	/* The keys in default-accels */
	run(right);
	expect("(let ((pos (waveedit-get-scroll)))"
	       " (<= -16 (- (cadddr pos) 32000 (caddr pos)) 16))", "#t");
	run(left);
	expect("(<= -32 (- (cadddr (waveedit-get-scroll)) 32000) 32)", "#t");
	run("(waveedit-set-scroll-position! 0)");
	run(left);
	expect("(cadddr (waveedit-get-scroll))", "0");
	run("(let ((pos (waveedit-get-scroll)))"
	    " (waveedit-set-scroll-position! (caddr (cddr pos))))");
	expect("(let ((pos (waveedit-get-scroll)))"
	       " (<= -1 (- (cadddr pos) (- 100000 (car pos))) 1))", "#t");
	for (i = 0; i < 3; i++) {
		run(right);
	}
	expect("(let ((pos (waveedit-get-scroll)))"
	       " (<= -1 (- (cadddr pos) (- 100000 (car pos))) 1))", "#t");
}


/* Edits.
 */

/* The tracks have the original samples, but skip samples are missing at pos. */
static void expect_samples(long pos, long skip)
{
	const long length = FRAMES - skip;
	SAMPLE *samples = g_new(SAMPLE, FRAMES + 1);
	gpsm_item_t *item;
	swfd_t fd;
	long i;

	gpsm_grp_foreach_item(project, item) {
		g_assert_cmpint(gpsm_item_hsize(item), ==, length);
		fd = sw_open(gpsm_swfile_filename(item), O_RDONLY);
		g_assert_cmpint(sw_read(fd, samples, length * SAMPLE_SIZE), ==,
				length * SAMPLE_SIZE);
		sw_close(fd);
		for (i = 0; i < length; i++) {
			g_assert_cmpfloat(samples[i], ==, sample_at(
				i < pos ? i : i + skip));
		}
	}
	g_free(samples);
}

static void test_edits(GtkWindow *window)
{
	open_project(window);
	open_window("project");

	/* Nothing to do: the user would only hear the bell. */
	run("(waveedit-undo)");
	run("(waveedit-redo)");
	run("(waveedit-cut)");
	run("(waveedit-delete)");
	run("(waveedit-copy)");
	expect_samples(0, 0);

	run("(waveedit-set-selection! '(1000 . 500))");
	run("(waveedit-cut)");
	expect_samples(START, LENGTH);
	expect("(waveedit-get-selection)", "(0 . 0)");
	run("(waveedit-undo)");
	expect_samples(0, 0);
	run("(waveedit-redo)");
	expect_samples(START, LENGTH);
	run("(waveedit-set-marker! 1000)");
	run("(waveedit-paste)");
	expect_samples(0, 0);
	expect("(waveedit-get-selection)", "(1000 . 500)");
	run("(waveedit-delete)");
	expect_samples(START, LENGTH);
	run("(waveedit-undo)");
	expect_samples(0, 0);
	run("(waveedit-undo)");
	expect_samples(START, LENGTH);
	run("(waveedit-redo)");
	expect_samples(0, 0);

	/* In one command, so that the menus are not up to date yet. Puts a copy
	 * behind the original, and deletes that. */
	run("(begin (waveedit-set-selection! '(1000 . 500)) (waveedit-copy)"
	    " (waveedit-set-marker! 1500) (waveedit-paste)"
	    " (waveedit-set-selection! '(1000 . 500)) (waveedit-delete))");
	expect_samples(0, 0);
	g_assert_null(get_dialog(glame_wave_window_get_active()));
}

/* A group that a script adds is not a track. */
static void test_nested_group(GtkWindow *window)
{
	GlameWaveWindow *wave;

	open_project(window);
	wave = open_window("project");
	define("nested", "(gpsm-newgrp \"nested\")");
	run("(for-each (lambda (track i)"
	    " (gpsm-item-place nested (gpsm-swfile-cow track) 0 i))"
	    " (gpsm-grp-items project) '(0 1))");
	run("(gpsm-item-place (waveedit-gpsm-grp) nested 0 2)");
	settle();

	run("(waveedit-set-selection! '(1000 . 500))");
	run("(waveedit-cut)");
	expect_samples(START, LENGTH);
	run("(waveedit-undo)");
	expect_samples(0, 0);
	run("(waveedit-redo)");
	run("(waveedit-set-marker! 1000)");
	run("(waveedit-paste)");
	expect_samples(0, 0);
	run("(waveedit-delete)");
	expect_samples(START, LENGTH);
	expect("(map gpsm-item-hsize (gpsm-grp-items nested))",
	       "(100000 100000)");
	g_assert_null(get_dialog(wave));

	/* All edits are in the project, so this does not ask. */
	gtk_window_close(GTK_WINDOW(wave));
	expect_no_window();
	expect("(gpsm-item-hsize nested)", "glame-error");
}

static void test_export(GtkWindow *window)
{
	GlameWaveWindow *wave;

	open_project(window);
	wave = open_window("project");
	run("(waveedit-export-selection)");
	g_assert_null(get_dialog(wave));
	run("(waveedit-set-selection! '(1000 . 500))");
	run("(waveedit-export-selection)");
	g_assert_true(GLAME_IS_EXPORT(get_dialog(wave)));

	/* As for the user, nothing else happens meanwhile. */
	run("(waveedit-delete)");
	run(PLAY);
	expect_samples(0, 0);
	g_assert_true(glame_wave_window_can_run(wave));
	close_dialog(wave);
	run("(waveedit-delete)");
	expect_samples(START, LENGTH);
}

void add_tests(void)
{
	ui_add_test("/wave-script/no-window", test_no_window);
	ui_add_test("/wave-script/wrong-arguments", test_wrong_arguments);
	ui_add_test("/wave-script/new", test_new);
	ui_add_test("/wave-script/active", test_active);
	ui_add_test("/wave-script/group", test_group);
	ui_add_test("/wave-script/positions", test_positions);
	ui_add_test("/wave-script/zoom", test_zoom);
	ui_add_test("/wave-script/scroll", test_scroll);
	ui_add_test("/wave-script/edits", test_edits);
	ui_add_test("/wave-script/nested-group", test_nested_group);
	ui_add_test("/wave-script/export", test_export);
}
