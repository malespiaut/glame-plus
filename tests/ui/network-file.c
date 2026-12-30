/* Running, saving, opening and registering networks. */

#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <unistd.h>
#include <glib/gstdio.h>
#include "filter.h"
#include "glame_network_file.h"
#include "glame_network_node.h"
#include "glame_network_window.h"
#include "glame_plugin_name.h"
#include "glame_swapfile_page.h"
#include "glame_wave_view.h"
#include "glame_wave_window.h"
#include "glame_window.h"
#include "glmid.h"
#include "gpsm.h"
#include "swapfile.h"
#include "ui_test.h"

#define RATE 44100
#define FRAMES 6000
#define TRACKS 2
#define START 1000
#define LENGTH 3000


/* What the user chooses in the file dialogs, or NULL.
 */

static GFile *chosen_file;

GFile *__wrap_gtk_file_dialog_open_finish(GtkFileDialog *self,
					  GAsyncResult *result,
					  GError **error);
GFile *__real_gtk_file_dialog_open_finish(GtkFileDialog *self,
					  GAsyncResult *result,
					  GError **error);
GFile *__wrap_gtk_file_dialog_save_finish(GtkFileDialog *self,
					  GAsyncResult *result,
					  GError **error);
GFile *__real_gtk_file_dialog_save_finish(GtkFileDialog *self,
					  GAsyncResult *result,
					  GError **error);

static GFile *get_chosen_file(void)
{
	return chosen_file ? g_object_ref(chosen_file) : NULL;
}

GFile *__wrap_gtk_file_dialog_open_finish(GtkFileDialog *self,
					  GAsyncResult *result, GError **error)
{
	g_assert_null(__real_gtk_file_dialog_open_finish(self, result, error));

	return get_chosen_file();
}

GFile *__wrap_gtk_file_dialog_save_finish(GtkFileDialog *self,
					  GAsyncResult *result, GError **error)
{
	g_assert_null(__real_gtk_file_dialog_save_finish(self, result, error));

	return get_chosen_file();
}


/* A fake plugin.
 */

/* What it does after it has halved its input */
enum { PASS, FAIL, BLOCK };

static int fake_effect_f(filter_t *n)
{
	filter_pipe_t *in = filterport_get_pipe(
		filterportdb_get_port(filter_portdb(n), PORTNAME_IN));
	filter_pipe_t *out = filterport_get_pipe(
		filterportdb_get_port(filter_portdb(n), PORTNAME_OUT));
	filter_param_t *mode = filterparamdb_get_param(filter_paramdb(n),
						       "mode");
	filter_buffer_t *buf;
	int i;

	if (!in || !out) {
		FILTER_ERROR_RETURN("not connected");
	}
	FILTER_AFTER_INIT;

	while ((buf = sbuf_get(in))) {
		FILTER_CHECK_STOP;
		buf = sbuf_make_private(buf);
		for (i = 0; i < sbuf_size(buf); i++) {
			sbuf_buf(buf)[i] *= 0.5;
		}
		sbuf_queue(out, buf);
		if (filterparam_val_long(mode) == FAIL) {
			FILTER_ERROR_STOP("fake error");
		}
		while (filterparam_val_long(mode) == BLOCK) {
			FILTER_CHECK_STOP;
			g_usleep(1000);
		}
	}

	FILTER_BEFORE_STOPCLEANUP;
	sbuf_queue(out, NULL);
	FILTER_BEFORE_CLEANUP;
	FILTER_RETURN;
}

static void add_port(filter_t *filter, const char *name, int flag)
{
	filterportdb_add_port(filter_portdb(filter), name,
			      FILTER_PORTTYPE_SAMPLE, flag, FILTERPORT_END);
}

static void add_plugin(void)
{
	filter_t *effect;

	if (plugin_get("fake_effect")) {
		return;
	}
	effect = filter_creat(NULL);
	add_port(effect, PORTNAME_IN, FILTER_PORTFLAG_INPUT);
	add_port(effect, PORTNAME_OUT, FILTER_PORTFLAG_OUTPUT);
	filterparamdb_add_param_long(filter_paramdb(effect), "mode",
				     FILTER_PARAMTYPE_LONG, PASS,
				     FILTERPARAM_END);
	effect->f = fake_effect_f;
	filter_register(effect, plugin_add("fake_effect"));
}


/* Windows and dialogs.
 */

static GtkWindow *main_window;
static gpsm_grp_t *project;

static gpointer get_child(gpointer widget, GType type, const char *name)
{
	return gtk_widget_get_template_child(widget, type, name);
}

static gboolean is_open(gpointer page)
{
	return glame_swapfile_page_state(page) == GLAME_SWAPFILE_OPEN;
}

static gboolean is_mapped(gpointer widget)
{
	return gtk_widget_get_mapped(widget);
}

static gboolean is_null(gpointer pointer)
{
	return *(gpointer *)pointer == NULL;
}

static void settle(void)
{
	while (g_main_context_iteration(NULL, FALSE)) {
	}
}

static void activate(gpointer window, const char *action)
{
	/* A window can enable its actions later. */
	settle();
	g_assert_true(gtk_widget_activate_action(window, action, NULL));
}

static void prepare(GtkWindow *window)
{
	gpointer page = get_child(window, GLAME_TYPE_WINDOW, "swapfile_page");

	main_window = window;
	if (glame_swapfile_page_state(page) == GLAME_SWAPFILE_WELCOME) {
		gtk_widget_activate_action(page, "swapfile.create", NULL);
	}
	ui_wait_until(is_open, page);
	add_plugin();
	g_clear_object(&chosen_file);
}

