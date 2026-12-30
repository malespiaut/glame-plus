/* Keyboard shortcuts that run Scheme code. Those that play or record are in
 * play.c, which has a fake sound device. */

#include <glib/gstdio.h>
#include <libguile.h>
#include "clipboard.h"
#include "glame_accel.h"
#include "glame_accel_dialog.h"
#include "glame_console.h"
#include "glame_export.h"
#include "glame_network_node.h"
#include "glame_network_view.h"
#include "glame_network_window.h"
#include "glame_swapfile_page.h"
#include "glame_tree.h"
#include "glame_wave_window.h"
#include "glame_window.h"
#include "gpsm.h"
#include "swapfile.h"
#include "ui_test.h"

#define CONTROL GDK_CONTROL_MASK
#define SHIFT GDK_SHIFT_MASK
#define FRAMES 100000


/* Scheme.
 */

/* Returns what the code evaluates to, as text, or the key of its error. */
static char *evaluate(const char *code)
{
	char *caught = g_strdup_printf(
		"(catch #t (lambda () (object->string %s))"
		" (lambda (key . args) (symbol->string key)))", code);
	char *guile = scm_to_utf8_string(scm_c_eval_string(caught));
	char *result = g_strdup(guile);

	free(guile);
	g_free(caught);

	return result;
}

static void expect(const char *code, const char *expected)
{
	char *result = evaluate(code);

	if (g_strcmp0(result, expected) != 0) {
		g_error("%s: %s, expected %s", code, result, expected);
	}
	g_free(result);
}


/* The file of the user.
 */

static char *get_filename(void)
{
	return g_build_filename(g_get_home_dir(), ".glame-accels", NULL);
}

static void write_file(const char *text)
{
	char *filename = get_filename();

	g_assert_true(g_file_set_contents(filename, text, -1, NULL));
	g_free(filename);
}

static char *read_file(void)
{
	char *filename = get_filename();
	char *text;

	g_assert_true(g_file_get_contents(filename, &text, NULL, NULL));
	g_free(filename);

	return text;
}

static void remove_file(void)
{
	char *filename = get_filename();

	g_unlink(filename);
	g_free(filename);
	g_assert_null(glame_accel_load());
}

/* A copy of src/gui/default-accels at the tag "archive" */
static char *read_archive(void)
{
	char *filename = g_test_build_filename(G_TEST_DIST, "..", "data",
					       "archive-accels", NULL);
	char *text;

	g_assert_true(g_file_get_contents(filename, &text, NULL, NULL));
	g_free(filename);

	return text;
}

static guint count(glame_accel_scope_t scope)
{
	return g_list_model_get_n_items(glame_accel_get_list(scope));
}

/* Returns NULL if there is none. */
static const glame_accel_t *find(glame_accel_scope_t scope, guint key,
				 guint state)
{
	const glame_accel_t wanted = {
		.key = key, .state = state, .mask = GLAME_ACCEL_MASK
	};
	guint i;

	for (i = 0; i < count(scope); i++) {
		GtkShortcut *shortcut = g_list_model_get_item(
			glame_accel_get_list(scope), i);
		const glame_accel_t *accel = glame_accel_get(shortcut);

		g_object_unref(shortcut);
		if (glame_accel_overlap(accel, &wanted)) {
			return accel;
		}
	}

	return NULL;
}

static void expect_code(glame_accel_scope_t scope, guint key, guint state,
			const char *code)
{
	const glame_accel_t *accel = find(scope, key, state);

	g_assert_cmpstr(accel ? accel->code : NULL, ==, code);
}


/* The windows.
 */

static GtkWindow *main_window;

static gpointer get_child(gpointer widget, GType type, const char *name)
{
	return gtk_widget_get_template_child(widget, type, name);
}

static gboolean is_open(gpointer page)
{
	return glame_swapfile_page_state(page) == GLAME_SWAPFILE_OPEN;
}

static void settle(void)
{
	while (g_main_context_iteration(NULL, FALSE)) {
	}
}

static void add_track(gpsm_grp_t *group)
{
	gpsm_swfile_t *swfile = gpsm_newswfile_with("track", 44100, 0.0);
	swfd_t fd = sw_open(gpsm_swfile_filename(swfile), O_RDWR);

	g_assert_cmpint(sw_ftruncate(fd, FRAMES * SAMPLE_SIZE), ==, 0);
	sw_close(fd);
	gpsm_invalidate_swapfile(gpsm_swfile_filename(swfile));
	g_assert_cmpint(gpsm_grp_append(group, (gpsm_item_t *)swfile), ==, 0);
}

/* The project has a single track, which is selected. */
static void open_project(GtkWindow *window)
{
	gpointer page = get_child(window, GLAME_TYPE_WINDOW, "swapfile_page");
	GtkWidget *tree = get_child(window, GLAME_TYPE_WINDOW, "tree");
	GtkColumnView *view = get_child(tree, GLAME_TYPE_TREE, "view");
	GtkSelectionModel *rows;

	main_window = window;
	if (glame_swapfile_page_state(page) == GLAME_SWAPFILE_WELCOME) {
		/* Scheme code would disturb the thread. */
		g_assert_false(g_action_group_has_action(G_ACTION_GROUP(window),
							 "shortcuts"));
		gtk_widget_activate_action(page, "swapfile.create", NULL);
	}
	ui_wait_until(is_open, page);
	while (gpsm_grp_nritems(gpsm_root())) {
		gpsm_item_destroy(gpsm_grp_first(gpsm_root()));
	}
	add_track(gpsm_add_project("Song"));
	rows = gtk_column_view_get_model(view);
	gtk_tree_list_row_set_expanded(g_list_model_get_item(
		G_LIST_MODEL(rows), 0), TRUE);
	gtk_selection_model_select_item(rows, 1, TRUE);
	gtk_widget_grab_focus(GTK_WIDGET(view));
	settle();
}

static gboolean has_width(gpointer view)
{
	return gtk_widget_get_mapped(view) && gtk_widget_get_width(view) > 0
		&& gtk_adjustment_get_page_size(gtk_scrollable_get_hadjustment(
			GTK_SCROLLABLE(view))) > 0;
}

static GtkWindow *open_wave(void)
{
	GlameWaveWindow *window;

	expect("(waveedit-new (gpsm-item-parent (swapfilegui-active-item)))",
	       "#<unspecified>");
	window = glame_wave_window_get_active();
	ui_wait_until(has_width, glame_wave_window_get_view(window));
	settle();

	return GTK_WINDOW(window);
}

