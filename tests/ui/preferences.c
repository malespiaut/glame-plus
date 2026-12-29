/* The preferences dialog reads, saves and applies the configuration.
 *
 * The first test writes ~/.glamerc with cglame. Each test after it starts a
 * new process with the configuration that the test before it left. */

#include <glib/gstdio.h>
#include <stdlib.h>
#include "audio_io.h"
#include "glame_preferences.h"
#include "glame_swapfile_page.h"
#include "glame_window.h"
#include "glconfig.h"
#include "gpsm.h"
#include "ui_test.h"

/* What the user of cglame has set. No dialog knows the first one. */
#define UNKNOWN "(unknown/key \"a \\\"b\\\"\" 1.5 x)"
#define CGLAME_SETTINGS \
	"(glame-config-set! 'unknown/key '(\"a \\\"b\\\"\" 1.5 x))" \
	"(glame-config-set! 'swapfile/maxundo 7)" \
	"(glame-config-set! 'audio_io/input_rate 96000)"

/* What the tests type into the rows of the dialog. */
static const struct {
	const char *row;
	const char *text;
} changes[] = {
	{ "undo", "9" },
	{ "cache", "64" },
	{ "popup_delay", "350" },
	{ "input_rate", "22050" },
	{ "buffer_size", "512" },
};

/* What must then be in the configuration, besides swapfile/defaultpath. */
static const struct {
	const char *key;
	long value;
} saved_numbers[] = {
	{ "swapfile/maxundo", 9 },
	{ "swapfile/maxvm", 64*1024*1024 },
	{ "swapfile/maxlru", 512 },
	{ "swapfile/maxfds", 32 },
	{ "swapfile/maxmaps", 64 },
	{ "edit_filter/popupTimeout", 350 },
	{ "edit_filter/macMode", 1 },
	{ "waveedit/scroll", 0 },
	{ "audio_io/input_rate", 22050 },
	{ "filter/wbufsize", 512 },
};
static const struct {
	const char *key;
	const char *value;
} saved_strings[] = {
	{ "audio_io/input_plugin", "fake_audio_in" },
	{ "audio_io/input_dev", "some \"input\"" },
	{ "audio_io/output_plugin", "fake_audio_out" },
	{ "audio_io/output_dev", "some output" },
};

static char *home_path(const char *name)
{
	return g_build_filename(g_get_home_dir(), name, NULL);
}

static void write_file(const char *name, const char *contents)
{
	char *path = home_path(name);

	g_assert_true(g_file_set_contents(path, contents, -1, NULL));
	g_free(path);
}

static char *read_config(void)
{
	char *path = home_path(".glamerc");
	char *contents;

	g_assert_true(g_file_get_contents(path, &contents, NULL, NULL));
	g_free(path);

	return contents;
}

static void expect_string(const char *key, const char *expected)
{
	char *value;

	g_assert_cmpint(glame_config_get_string(key, &value), ==, 0);
	g_assert_cmpstr(value, ==, expected);
	free(value);
}

static void expect_number(const char *key, long expected)
{
	long value;

	g_assert_cmpint(glame_config_get_long(key, &value), ==, 0);
	g_assert_cmpint(value, ==, expected);
}

static void expect_path(const char *name)
{
	char *path = home_path(name);

	expect_string("swapfile/defaultpath", path);
	g_free(path);
}

static void expect_saved(void)
{
	char *config = read_config();
	guint i;

	for (i = 0; i < G_N_ELEMENTS(saved_numbers); i++) {
		expect_number(saved_numbers[i].key, saved_numbers[i].value);
	}
	for (i = 0; i < G_N_ELEMENTS(saved_strings); i++) {
		expect_string(saved_strings[i].key, saved_strings[i].value);
	}
	g_assert_nonnull(strstr(config, UNKNOWN));
	g_free(config);
}

static void expect_audio(const char *plugin, int (*f)(filter_t *),
			 const char *device)
{
	filter_t *filter = plugin_query(plugin_get(plugin), PLUGIN_FILTER);

	g_assert_true(filter->f == f);
	g_assert_cmpstr(filterparam_val_string(filterparamdb_get_param(
		filter_paramdb(filter), "device")), ==, device);
}

/* Filters that never run. */
static int fake_in(filter_t *n)
{
	return -1;
}