/* The newest one comes first. */
static GtkWindow *find_window(GType type)
{
	GList *item = gtk_application_get_windows(
		GTK_APPLICATION(g_application_get_default()));

	while (item && !G_TYPE_CHECK_INSTANCE_TYPE(item->data, type)) {
		item = item->next;
	}

	return item ? item->data : NULL;
}

static GtkWindow *find_editor(void)
{
	return find_window(GLAME_TYPE_NETWORK_WINDOW);
}

static gboolean has_editor(gpointer data)
{
	return find_editor() != NULL;
}

static GtkWindow *get_editor(void)
{
	ui_wait_until(has_editor, NULL);
	ui_wait_until(is_mapped, find_editor());

	return find_editor();
}

/* Owned by its window. */
static GtkWindow *edit(filter_t *net)
{
	glame_network_window_edit(GTK_WIDGET(main_window), net, NULL, NULL);

	return get_editor();
}

static gpointer get_dialog(gpointer window)
{
	return adw_application_window_get_visible_dialog(window);
}

static gboolean has_dialog(gpointer window)
{
	return get_dialog(window)
		&& gtk_widget_get_mapped(
			adw_dialog_get_child(get_dialog(window)));
}

static gboolean has_no_dialog(gpointer window)
{
	return !get_dialog(window);
}

static void answer(gpointer window, const char *response)
{
	AdwDialog *dialog;
	char *signal = g_strdup_printf("response::%s", response);

	ui_wait_until(has_dialog, window);
	dialog = g_object_ref(get_dialog(window));
	g_assert_true(ADW_IS_ALERT_DIALOG(dialog));
	/* In the order of libadwaita. The answer can destroy the window. */
	adw_dialog_force_close(dialog);
	g_signal_emit_by_name(dialog, signal, response);
	g_object_unref(dialog);
	g_free(signal);
}

/* Closes an error dialog that contains text. */
static void expect_error(gpointer window, const char *text)
{
	const char *body;

	ui_wait_until(has_dialog, window);
	g_assert_true(ADW_IS_ALERT_DIALOG(get_dialog(window)));
	body = adw_alert_dialog_get_body(get_dialog(window));
	if (!strstr(body, text)) {
		g_error("%s", body);
	}
	adw_dialog_close(get_dialog(window));
	ui_wait_until(has_no_dialog, window);
}

/* Closes the window without an answer from the user. */
static void close_window(GtkWindow *window)
{
	g_object_add_weak_pointer(G_OBJECT(window), (gpointer *)&window);
	gtk_window_close(window);
	g_assert_false(window && get_dialog(window));
	ui_wait_until(is_null, &window);
}

static void discard(GtkWindow *window)
{
	g_object_add_weak_pointer(G_OBJECT(window), (gpointer *)&window);
	gtk_window_close(window);
	answer(window, "discard");
	ui_wait_until(is_null, &window);
}


/* Networks.
 */

static GtkWidget *get_view(gpointer window)
{
	return gtk_scrolled_window_get_child(get_child(
		window, GLAME_TYPE_NETWORK_WINDOW, "scrolled"));
}

static GtkWidget *find_node(gpointer window, const char *name)
{
	GtkWidget *child = gtk_widget_get_first_child(get_view(window));

	while (child && (!GLAME_IS_NETWORK_NODE(child)
			 || !g_str_equal(filter_name(
				 glame_network_node_get_filter(
					 GLAME_NETWORK_NODE(child))), name))) {
		child = gtk_widget_get_next_sibling(child);
	}
	g_assert_nonnull(child);

	return child;
}

static filter_t *add(filter_t *net, const char *plugin, const char *name,
		     const char *x)
{
	filter_t *filter = filter_instantiate(plugin_get(plugin));

	g_assert_nonnull(filter);
	g_assert_cmpint(filter_add_node(net, filter, name), ==, 0);
	filter_set_property(filter, "canvas_x", x);
	filter_set_property(filter, "canvas_y", "-20.5");

	return filter;
}

static filter_pipe_t *connect_nodes(filter_t *from, filter_t *to)
{
	filter_pipe_t *pipe = filterport_connect(
		filterportdb_get_port(filter_portdb(from), PORTNAME_OUT),
		filterportdb_get_port(filter_portdb(to), PORTNAME_IN));

	g_assert_nonnull(pipe);

	return pipe;
}

static void set_mode(filter_t *effect, long mode)
{
	filterparam_set_long(filterparamdb_get_param(filter_paramdb(effect),
						     "mode"), mode);
}

/* noise -> effect -> drop. The effect can block, so that it does not end. */
static filter_t *new_net(long mode)
{
	filter_t *net = filter_creat(NULL);
	filter_t *noise = add(net, "noise", "noise", "0");
	filter_t *effect = add(net, "fake_effect", "effect", "150");
	filter_t *drop = add(net, "drop", "drop", "300");

	set_mode(effect, mode);
	connect_nodes(noise, effect);
	connect_nodes(effect, drop);

	return net;
}

static const char *get_run_text(gpointer window)
{
	return gtk_widget_get_tooltip_text(get_child(
		window, GLAME_TYPE_NETWORK_WINDOW, "run_button"));
}

static gboolean has_stopped(gpointer window)
{
	return g_str_equal(get_run_text(window), "Run");
}

static void run(GtkWindow *window)
{
	ui_press_key(GTK_WIDGET(window), GDK_KEY_F5, 0);
	g_assert_cmpstr(get_run_text(window), ==, "Stop");
}

static gboolean is_marked(gpointer window, const char *name)
{
	return gtk_widget_has_css_class(find_node(window, name), "error");
}


/* Files.
 */

static void choose(const char *folder, const char *name)
{
	g_clear_object(&chosen_file);
	chosen_file = g_file_new_build_filename(folder, name, NULL);
}