/* A network with two nodes, which are selected and connected. */
static GtkWindow *open_network(void)
{
	GlameNetworkWindow *window;
	GtkWidget *child;

	scm_c_eval_string(
		"(let* ((net (filter-new))"
		"       (add (lambda (plugin name x)"
		"              (let ((node (filter-add-node net (filter-new"
		"                            (plugin-get plugin)) name)))"
		"                (set-property! node \"canvas_x\" x)"
		"                (set-property! node \"canvas_y\" \"0\")"
		"                node))))"
		"  (filter-connect (add \"sine\" \"source\" \"0\") \"out\""
		"                  (add \"drop\" \"dest\" \"150\") \"in\")"
		"  (editfilter-new net))");
	window = glame_network_window_active();
	ui_wait_until(has_width, glame_network_window_get_view(window));
	settle();
	for (child = gtk_widget_get_first_child(GTK_WIDGET(
		     glame_network_window_get_view(window))); child;
	     child = gtk_widget_get_next_sibling(child)) {
		if (GLAME_IS_NETWORK_NODE(child)) {
			gtk_widget_grab_focus(child);
			ui_type_key(GTK_WINDOW(window), GDK_KEY_space, CONTROL);
		}
	}
	expect("(length (editfilter-get-selection))", "2");

	return GTK_WINDOW(window);
}

/* Without a question about changes */
static void discard(GtkWindow *window)
{
	gtk_window_destroy(window);
	settle();
}

static GtkWindow *open_window(glame_accel_scope_t scope)
{
	return scope == GLAME_ACCEL_PROJECT ? main_window
		: scope == GLAME_ACCEL_WAVE ? open_wave() : open_network();
}

static AdwDialog *get_dialog(GtkWindow *window)
{
	return adw_application_window_get_visible_dialog(
		ADW_APPLICATION_WINDOW(window));
}


/* The defaults.
 */

typedef struct {
	glame_accel_scope_t scope;
	guint key, state;
	const char *prepare;	/* or NULL */
	const char *check;	/* is false before the key and true after it */
} default_t;

#define PROJECT GLAME_ACCEL_PROJECT
#define WAVE GLAME_ACCEL_WAVE
#define NETWORK GLAME_ACCEL_NETWORK
#define POSITION "(gpsm-swfile-position (swapfilegui-active-item))"
#define SCROLL "(cadddr (waveedit-get-scroll))"
#define LENGTH "(gpsm-item-hsize (waveedit-gpsm-grp))"
#define SELECT "(waveedit-set-selection! '(1000 . 500))"
#define ZOOM_IN "(waveedit-set-zoom! 16)"
#define NODES "(length (filter-nodes (editfilter-network)))"

static const default_t defaults[] = {
	{ PROJECT, GDK_KEY_l, CONTROL, NULL,
	  "(< -1.6 " POSITION " -1.5)" },
	{ PROJECT, GDK_KEY_r, CONTROL, NULL,
	  "(< 1.5 " POSITION " 1.6)" },
	{ PROJECT, GDK_KEY_m, CONTROL,
	  "(gpsm-swfile-set-position! (swapfilegui-active-item) 1.57)",
	  "(= " POSITION " 0)" },
	{ PROJECT, GDK_KEY_w, 0, NULL,
	  "(gpsm-item? (waveedit-gpsm-grp))" },

	{ WAVE, GDK_KEY_Page_Up, 0, ZOOM_IN,
	  "(> (waveedit-get-zoom) 21)" },
	{ WAVE, GDK_KEY_Page_Down, 0, ZOOM_IN,
	  "(= (waveedit-get-zoom) 12)" },
	{ WAVE, GDK_KEY_Left, 0,
	  "(begin " ZOOM_IN " (waveedit-set-scroll-position! 16000))",
	  "(< 0 " SCROLL " 15999)" },
	{ WAVE, GDK_KEY_Right, 0,
	  "(begin " ZOOM_IN " (waveedit-set-scroll-position! 16000))",
	  "(> " SCROLL " 16001)" },
	{ WAVE, GDK_KEY_Home, 0,
	  "(begin " ZOOM_IN " (waveedit-set-scroll-position! 16000))",
	  "(= " SCROLL " 0)" },
	{ WAVE, GDK_KEY_End, 0, ZOOM_IN,
	  "(let ((pos (waveedit-get-scroll)))"
	  " (<= 99990 (+ (car pos) (cadddr pos)) 100010))" },
	{ WAVE, GDK_KEY_x, CONTROL, SELECT, "(= " LENGTH " 99500)" },
	{ WAVE, GDK_KEY_c, CONTROL,
	  "(begin (empty-clipboard) " SELECT ")", "(copied?)" },
	{ WAVE, GDK_KEY_v, CONTROL,
	  "(begin " SELECT " (waveedit-copy) (waveedit-set-selection!"
	  " '(0 . 0)))", "(= " LENGTH " 100500)" },
	{ WAVE, GDK_KEY_k, CONTROL, SELECT, "(= " LENGTH " 99500)" },
	{ WAVE, GDK_KEY_z, CONTROL, "(begin " SELECT " (waveedit-delete))",
	  "(= " LENGTH " 100000)" },
	{ WAVE, GDK_KEY_r, CONTROL,
	  "(begin " SELECT " (waveedit-delete) (waveedit-undo))",
	  "(= " LENGTH " 99500)" },
	{ WAVE, GDK_KEY_s, CONTROL, SELECT, "(exports?)" },
	{ WAVE, GDK_KEY_s, 0, "(glame-config-set! 'waveedit/scroll 1)",
	  "(= (glame-config-get 'waveedit/scroll) 0)" },

	{ NETWORK, GDK_KEY_v, 0, "(editfilter-zoom-in 2)",
	  "(< (zoomed) 1.1)" },
	{ NETWORK, GDK_KEY_e, 0, "(editfilter-collapse-selection)",
	  "(= " NODES " 2)" },
	{ NETWORK, GDK_KEY_c, 0, NULL, "(= " NODES " 1)" },
	{ NETWORK, GDK_KEY_plus, SHIFT, NULL, "(< 1.4 (zoomed) 1.6)" },
	{ NETWORK, GDK_KEY_bracketright, 0, NULL, "(< 3.9 (zoomed) 4.1)" },
	{ NETWORK, GDK_KEY_Page_Down, 0, NULL, "(< 1.4 (zoomed) 1.6)" },
	{ NETWORK, GDK_KEY_minus, 0, NULL, "(< 0.6 (zoomed) 0.7)" },
	{ NETWORK, GDK_KEY_bracketleft, 0, NULL, "(< 0.2 (zoomed) 0.3)" },
	{ NETWORK, GDK_KEY_Page_Up, 0, NULL, "(< 0.6 (zoomed) 0.7)" },
	{ NETWORK, GDK_KEY_Delete, 0, NULL, "(= " NODES " 0)" },
	{ NETWORK, GDK_KEY_d, 0, NULL, "(= " NODES " 0)" },
	{ NETWORK, GDK_KEY_g, 0, NULL, "(grouped?)" },
	{ NETWORK, GDK_KEY_u, 0, "(editfilter-group-selection)",
	  "(not (grouped?))" },
	{ NETWORK, GDK_KEY_y, 0,
	  "(editfilter-set-clipboard! (filter-new))",
	  "(= (length (filter-nodes (editfilter-clipboard))) 2)" },
	{ NETWORK, GDK_KEY_p, 0,
	  "(editfilter-set-clipboard! (editfilter-network))",
	  "(= " NODES " 4)" },
};