static int fake_out(filter_t *n)
{
	return -1;
}

/* The engine must use the configuration that expect_saved() expects. */
static void expect_applied(void)
{
	filter_t *in = plugin_query(plugin_get("audio_in"), PLUGIN_FILTER);

	g_assert_cmpint(gpsm_set_max_saved_ops(-1), ==, 9);
	g_assert_cmpint(_GLAME_WBUFSIZE, ==, 512);
	expect_audio("audio_in", fake_in, "some \"input\"");
	expect_audio("audio_out", fake_out, "some output");
	g_assert_cmpint(filterparam_val_long(filterparamdb_get_param(
		filter_paramdb(in), "rate")), ==, 22050);
}


/* The dialog.
 */

static gboolean is_open(gpointer page)
{
	return glame_swapfile_page_state(page) == GLAME_SWAPFILE_OPEN;
}

static gpointer get_row(GtkWidget *dialog, const char *name)
{
	GObject *row = gtk_widget_get_template_child(dialog,
		GLAME_TYPE_PREFERENCES, name);

	g_assert_nonnull(row);

	return row;
}

/* A dialog has a size before its content is mapped. Until then, closing it
 * does nothing in libadwaita 1.5. */
static gboolean is_mapped(gpointer widget)
{
	return gtk_widget_get_mapped(widget);
}

static GtkWidget *open_dialog(GtkWindow *window)
{
	AdwApplicationWindow *self = ADW_APPLICATION_WINDOW(window);
	gpointer page = gtk_widget_get_template_child(GTK_WIDGET(window),
		GLAME_TYPE_WINDOW, "swapfile_page");
	AdwDialog *dialog;

	/* Not while a thread opens the swapfile. */
	if (!is_open(page)) {
		gtk_widget_activate_action(GTK_WIDGET(window),
					   "win.preferences", NULL);
		g_assert_null(adw_application_window_get_visible_dialog(self));
	}
	ui_wait_until(is_open, page);
	gtk_widget_activate_action(GTK_WIDGET(window), "win.preferences",
				   NULL);
	dialog = adw_application_window_get_visible_dialog(self);
	g_assert_true(GLAME_IS_PREFERENCES(dialog));
	ui_wait_until(is_mapped, get_row(GTK_WIDGET(dialog), "browse"));

	return GTK_WIDGET(dialog);
}

static double get_number(GtkWidget *dialog, const char *name)
{
	return adw_spin_row_get_value(get_row(dialog, name));
}

static void type_number(GtkWidget *dialog, const char *name,
			const char *text)
{
	gtk_editable_set_text(get_row(dialog, name), text);
	adw_spin_row_update(get_row(dialog, name));
}

static const char *get_plugin(GtkWidget *dialog, const char *name)
{
	return gtk_string_object_get_string(
		adw_combo_row_get_selected_item(get_row(dialog, name)));
}

static void select_plugin(GtkWidget *dialog, const char *name,
			  const char *plugin)
{
	AdwComboRow *row = get_row(dialog, name);
	GListModel *model = adw_combo_row_get_model(row);
	guint i;

	for (i = 0; i < g_list_model_get_n_items(model); i++) {
		adw_combo_row_set_selected(row, i);
		if (g_str_equal(get_plugin(dialog, name), plugin)) {
			return;
		}
	}
	g_error("%s is not in the list", plugin);
}

static void enter_device(GtkWidget *dialog, const char *name,
			 const char *device)
{
	gtk_editable_set_text(get_row(dialog, name), device);
	g_signal_emit_by_name(get_row(dialog, name), "apply");
}

static void expect_text(GtkWidget *dialog, const char *name,
			const char *expected)
{
	g_assert_cmpstr(gtk_editable_get_text(get_row(dialog, name)), ==,
			expected);
}

static void save_pages(GtkWindow *window, GtkWidget *dialog,
		       const char *prefix)
{
	static const char *pages[] = { "swapfile", "network", "wave",
		"audio" };
	guint i;

	for (i = 0; i < G_N_ELEMENTS(pages); i++) {
		char *name = g_strdup_printf("%s-%s.png", prefix,
					     pages[i]);

		adw_preferences_dialog_set_visible_page_name(
			ADW_PREFERENCES_DIALOG(dialog), pages[i]);
		ui_save_png(window, name);
		g_free(name);
	}
}