static void choose_own(const char *name)
{
	GFile *folder = glame_network_file_get_folder();

	choose(g_file_peek_path(folder), name);
	g_object_unref(folder);
}

static char *read_chosen(void)
{
	char *text;

	g_assert_true(g_file_get_contents(g_file_peek_path(chosen_file),
					  &text, NULL, NULL));

	return text;
}

static void write_chosen(const char *text)
{
	g_assert_true(g_file_set_contents(g_file_peek_path(chosen_file), text,
					  -1, NULL));
}

static GtkWindow *find_chooser(void)
{
	GListModel *windows = gtk_window_get_toplevels();
	GtkWindow *found = NULL;
	guint i;

	for (i = 0; i < g_list_model_get_n_items(windows); i++) {
		GtkWindow *window = g_list_model_get_item(windows, i);

		if (g_str_equal(G_OBJECT_TYPE_NAME(window),
				"GtkFileChooserDialog")) {
			found = window;
		}
		g_object_unref(window);
	}

	return found;
}

static gboolean has_chooser(gpointer data)
{
	return find_chooser() != NULL;
}

static gboolean has_no_chooser(gpointer data)
{
	return !find_chooser();
}

/* The user has made a choice. */
static void finish_file_dialog(void)
{
	ui_wait_until(has_chooser, NULL);
	gtk_window_close(find_chooser());
	ui_wait_until(has_no_chooser, NULL);
	settle();
}

static void open_chosen(void)
{
	activate(main_window, "win.open-network");
	finish_file_dialog();
}

static void fill_form(gpointer window, const char *name, const char *category)
{
	gpointer form;

	ui_wait_until(has_dialog, window);
	form = get_dialog(window);
	g_assert_true(GLAME_IS_PLUGIN_NAME(form));
	gtk_editable_set_text(get_child(form, GLAME_TYPE_PLUGIN_NAME, "name"),
			      name);
	gtk_editable_set_text(get_child(form, GLAME_TYPE_PLUGIN_NAME,
					"category"), category);
}

static void apply_form(gpointer window)
{
	GtkWidget *apply = get_child(get_dialog(window),
				     GLAME_TYPE_PLUGIN_NAME, "apply");

	g_assert_true(gtk_widget_get_sensitive(apply));
	g_signal_emit_by_name(apply, "clicked");
}

static void save_as(gpointer window, const char *name, const char *category)
{
	fill_form(window, name, category);
	apply_form(window);
	finish_file_dialog();
	ui_wait_until(has_no_dialog, window);
}


/* Saving and opening.
 */

/* A network with everything that a file has to keep. */
static filter_t *new_song(void)
{
	filter_t *net = filter_creat(NULL);
	filter_t *sub = filter_creat(NULL);
	filter_t *tone = add(net, "sine", "a \"tone\"", "0.5");
	filter_t *mix = add(net, "mix", "net", "150");
	filter_t *node;
	filter_port_t *port;

	node = add(sub, "volume_adjust", "volume", "10");
	port = filterportdb_add_port(filter_portdb(sub), "in",
				     FILTER_PORTTYPE_SAMPLE,
				     FILTER_PORTFLAG_INPUT,
				     FILTERPORT_DESCRIPTION, "in",
				     FILTERPORT_END);
	g_assert_cmpint(filterport_redirect(port, filterportdb_get_port(
		filter_portdb(node), "in")), ==, 0);
	g_assert_cmpint(filter_add_node(net, sub, "inner"), ==, 0);
	filter_set_property(sub, "canvas_x", "300");
	filter_set_property(sub, "canvas_y", "77.5");
	filterparam_set_double(filterparamdb_get_param(
		filter_paramdb(tone), "frequency"), 523.25);
	filterparam_set_double(filterparamdb_get_param(
		filterpipe_destparamdb(connect_nodes(tone, mix)), "gain"),
		0.25);
	connect_nodes(mix, sub);

	return net;
}

static void expect_song(filter_t *net)
{
	filter_t *tone = filter_get_node(net, "a \"tone\"");
	filter_t *mix = filter_get_node(net, "net");
	filter_t *inner = filter_get_node(net, "inner");
	filter_pipe_t *pipe;

	g_assert_cmpint(filter_nrnodes(net), ==, 3);
	g_assert_true(tone && mix && inner);
	g_assert_cmpint(filter_nrnodes(inner), ==, 1);
	g_assert_cmpstr(filter_get_property(tone, "canvas_x"), ==, "0.5");
	g_assert_cmpstr(filter_get_property(tone, "canvas_y"), ==, "-20.5");
	g_assert_cmpstr(filter_get_property(inner, "canvas_y"), ==, "77.5");
	g_assert_cmpfloat(filterparam_val_double(filterparamdb_get_param(
		filter_paramdb(tone), "frequency")), ==, 523.25);
	pipe = filterport_get_pipe(filterportdb_get_port(filter_portdb(mix),
							 "in"));
	g_assert_true(filterport_filter(filterpipe_source(pipe)) == tone);
	g_assert_cmpfloat(filterparam_val_double(filterparamdb_get_param(
		filterpipe_destparamdb(pipe), "gain")), ==, 0.25);
	g_assert_cmpint(filterport_nrpipes(filterportdb_get_port(
		filter_portdb(mix), "out")), ==, 1);
	/* The pipe goes to the filter that has the port. */
	g_assert_cmpint(filterport_nrpipes(filterportdb_get_port(
		filter_portdb(filter_get_node(inner, "volume")), "in")), ==,
		1);
}

static filter_t *get_net(gpointer window)
{
	return glame_network_node_get_filter(GLAME_NETWORK_NODE(
		find_node(window, "inner")))->net;
}

