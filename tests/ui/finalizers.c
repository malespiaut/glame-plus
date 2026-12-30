/* Filter handles are finalized while no Scheme code runs. */

#include <gc/gc.h>
#include "glscript.h"
#include "ui_test.h"

#define HANDLES 1000

static GThread *main_thread;
static int deleted;

static void filter_deleted(glsig_handler_t *handler, long sig, va_list va)
{
	g_assert_true(g_thread_self() == main_thread);
	deleted++;
}

/* Not inlined, to leave no handle on the stack of the caller. */
static G_NO_INLINE void drop_handles(void)
{
	filter_t *filter;
	int i;

	for (i = 0; i < HANDLES; i++) {
		filter = filter_creat(NULL);
		glsig_add_handler(filter_emitter(filter), GLSIG_FILTER_DELETED,
				  filter_deleted, NULL);
		filter2scm(filter);
	}
}

/* Guile scans the stack conservatively, so a few handles may survive. */
static gboolean most_deleted(gpointer data)
{
	return deleted > 0.95 * HANDLES;
}

static void test_finalizers(GtkWindow *window)
{
	main_thread = g_thread_self();

	drop_handles();
	/* Unlike scm_gc(), this does not run finalizers itself. */
	GC_gcollect();
	g_assert_cmpint(deleted, ==, 0);

	ui_wait_until(most_deleted, NULL);
}

/* As for the networks of windows, whose handles come and go */
static G_NO_INLINE void drop_kept_handles(filter_t **filters)
{
	int i;

	for (i = 0; i < HANDLES; i++) {
		glscript_keep_filter(filters[i]);
		filter2scm(filters[i]);
	}
}

static void expect_refused(const char *code)
{
	char *caught = g_strdup_printf(
		"(catch 'glame-error (lambda () %s #f) (lambda args #t))",
		code);

	g_assert_true(scm_is_true(scm_c_eval_string(caught)));
	g_free(caught);
}

/* Not in "deleted", because filters of the other test may have survived. */
static void count_deleted(glsig_handler_t *handler, long sig, va_list va)
{
	++*(int *)glsig_handler_private(handler);
}

static void test_kept(GtkWindow *window)
{
	filter_t *filters[HANDLES];
	int n_deleted = 0;
	int i;

	for (i = 0; i < HANDLES; i++) {
		filters[i] = filter_creat(NULL);
		glsig_add_handler(filter_emitter(filters[i]),
				  GLSIG_FILTER_DELETED, count_deleted,
				  &n_deleted);
	}
	drop_kept_handles(filters);
	scm_gc();
	g_assert_cmpint(n_deleted, ==, 0);

	scm_c_define("kept", filter2scm(filters[0]));
	expect_refused("(filter-delete kept)");
	expect_refused("(filter-add-node (filter-new) kept \"x\")");
	expect_refused("(glame_create_plugin kept \"kept\")");
	expect_refused("(glame_plugin_define kept \"kept\")");
	g_assert_cmpint(n_deleted, ==, 0);

	/* A copy is a normal filter. */
	scm_c_eval_string("(filter-delete (filter-new kept))");
	g_assert_cmpint(n_deleted, ==, 1);
	for (i = 0; i < HANDLES; i++) {
		filter_delete(filters[i]);
	}
	g_assert_cmpint(n_deleted, ==, HANDLES + 1);
	expect_refused("(filter-name kept)");
}

void add_tests(void)
{
	ui_add_test("/finalizers/main-loop", test_finalizers);
	ui_add_test("/finalizers/kept", test_kept);
}
