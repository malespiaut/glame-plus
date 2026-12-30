/*
 * ui_test.c - what the tests of the GTK interface share
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "glame_application.h"
#include "ui_test.h"

#define TIMEOUT_SECONDS 20

typedef void (*test_body_t)(GtkWindow *window);

static gboolean run_body(gpointer body)
{
	GApplication *app = g_application_get_default();
	GtkWindow *window = NULL;

	/* Pictures must not show half of a transition. */
	g_object_set(gtk_settings_get_default(),
		     "gtk-enable-animations", FALSE, NULL);

	g_set_weak_pointer(&window, gtk_application_get_active_window(
		GTK_APPLICATION(app)));
	g_assert_nonnull(window);
	((test_body_t)body)(window);
	/* The test may have closed it. */
	if (window) {
		gtk_window_close(window);
	}
	g_clear_weak_pointer(&window);

	return G_SOURCE_REMOVE;
}

static void start_body(GApplication *app, gpointer body)
{
	/* A second GLAME also activates the application. */
	g_signal_handlers_disconnect_by_func(app, start_body, body);
	g_idle_add(run_body, body);
}

static void run_test(gconstpointer body)
{
	GlameApplication *app = glame_application_new();

	g_signal_connect_after(app, "activate",
			       G_CALLBACK(start_body), (gpointer)body);
	g_assert_cmpint(g_application_run(G_APPLICATION(app), 0, NULL), ==, 0);
	g_assert_null(gtk_application_get_windows(GTK_APPLICATION(app)));
	g_object_unref(app);
}

void ui_add_test(const char *path, void (*body)(GtkWindow *window))
{
	g_test_add_data_func(path, body, run_test);
}

static gboolean keep_awake(gpointer data)
{
	return G_SOURCE_CONTINUE;
}

void ui_wait_until(gboolean (*done)(gpointer data), gpointer data)
{
	gint64 end = g_get_monotonic_time() + TIMEOUT_SECONDS * G_USEC_PER_SEC;
	guint timer = g_timeout_add(10, keep_awake, NULL);

	while (!done(data)) {
		g_assert_cmpint(g_get_monotonic_time(), <, end);
		g_main_context_iteration(NULL, TRUE);
	}
	g_source_remove(timer);
}

static void frame_painted(GdkFrameClock *clock, gboolean *painted)
{
	*painted = TRUE;
}

static gboolean is_painted(gpointer painted)
{
	return *(gboolean *)painted;
}

/* Waits until the window shows its latest state. */
static void wait_for_frame(GtkWidget *window)
{
	GdkFrameClock *clock = gtk_widget_get_frame_clock(window);
	gboolean painted = FALSE;
	gulong handler;

	handler = g_signal_connect(clock, "after-paint",
				   G_CALLBACK(frame_painted), &painted);
	gtk_widget_queue_draw(window);
	ui_wait_until(is_painted, &painted);
	g_signal_handler_disconnect(clock, handler);
}

void ui_save_png(GtkWindow *window, const char *name)
{
	GtkSnapshot *snapshot = gtk_snapshot_new();
	GdkPaintable *paintable;
	GskRenderNode *node;
	GdkTexture *texture;
	char *filename;

	/* A list that drops rows in the first frame also drops its picture. */
	wait_for_frame(GTK_WIDGET(window));
	wait_for_frame(GTK_WIDGET(window));

	paintable = gtk_widget_paintable_new(GTK_WIDGET(window));
	gdk_paintable_snapshot(paintable, GDK_SNAPSHOT(snapshot),
			       gdk_paintable_get_intrinsic_width(paintable),
			       gdk_paintable_get_intrinsic_height(paintable));
	node = gtk_snapshot_free_to_node(snapshot);
	g_assert_nonnull(node);
	texture = gsk_renderer_render_texture(
		gtk_native_get_renderer(GTK_NATIVE(window)), node, NULL);

	filename = g_test_build_filename(G_TEST_BUILT, name, NULL);
	g_assert_true(gdk_texture_save_to_png(texture, filename));
	g_test_message("Saved %s", filename);

	g_free(filename);
	g_object_unref(texture);
	gsk_render_node_unref(node);
	g_object_unref(paintable);
}

/* GTK binds some keys together, such as both space bars. */
static gboolean has_key(gpointer trigger, gpointer key)
{
	if (GTK_IS_ALTERNATIVE_TRIGGER(trigger)) {
		return has_key(gtk_alternative_trigger_get_first(trigger), key)
			|| has_key(gtk_alternative_trigger_get_second(trigger),
				   key);
	}

	return gtk_shortcut_trigger_equal(trigger, key);
}