static double first_width;

static GtkWidget *get_node(void)
{
	GtkWidget *child = gtk_widget_get_first_child(GTK_WIDGET(
		glame_network_window_get_view(glame_network_window_active())));

	while (!GLAME_IS_NETWORK_NODE(child)) {
		child = gtk_widget_get_next_sibling(child);
	}

	return child;
}

static double get_width(void)
{
	GtkWidget *node = get_node();
	graphene_rect_t area;

	/* Lays it out again. */
	ui_save_png(GTK_WINDOW(gtk_widget_get_root(node)), "accel.png");
	g_assert_true(gtk_widget_compute_bounds(
			      node, gtk_widget_get_parent(node), &area));

	return area.size.width;
}

/* Returns how much larger the nodes are than at first. */
static SCM zoomed(void)
{
	return scm_from_double(get_width() / first_width);
}

static SCM empty_clipboard(void)
{
	clipboard_empty();

	return SCM_UNSPECIFIED;
}

static SCM copied(void)
{
	return scm_from_bool(!clipboard_is_empty());
}

static SCM exports(void)
{
	return scm_from_bool(GLAME_IS_EXPORT(
		adw_application_window_get_visible_dialog(
			ADW_APPLICATION_WINDOW(
				glame_wave_window_get_active()))));
}

/* Both nodes are selected. In a group, a click changes both. */
static SCM grouped(void)
{
	GtkWidget *node = get_node();
	SCM s_n;

	gtk_widget_grab_focus(node);
	ui_type_key(GTK_WINDOW(gtk_widget_get_root(node)), GDK_KEY_space,
		    CONTROL);
	s_n = scm_length(scm_c_eval_string("(editfilter-get-selection)"));
	ui_type_key(GTK_WINDOW(gtk_widget_get_root(node)), GDK_KEY_space,
		    CONTROL);

	return scm_from_bool(scm_to_int(s_n) != 1);
}

static void close_dialog(GtkWindow *window)
{
	g_assert_true(GLAME_IS_ACCEL_DIALOG(get_dialog(window)));
	adw_dialog_force_close(get_dialog(window));
	settle();
}

static void test_defaults(GtkWindow *window)
{
	/* The list of shortcuts, and in play.c the space bar with four
	 * combinations of modifiers, and "r" */
	guint n[] = { 1, 1 + 5, 1 };
	guint i;

	remove_file();
	scm_c_define_gsubr("zoomed", 0, 0, 0, zoomed);
	scm_c_define_gsubr("grouped?", 0, 0, 0, grouped);
	scm_c_define_gsubr("exports?", 0, 0, 0, exports);
	scm_c_define_gsubr("copied?", 0, 0, 0, copied);
	scm_c_define_gsubr("empty-clipboard", 0, 0, 0, empty_clipboard);
	for (i = 0; i < G_N_ELEMENTS(defaults); i++) {
		const default_t *test = &defaults[i];

		g_test_message("%s", find(test->scope, test->key,
					  test->state)->desc);
		open_project(window);
		window = open_window(test->scope);
		if (test->scope == NETWORK) {
			first_width = get_width();
		}
		if (test->prepare) {
			g_free(evaluate(test->prepare));
		}
		expect(test->check, "#f");
		ui_type_key(window, test->key, test->state);
		expect(test->check, "#t");
		settle();
		if (glame_wave_window_get_active()) {
			discard(GTK_WINDOW(glame_wave_window_get_active()));
		}
		if (glame_network_window_active()) {
			discard(GTK_WINDOW(glame_network_window_active()));
		}
		window = main_window;
		n[test->scope]++;
	}
	open_project(window);
	for (i = 0; i < GLAME_ACCEL_N_SCOPES; i++) {
		window = open_window(i);
		ui_type_key(window, GDK_KEY_question, CONTROL);
		close_dialog(window);
		if (i != PROJECT) {
			discard(window);
		}
		g_assert_cmpuint(count(i), ==, n[i]);
	}
}


/* The file.
 */