static void test_round_trip(GtkWindow *window)
{
	filter_t *net = new_song();
	GtkWidget *node;
	char *before, *after;

	prepare(window);
	window = edit(net);
	g_assert_cmpstr(gtk_window_get_title(window), ==, "New Network");
	choose_own("song.scm");
	/* There is no file yet, so it asks for one. */
	activate(window, "editor.save");
	fill_form(window, "my song", "My \"Filters\"");
	ui_save_png(window, "network-save.png");
	apply_form(window);
	finish_file_dialog();
	g_assert_cmpstr(gtk_window_get_title(window), ==, "song.scm");
	expect_song(net);
	before = filter_to_string(net);
	close_window(window);

	/* Its own folder needs no warning. */
	open_chosen();
	window = get_editor();
	g_assert_cmpstr(gtk_window_get_title(window), ==, "song.scm");
	net = get_net(window);
	expect_song(net);
	after = filter_to_string(net);
	g_assert_cmpstr(before, ==, after);
	free(before);
	free(after);

	/* The file remembers the name and the category. */
	node = find_node(window, "inner");
	glame_network_node_set_pos(GLAME_NETWORK_NODE(node), 5, 6);
	ui_press_key(GTK_WIDGET(window), GDK_KEY_s, GDK_CONTROL_MASK);
	g_assert_null(get_dialog(window));
	close_window(window);
	before = read_chosen();
	g_assert_nonnull(strstr(before, "\"my song\""));
	g_assert_nonnull(strstr(before, "PLUGIN_CATEGORY "
				"\"My \\\"Filters\\\"\""));
	g_free(before);
	open_chosen();
	window = get_editor();
	g_assert_cmpstr(filter_get_property(filter_get_node(get_net(window),
							    "inner"),
					    "canvas_x"), ==, "5.0");
	close_window(window);
}

static void open_archive(void)
{
	char *folder = g_test_build_filename(G_TEST_DIST, "..", "data", NULL);

	choose(folder, "archive-network.scm");
	g_free(folder);
	open_chosen();
}

/* A file of the old version, from another folder. */
static void test_archive(GtkWindow *window)
{
	GtkWindow *editor;

	prepare(window);
	open_archive();
	ui_save_png(window, "network-warning.png");
	answer(window, "cancel");
	settle();
	g_assert_null(find_editor());

	open_archive();
	answer(window, "open");
	editor = get_editor();
	ui_save_png(editor, "network-archive.png");
	g_assert_cmpint(filter_nrnodes(get_net(editor)), ==, 5);
	g_assert_true(is_mapped(find_node(editor, "echo2")));
	/* It does not know its category, so it asks before it overwrites. */
	activate(editor, "editor.save");
	ui_wait_until(has_dialog, editor);
	g_assert_cmpstr(glame_plugin_name_get_name(get_dialog(editor)), ==,
			"tone-and-noise");
	adw_dialog_close(get_dialog(editor));
	ui_wait_until(has_no_dialog, editor);
	close_window(editor);
}

/* A link in the folder of the user can lead to any file. */
static void test_link(GtkWindow *window)
{
	char *target = g_test_build_filename(G_TEST_DIST, "..", "data",
					     "archive-network.scm", NULL);

	prepare(window);
	choose_own("link.scm");
	g_assert_cmpint(symlink(target, g_file_peek_path(chosen_file)), ==, 0);
	open_chosen();
	answer(window, "cancel");
	settle();
	g_assert_null(find_editor());
	g_free(target);
}

static void test_scheme_errors(GtkWindow *window)
{
	static const char *const texts[] = {
		"(glame_plugin_define (filter-new)",
		"(car '())",
		"(begin (glame_plugin_define (filter-new) \"x\") (car '()))",
		"(+ 1 2)",
		"no Scheme",
		"(quit)",
		"(begin (glame_plugin_define (filter-new) \"x\") (exit 3))",
	};
	guint i;

	prepare(window);
	choose_own("broken.scm");
	for (i = 0; i < G_N_ELEMENTS(texts); i++) {
		write_chosen(texts[i]);
		open_chosen();
		expect_error(window, "The network cannot be loaded");
		g_assert_null(find_editor());
	}
	choose_own("missing.scm");
	open_chosen();
	answer(window, "open");
	expect_error(window, "The network cannot be loaded");
}

static guint count_files(void)
{
	GFile *folder = g_file_get_parent(chosen_file);
	GDir *dir = g_dir_open(g_file_peek_path(folder), 0, NULL);
	guint count = 0;

	while (g_dir_read_name(dir)) {
		count++;
	}
	g_dir_close(dir);
	g_object_unref(folder);

	return count;
}

/* Makes writing fail in the middle of the file, like on a full disk. */
static void limit_file_size(rlim_t size)
{
	struct rlimit limit;

	signal(SIGXFSZ, SIG_IGN);
	getrlimit(RLIMIT_FSIZE, &limit);
	limit.rlim_cur = size;
	g_assert_cmpint(setrlimit(RLIMIT_FSIZE, &limit), ==, 0);
}