typedef enum {
	CAPTURE = 1,
	BUBBLE = 2
} phases_t;

static gboolean try_key(GtkWidget *widget, guint key,
			GdkModifierType modifiers, phases_t phases)
{
	GListModel *controllers = gtk_widget_observe_controllers(widget);
	GtkShortcutTrigger *trigger = gtk_keyval_trigger_new(key, modifiers);
	gboolean found = FALSE;
	guint i, j;

	for (i = 0; i < g_list_model_get_n_items(controllers); i++) {
		GObject *controller = g_list_model_get_object(controllers, i);
		GtkPropagationPhase phase =
			gtk_event_controller_get_propagation_phase(
				GTK_EVENT_CONTROLLER(controller));
		/* Some only tell menus their keys. */
		guint n = GTK_IS_SHORTCUT_CONTROLLER(controller)
			&& phase != GTK_PHASE_NONE
			&& phases & (phase == GTK_PHASE_CAPTURE ? CAPTURE
				     : BUBBLE)
			? g_list_model_get_n_items(G_LIST_MODEL(controller))
			: 0;

		for (j = 0; j < n && !found; j++) {
			GtkShortcut *shortcut = g_list_model_get_item(
				G_LIST_MODEL(controller), j);

			if (has_key(gtk_shortcut_get_trigger(shortcut),
				    trigger)) {
				found = gtk_shortcut_action_activate(
					gtk_shortcut_get_action(shortcut), 0,
					widget,
					gtk_shortcut_get_arguments(shortcut));
			}
			g_object_unref(shortcut);
		}
		g_object_unref(controller);
	}
	g_object_unref(trigger);
	g_object_unref(controllers);

	return found;
}

void ui_press_key(GtkWidget *widget, guint key, GdkModifierType modifiers)
{
	g_assert_true(try_key(widget, key, modifiers, CAPTURE | BUBBLE));
}

/* From the window, or the dialog in it, to the widget. */
static gboolean capture_key(GtkWidget *widget, guint key,
			    GdkModifierType modifiers)
{
	GtkWidget *parent = ADW_IS_DIALOG(widget) ? NULL
		: gtk_widget_get_parent(widget);

	return (parent && capture_key(parent, key, modifiers))
		|| try_key(widget, key, modifiers, CAPTURE);
}

void ui_type_key(GtkWindow *window, guint key, GdkModifierType modifiers)
{
	GtkWidget *widget = gtk_window_get_focus(window);

	if (!widget) {
		widget = GTK_WIDGET(window);
	}
	if (capture_key(widget, key, modifiers)) {
		return;
	}
	while (widget && !try_key(widget, key, modifiers, BUBBLE)) {
		/* The window gets no keys while it has a dialog. */
		widget = ADW_IS_DIALOG(widget) ? NULL
			: gtk_widget_get_parent(widget);
	}
	g_assert_nonnull(widget);
}

gboolean ui_has_label(GtkWidget *widget, const char *text)
{
	GtkWidget *child;

	if (g_strcmp0(GTK_IS_LABEL(widget)
		      ? gtk_label_get_text(GTK_LABEL(widget))
		      : gtk_widget_get_tooltip_text(widget), text) == 0) {
		return TRUE;
	}
	for (child = gtk_widget_get_first_child(widget); child;
	     child = gtk_widget_get_next_sibling(child)) {
		if (ui_has_label(child, text)) {
			return TRUE;
		}
	}

	return FALSE;
}

static gboolean finished;

/* The program may call exit(), as Guile does for (quit). */
static void check_finished(void)
{
	if (!finished) {
		fputs("Bail out! The program ended during a test\n", stderr);
		_exit(1);
	}
}

static void run_tests(void)
{
	int status;

	add_tests();
	atexit(check_finished);
	status = g_test_run();
	finished = TRUE;
	exit(status);
}

/* GTK 4.24.2 warns about this for every popover on X11, even in a program that
 * has nothing but a popover. Any other warning still fails the test. */
static GLogWriterOutput write_log(GLogLevelFlags level,
				  const GLogField *fields, gsize n_fields,
				  gpointer data)
{
	gsize i;

	for (i = 0; i < n_fields; i++) {
		if (g_str_equal(fields[i].key, "MESSAGE")
		    && g_str_has_prefix(fields[i].value,
					"gdk_frame_timings_submitted()")) {
			return G_LOG_WRITER_HANDLED;
		}
	}

	return g_log_writer_default(level, fields, n_fields, data);
}

int main(int argc, char **argv)
{
	g_test_init(&argc, &argv, NULL);
	g_log_set_writer_func(write_log, NULL, NULL);

	return glame_ui_init(run_tests, argc, argv);
}
