/*
 * glame_application.c
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <locale.h>
#include <signal.h>
#include <gc/gc.h>
#include <glib-unix.h>
#include <libguile.h>
#include "glame_application.h"
#include "glame_console.h"
#include "glame_network_script.h"
#include "glame_wave_script.h"
#include "glame_window.h"
#include "glconfig.h"
#include "glmid.h"
#include "gpsm.h"

/* Ctrl+C, kill, and the end of the session or terminal. */
static const int quit_signals[] = { SIGINT, SIGTERM, SIGHUP };

struct _GlameApplication {
	AdwApplication parent_instance;

	GSource *after_gc;
	guint signal_ids[G_N_ELEMENTS(quit_signals)];	/* 0: ignored */
	GlameConsole *console;
};

G_DEFINE_FINAL_TYPE(GlameApplication, glame_application, ADW_TYPE_APPLICATION)

/* Guile queues its after-GC hook, which finalizes SMOBs, until the main thread
 * runs Scheme code. The GUI may not do so for hours, so this source runs the
 * hook from the main loop, once after each garbage collection. */
static GC_word handled_gc_no;

static gboolean after_gc_prepare(GSource *source, int *timeout)
{
	*timeout = -1;

	return GC_get_gc_no() != handled_gc_no;
}

static gboolean after_gc_dispatch(GSource *source, GSourceFunc callback,
				  gpointer data)
{
	handled_gc_no = GC_get_gc_no();
	glame_console_run_asyncs();

	return G_SOURCE_CONTINUE;
}

static GSourceFuncs after_gc_funcs = {
	.prepare = after_gc_prepare,
	.dispatch = after_gc_dispatch,
};

/* Nobody may be there to answer, so no window asks about changes. The windows
 * cancel their jobs, and GLAME quits when these have stopped. */
static gboolean quit_signal_received(gpointer app)
{
	GList *windows = g_list_copy_deep(gtk_application_get_windows(app),
					  (GCopyFunc)g_object_ref, NULL);
	GList *item;

	for (item = windows; item; item = item->next) {
		if (GLAME_IS_WINDOW(item->data)) {
			glame_window_force_close(item->data);
		} else {
			gtk_window_destroy(item->data);
		}
	}
	g_list_free_full(windows, g_object_unref);

	return G_SOURCE_CONTINUE;
}

static void watch_signals(GlameApplication *self)
{
	struct sigaction old;
	guint i;

	for (i = 0; i < G_N_ELEMENTS(quit_signals); i++) {
		/* nohup and shells let a program ignore some of them. */
		if (sigaction(quit_signals[i], NULL, &old) == 0
		    && old.sa_handler == SIG_IGN) {
			continue;
		}
		self->signal_ids[i] = g_unix_signal_add(quit_signals[i],
							quit_signal_received,
							self);
	}
}

static void glame_application_startup(GApplication *app)
{
	GlameApplication *self = GLAME_APPLICATION(app);
	static const char *preferences_keys[] = { "<Control>comma", NULL };
	static const char *rename_keys[] = { "F2", NULL };
	static const char *export_keys[] = { "<Control>e", NULL };

	G_APPLICATION_CLASS(glame_application_parent_class)->startup(app);

	/* First, to show the errors of what follows. It does not belong to the
	 * application, which would keep running for a hidden window. */
	self->console = glame_console_new();

	/* Before the swapfile opens. */
	glame_config_apply();
	gtk_application_set_accels_for_action(GTK_APPLICATION(app),
					      "win.preferences",
					      preferences_keys);
	gtk_application_set_accels_for_action(GTK_APPLICATION(app),
					      "win.rename", rename_keys);
	gtk_application_set_accels_for_action(GTK_APPLICATION(app),
					      "win.export", export_keys);

	self->after_gc = g_source_new(&after_gc_funcs, sizeof(GSource));
	g_source_attach(self->after_gc, NULL);

	watch_signals(self);
}

static void glame_application_shutdown(GApplication *app)
{
	GlameApplication *self = GLAME_APPLICATION(app);
	guint i;

	/* Errors go to the terminal again. */
	gtk_window_destroy(GTK_WINDOW(self->console));

	/* Saves the project tree. */
	gpsm_close();

	/* Not earlier, or a second signal would interrupt the saving. */
	for (i = 0; i < G_N_ELEMENTS(self->signal_ids); i++) {
		g_clear_handle_id(&self->signal_ids[i], g_source_remove);
	}

	g_source_destroy(self->after_gc);
	g_source_unref(self->after_gc);

	G_APPLICATION_CLASS(glame_application_parent_class)->shutdown(app);
}

/* Also runs when a second GLAME starts: show the window that is there. */
static void glame_application_activate(GApplication *app)
{
	GtkWindow *window;

	window = gtk_application_get_active_window(GTK_APPLICATION(app));
	if (!window) {
		window = GTK_WINDOW(glame_window_new(GLAME_APPLICATION(app)));
	}
	gtk_window_present(window);
}

/* Files from the command line or the file manager, also of a second GLAME. */
static void glame_application_open(GApplication *app, GFile **files,
				   int n_files, const char *hint)
{
	GList *item = gtk_application_get_windows(GTK_APPLICATION(app));
	GlameWindow *window;

	while (item && !GLAME_IS_WINDOW(item->data)) {
		item = item->next;
	}
	window = item ? item->data : glame_window_new(GLAME_APPLICATION(app));
	gtk_window_present(GTK_WINDOW(window));
	glame_window_import(window, files, n_files);
}

static void glame_application_class_init(GlameApplicationClass *class)
{
	GApplicationClass *app_class = G_APPLICATION_CLASS(class);

	app_class->startup = glame_application_startup;
	app_class->activate = glame_application_activate;
	app_class->open = glame_application_open;
	app_class->shutdown = glame_application_shutdown;
}

static void glame_application_init(GlameApplication *self)
{
}

void glame_app_show_console(GlameApplication *self)
{
	gtk_window_present(GTK_WINDOW(self->console));
}

GlameApplication *glame_application_new(void)
{
	return g_object_new(GLAME_TYPE_APPLICATION,
			    "application-id", GLAME_APPLICATION_ID,
			    "flags", G_APPLICATION_HANDLES_OPEN, NULL);
}

static void (*ui_main)(void);

static void start_main(void)
{
	glame_console_block_asyncs();
	glame_wave_script_init();
	glame_network_script_init();
	ui_main();
}

int glame_ui_init(void (*main_func)(void), int argc, char **argv)
{
	/* gtk_init() would set LC_NUMERIC to the user's locale. Networks and
	 * ~/.glamerc need the "C" that glame_init() sets. */
	gtk_disable_setlocale();
	setlocale(LC_ALL, "");

	ui_main = main_func;

	return glame_init(start_main, argc, argv);
}