static void test_write_error(GtkWindow *window)
{
	GtkWidget *node;
	char *before, *after, *link;
	guint files;

	prepare(window);
	window = edit(new_song());
	choose_own("full.scm");
	activate(window, "editor.save-as");
	save_as(window, "full", "Test");
	before = read_chosen();
	g_assert_cmpuint(strlen(before), >, 1000);
	files = count_files();

	node = find_node(window, "inner");
	glame_network_node_set_pos(GLAME_NETWORK_NODE(node), 1, 2);
	limit_file_size(1000);
	activate(window, "editor.save");
	limit_file_size(RLIM_INFINITY);
	expect_error(window, "The network was not saved: ");
	after = read_chosen();
	g_assert_cmpstr(before, ==, after);
	g_assert_cmpuint(count_files(), ==, files);
	g_assert_true(glame_network_window_unsaved(
		GLAME_NETWORK_WINDOW(window)));
	g_free(after);

	/* A link stays, and its target has the new text. */
	link = g_build_filename(g_get_home_dir(), "link.scm", NULL);
	g_assert_cmpint(symlink(g_file_peek_path(chosen_file), link), ==, 0);
	g_assert_true(glame_network_file_write(link, "new", NULL));
	g_assert_true(g_file_test(link, G_FILE_TEST_IS_SYMLINK));
	after = read_chosen();
	g_assert_cmpstr(after, ==, "new");
	g_free(after);
	g_free(before);
	g_free(link);
	discard(window);
}

/* It asks for no name and no file. */
static void test_empty(GtkWindow *window)
{
	filter_t *net = filter_creat(NULL);
	char *before, *after;

	prepare(window);
	window = edit(net);
	activate(window, "editor.save");
	expect_error(window, "The network is empty");
	activate(window, "editor.save-as");
	expect_error(window, "The network is empty");

	/* The file of a network stays when all nodes are deleted. */
	add(net, "noise", "noise", "0");
	choose_own("empty.scm");
	activate(window, "editor.save");
	save_as(window, "empty", "Test");
	before = read_chosen();
	filter_delete(filter_get_node(net, "noise"));
	activate(window, "editor.save");
	expect_error(window, "The network is empty");
	after = read_chosen();
	g_assert_cmpstr(before, ==, after);
	g_free(before);
	g_free(after);
	discard(window);
}

static void act(gpointer window, const char *node, const char *action)
{
	gtk_widget_grab_focus(find_node(window, node));
	activate(get_view(window), action);
}

/* All nodes of a network inside are deleted. It stays, also in the file. */
static void test_emptied(GtkWindow *window)
{
	filter_t *net = new_net(PASS);
	GtkWindow *outer, *inner;
	char *before, *after;

	prepare(window);
	outer = edit(net);
	act(outer, "effect", "network.connect");
	act(outer, "drop", "network.toggle");
	activate(get_view(outer), "network.collapse");
	settle();
	act(outer, "Collapsed", "network.open");
	inner = get_editor();
	g_assert_true(inner != outer);
	act(inner, "effect", "network.connect");
	act(inner, "drop", "network.toggle");
	activate(get_view(inner), "network.delete");
	g_assert_cmpint(filter_nrnodes(filter_get_node(net, "Collapsed")), ==,
			0);
	close_window(inner);
	choose_own("emptied.scm");
	activate(outer, "editor.save");
	save_as(outer, "emptied", "Test");
	before = filter_to_string(net);
	close_window(outer);

	open_chosen();
	window = get_editor();
	net = glame_network_node_get_filter(GLAME_NETWORK_NODE(
		find_node(window, "Collapsed")))->net;
	after = filter_to_string(net);
	g_assert_cmpstr(before, ==, after);
	free(before);
	free(after);
	g_assert_false(glame_network_window_unsaved(
		GLAME_NETWORK_WINDOW(window)));

	/* It can be changed, saved and run like any other. */
	glame_network_node_set_pos(GLAME_NETWORK_NODE(find_node(
		window, "Collapsed")), 1, 2);
	connect_nodes(filter_get_node(net, "noise"),
		      add(net, "drop", "drop", "300"));
	g_assert_true(glame_network_window_unsaved(
		GLAME_NETWORK_WINDOW(window)));
	run(window);
	activate(window, "editor.run");
	ui_wait_until(has_stopped, window);
	g_assert_null(get_dialog(window));
	gtk_window_close(window);
	answer(window, "cancel");
	activate(window, "editor.save");
	g_assert_null(get_dialog(window));
	close_window(window);
}

/* A network that has no text cannot be saved, but it can be lost. */
static void test_no_text(GtkWindow *window)
{
	filter_t *net = filter_creat(NULL);
	filter_t *node = filter_creat(NULL);

	prepare(window);
	/* A filter without a plugin */
	node->f = fake_effect_f;
	g_assert_cmpint(filter_add_node(net, node, "node"), ==, 0);
	g_assert_null(filter_to_string(net));
	discard(edit(net));
}

static void test_unsaved(GtkWindow *window)
{
	GtkApplication *app = GTK_APPLICATION(g_application_get_default());
	GtkWindow *editor;

	prepare(window);
	activate(window, "win.new-network");
	editor = get_editor();
	/* Nothing was changed. */
	close_window(editor);

	editor = edit(new_song());
	glame_network_node_set_pos(GLAME_NETWORK_NODE(find_node(
		editor, "inner")), 1, 2);
	gtk_window_close(editor);
	ui_wait_until(has_dialog, editor);
	ui_save_png(editor, "network-unsaved.png");
	answer(editor, "cancel");
	g_assert_true(find_editor() == editor);

	/* So does closing the main window. */
	g_assert_false(glame_wave_window_close_all(app));
	answer(editor, "cancel");
	discard(editor);

	editor = edit(new_song());
	glame_network_node_set_pos(GLAME_NETWORK_NODE(find_node(
		editor, "inner")), 1, 2);
	choose_own("unsaved.scm");
	g_object_add_weak_pointer(G_OBJECT(editor), (gpointer *)&editor);
	gtk_window_close(editor);
	answer(editor, "save");
	fill_form(editor, "unsaved", "Test");
	apply_form(editor);
	finish_file_dialog();
	ui_wait_until(is_null, &editor);
	open_chosen();
	editor = get_editor();
	g_assert_cmpstr(filter_get_property(filter_get_node(
		get_net(editor), "inner"), "canvas_x"), ==, "1.0");
	g_assert_true(glame_wave_window_close_all(app));
	g_assert_null(find_editor());
}