static void test_archive(GtkWindow *window)
{
	const glame_accel_t added = {
		.key = GDK_KEY_q, .mask = GLAME_ACCEL_MASK,
		.desc = "New & <old>", .code = "(if (< 1 2) \"&\")"
	};
	char *archive = read_archive();
	GtkWindow *network;
	char *text, *line;
	guint i;

	open_project(window);
	write_file(archive);
	g_assert_null(glame_accel_load());
	/* Besides those, the defaults have another key for the list. */
	expect_code(PROJECT, GDK_KEY_F1, 0,
		    "(glame-accel-edit-dialog \"swapfile\" #f)");
	expect_code(PROJECT, GDK_KEY_question, CONTROL,
		    "(glame-accel-edit-dialog \"\" #t)");
	expect_code(WAVE, GDK_KEY_Page_Down, 0,
		    "(waveedit-set-zoom! (* (waveedit-get-zoom) 1.33))");
	expect_code(NETWORK, GDK_KEY_d, 0, "(editfilter-delete-selection)");

	/* This code still works, but the defaults are better now. It replaces
	 * the node that has the focus, and the keys go on to work. */
	network = open_network();
	ui_type_key(network, GDK_KEY_y, 0);
	expect(NODES, "2");
	ui_type_key(network, GDK_KEY_p, 0);
	expect(NODES, "4");
	ui_type_key(network, GDK_KEY_F1, 0);
	close_dialog(network);
	discard(network);

	/* A change keeps each line, except the one with the encoding. */
	g_assert_true(glame_accel_change(PROJECT, NULL, &added, NULL));
	expect_code(PROJECT, GDK_KEY_q, 0, added.code);
	g_assert_cmpstr(find(PROJECT, GDK_KEY_q, 0)->desc, ==, added.desc);
	text = read_file();
	for (line = strtok(archive, "\n"); line; line = strtok(NULL, "\n")) {
		if (!g_str_has_prefix(line, "<?xml") && !strstr(text, line)) {
			g_error("Lost: %s", line);
		}
	}
	g_free(text);

	/* So does a reset with what GLAME does not know. */
	for (i = 0; i < GLAME_ACCEL_N_SCOPES; i++) {
		g_assert_true(glame_accel_reset(i, NULL));
	}
	g_assert_null(find(PROJECT, GDK_KEY_F1, 0));
	expect_code(NETWORK, GDK_KEY_d, 0, "(editfilter-delete-focused)");
	text = read_file();
	g_assert_nonnull(strstr(text, "\"list_keybindings_waveview\""));
	g_assert_nonnull(strstr(text, "(timeline-active-group)"));
	g_assert_null(strstr(text, "waveedit-"));
	g_free(text);
	g_free(archive);
	remove_file();
}

static void test_change(GtkWindow *window)
{
	const glame_accel_t moved = {
		.key = GDK_KEY_O, .state = SHIFT, .mask = GLAME_ACCEL_MASK,
		.desc = "Open", .code = "(waveedit-new (swapfilegui-active-item))"
	};
	glame_accel_t *old, *other;
	guint n;

	open_project(window);
	remove_file();
	n = count(PROJECT);
	old = glame_accel_copy(find(PROJECT, GDK_KEY_w, 0));
	g_assert_true(glame_accel_change(PROJECT, old, &moved, NULL));
	glame_accel_free(old);
	g_assert_cmpuint(count(PROJECT), ==, n);
	g_assert_null(find(PROJECT, GDK_KEY_w, 0));
	/* Also after the next start */
	g_assert_null(glame_accel_load());
	g_assert_null(find(PROJECT, GDK_KEY_w, 0));
	ui_type_key(window, GDK_KEY_o, SHIFT);
	g_assert_nonnull(glame_wave_window_get_active());
	discard(GTK_WINDOW(glame_wave_window_get_active()));

	/* The new one replaces another one with the same key. */
	old = glame_accel_copy(find(PROJECT, GDK_KEY_o, SHIFT));
	other = glame_accel_copy(old);
	other->key = GDK_KEY_l;
	other->state = CONTROL;
	g_assert_true(glame_accel_change(PROJECT, old, other, NULL));
	g_assert_cmpuint(count(PROJECT), ==, n - 1);
	expect_code(PROJECT, GDK_KEY_l, CONTROL, moved.code);
	g_assert_null(find(PROJECT, GDK_KEY_o, SHIFT));

	/* Without the user's own, the default one does not come back. */
	g_assert_true(glame_accel_change(PROJECT, other, NULL, NULL));
	g_assert_null(find(PROJECT, GDK_KEY_l, CONTROL));
	glame_accel_free(old);
	glame_accel_free(other);

	g_assert_true(glame_accel_reset(PROJECT, NULL));
	g_assert_cmpuint(count(PROJECT), ==, n);
	remove_file();
}

/* Here, only Control counts. */
static void test_mask(GtkWindow *window)
{
	open_project(window);
	write_file("<glame-accels><scope scope=\"swapfile\">"
		   "<accel state=\"0\" mask=\"4\" spec=\"w\">"
		   "(set! pressed #t)</accel>"
		   "</scope></glame-accels>");
	g_assert_null(glame_accel_load());
	scm_c_eval_string("(define pressed #f)");
	ui_type_key(window, GDK_KEY_w, SHIFT);
	expect("pressed", "#t");
	scm_c_eval_string("(define pressed #f)");
	ui_type_key(window, GDK_KEY_w, GDK_ALT_MASK | SHIFT);
	expect("pressed", "#t");
	g_assert_null(find(PROJECT, GDK_KEY_w, CONTROL));
	remove_file();
}

/* A file can have any encoding that libxml2 knows. */
static void test_encoding(GtkWindow *window)
{
	const glame_accel_t added = {
		.key = GDK_KEY_q, .mask = GLAME_ACCEL_MASK, .code = "1"
	};
	char *filename = get_filename();
	char *text;
	gsize size;

	open_project(window);
	text = g_convert("<?xml version=\"1.0\" encoding=\"UTF-16\"?>"
			 "<glame-accels><scope scope=\"swapfile\">"
			 "<accel spec=\"o\" desc=\"Größe\">2</accel>"
			 "</scope></glame-accels>", -1, "UTF-16", "UTF-8",
			 NULL, &size, NULL);
	g_assert_true(g_file_set_contents(filename, text, size, NULL));
	g_free(text);
	g_free(filename);
	g_assert_null(glame_accel_load());
	g_assert_true(glame_accel_change(PROJECT, NULL, &added, NULL));

	g_assert_null(glame_accel_load());
	expect_code(PROJECT, GDK_KEY_q, 0, "1");
	expect_code(PROJECT, GDK_KEY_o, 0, "2");
	g_assert_cmpstr(find(PROJECT, GDK_KEY_o, 0)->desc, ==, "Größe");
	remove_file();
}

/* A shortcut that is not valid does not affect the others. */
static void test_invalid(GtkWindow *window)
{
	char *problem, *text;

	open_project(window);
	write_file("<glame-accels>\n<scope scope=\"swapfile\">\n"
		   "<accel state=\"0\" spec=\"Pgup\">1</accel>\n"
		   "<accel state=\"x\" spec=\"q\">1</accel>\n"
		   "<!-- mine --><accel spec=\"o\">2</accel>\n"
		   "</scope>\n</glame-accels>\n");
	problem = glame_accel_load();
	g_assert_cmpstr(problem, ==,
			"Line 3: the shortcut “Pgup” is not valid.\n"
			"Line 4: the shortcut “q” is not valid.\n");
	g_free(problem);
	expect_code(PROJECT, GDK_KEY_o, 0, "2");
	g_assert_null(find(PROJECT, GDK_KEY_q, 0));
	g_assert_true(glame_accel_reset(PROJECT, NULL));
	text = read_file();
	g_assert_nonnull(strstr(text, "Pgup"));
	g_assert_nonnull(strstr(text, "mine"));
	g_assert_null(strstr(text, "\"o\""));
	g_free(text);
	remove_file();
}

