/* Jobs run networks and functions while the main loop goes on. */

#include <unistd.h>
#include "glame_job.h"
#include "ui_test.h"

#define BUFSIZE 1024

typedef struct {
	GThread *main_thread;
	GlameJob *job;
	filter_t *net;
	int released;		/* the work may end, atomic */
	int working;		/* the work has begun, atomic */
	int stopped;		/* the work has ended, atomic */
	int finished;		/* times that "finished" came */
	int destroyed;		/* times that data was destroyed */
	double fraction;	/* from the last notification */
} fixture_t;

/* Filters find it here, because they get no data. */
static fixture_t fixture;

static void init_fixture(void)
{
	fixture = (fixture_t){ .main_thread = g_thread_self() };
}

static void destroy_data(gpointer data)
{
	g_assert_true(data == &fixture);
	g_assert_true(g_thread_self() == fixture.main_thread);
	/* The work must not use the data after this. */
	g_assert_cmpint(g_atomic_int_get(&fixture.working), ==,
			g_atomic_int_get(&fixture.stopped));
	fixture.destroyed++;
	if (fixture.net) {
		g_assert_false(FILTER_IS_LAUNCHED(fixture.net));
		filter_delete(fixture.net);
	}
}

static void job_finished(GlameJob *job, gpointer data)
{
	g_assert_true(g_thread_self() == fixture.main_thread);
	g_assert_false(glame_job_get_running(job));
	g_assert_cmpint(fixture.destroyed, ==, 0);
	fixture.finished++;
}

static void fraction_changed(GlameJob *job, GParamSpec *pspec, gpointer data)
{
	g_assert_true(g_thread_self() == fixture.main_thread);
	g_object_get(job, "fraction", &fixture.fraction, NULL);
}

static void watch_job(GlameJob *job)
{
	fixture.job = job;
	g_assert_true(glame_job_get_running(job));
	g_assert_null(glame_job_get_error(job));
	g_signal_connect(job, "finished", G_CALLBACK(job_finished), NULL);
	g_signal_connect(job, "notify::fraction",
			 G_CALLBACK(fraction_changed), NULL);
}

static gboolean is_destroyed(gpointer data)
{
	return fixture.destroyed > 0;
}

static gboolean is_working(gpointer data)
{
	return g_atomic_int_get(&fixture.working);
}

static gboolean is_half_done(gpointer data)
{
	return fixture.fraction == 0.5;
}

/* Checks the end of the job, and drops it. If message is NULL, expects
 * success, and else an error with this code and message. */
static void expect_end(int code, const char *message)
{
	GError *error;

	ui_wait_until(is_destroyed, NULL);
	g_assert_cmpint(fixture.finished, ==, 1);
	g_assert_cmpint(fixture.destroyed, ==, 1);
	g_object_get(fixture.job, "error", &error, NULL);
	if (message) {
		g_assert_error(error, G_IO_ERROR, code);
		g_assert_cmpstr(error->message, ==, message);
		g_error_free(error);
	} else {
		g_assert_no_error(error);
		g_assert_cmpfloat(fixture.fraction, ==, 1.0);
	}
	g_assert_finalize_object(fixture.job);
}


/*
 * Functions
 */

static void run_function(glame_job_func_t *func)
{
	init_fixture();
	watch_job(glame_job_new(func, &fixture, destroy_data));
}

/* Goes on until the main loop has shown the fraction and released it. */
static gboolean count_to_half(glame_task_t *task, gpointer data, GError **error)
{
	g_assert_true(data == &fixture);
	g_assert_true(g_thread_self() != fixture.main_thread);
	g_atomic_int_set(&fixture.working, 1);
	while (!g_atomic_int_get(&fixture.released)
	       && !glame_task_progress(0.5, task)) {
		g_usleep(1000);
	}
	g_atomic_int_set(&fixture.stopped, 1);

	return g_atomic_int_get(&fixture.released);
}

static gboolean fail(glame_task_t *task, gpointer data, GError **error)
{
	g_set_error(error, G_IO_ERROR, G_IO_ERROR_NO_SPACE, "Disk full");

	return FALSE;
}

static gboolean fail_silently(glame_task_t *task, gpointer data, GError **error)
{
	return FALSE;
}

static void test_function(GtkWindow *window)
{
	run_function(count_to_half);
	ui_wait_until(is_half_done, NULL);
	g_assert_true(glame_job_get_running(fixture.job));
	g_atomic_int_set(&fixture.released, 1);
	expect_end(0, NULL);
}