/* Running.
 */

static void test_failing_node(GtkWindow *window)
{
	filter_t *net, *effect, *sub;
	filter_t *nodes[2] = { NULL };

	prepare(window);
	net = new_net(FAIL);
	effect = filter_get_node(net, "effect");
	window = edit(net);
	run(window);
	ui_wait_until(has_stopped, window);
	g_assert_true(is_marked(window, "effect"));
	g_assert_false(is_marked(window, "noise"));
	g_assert_true(ui_has_label(find_node(window, "effect"),
				   "Error: fake error"));
	g_assert_true(gtk_widget_is_focus(find_node(window, "effect")));
	g_assert_null(get_dialog(window));
	ui_save_png(window, "network-failed.png");

	/* The mark goes when the network runs again. */
	set_mode(effect, BLOCK);
	run(window);
	g_assert_false(is_marked(window, "effect"));
	activate(window, "editor.run");
	ui_wait_until(has_stopped, window);
	g_assert_false(is_marked(window, "effect"));

	/* The node that contains it shows the error, too. */
	set_mode(effect, FAIL);
	nodes[0] = effect;
	sub = filter_collapse("sub", nodes);
	g_assert_nonnull(sub);
	settle();
	run(window);
	ui_wait_until(has_stopped, window);
	g_assert_true(is_marked(window, "sub"));
	g_assert_true(ui_has_label(find_node(window, "sub"),
				   "Error: fake error"));
	discard(window);

	/* No node is to blame. */
	window = edit(filter_creat(NULL));
	activate(window, "editor.run");
	expect_error(window, "The network is empty");
	close_window(window);
}

/* The windows from "Open Down" show the same errors as the one that runs. */
static void test_failing_inside(GtkWindow *window)
{
	filter_t *net, *effect, *sub, *deep;
	filter_t *nodes[2] = { NULL };
	GtkWindow *sub_window, *deep_window;

	prepare(window);
	net = new_net(FAIL);
	effect = filter_get_node(net, "effect");
	nodes[0] = effect;
	deep = filter_collapse("deep", nodes);
	nodes[0] = deep;
	sub = filter_collapse("sub", nodes);
	g_assert_true(deep && sub);
	window = edit(net);
	glame_network_window_open(GTK_WIDGET(window), sub);
	sub_window = get_editor();
	glame_network_window_open(GTK_WIDGET(window), deep);
	deep_window = get_editor();
	g_assert_true(window != sub_window && sub_window != deep_window);

	run(window);
	ui_wait_until(has_stopped, window);
	g_assert_true(is_marked(window, "sub"));
	g_assert_true(is_marked(sub_window, "deep"));
	g_assert_true(is_marked(deep_window, "effect"));
	g_assert_true(ui_has_label(find_node(deep_window, "effect"),
				   "Error: fake error"));
	ui_save_png(deep_window, "network-failed-inside.png");

	/* The marks go when the network runs again. */
	set_mode(effect, BLOCK);
	run(window);
	g_assert_false(is_marked(window, "sub"));
	g_assert_false(is_marked(sub_window, "deep"));
	g_assert_false(is_marked(deep_window, "effect"));
	activate(window, "editor.run");
	ui_wait_until(has_stopped, window);
	g_assert_false(is_marked(deep_window, "effect"));

	g_object_add_weak_pointer(G_OBJECT(deep_window),
				  (gpointer *)&deep_window);
	discard(window);
	ui_wait_until(is_null, &deep_window);
}

static void test_stop(GtkWindow *window)
{
	filter_t *net;

	prepare(window);
	net = new_net(BLOCK);
	window = edit(net);
	run(window);
	ui_save_png(window, "network-running.png");
	/* A network that runs cannot be changed. */
	filter_delete(filter_get_node(net, "drop"));
	g_assert_cmpint(filter_nrnodes(net), ==, 3);
	g_usleep(50000);
	settle();
	activate(window, "editor.run");
	ui_wait_until(has_stopped, window);
	g_assert_null(get_dialog(window));
	g_assert_false(is_marked(window, "effect"));

	/* It has run, but it is still the same. */
	g_assert_false(glame_network_window_unsaved(
		GLAME_NETWORK_WINDOW(window)));

	run(window);
	close_window(window);
}

/* GTK 4.24.2 can crash if its dialog closes while the path bar loads. */
static gboolean shows_folder(gpointer data)
{
	return find_chooser()
		&& ui_has_label(GTK_WIDGET(find_chooser()), "networks");
}

/* GLAME must quit although nobody closes the file dialog. */
static void test_signal(GtkWindow *window)
{
	prepare(window);
	window = edit(new_net(BLOCK));
	g_object_add_weak_pointer(G_OBJECT(window), (gpointer *)&window);
	run(window);
	activate(window, "editor.save-as");
	fill_form(window, "signal", "Test");
	apply_form(window);
	ui_wait_until(shows_folder, NULL);
	kill(getpid(), SIGTERM);
	ui_wait_until(is_null, &window);

	/* An answer that comes too late. */
	choose_own("signal.scm");
	finish_file_dialog();
	g_assert_false(g_file_query_exists(chosen_file, NULL));
}


/* Plugins.
 */

