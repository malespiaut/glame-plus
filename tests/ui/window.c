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

void add_tests(void)
{
	ui_add_test("/window/open-and-close", test_window);
}