static void test_function_error(GtkWindow *window)
{
	run_function(fail);
	expect_end(G_IO_ERROR_NO_SPACE, "Disk full");
	run_function(fail_silently);
	expect_end(G_IO_ERROR_FAILED, "Unknown error");
}

static void test_function_cancel(GtkWindow *window)
{
	run_function(count_to_half);
	ui_wait_until(is_half_done, NULL);
	glame_job_cancel(fixture.job);
	g_assert_true(glame_job_get_running(fixture.job));
	expect_end(G_IO_ERROR_CANCELLED, "Cancelled");
}

/* The function has done its work before it could notice. */
static void test_function_cancel_late(GtkWindow *window)
{
	run_function(count_to_half);
	g_atomic_int_set(&fixture.released, 1);
	glame_job_cancel(fixture.job);
	expect_end(0, NULL);
}


/*
 * Networks
 */

/* Works until released or stopped. */
static int work_f(filter_t *n)
{
	FILTER_AFTER_INIT;
	g_atomic_int_set(&fixture.working, 1);
	while (!g_atomic_int_get(&fixture.released)) {
		FILTER_CHECK_STOP;
		usleep(1000);
	}

	FILTER_BEFORE_STOPCLEANUP;
	g_atomic_int_set(&fixture.stopped, 1);
	FILTER_BEFORE_CLEANUP;

	FILTER_RETURN;
}

static int fail_at_start_f(filter_t *n)
{
	FILTER_ERROR_RETURN("no input");
}

static int fail_later_f(filter_t *n)
{
	FILTER_AFTER_INIT;
	while (!g_atomic_int_get(&fixture.released)) {
		FILTER_CHECK_STOP;
		usleep(1000);
	}
	FILTER_ERROR_STOP("no space");

	FILTER_BEFORE_STOPCLEANUP;
	FILTER_BEFORE_CLEANUP;

	FILTER_RETURN;
}

/* Like opening a sound device that does not answer. */
static int slow_start_f(filter_t *n)
{
	g_atomic_int_set(&fixture.working, 1);
	while (!g_atomic_int_get(&fixture.released)) {
		usleep(1000);
	}
	g_atomic_int_set(&fixture.stopped, 1);

	return work_f(n);
}

static void add_filter(filter_t *net, const char *name, int (*f)(filter_t *))
{
	filter_t *node = filter_creat(NULL);

	node->f = f;
	g_assert_cmpint(filter_add_node(net, node, name), ==, 0);
}

static double half(gpointer data)
{
	g_assert_true(data == &fixture);
	g_assert_true(g_thread_self() == fixture.main_thread);

	return 0.5;
}

static void init_net(void)
{
	init_fixture();
	fixture.net = filter_creat(NULL);
}

static void run_net(void)
{
	watch_job(glame_job_new_network(fixture.net, BUFSIZE, half, &fixture,
					destroy_data));
}

static void test_network(GtkWindow *window)
{
	init_net();
	add_filter(fixture.net, "one", work_f);
	add_filter(fixture.net, "two", work_f);
	run_net();
	ui_wait_until(is_working, NULL);
	ui_wait_until(is_half_done, NULL);
	g_assert_true(glame_job_get_running(fixture.job));
	g_atomic_int_set(&fixture.released, 1);
	expect_end(0, NULL);
}

static void test_network_no_start(GtkWindow *window)
{
	filter_t *subnet;

	init_net();
	add_filter(fixture.net, "bad", fail_at_start_f);
	add_filter(fixture.net, "good", work_f);
	run_net();
	expect_end(G_IO_ERROR_FAILED, "bad: no input");

	/* Every failing filter, also inside of another network. A network lists
	 * the last filter first. */
	init_net();
	add_filter(fixture.net, "bad", fail_at_start_f);
	subnet = filter_creat(NULL);
	add_filter(subnet, "inner", fail_at_start_f);
	g_assert_cmpint(filter_add_node(fixture.net, subnet, "subnet"), ==, 0);
	run_net();
	expect_end(G_IO_ERROR_FAILED, "inner: no input\nbad: no input");

	/* A network without filters cannot even be launched. */
	init_net();
	run_net();
	expect_end(G_IO_ERROR_FAILED, "The network cannot be started");
}

static void test_network_error(GtkWindow *window)
{
	init_net();
	add_filter(fixture.net, "good", work_f);
	add_filter(fixture.net, "bad", fail_later_f);
	run_net();
	ui_wait_until(is_working, NULL);
	ui_wait_until(is_half_done, NULL);
	g_atomic_int_set(&fixture.released, 1);
	expect_end(G_IO_ERROR_FAILED, "bad: no space");
}