static void test_register(GtkWindow *window)
{
	filter_t *net, *inner;
	plugin_t *plugin;
	GtkWidget *apply;

	prepare(window);
	net = new_net(PASS);
	window = edit(net);
	activate(window, "editor.register");
	fill_form(window, "This name is longer than 31 bytes", "Test");
	apply = get_child(get_dialog(window), GLAME_TYPE_PLUGIN_NAME, "apply");
	g_assert_false(gtk_widget_get_sensitive(apply));
	fill_form(window, "fake_effect", "Test");
	apply_form(window);
	g_assert_true(ui_has_label(get_dialog(window), "There is already a "
				   "plugin with this name."));
	ui_save_png(window, "network-register.png");
	g_assert_false(gtk_widget_get_sensitive(apply));
	fill_form(window, "my-plugin", "Test");
	apply_form(window);
	ui_wait_until(has_no_dialog, window);

	plugin = plugin_get("my-plugin");
	g_assert_nonnull(plugin);
	g_assert_cmpstr(plugin_query(plugin, PLUGIN_CATEGORY), ==, "Test");

	/* The network itself can still be changed. */
	filter_delete(filter_get_node(net, "effect"));
	g_assert_cmpint(filter_nrnodes(net), ==, 2);
	discard(window);

	/* Another network uses it at once. */
	net = filter_creat(NULL);
	inner = add(net, "my-plugin", "inner", "0");
	g_assert_cmpint(filter_nrnodes(inner), ==, 3);
	window = edit(net);
	run(window);
	activate(window, "editor.run");
	ui_wait_until(has_stopped, window);
	g_assert_null(get_dialog(window));
	close_window(window);
}

static void test_load_plugin(GtkWindow *window)
{
	prepare(window);
	choose_own("plugin.scm");
	write_chosen("(let ((net (filter-new)))"
		     " (filter-add-node net (filter-new (plugin-get"
		     " \"noise\")) \"noise\")"
		     " (glame_plugin_define net \"loaded\"))");
	activate(window, "win.load-plugin");
	finish_file_dialog();
	g_assert_null(get_dialog(window));
	g_assert_nonnull(plugin_get("loaded"));

	/* The name is in use. */
	activate(window, "win.load-plugin");
	finish_file_dialog();
	expect_error(window, "The plugin cannot be loaded");
	write_chosen("(quit)");
	activate(window, "win.load-plugin");
	finish_file_dialog();
	expect_error(window, "The plugin cannot be loaded");
	choose(g_get_home_dir(), "plugin.so");
	activate(window, "win.load-plugin");
	finish_file_dialog();
	answer(window, "open");
	expect_error(window, "The plugin cannot be loaded");
}

static void test_inner_network(GtkWindow *window)
{
	filter_t *net = new_song();
	GtkWindow *outer, *inner;
	char *text;

	prepare(window);
	outer = edit(net);
	glame_network_window_open(GTK_WIDGET(outer),
				  filter_get_node(net, "inner"));
	inner = get_editor();
	g_assert_true(inner != outer);
	g_assert_false(gtk_widget_get_visible(get_child(
		inner, GLAME_TYPE_NETWORK_WINDOW, "run_button")));

	/* There is no Save, not even with its shortcut. */
	g_assert_false(gtk_widget_get_visible(get_child(
		inner, GLAME_TYPE_NETWORK_WINDOW, "save_button")));
	activate(inner, "editor.save");
	g_assert_null(adw_application_window_get_visible_dialog(
		ADW_APPLICATION_WINDOW(inner)));

	/* This saves a copy, and leaves the outer network as it is. */
	choose_own("inner.scm");
	activate(inner, "editor.save-as");
	save_as(inner, "inner", "Test");
	text = read_chosen();
	g_assert_nonnull(strstr(text, "volume_adjust"));
	g_free(text);
	g_assert_false(glame_network_window_unsaved(
		GLAME_NETWORK_WINDOW(outer)));

	g_object_add_weak_pointer(G_OBJECT(inner), (gpointer *)&inner);
	close_window(outer);
	ui_wait_until(is_null, &inner);
}


/* Networks for the selection of the wave editor.
 */

static float sample_at(int track, long pos)
{
	return (track ? -1.0 : 1.0) * (pos % 512 + 1) / 1024;
}

static void add_tracks(void)
{
	static const char *const names[TRACKS] = { "left track", "right" };
	SAMPLE samples[FRAMES];
	int track;
	long i;

	while (gpsm_grp_nritems(gpsm_root())) {
		gpsm_item_destroy(gpsm_grp_first(gpsm_root()));
	}
	project = gpsm_add_project("Song");
	for (track = 0; track < TRACKS; track++) {
		gpsm_swfile_t *file = gpsm_newswfile_with(names[track], RATE,
							  0.0);
		swfd_t fd = sw_open(gpsm_swfile_filename(file), O_RDWR);

		for (i = 0; i < FRAMES; i++) {
			samples[i] = sample_at(track, i);
		}
		g_assert_cmpint(sw_write(fd, samples, sizeof(samples)), ==,
				sizeof(samples));
		sw_close(fd);
		gpsm_invalidate_swapfile(gpsm_swfile_filename(file));
		g_assert_cmpint(gpsm_grp_append(project, (gpsm_item_t *)file),
				==, 0);
	}
}

/* The network has halved the tracks from start on, or all of them if length
 * is 0. */
static void expect_tracks(long start, long length)
{
	SAMPLE samples[FRAMES];
	gpsm_item_t *item;
	int track = 0;
	long i;

	gpsm_grp_foreach_item(project, item) {
		swfd_t fd = sw_open(gpsm_swfile_filename(item), O_RDONLY);

		g_assert_cmpint(gpsm_item_hsize(item), ==, FRAMES);
		g_assert_cmpint(sw_read(fd, samples, sizeof(samples)), ==,
				sizeof(samples));
		sw_close(fd);
		for (i = 0; i < FRAMES; i++) {
			float factor = i >= start && i < start + length
				? 0.5 : 1.0;

			g_assert_cmpfloat(samples[i], ==,
					  factor * sample_at(track, i));
		}
		track++;
	}
}

