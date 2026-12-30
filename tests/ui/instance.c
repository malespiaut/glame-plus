/* A second GLAME uses the one that is running, and gives its files to it.
 *
 * The test is the first GLAME. Both are on a session bus of their own. */

#include "glame_import.h"
#include "glame_preferences.h"
#include "glame_swapfile_page.h"
#include "glame_window.h"
#include "ui_test.h"

static gboolean is_open(gpointer page)
{
	return glame_swapfile_page_state(page) == GLAME_SWAPFILE_OPEN;
}

static gpointer get_page(GtkWindow *window)
{
	return gtk_widget_get_template_child(GTK_WIDGET(window),
					     GLAME_TYPE_WINDOW,
					     "swapfile_page");
}

static void second_ended(GObject *process, GAsyncResult *result, gpointer ended)
{
	GError *error = NULL;

	g_subprocess_wait_check_finish(G_SUBPROCESS(process), result, &error);
	g_assert_no_error(error);
	*(gboolean *)ended = TRUE;
}

static gboolean is_set(gpointer flag)
{
	return *(gboolean *)flag;
}

/* Starts GLAME with files and waits until it has quit. */
static void start_second(const char *file, const char *other)
{
	GError *error = NULL;
	GSubprocess *process = g_subprocess_new(G_SUBPROCESS_FLAGS_NONE,
						&error, g_getenv("GLAME"),
						file, other, NULL);
	gboolean ended = FALSE;

	g_assert_no_error(error);
	g_subprocess_wait_check_async(process, NULL, second_ended, &ended);
	ui_wait_until(is_set, &ended);
	g_object_unref(process);
}

static AdwDialog *get_dialog(GtkWindow *window)
{
	return adw_application_window_get_visible_dialog(
		ADW_APPLICATION_WINDOW(window));
}

static gboolean has_no_dialog(gpointer window)
{
	return !get_dialog(window);
}

static gboolean has_import(gpointer window)
{
	AdwDialog *dialog = get_dialog(window);

	return dialog && GLAME_IS_IMPORT(dialog);
}

static void close_import(GtkWindow *window)
{
	ui_wait_until(has_import, window);
	adw_dialog_force_close(get_dialog(window));
	ui_wait_until(has_no_dialog, window);
}

static void test_second(GtkWindow *window)
{
	GApplication *app = g_application_get_default();
	AdwDialog *preferences;

	g_assert_false(g_application_get_is_remote(app));

	/* The files wait until there is a swapfile. */
	start_second("one.wav", "two.wav");
	g_assert_null(get_dialog(window));
	gtk_widget_activate_action(get_page(window), "swapfile.create", NULL);
	ui_wait_until(is_open, get_page(window));
	ui_wait_until(has_import, window);
	g_assert_true(ui_has_label(GTK_WIDGET(window), "one.wav"));
	g_assert_true(ui_has_label(GTK_WIDGET(window), "two.wav"));
	ui_save_png(window, "instance.png");
	close_import(window);

	/* And until the user has closed a dialog. */
	preferences = ADW_DIALOG(glame_preferences_new());
	adw_dialog_present(preferences, GTK_WIDGET(window));
	start_second("three.wav", NULL);
	g_assert_true(get_dialog(window) == preferences);
	adw_dialog_force_close(preferences);
	ui_wait_until(has_import, window);
	g_assert_true(ui_has_label(GTK_WIDGET(window), "three.wav"));
	close_import(window);

	/* Without files, it only shows the window. */
	start_second(NULL, NULL);
	g_assert_null(get_dialog(window));
	g_assert_cmpuint(g_list_length(gtk_application_get_windows(
		GTK_APPLICATION(app))), ==, 1);
}

/* Closing the window with files that wait does not show them any more. */
static void test_close(GtkWindow *window)
{
	ui_wait_until(is_open, get_page(window));
	adw_dialog_present(ADW_DIALOG(glame_preferences_new()),
			   GTK_WIDGET(window));
	start_second("one.wav", NULL);
	gtk_window_destroy(window);
}

void add_tests(void)
{
	char *daemon = g_find_program_in_path("dbus-daemon");
	char *display = g_strdup(g_getenv("DISPLAY"));

	if (!daemon) {
		g_printerr("Skipped: dbus-daemon is not installed\n");
		exit(77);
	}
	g_free(daemon);
	/* Ends with this program. It takes the display out of the environment. */
	g_test_dbus_up(g_test_dbus_new(G_TEST_DBUS_NONE));
	g_setenv("DISPLAY", display, TRUE);
	g_free(display);
	ui_add_test("/instance/second", test_second);
	ui_add_test("/instance/close", test_close);
}