static gboolean folder_done(gpointer dialog)
{
	return gtk_widget_get_sensitive(get_row(dialog, "browse"));
}

static void choose_folder(GtkWidget *dialog, const char *name)
{
	char *folder = home_path(name);

	glame_preferences_set_folder(GLAME_PREFERENCES(dialog), folder);
	g_assert_false(folder_done(dialog));
	ui_wait_until(folder_done, dialog);
	g_free(folder);
}

static void make_folder(const char *name, int mode)
{
	char *path = home_path(name);

	g_assert_cmpint(g_mkdir(path, 0700), ==, 0);
	g_assert_cmpint(g_chmod(path, mode), ==, 0);
	g_free(path);
}


/* As long as there is a dialog, closing the window only closes that. */
static void close_dialog(GtkWidget *dialog)
{
	g_assert_true(adw_dialog_close(ADW_DIALOG(dialog)));
}


/* The tests.
 */

static void test_change(GtkWindow *window)
{
	GtkWidget *dialog = open_dialog(window);
	char *before = read_config();
	char *after;
	guint i;

	/* Shows what cglame wrote, and changes nothing by itself. */
	g_assert_cmpfloat(get_number(dialog, "undo"), ==, 7);
	g_assert_cmpfloat(get_number(dialog, "cache"), ==, 256);
	g_assert_cmpfloat(get_number(dialog, "input_rate"), ==, 96000);
	g_assert_cmpstr(get_plugin(dialog, "output_plugin"), ==, "audio_out");
	after = read_config();
	g_assert_cmpstr(after, ==, before);

	/* Loading the file again loses what is not saved. */
	for (i = 0; i < G_N_ELEMENTS(changes); i++) {
		type_number(dialog, changes[i].row, changes[i].text);
		glame_config_load();
	}
	adw_switch_row_set_active(get_row(dialog, "one_button"), TRUE);
	glame_config_load();
	adw_switch_row_set_active(get_row(dialog, "scroll"), FALSE);
	glame_config_load();

	/* Another plugin comes with its own device. */
	select_plugin(dialog, "input_plugin", "fake_audio_in");
	expect_text(dialog, "input_device", "fake:in");
	expect_audio("audio_in", fake_in, "fake:in");
	enter_device(dialog, "input_device", " some \"input\" ");
	expect_text(dialog, "input_device", "some \"input\"");
	select_plugin(dialog, "output_plugin", "fake_audio_out");
	enter_device(dialog, "output_device", "some output");
	glame_config_load();
	expect_saved();
	expect_applied();

	/* This saves everything, so it comes last. */
	make_folder("folder", 0700);
	choose_folder(dialog, "folder");
	expect_path("folder/.glameswap");
	save_pages(window, dialog, "preferences");

	close_dialog(dialog);
	g_free(after);
	g_free(before);
}

static void test_restart(GtkWindow *window)
{
	GtkWidget *dialog = open_dialog(window);
	guint i;

	expect_path("folder/.glameswap");
	expect_saved();
	expect_applied();

	for (i = 0; i < G_N_ELEMENTS(changes); i++) {
		expect_text(dialog, changes[i].row, changes[i].text);
	}
	g_assert_true(adw_switch_row_get_active(get_row(dialog,
							"one_button")));
	g_assert_false(adw_switch_row_get_active(get_row(dialog, "scroll")));
	g_assert_cmpstr(get_plugin(dialog, "input_plugin"), ==,
			"fake_audio_in");
	g_assert_cmpstr(get_plugin(dialog, "output_plugin"), ==,
			"fake_audio_out");
	expect_text(dialog, "input_device", "some \"input\"");
	expect_text(dialog, "output_device", "some output");
	close_dialog(dialog);
}

/* Types text into the row of a number, which must go back to the old one. */
static void expect_refused(GtkWidget *dialog, const char *name,
			   const char *text)
{
	double before = get_number(dialog, name);

	type_number(dialog, name, text);
	g_assert_cmpfloat(get_number(dialog, name), ==, before);
}