/* Before the next test starts the application. */
static void write_broken_file(void)
{
	write_file("<glame-accels>\n<scope scope=\"swapfile\">\n");
}

static void test_broken_file(GtkWindow *window)
{
	const glame_accel_t added = {
		.key = GDK_KEY_q, .mask = GLAME_ACCEL_MASK, .code = "1"
	};
	char *filename = get_filename();
	char *backup = g_strconcat(filename, ".broken", NULL);
	AdwDialog *dialog;
	char *text;

	ui_wait_until(is_open, get_child(window, GLAME_TYPE_WINDOW,
					 "swapfile_page"));
	dialog = get_dialog(window);
	g_assert_true(ADW_IS_ALERT_DIALOG(dialog));
	g_assert_cmpstr(adw_alert_dialog_get_heading(ADW_ALERT_DIALOG(dialog)),
			==, "Cannot Read All of ~/.glame-accels");
	g_assert_true(g_str_has_prefix(
		adw_alert_dialog_get_body(ADW_ALERT_DIALOG(dialog)),
		"Line 3: "));
	ui_save_png(window, "accel-broken.png");
	adw_dialog_force_close(dialog);
	settle();
	open_project(window);
	ui_type_key(window, GDK_KEY_w, 0);
	g_assert_nonnull(glame_wave_window_get_active());
	discard(GTK_WINDOW(glame_wave_window_get_active()));

	/* Saving does not destroy it. */
	g_assert_true(glame_accel_change(PROJECT, NULL, &added, NULL));
	g_assert_true(g_file_get_contents(backup, &text, NULL, NULL));
	g_assert_cmpstr(text, ==, "<glame-accels>\n<scope scope=\"swapfile\">\n");
	g_unlink(backup);
	g_free(text);
	g_free(backup);
	g_free(filename);
	remove_file();
}


/* The windows.
 */

static gboolean try_shortcut(GtkWidget *widget, guint key)
{
	const glame_accel_t *accel = find(PROJECT, key, 0);
	guint i;

	for (i = 0; i < count(PROJECT); i++) {
		GtkShortcut *shortcut = g_list_model_get_item(
			glame_accel_get_list(PROJECT), i);

		g_object_unref(shortcut);
		if (glame_accel_get(shortcut) == accel) {
			return gtk_shortcut_action_activate(
				gtk_shortcut_get_action(shortcut), 0, widget,
				NULL);
		}
	}
	g_assert_not_reached();
}

/* While the user types a name */
static void test_text_field(GtkWindow *window)
{
	GtkWidget *tree = get_child(window, GLAME_TYPE_WINDOW, "tree");

	open_project(window);
	gtk_widget_activate_action(tree, "win.rename", NULL);
	g_assert_true(GTK_IS_TEXT(gtk_window_get_focus(window)));
	g_assert_false(try_shortcut(tree, GDK_KEY_w));
	g_assert_null(glame_wave_window_get_active());

	/* The same with a menu */
	gtk_widget_grab_focus(tree);
	gtk_menu_button_popup(get_child(window, GLAME_TYPE_WINDOW,
					"menu_button"));
	settle();
	g_assert_false(try_shortcut(tree, GDK_KEY_w));
	gtk_menu_button_popdown(get_child(window, GLAME_TYPE_WINDOW,
					  "menu_button"));
	settle();
	gtk_widget_grab_focus(tree);
	g_assert_true(try_shortcut(tree, GDK_KEY_w));
	discard(GTK_WINDOW(glame_wave_window_get_active()));
}

static void test_scheme_error(GtkWindow *window)
{
	const glame_accel_t broken = {
		.key = GDK_KEY_q, .mask = GLAME_ACCEL_MASK, .code = "(car 1"
	};

	open_project(window);
	g_assert_true(glame_accel_change(PROJECT, NULL, &broken, NULL));
	ui_type_key(window, GDK_KEY_q, 0);
	g_assert_false(glame_console_run("(car 1)"));
	g_assert_true(glame_console_run("(car '(1))"));
	remove_file();
}

/* Returns the key that a menu shows for an item. The type is private. */
static char *get_menu_key(GtkWidget *widget, const char *text)
{
	GtkWidget *child;
	char *label, *key = NULL;

	if (g_str_equal(G_OBJECT_TYPE_NAME(widget), "GtkModelButton")) {
		g_object_get(widget, "text", &label, "accel", &key, NULL);
		if (g_strcmp0(label, text) == 0) {
			g_free(label);
			return key ? key : g_strdup("none");
		}
		g_free(label);
		g_clear_pointer(&key, g_free);
	}
	for (child = gtk_widget_get_first_child(widget); child && !key;
	     child = gtk_widget_get_next_sibling(child)) {
		key = get_menu_key(child, text);
	}

	return key;
}

static void expect_menu_key(GtkWindow *window, const char *item,
			    const char *key)
{
	GtkWidget *popup;
	char *found;

	gtk_widget_activate_action(
		window == main_window
		? get_child(window, GLAME_TYPE_WINDOW, "tree")
		: GTK_WIDGET(window), "menu.popup", NULL);
	popup = GTK_WIDGET(window);
	settle();
	found = get_menu_key(popup, item);
	g_assert_cmpstr(found, ==, key);
	g_free(found);
}

