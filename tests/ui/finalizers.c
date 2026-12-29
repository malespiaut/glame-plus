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

void add_tests(void)
{
	ui_add_test("/finalizers/main-loop", test_finalizers);
}
