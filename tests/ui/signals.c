/* A signal quits GLAME like the user does, and the project tree is there in the
 * next start.
 *
 * Each test starts the application with the swapfile as the test before it
 * left it, so they need their order. */

#include <signal.h>
#include <unistd.h>
#include "glame_console.h"
#include "glame_swapfile_page.h"
#include "glame_wave_window.h"
#include "glame_window.h"
#include "gpsm.h"
#include "ui_test.h"

static GlameSwapfilePage *get_page(GtkWindow *window)
{
	return GLAME_SWAPFILE_PAGE(gtk_widget_get_template_child(
		GTK_WIDGET(window), GLAME_TYPE_WINDOW, "swapfile_page"));
}

static gboolean is_open(gpointer page)
{
	return glame_swapfile_page_state(page) == GLAME_SWAPFILE_OPEN;
}

static gboolean has_no_windows(gpointer app)
{
	return !gtk_application_get_windows(app);
}

/* Sends the signal, which must close all windows. */
static void quit_by(int sig)
{
	kill(getpid(), sig);
	ui_wait_until(has_no_windows, g_application_get_default());
}

static void add_track(const char *label)
{
	g_assert_cmpint(gpsm_grp_append(gpsm_root(),
					(gpsm_item_t *)gpsm_newswfile(label)),
			==, 0);
}

/* Waits for the project, which must have tracks with these labels. */
static void expect_tracks(GtkWindow *window, const char *expected)
{
	GString *labels = g_string_new(NULL);
	gpsm_item_t *item;

	ui_wait_until(is_open, get_page(window));
	gpsm_grp_foreach_item(gpsm_root(), item) {
		g_string_append_printf(labels, "%s ", gpsm_item_label(item));
	}
	g_assert_cmpstr(labels->str, ==, expected);
	g_string_free(labels, TRUE);
}

/* The next start must know where the new swapfile is. */
static void test_opening(GtkWindow *window)
{
	gtk_widget_activate_action(GTK_WIDGET(get_page(window)),
				   "swapfile.create", NULL);
	g_assert_cmpint(glame_swapfile_page_state(get_page(window)), ==,
			GLAME_SWAPFILE_OPENING);
	quit_by(SIGHUP);
}

static void test_term(GtkWindow *window)
{
	expect_tracks(window, "");
	add_track("term");
	quit_by(SIGTERM);
}

/* Evaluates a command in the console, which changes the handler of SIGINT. */
static void evaluate(const char *command)
{
	GListModel *windows = gtk_window_get_toplevels();
	gpointer console = NULL;
	gpointer entry;
	guint i;

	for (i = 0; !GLAME_IS_CONSOLE(console); i++) {
		console = g_list_model_get_item(windows, i);
		g_assert_nonnull(console);
		g_object_unref(console);
	}
	entry = gtk_widget_get_template_child(console, GLAME_TYPE_CONSOLE,
					      "entry");
	gtk_editable_set_text(entry, command);
	g_signal_emit_by_name(entry, "activate");
}

static void test_int(GtkWindow *window)
{
	expect_tracks(window, "term ");
	evaluate("(+ 1 1)");
	add_track("int");
	quit_by(SIGINT);
}

static gboolean run_until_cancelled(glame_task_t *task, gpointer data,
				    GError **error)
{
	while (!glame_task_progress(0.5, task)) {
		g_usleep(1000);
	}

	return FALSE;
}

/* The user would have to close the dialogs, and to answer if the wave may be
 * lost. */
static void test_busy(GtkWindow *window)
{
	GList *item;

	expect_tracks(window, "term int ");
	add_track("busy");

	gtk_widget_activate_action(GTK_WIDGET(window), "win.record-wave", NULL);
	item = gtk_application_get_windows(gtk_window_get_application(window));
	while (!GLAME_IS_WAVE_WINDOW(item->data)) {
		item = item->next;
	}
	glame_wave_window_run(item->data, glame_job_new(run_until_cancelled,
							NULL, NULL),
			      GLAME_RUN_EDIT);
	gtk_window_close(item->data);
	g_assert_nonnull(adw_application_window_get_visible_dialog(item->data));

	gtk_widget_activate_action(GTK_WIDGET(window), "win.edit-file", NULL);
	gtk_widget_activate_action(GTK_WIDGET(window), "win.preferences", NULL);
	g_assert_nonnull(adw_application_window_get_visible_dialog(
		ADW_APPLICATION_WINDOW(window)));
	quit_by(SIGTERM);
}

static void ignore_hangup(void)
{
	signal(SIGHUP, SIG_IGN);
}

/* As with nohup. */
static void test_ignored(GtkWindow *window)
{
	expect_tracks(window, "term int busy ");
	kill(getpid(), SIGHUP);
	g_usleep(100000);
	while (g_main_context_iteration(NULL, FALSE)) {
	}
	g_assert_true(gtk_widget_get_visible(GTK_WIDGET(window)));
}

void add_tests(void)
{
	ui_add_test("/signals/opening", test_opening);
	ui_add_test("/signals/term", test_term);
	ui_add_test("/signals/int", test_int);
	ui_add_test("/signals/busy", test_busy);
	g_test_add_func("/signals/ignored-prepare", ignore_hangup);
	ui_add_test("/signals/ignored", test_ignored);
}