static void test_menus(GtkWindow *window)
{
	const glame_accel_t help = {
		.key = GDK_KEY_F1, .mask = GLAME_ACCEL_MASK,
		.code = "(set! pressed 1)"
	};
	glame_accel_t *old, *new;

	open_project(window);
	remove_file();
	expect_menu_key(window, "Edit", "w");
	expect_menu_key(window, "Rename", "F2");
	window = open_wave();
	/* An old file can still have F1 for something else. */
	g_assert_true(glame_accel_change(WAVE, NULL, &help, NULL));
	scm_c_eval_string("(define pressed 0)");
	ui_type_key(window, GDK_KEY_F1, 0);
	expect("pressed", "1");
	expect_menu_key(window, "Help", "none");
	remove_file();
	expect_menu_key(window, "Help", "F1");

	expect_menu_key(window, "Cut", "<Control>x");
	expect_menu_key(window, "Redo", "<Control>r");
	expect_menu_key(window, "Export…", "<Control>e");
	expect_menu_key(window, "Select None", "<Shift><Control>a");
	expect_menu_key(window, "Crop to Selection", "none");
	expect_menu_key(window, "Keyboard Shortcuts", "<Control>question");

	/* The user moves Cut to a key that was something else. */
	old = glame_accel_copy(find(WAVE, GDK_KEY_x, CONTROL));
	new = glame_accel_copy(old);
	new->key = GDK_KEY_e;
	g_assert_true(glame_accel_change(WAVE, old, new, NULL));
	expect_menu_key(window, "Cut", "<Control>e");
	expect_menu_key(window, "Export…", "none");
	g_assert_true(glame_accel_change(WAVE, new, NULL, NULL));
	expect_menu_key(window, "Cut", "none");
	expect_menu_key(window, "Export…", "<Control>e");
	glame_accel_free(old);
	glame_accel_free(new);
	remove_file();
	expect_menu_key(window, "Cut", "<Control>x");
	discard(window);
}


/* The original GLAME numbers the modifiers as X11 does. There, Super is 64. */
static void test_super(GtkWindow *window)
{
	const glame_accel_t key = {
		.key = GDK_KEY_F1, .state = GDK_SUPER_MASK,
		.mask = GLAME_ACCEL_MASK | GDK_SUPER_MASK
	};
	glame_accel_t *old, *new;
	char *problem, *text;

	open_project(window);
	write_file("<glame-accels><scope scope=\"swapfile\">\n"
		   "<accel state=\"64\" mask=\"77\" spec=\"q\">"
		   "(set! pressed 1)</accel>\n"
		   "<accel state=\"0\" mask=\"77\" spec=\"q\">"
		   "(set! pressed 2)</accel>\n"
		   "<accel state=\"64\" mask=\"77\" spec=\"F1\">1</accel>\n"
		   "<accel state=\"0\" mask=\"29\" spec=\"o\">"
		   "(set! pressed 3)</accel>\n"
		   "<accel state=\"2\" mask=\"15\" spec=\"a\">1</accel>\n"
		   "<accel state=\"16\" mask=\"29\" spec=\"b\">1</accel>\n"
		   "<accel state=\"67108864\" mask=\"-1\" spec=\"c\">1</accel>\n"
		   "</scope></glame-accels>");
	problem = glame_accel_load();
	g_assert_cmpstr(problem, ==,
			"Line 6: the shortcut “a” is not valid.\n"
			"Line 7: the shortcut “b” is not valid.\n"
			"Line 8: the shortcut “c” is not valid.\n");
	g_free(problem);
	scm_c_eval_string("(define pressed 0)");
	ui_type_key(window, GDK_KEY_q, GDK_SUPER_MASK);
	expect("pressed", "1");
	ui_type_key(window, GDK_KEY_q, 0);
	expect("pressed", "2");
	/* Without a mask, or with one that lacks it, Super does not count. */
	ui_type_key(window, GDK_KEY_o, GDK_SUPER_MASK);
	expect("pressed", "3");
	ui_type_key(window, GDK_KEY_w, GDK_SUPER_MASK);
	discard(GTK_WINDOW(glame_wave_window_get_active()));
	/* The key for the help is another one. */
	g_assert_false(glame_accel_is_bound(PROJECT, &key));

	/* The file keeps these numbers. */
	old = glame_accel_copy(find(PROJECT, GDK_KEY_q, 0));
	new = glame_accel_copy(old);
	g_free(new->code);
	new->code = g_strdup("(set! pressed 4)");
	g_assert_cmpuint(old->state, ==, GDK_SUPER_MASK);
	g_assert_true(glame_accel_change(PROJECT, old, new, NULL));
	ui_type_key(window, GDK_KEY_q, GDK_SUPER_MASK);
	expect("pressed", "4");
	text = read_file();
	g_assert_nonnull(strstr(text, "<accel state=\"64\" mask=\"77\" "
				"spec=\"q\">(set! pressed 4)"));
	g_assert_nonnull(strstr(text, "pressed 2"));
	g_assert_nonnull(strstr(text, "<accel state=\"16\" mask=\"29\" "
				"spec=\"b\">"));
	g_free(text);
	glame_accel_free(old);
	glame_accel_free(new);
	expect_menu_key(window, "Help", "F1");
	remove_file();
}


/* The dialog.
 */

static gpointer child_of(GtkWindow *window, const char *name)
{
	return get_child(get_dialog(window), GLAME_TYPE_ACCEL_DIALOG, name);
}

static GtkWidget *find_row(GtkWidget *widget, const char *title)
{
	GtkWidget *child, *found = NULL;

	if (ADW_IS_ACTION_ROW(widget)
	    && g_str_equal(adw_preferences_row_get_title(
				   ADW_PREFERENCES_ROW(widget)), title)) {
		return widget;
	}
	for (child = gtk_widget_get_first_child(widget); child && !found;
	     child = gtk_widget_get_next_sibling(child)) {
		found = find_row(child, title);
	}

	return found;
}

static void open_row(GtkWindow *window, const char *title)
{
	GtkWidget *row = find_row(child_of(window, "page"), title);

	g_assert_nonnull(row);
	adw_action_row_activate(ADW_ACTION_ROW(row));
	settle();
}

static void click(GtkWindow *window, const char *name)
{
	GtkWidget *button = child_of(window, name);

	g_assert_true(gtk_widget_is_sensitive(button));
	g_signal_emit_by_name(button, "clicked");
	settle();
}

/* The dialog gets every key while the button is pressed. */
static gboolean press(GtkWindow *window, guint key, guint state)
{
	GListModel *controllers = gtk_widget_observe_controllers(
		GTK_WIDGET(get_dialog(window)));
	gboolean handled = FALSE;
	guint i;

	for (i = 0; i < g_list_model_get_n_items(controllers); i++) {
		GtkEventController *controller = g_list_model_get_item(
			controllers, i);

		if (GTK_IS_EVENT_CONTROLLER_KEY(controller)
		    && gtk_event_controller_get_propagation_phase(controller)
		    == GTK_PHASE_CAPTURE) {
			g_signal_emit_by_name(controller, "key-pressed", key,
					      0, state, &handled);
		}
		g_object_unref(controller);
	}
	g_object_unref(controllers);

	return handled;
}