static void test_invalid(GtkWindow *window)
{
	GtkWidget *dialog = open_dialog(window);
	char *before = read_config();
	char *after;
	guint i;

	for (i = 0; i < G_N_ELEMENTS(changes); i++) {
		expect_refused(dialog, changes[i].row, "");
		expect_refused(dialog, changes[i].row, "0");
		expect_refused(dialog, changes[i].row, "-1");
		expect_refused(dialog, changes[i].row, "100.5");
		expect_refused(dialog, changes[i].row, "word");
		expect_refused(dialog, changes[i].row, "1000000000");
	}

	/* Something else is there, no permission, a name that cannot be
	 * saved, and no folder at all. */
	make_folder("other", 0700);
	write_file("other/.glameswap", "precious");
	choose_folder(dialog, "other");
	make_folder("forbidden", 0500);
	choose_folder(dialog, "forbidden");
	make_folder("\xff", 0700);
	choose_folder(dialog, "\xff");
	choose_folder(dialog, "missing");
	save_pages(window, dialog, "invalid");
	expect_path("folder/.glameswap");
	after = read_config();
	g_assert_cmpstr(after, ==, before);

	/* No device means the one of the plugin. */
	enter_device(dialog, "output_device", " ");
	expect_text(dialog, "output_device", "fake:out");
	expect_string("audio_io/output_dev", "fake:out");
	expect_audio("audio_out", fake_out, "fake:out");

	/* An existing swapfile, and back to what GLAME finds itself. */
	choose_folder(dialog, ".glameswap");
	expect_path(".glameswap");
	select_plugin(dialog, "output_plugin", "audio_out");
	g_assert_true(((filter_t *)plugin_query(plugin_get("audio_out"),
						PLUGIN_FILTER))->f
		      != fake_out);

	close_dialog(dialog);
	g_free(after);
	g_free(before);
}

/* What the dialog would not save, but cglame does. */
static void test_unusual(GtkWindow *window)
{
	GtkWidget *dialog;

	glame_config_set_long("swapfile/maxundo", 0);
	glame_config_set_long("swapfile/maxvm", 1000000);
	glame_config_set_string("audio_io/output_plugin", "fake-audio-out");
	dialog = open_dialog(window);
	g_assert_cmpfloat(get_number(dialog, "undo"), ==, 0);
	g_assert_cmpfloat(get_number(dialog, "cache"), ==, 0);
	g_assert_cmpstr(get_plugin(dialog, "output_plugin"), ==,
			"fake_audio_out");

	/* The lowest valid number is saved, and lower ones are not. */
	type_number(dialog, "undo", "1");
	type_number(dialog, "cache", "5");
	glame_config_load();
	expect_number("swapfile/maxundo", 1);
	expect_number("swapfile/maxvm", 32*1024*1024);
	g_assert_cmpfloat(get_number(dialog, "cache"), ==, 32);
	type_number(dialog, "undo", "3");
	type_number(dialog, "cache", "64");
	expect_refused(dialog, "undo", "0");
	expect_refused(dialog, "cache", "5");
	select_plugin(dialog, "output_plugin", "audio_out");
	glame_config_load();
	expect_number("swapfile/maxundo", 3);
	expect_number("swapfile/maxvm", 64*1024*1024);
	expect_string("audio_io/output_plugin", "audio_out");
	close_dialog(dialog);
}

/* The same for numbers above the range. */
static void test_too_large(GtkWindow *window)
{
	/* In the order of the changes above. */
	static const char *large[] = { "999", "999", "4999", "95999", "8191" };
	GtkWidget *dialog;
	guint i;

	glame_config_set_long("swapfile/maxundo", 1000);
	glame_config_set_long("swapfile/maxvm", 1000*1024*1024);
	glame_config_set_long("edit_filter/popupTimeout", 5000);
	glame_config_set_long("audio_io/input_rate", 96000);
	glame_config_set_long("filter/wbufsize", 8192);
	dialog = open_dialog(window);
	for (i = 0; i < G_N_ELEMENTS(changes); i++) {
		g_assert_cmpfloat(get_number(dialog, changes[i].row), ==,
				  atoi(large[i]) + 1);
	}

	/* The first new number must be valid, and so must those after it. */
	type_number(dialog, "undo", large[0]);
	expect_text(dialog, "undo", "32");
	glame_config_load();
	expect_number("swapfile/maxundo", 32);
	for (i = 0; i < G_N_ELEMENTS(changes); i++) {
		type_number(dialog, changes[i].row, changes[i].text);
		expect_refused(dialog, changes[i].row, large[i]);
		expect_text(dialog, changes[i].row, changes[i].text);
	}
	glame_config_load();
	expect_number("swapfile/maxundo", 9);
	expect_number("swapfile/maxvm", 64*1024*1024);
	expect_number("edit_filter/popupTimeout", 350);
	expect_number("audio_io/input_rate", 22050);
	expect_number("filter/wbufsize", 512);
	close_dialog(dialog);
}