static void test_network_cancel(GtkWindow *window)
{
	init_net();
	add_filter(fixture.net, "work", work_f);
	run_net();
	ui_wait_until(is_working, NULL);
	glame_job_cancel(fixture.job);
	glame_job_cancel(fixture.job);
	expect_end(G_IO_ERROR_CANCELLED, "Cancelled");

	/* At once, probably before the network has started. */
	init_net();
	add_filter(fixture.net, "work", work_f);
	run_net();
	glame_job_cancel(fixture.job);
	expect_end(G_IO_ERROR_CANCELLED, "Cancelled");
}

/* A filter that is slow to start does not block the main loop either. */
static void test_network_slow_start(GtkWindow *window)
{
	init_net();
	add_filter(fixture.net, "slow", slow_start_f);
	run_net();
	ui_wait_until(is_working, NULL);
	ui_wait_until(is_half_done, NULL);
	glame_job_cancel(fixture.job);
	g_atomic_int_set(&fixture.released, 1);
	expect_end(G_IO_ERROR_CANCELLED, "Cancelled");
}


/*
 * The main loop, and dropping jobs
 */

static gboolean count_tick(gpointer ticks)
{
	return ++*(int *)ticks < 10 ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
}

static gboolean ten_ticks(gpointer ticks)
{
	return *(int *)ticks == 10;
}

static void test_main_loop(GtkWindow *window)
{
	int ticks = 0;

	init_net();
	add_filter(fixture.net, "work", work_f);
	run_net();
	ui_wait_until(is_working, NULL);

	/* The network cannot end during this. */
	g_timeout_add(5, count_tick, &ticks);
	ui_wait_until(ten_ticks, &ticks);
	/* This waits until the window is drawn. */
	ui_save_png(window, "job.png");
	g_assert_true(glame_job_get_running(fixture.job));

	g_atomic_int_set(&fixture.released, 1);
	expect_end(0, NULL);
}

static void expect_drop(void)
{
	g_assert_finalize_object(fixture.job);
	g_assert_cmpint(fixture.destroyed, ==, 0);
	ui_wait_until(is_destroyed, NULL);
	g_assert_cmpint(fixture.finished, ==, 0);
	g_assert_cmpint(fixture.destroyed, ==, 1);
}

static void test_drop(GtkWindow *window)
{
	run_function(count_to_half);
	ui_wait_until(is_half_done, NULL);
	expect_drop();

	init_net();
	add_filter(fixture.net, "work", work_f);
	run_net();
	ui_wait_until(is_working, NULL);
	expect_drop();
}

static void drop_job(GlameJob *job, gpointer data)
{
	g_object_unref(job);
}

static void test_drop_in_handler(GtkWindow *window)
{
	run_function(fail);
	g_signal_connect(fixture.job, "finished", G_CALLBACK(drop_job), NULL);
	g_object_add_weak_pointer(G_OBJECT(fixture.job),
				  (gpointer *)&fixture.job);
	ui_wait_until(is_destroyed, NULL);
	g_assert_cmpint(fixture.finished, ==, 1);
	g_assert_null(fixture.job);
}

static void check_destroyed(gpointer data)
{
	g_assert_cmpint(fixture.destroyed, ==, 1);
}

/* The window closes after this. The application waits for the work to stop. */
static void test_drop_and_quit(GtkWindow *window)
{
	g_test_queue_destroy(check_destroyed, NULL);
	init_net();
	add_filter(fixture.net, "work", work_f);
	run_net();
	ui_wait_until(is_working, NULL);
	g_assert_finalize_object(fixture.job);
}

void add_tests(void)
{
	ui_add_test("/job/function", test_function);
	ui_add_test("/job/function-error", test_function_error);
	ui_add_test("/job/function-cancel", test_function_cancel);
	ui_add_test("/job/function-cancel-late", test_function_cancel_late);
	ui_add_test("/job/network", test_network);
	ui_add_test("/job/network-no-start", test_network_no_start);
	ui_add_test("/job/network-error", test_network_error);
	ui_add_test("/job/network-cancel", test_network_cancel);
	ui_add_test("/job/network-slow-start", test_network_slow_start);
	ui_add_test("/job/main-loop", test_main_loop);
	ui_add_test("/job/drop", test_drop);
	ui_add_test("/job/drop-in-handler", test_drop_in_handler);
	ui_add_test("/job/drop-and-quit", test_drop_and_quit);
}