static void choose_key(GtkWindow *window, guint key, guint state)
{
	g_assert_false(press(window, key, state));
	gtk_toggle_button_set_active(child_of(window, "key"), TRUE);
	g_assert_false(gtk_widget_get_sensitive(child_of(window, "save")));
	g_assert_true(press(window, key, state));
	g_assert_false(gtk_toggle_button_get_active(child_of(window, "key")));
}

static void expect_warning(GtkWindow *window, const char *start)
{
	GtkLabel *warning = child_of(window, "warning");

	g_assert_true(gtk_widget_get_visible(GTK_WIDGET(warning)));
	g_assert_true(g_str_has_prefix(gtk_label_get_text(warning), start));
}

static void expect_no_warning(GtkWindow *window)
{
	g_assert_false(gtk_widget_get_visible(child_of(window, "warning")));
}

static const char *get_key(GtkWindow *window)
{
	return gtk_button_get_label(child_of(window, "key"));
}

static void test_dialog(GtkWindow *window)
{
	open_project(window);
	remove_file();
	gtk_widget_activate_action(GTK_WIDGET(window), "win.shortcuts", NULL);
	settle();
	g_assert_nonnull(find_row(child_of(window, "page"), "Cut"));
	g_assert_nonnull(find_row(child_of(window, "page"), "View all"));
	ui_save_png(window, "accel-list.png");

	/* Change */
	open_row(window, "Open waveedit window");
	g_assert_cmpstr(get_key(window), ==, "W");
	expect_no_warning(window);
	choose_key(window, GDK_KEY_L, CONTROL);
	g_assert_cmpstr(get_key(window), ==, "Ctrl+L");
	expect_warning(window, "“Set left” has this key.");
	choose_key(window, GDK_KEY_e, CONTROL);
	expect_warning(window, "This window already does something else");
	ui_save_png(window, "accel-form.png");
	choose_key(window, GDK_KEY_Escape, 0);
	g_assert_cmpstr(get_key(window), ==, "Ctrl+E");
	choose_key(window, GDK_KEY_O, SHIFT);
	expect_no_warning(window);
	click(window, "save");
	g_assert_null(find(PROJECT, GDK_KEY_w, 0));
	expect_code(PROJECT, GDK_KEY_o, SHIFT,
		    "(waveedit-new (swapfilegui-active-item))");

	/* Remove */
	open_row(window, "Set right");
	click(window, "remove");
	g_assert_null(find_row(child_of(window, "page"), "Set right"));
	g_assert_null(find(PROJECT, GDK_KEY_r, CONTROL));

	/* Add */
	click(window, "add");
	g_assert_false(gtk_widget_get_sensitive(child_of(window, "save")));
	g_assert_false(gtk_widget_get_visible(child_of(window, "remove")));
	choose_key(window, GDK_KEY_x, CONTROL);
	g_assert_false(gtk_widget_get_sensitive(child_of(window, "save")));
	adw_combo_row_set_selected(child_of(window, "scope"), WAVE);
	expect_warning(window, "“Cut” has this key.");
	adw_combo_row_set_selected(child_of(window, "scope"), NETWORK);
	expect_no_warning(window);
	/* Not opened yet, but its keys are known. */
	choose_key(window, GDK_KEY_c, CONTROL);
	expect_warning(window, "This window already does something else");
	gtk_text_buffer_set_text(child_of(window, "code"), "\n(car '(1))\n",
				 -1);
	click(window, "save");
	expect_code(NETWORK, GDK_KEY_c, CONTROL, "(car '(1))");

	/* Reset */
	click(window, "reset");
	g_assert_true(ADW_IS_ALERT_DIALOG(get_dialog(window)));
	g_signal_emit_by_name(get_dialog(window), "response::reset", "reset");
	adw_dialog_force_close(get_dialog(window));
	settle();
	g_assert_null(find(NETWORK, GDK_KEY_c, CONTROL));
	g_assert_nonnull(find(PROJECT, GDK_KEY_w, 0));
	g_assert_nonnull(find_row(child_of(window, "page"), "Set right"));
	close_dialog(window);
	remove_file();
}

static gboolean overlap(guint key, guint state, guint other_key, guint other)
{
	const glame_accel_t a = {
		.key = key, .state = state, .mask = GLAME_ACCEL_MASK
	};
	const glame_accel_t b = {
		.key = other_key, .state = other, .mask = GLAME_ACCEL_MASK
	};

	return glame_accel_overlap(&a, &b);
}

/* On a US keyboard, "?" needs Shift. GTK runs shortcuts with and without it. */
static void test_symbols(GtkWindow *window)
{
	glame_accel_t added = {
		.key = GDK_KEY_question, .state = CONTROL,
		.mask = GLAME_ACCEL_MASK, .code = "(set! pressed 2)"
	};
	guint n;
	char *text;

	g_assert_true(overlap(GDK_KEY_dead_tilde, 0, GDK_KEY_dead_tilde,
			      SHIFT));
	g_assert_true(overlap(GDK_KEY_ISO_Left_Tab, SHIFT, GDK_KEY_Tab,
			      SHIFT));
	g_assert_false(overlap(GDK_KEY_question, 0, GDK_KEY_question, CONTROL));
	/* Here, Shift makes a difference. */
	g_assert_false(overlap(GDK_KEY_w, 0, GDK_KEY_w, SHIFT));
	g_assert_false(overlap(GDK_KEY_space, 0, GDK_KEY_space, SHIFT));
	g_assert_false(overlap(GDK_KEY_KP_Add, 0, GDK_KEY_KP_Add, SHIFT));
	g_assert_false(overlap(GDK_KEY_F5, 0, GDK_KEY_F5, SHIFT));

	/* The original GLAME needs this state. */
	open_project(window);
	n = count(PROJECT);
	write_file("<glame-accels><scope scope=\"swapfile\">"
		   "<accel state=\"5\" spec=\"question\">"
		   "(set! pressed 1)</accel>"
		   "</scope></glame-accels>");
	g_assert_null(glame_accel_load());
	g_assert_cmpuint(count(PROJECT), ==, n);
	scm_c_eval_string("(define pressed 0)");
	ui_type_key(window, GDK_KEY_question, CONTROL | SHIFT);
	expect("pressed", "1");
	scm_c_eval_string("(define pressed 0)");
	ui_type_key(window, GDK_KEY_question, CONTROL);
	expect("pressed", "1");

	/* A new one replaces it in the file. */
	g_assert_true(glame_accel_change(PROJECT, NULL, &added, NULL));
	text = read_file();
	g_assert_null(strstr(text, "pressed 1"));
	g_assert_nonnull(strstr(text, "pressed 2"));
	g_free(text);
	remove_file();

	gtk_widget_activate_action(GTK_WIDGET(window), "win.shortcuts", NULL);
	settle();
	click(window, "add");
	choose_key(window, GDK_KEY_question, CONTROL | SHIFT);
	expect_warning(window, "“List keybindings” has this key.");
	choose_key(window, GDK_KEY_comma, CONTROL | SHIFT);
	expect_warning(window, "This window already does something else");
	choose_key(window, GDK_KEY_F1, 0);
	expect_warning(window, "This window already does something else");
	adw_combo_row_set_selected(child_of(window, "scope"), WAVE);
	expect_warning(window, "This window already does something else");
	adw_combo_row_set_selected(child_of(window, "scope"), NETWORK);
	expect_warning(window, "This window already does something else");
	close_dialog(window);
}