static gboolean is_closed(gpointer window)
{
	return !adw_application_window_get_visible_dialog(window);
}

/* Closing the dialog must not lose the folder, or the error. */
static void test_close(GtkWindow *window)
{
	GtkWidget *dialog = open_dialog(window);
	char *folder = home_path("closed");
	char *missing = home_path("missing");

	glame_preferences_set_folder(GLAME_PREFERENCES(dialog), missing);
	adw_dialog_close(ADW_DIALOG(dialog));
	ui_wait_until(folder_done, dialog);
	g_assert_false(is_closed(window));
	ui_save_png(window, "preferences-close-error.png");

	make_folder("closed", 0700);
	glame_preferences_set_folder(GLAME_PREFERENCES(dialog), folder);
	/* This also closes only the dialog. */
	gtk_window_close(window);
	ui_wait_until(is_closed, window);
	glame_config_load();
	expect_path("closed/.glameswap");
	g_free(missing);
	g_free(folder);
}

/* A hand edited ~/.glamerc with values of the wrong type. */
static void test_wrong_type(GtkWindow *window)
{
	GtkWidget *dialog = open_dialog(window);

	g_assert_cmpint(gpsm_set_max_saved_ops(-1), ==, 5);
	g_assert_cmpfloat(get_number(dialog, "undo"), ==, 5);
	g_assert_cmpfloat(get_number(dialog, "cache"), ==, 256);
	g_assert_true(adw_switch_row_get_active(get_row(dialog, "scroll")));
	g_assert_cmpstr(get_plugin(dialog, "output_plugin"), ==, "audio_out");
	close_dialog(dialog);
}

static void write_wrong_types(void)
{
	char *path = home_path(".glameswap");
	char *config = g_strdup_printf("(define glame-config '("
		"(swapfile/defaultpath . \"%s\")"
		"(swapfile/maxundo . \"five\")"
		"(swapfile/maxvm 1 2)"
		"(waveedit/scroll . \"no\")"
		"(audio_io/output_plugin . 5)))", path);

	write_file(".glamerc", config);
	g_free(config);
	g_free(path);
}

/* Runs a test in a new process, which reads ~/.glamerc again. */
static void run_process(gconstpointer path)
{
	g_test_trap_subprocess(path, 0, G_TEST_SUBPROCESS_INHERIT_STDERR);
	g_test_trap_assert_passed();
}

static void add_process(const char *name, void (*body)(GtkWindow *window))
{
	char *path = g_strconcat("/preferences/", name, NULL);
	char *process = g_strconcat(path, "/subprocess/run", NULL);

	g_test_add_data_func_full(path, process, run_process, g_free);
	ui_add_test(process, body);
	g_free(path);
}

static void write_with_cglame(void)
{
	char *script = home_path(".glame.scm");

	/* cglame reads it first, then saves the configuration. */
	write_file(".glame.scm", CGLAME_SETTINGS);
	g_assert_cmpint(system("echo '(quit)' | \"$CGLAME\" -c"
			       " \"$HOME/.glameswap\" > /dev/null"), ==, 0);
	g_assert_cmpint(g_unlink(script), ==, 0);
	g_free(script);
}

void add_tests(void)
{
	aio_generic_register_input(NULL, "fake-audio-in", fake_in, "fake:in");
	aio_generic_register_output(NULL, "fake-audio-out", fake_out,
				    "fake:out");

	g_test_add_func("/preferences/cglame", write_with_cglame);
	add_process("change", test_change);
	add_process("restart", test_restart);
	add_process("invalid", test_invalid);
	add_process("unusual", test_unusual);
	add_process("too-large", test_too_large);
	add_process("close", test_close);
	g_test_add_func("/preferences/write-wrong-types", write_wrong_types);
	add_process("wrong-type", test_wrong_type);
}
