/* Engine signals reach the main thread, whichever thread emits them. */

#include "gpsm.h"
#include "glame_forward.h"
#include "ui_test.h"

#define SIGNALS 100

typedef struct {
	glsig_emitter_t emitter;
	glame_forward_t *forward;
	GThread *main_thread;
	long received;
} fixture_t;

static void init_fixture(fixture_t *fixture, glsig_callb_t *handler)
{
	INIT_GLSIG_EMITTER(&fixture->emitter);
	fixture->main_thread = g_thread_self();
	fixture->received = 0;
	fixture->forward = glame_forward_new(&fixture->emitter,
					     GPSM_SIG_SWFILE_INSERT,
					     GLAME_FORWARD_3_ARGS,
					     handler, fixture);
}

/* Expects the values that emit_signals() sends, in the same order. */
static void count_signal(glsig_handler_t *handler, long sig, va_list va)
{
	fixture_t *fixture = glsig_handler_private(handler);
	fixture_t *object;
	long position, size;

	GLSIGH_GETARGS3(va, object, position, size);
	g_assert_true(g_thread_self() == fixture->main_thread);
	g_assert_cmpint(sig, ==, GPSM_SIG_SWFILE_INSERT);
	g_assert_true(object == fixture);
	g_assert_cmpint(position, ==, fixture->received);
	g_assert_cmpint(size, ==, -1);
	fixture->received++;
}

static void free_on_signal(glsig_handler_t *handler, long sig, va_list va)
{
	fixture_t *fixture = glsig_handler_private(handler);

	fixture->received++;
	glame_forward_free(fixture->forward);
}

static gpointer emit_signals(gpointer data)
{
	fixture_t *fixture = data;
	long i;

	for (i = 0; i < SIGNALS; i++) {
		glsig_emit(&fixture->emitter, GPSM_SIG_SWFILE_INSERT,
			   fixture, i, -1L);
		/* Not in the mask. */
		glsig_emit(&fixture->emitter, GPSM_SIG_ITEM_CHANGED, fixture);
	}

	return NULL;
}

static void emit_from_thread(fixture_t *fixture)
{
	g_thread_join(g_thread_new("emitter", emit_signals, fixture));
}

static gboolean all_received(gpointer fixture)
{
	return ((fixture_t *)fixture)->received == SIGNALS;
}

/* Runs what is waiting in the main loop. */
static void run_pending(void)
{
	while (g_main_context_iteration(NULL, FALSE)) {
	}
}

static void test_other_thread(GtkWindow *window)
{
	fixture_t fixture;

	init_fixture(&fixture, count_signal);
	emit_from_thread(&fixture);
	g_assert_cmpint(fixture.received, ==, 0);
	ui_wait_until(all_received, &fixture);
	glame_forward_free(fixture.forward);
}

static void test_main_thread(GtkWindow *window)
{
	fixture_t fixture;

	init_fixture(&fixture, count_signal);
	emit_signals(&fixture);
	g_assert_cmpint(fixture.received, ==, SIGNALS);
	glame_forward_free(fixture.forward);

	emit_signals(&fixture);
	g_assert_cmpint(fixture.received, ==, SIGNALS);
}

static void test_free_drops_signals(GtkWindow *window)
{
	fixture_t fixture;

	init_fixture(&fixture, count_signal);
	emit_from_thread(&fixture);
	glame_forward_free(fixture.forward);
	run_pending();
	g_assert_cmpint(fixture.received, ==, 0);
}

static void test_free_in_handler(GtkWindow *window)
{
	fixture_t fixture;

	init_fixture(&fixture, free_on_signal);
	emit_from_thread(&fixture);
	run_pending();
	g_assert_cmpint(fixture.received, ==, 1);

	init_fixture(&fixture, free_on_signal);
	emit_signals(&fixture);
	g_assert_cmpint(fixture.received, ==, 1);
}

void add_tests(void)
{
	ui_add_test("/forward/other-thread", test_other_thread);
	ui_add_test("/forward/main-thread", test_main_thread);
	ui_add_test("/forward/free-drops-signals", test_free_drops_signals);
	ui_add_test("/forward/free-in-handler", test_free_in_handler);
}