/* Letters such as "ș" have a key, but GDK has no name for it. */
static void test_unnamed_keys(GtkWindow *window)
{
	static const guint keys[] = {
		0x1000219, GDK_KEY_Armenian_ayb, 0x1000905, 0x10081abc
	};
	glame_accel_t added = { .mask = GLAME_ACCEL_MASK, .code = "1" };
	char *problem;
	guint i, n;

	open_project(window);
	n = count(PROJECT);
	gtk_widget_activate_action(GTK_WIDGET(window), "win.shortcuts", NULL);
	settle();
	open_row(window, "Open waveedit window");
	choose_key(window, 0x1000219, 0);
	click(window, "save");
	g_assert_null(glame_accel_load());
	g_assert_cmpuint(count(PROJECT), ==, n);
	g_assert_null(find(PROJECT, GDK_KEY_w, 0));
	expect_code(PROJECT, 0x1000219, 0,
		    "(waveedit-new (swapfilegui-active-item))");
	g_assert_true(glame_accel_reset(PROJECT, NULL));
	g_assert_null(find(PROJECT, 0x1000219, 0));

	/* A disabled key cannot be a shortcut. */
	settle();
	click(window, "add");
	gtk_toggle_button_set_active(child_of(window, "key"), TRUE);
	g_assert_true(press(window, GDK_KEY_VoidSymbol, 0));
	g_assert_true(gtk_toggle_button_get_active(child_of(window, "key")));
	close_dialog(window);

	for (i = 0; i < G_N_ELEMENTS(keys); i++) {
		added.key = keys[i];
		g_assert_true(glame_accel_change(PROJECT, NULL, &added, NULL));
	}
	g_assert_null(glame_accel_load());
	for (i = 0; i < G_N_ELEMENTS(keys); i++) {
		expect_code(PROJECT, keys[i], 0, "1");
	}

	write_file("<glame-accels><scope scope=\"swapfile\">\n"
		   "<accel spec=\"U+\">1</accel>\n"
		   "<accel spec=\"U+110000\">1</accel>\n"
		   "<accel spec=\"0xffffff\">1</accel>\n"
		   "</scope></glame-accels>");
	problem = glame_accel_load();
	g_assert_cmpstr(problem, ==,
			"Line 2: the shortcut “U+” is not valid.\n"
			"Line 3: the shortcut “U+110000” is not valid.\n"
			"Line 4: the shortcut “0xffffff” is not valid.\n");
	g_free(problem);
	remove_file();
}

static void test_scheme_dialog(GtkWindow *window)
{
	open_project(window);
	expect("(glame-accel-edit-dialog 1 #f)", "wrong-type-arg");
	expect("(glame-accel-edit-dialog \"\" 1)", "wrong-type-arg");

	expect("(glame-accel-edit-dialog \"waveview\" #f)", "#<unspecified>");
	settle();
	g_assert_nonnull(find_row(child_of(window, "page"), "Cut"));
	g_assert_null(find_row(child_of(window, "page"), "View all"));
	g_assert_false(gtk_widget_get_visible(child_of(window, "add")));
	g_assert_false(gtk_widget_get_visible(child_of(window, "reset")));
	g_assert_false(gtk_list_box_row_get_activatable(GTK_LIST_BOX_ROW(
		find_row(child_of(window, "page"), "Cut"))));
	close_dialog(window);

	expect("(glame-accel-edit-dialog \"timeline\" #t)", "#<unspecified>");
	settle();
	g_assert_false(gtk_widget_get_visible(child_of(window, "add")));
	close_dialog(window);

	gpsm_item_destroy(gpsm_grp_first(gpsm_root()));
	settle();
	expect("(swapfilegui-active-item)", "#f");
}

static void test_save_error(GtkWindow *window)
{
	const char *home = g_get_home_dir();
	const guint n = count(PROJECT);

	open_project(window);
	gtk_widget_activate_action(GTK_WIDGET(window), "win.shortcuts", NULL);
	open_row(window, "Set right");
	g_assert_cmpint(g_chmod(home, 0500), ==, 0);
	click(window, "remove");
	g_assert_cmpint(g_chmod(home, 0700), ==, 0);
	g_assert_cmpuint(count(PROJECT), ==, n);
	g_assert_true(ADW_IS_ALERT_DIALOG(get_dialog(window)));
	adw_dialog_force_close(get_dialog(window));
	close_dialog(window);
}

void add_tests(void)
{
	ui_add_test("/accel/defaults", test_defaults);
	ui_add_test("/accel/archive", test_archive);
	ui_add_test("/accel/change", test_change);
	ui_add_test("/accel/mask", test_mask);
	ui_add_test("/accel/encoding", test_encoding);
	ui_add_test("/accel/invalid", test_invalid);
	g_test_add_func("/accel/write-broken-file", write_broken_file);
	ui_add_test("/accel/broken-file", test_broken_file);
	ui_add_test("/accel/text-field", test_text_field);
	ui_add_test("/accel/scheme-error", test_scheme_error);
	ui_add_test("/accel/menus", test_menus);
	ui_add_test("/accel/super", test_super);
	ui_add_test("/accel/dialog", test_dialog);
	ui_add_test("/accel/symbols", test_symbols);
	ui_add_test("/accel/unnamed-keys", test_unnamed_keys);
	ui_add_test("/accel/scheme-dialog", test_scheme_dialog);
	ui_add_test("/accel/save-error", test_save_error);
}