static GtkWindow *open_wave(void)
{
	GtkWindow *window;

	add_tracks();
	glame_wave_window_open(GTK_WIDGET(main_window),
			       (gpsm_item_t *)project);
	window = find_window(GLAME_TYPE_WAVE_WINDOW);
	ui_wait_until(is_mapped, window);

	return window;
}

static GlameWaveView *get_wave(gpointer window)
{
	return GLAME_WAVE_VIEW(gtk_scrolled_window_get_child(
		get_child(window, GLAME_TYPE_WAVE_WINDOW, "scrolled")));
}

static filter_t *get_swapfile_net(gpointer window)
{
	return glame_network_node_get_filter(GLAME_NETWORK_NODE(
		find_node(window, "right")))->net;
}

/* Puts a filter between the nodes of each track. */
static void complete_net(filter_t *net, long mode)
{
	static const char *const names[TRACKS] = { "left track", "right" };
	char *out;
	filter_t *effect;
	int track;

	for (track = 0; track < TRACKS; track++) {
		effect = add(net, "fake_effect", "effect", "220");
		set_mode(effect, mode);
		out = g_strdup_printf("%s-1", names[track]);
		connect_nodes(filter_get_node(net, names[track]), effect);
		connect_nodes(effect, filter_get_node(net, out));
		g_free(out);
	}
	settle();
}

static gboolean can_edit(gpointer window)
{
	return glame_wave_window_can_run(window);
}

static void test_custom(GtkWindow *window)
{
	GtkWindow *wave, *editor;
	filter_t *net;

	prepare(window);
	wave = open_wave();
	glame_wave_view_set_selection(get_wave(wave), START, LENGTH);
	activate(wave, "wave.apply-custom");
	editor = get_editor();
	net = get_swapfile_net(editor);
	g_assert_cmpint(filter_nrnodes(net), ==, 2 * TRACKS);
	complete_net(net, PASS);
	ui_save_png(editor, "network-custom.png");
	run(editor);
	ui_wait_until(has_stopped, editor);
	g_assert_null(get_dialog(editor));
	expect_tracks(START, LENGTH);
	ui_wait_until(can_edit, wave);
	activate(wave, "wave.undo");
	expect_tracks(0, 0);
	activate(wave, "wave.redo");
	expect_tracks(START, LENGTH);
	activate(wave, "wave.undo");
	g_assert_false(gpsm_op_can_undo((gpsm_item_t *)project));

	/* Nobody can edit the tracks while it runs. A run that changes nothing
	 * leaves no undo step. */
	set_mode(filter_get_node(net, "effect"), BLOCK);
	set_mode(filter_get_node(net, "effect-1"), BLOCK);
	run(editor);
	g_assert_false(can_edit(wave));
	discard(editor);
	ui_wait_until(can_edit, wave);

	/* The rest after the marker, without a selection. */
	add_tracks();
	gtk_window_destroy(wave);
	wave = open_wave();
	glame_wave_view_set_marker(get_wave(wave), START);
	activate(wave, "wave.apply-custom");
	editor = get_editor();
	complete_net(get_swapfile_net(editor), PASS);
	/* The network keeps the tracks. */
	gtk_window_destroy(wave);
	run(editor);
	ui_wait_until(has_stopped, editor);
	expect_tracks(START, FRAMES - START);
	g_assert_cmpint(gpsm_op_undo((gpsm_item_t *)project), ==, 0);
	expect_tracks(0, 0);
	discard(editor);

	/* Behind the end there is nothing to read. */
	wave = open_wave();
	glame_wave_view_set_marker(get_wave(wave), FRAMES);
	activate(wave, "wave.apply-custom");
	editor = get_editor();
	g_assert_cmpint(filter_nrnodes(get_swapfile_net(editor)), ==, TRACKS);
	close_window(editor);
	gtk_window_destroy(wave);
}

/* The run changes a wave that is in no project. */
static void test_custom_file(GtkWindow *window)
{
	GtkWindow *wave, *editor;
	GtkApplication *app = GTK_APPLICATION(g_application_get_default());

	prepare(window);
	wave = open_wave();
	gpsm_item_destroy((gpsm_item_t *)project);
	glame_wave_view_set_selection(get_wave(wave), START, LENGTH);
	activate(wave, "wave.apply-custom");
	editor = get_editor();
	complete_net(get_swapfile_net(editor), PASS);
	run(editor);
	ui_wait_until(has_stopped, editor);
	discard(editor);
	g_assert_false(glame_wave_window_close_all(app));
	answer(wave, "discard");
}

void add_tests(void)
{
	ui_add_test("/network-file/round-trip", test_round_trip);
	ui_add_test("/network-file/archive", test_archive);
	ui_add_test("/network-file/link", test_link);
	ui_add_test("/network-file/scheme-errors", test_scheme_errors);
	ui_add_test("/network-file/write-error", test_write_error);
	ui_add_test("/network-file/empty", test_empty);
	ui_add_test("/network-file/emptied", test_emptied);
	ui_add_test("/network-file/no-text", test_no_text);
	ui_add_test("/network-file/unsaved", test_unsaved);
	ui_add_test("/network-file/failing-node", test_failing_node);
	ui_add_test("/network-file/failing-inside", test_failing_inside);
	ui_add_test("/network-file/stop", test_stop);
	ui_add_test("/network-file/signal", test_signal);
	ui_add_test("/network-file/register", test_register);
	ui_add_test("/network-file/load-plugin", test_load_plugin);
	ui_add_test("/network-file/inner-network", test_inner_network);
	ui_add_test("/network-file/custom", test_custom);
	ui_add_test("/network-file/custom-file", test_custom_file);
}
