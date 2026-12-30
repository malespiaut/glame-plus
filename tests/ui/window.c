/* The application opens its window and quits when it is closed. */

#include "glame_window.h"
#include "ui_test.h"

static void test_window(GtkWindow *window)
{
	GdkTexture *texture;
	char *filename;
	GError *error = NULL;

	g_assert_true(GLAME_IS_WINDOW(window));
	g_assert_true(gtk_widget_get_mapped(GTK_WIDGET(window)));

	ui_save_png(window, "window.png");
	filename = g_test_build_filename(G_TEST_BUILT, "window.png", NULL);
	texture = gdk_texture_new_from_filename(filename, &error);
	g_assert_no_error(error);
	g_assert_cmpint(gdk_texture_get_width(texture), >=, 600);
	g_assert_cmpint(gdk_texture_get_height(texture), >=, 400);

	g_object_unref(texture);
	g_free(filename);
}

static void settle(void)
{
	while (g_main_context_iteration(NULL, FALSE)) {
	}
}

static void test_about(GtkWindow *window)
{
	GtkIconTheme *theme = gtk_icon_theme_get_for_display(
		gtk_widget_get_display(GTK_WIDGET(window)));
	AdwAboutDialog *dialog;

	g_assert_true(gtk_icon_theme_has_icon(theme, GLAME_APPLICATION_ID));
	g_assert_true(gtk_icon_theme_has_icon(theme, GLAME_APPLICATION_ID
					      "-symbolic"));

	gtk_widget_activate_action(GTK_WIDGET(window), "win.about", NULL);
	settle();
	dialog = ADW_ABOUT_DIALOG(adw_application_window_get_visible_dialog(
		ADW_APPLICATION_WINDOW(window)));
	g_assert_cmpint(g_strv_length((char **)
		adw_about_dialog_get_developers(dialog)), ==, 5);
	g_assert_cmpint(adw_about_dialog_get_license_type(dialog), ==,
			GTK_LICENSE_GPL_2_0);
	ui_save_png(window, "about.png");
	adw_dialog_force_close(ADW_DIALOG(dialog));
	settle();
}

void add_tests(void)
{
	ui_add_test("/window/open-and-close", test_window);
	ui_add_test("/window/about", test_about);
}
