/* Scheme code controls the network editor. */

#include <libguile.h>
#include "glame_network_node.h"
#include "glame_network_pipe.h"
#include "glame_network_view.h"
#include "glame_network_window.h"
#include "glscript.h"
#include "ui_test.h"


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
	/* Fail now, not at random, if nothing protects a network. */
	scm_gc();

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

static void run(const char *code)
{
	expect(code, "#<unspecified>");
}

/* Defines:
 * - net: a network with four nodes and two pipes
 * - names: evaluates to the sorted names of filters
 * - node: finds a node of the editor */
static void define_net(void)
{
	scm_c_eval_string(
		"(begin"
		" (define (names filters)"
		"   (sort (map filter-name filters) string<?))"
		" (define (node name)"
		"   (or-map (lambda (node)"
		"             (and (string=? (filter-name node) name) node))"
		"           (filter-nodes (editfilter-network))))"
		" (define net (filter-new))"
		" (define (add plugin name x y)"
		"   (let ((node (filter-add-node net"
		"                 (filter-new (plugin-get plugin)) name)))"
		"     (set-property! node \"canvas_x\" x)"
		"     (set-property! node \"canvas_y\" y)"
		"     node))"
		" (define source (add \"sine\" \"source\" \"0\" \"0\"))"
		" (define middle (add \"mix\" \"middle\" \"150\" \"0\"))"
		" (define dest (add \"drop\" \"dest\" \"300\" \"0\"))"
		" (add \"sine\" \"other\" \"0\" \"150\")"
		" (filter-connect source \"out\" middle \"in\")"
		" (filter-connect middle \"out\" dest \"in\"))");
}


/* The windows.
 */

static void settle(void)
{
	while (g_main_context_iteration(NULL, FALSE)) {
	}
}

static GlameNetworkView *get_view(void)
{
	return glame_network_window_get_view(
		glame_network_window_active());
}

static gboolean has_width(gpointer window)
{
	return gtk_widget_get_mapped(window) && gtk_widget_get_width(
		GTK_WIDGET(glame_network_window_get_view(window))) > 0;
}

/* Opens a copy of the network that the code evaluates to. */
static GlameNetworkWindow *open_window(const char *net)
{
	GlameNetworkWindow *old = glame_network_window_active();
	GlameNetworkWindow *window;
	char *code = g_strdup_printf("(editfilter-new %s)", net);

	run(code);
	g_free(code);
	window = glame_network_window_active();
	g_assert_nonnull(window);
	g_assert_true(window != old);
	ui_wait_until(has_width, window);
	settle();

	return window;
}

/* Without the question about changes. */
static void discard(GlameNetworkWindow *window)
{
	gtk_window_destroy(GTK_WINDOW(window));
	settle();
}

/* Otherwise, the main window would ask. */
static void discard_all(void)
{
	while (glame_network_window_active()) {
		discard(glame_network_window_active());
	}
}

static GtkWidget *find_node(const char *name)
{
	GtkWidget *node = gtk_widget_get_first_child(GTK_WIDGET(get_view()));

	while (node && (!GLAME_IS_NETWORK_NODE(node)
			|| g_strcmp0(filter_name(glame_network_node_get_filter(
				GLAME_NETWORK_NODE(node))), name) != 0)) {
		node = gtk_widget_get_next_sibling(node);
	}

	return node;
}

/* As the user does it with the keyboard. */
static void toggle(const char *name)
{
	GtkWidget *node = find_node(name);

	g_assert_nonnull(node);
	gtk_widget_grab_focus(node);
	ui_type_key(GTK_WINDOW(glame_network_window_active()),
		    GDK_KEY_space, GDK_CONTROL_MASK);
}

static void expect_selection(const char *names)
{
	expect("(names (editfilter-get-selection))", names);
}

static void expect_nodes(const char *names)
{
	expect("(names (filter-nodes (editfilter-network)))", names);
}


/* No window, and wrong arguments.
 */

/* With valid arguments, except for editfilter-new. */
static const char *const calls[] = {
	"(editfilter-network)",
	"(editfilter-redraw)",
	"(editfilter-view-all)",
	"(editfilter-zoom-in)",
	"(editfilter-zoom-in 2)",
	"(editfilter-zoom-out)",
	"(editfilter-zoom-out 2)",
	"(editfilter-get-selection)",
	"(editfilter-delete-selection)",
	"(editfilter-delete-focused)",
	"(editfilter-copy-selection)",
	"(editfilter-paste)",
	"(editfilter-group-selection)",
	"(editfilter-ungroup-selection)",
	"(editfilter-collapse-selection)",
	"(editfilter-expand-selected)",
	"(editfilter-clipboard)",
	"(editfilter-set-clipboard! net)",
};

static const struct {
	const char *code, *error;
} mistakes[] = {
	{ "(editfilter-new #f)", "wrong-type-arg" },
	{ "(editfilter-new 5)", "wrong-type-arg" },
	{ "(editfilter-new (plugin-get \"mix\"))", "wrong-type-arg" },
	{ "(editfilter-new (filter-new (plugin-get \"mix\")))",
	  "wrong-type-arg" },
	{ "(editfilter-new deleted)", "glame-error" },
	{ "(editfilter-zoom-in 'x)", "wrong-type-arg" },
	{ "(editfilter-zoom-in #f)", "wrong-type-arg" },
	{ "(editfilter-zoom-in 1+2i)", "wrong-type-arg" },
	{ "(editfilter-zoom-in 0)", "out-of-range" },
	{ "(editfilter-zoom-in +nan.0)", "out-of-range" },
	{ "(editfilter-zoom-out \"2\")", "wrong-type-arg" },
	{ "(editfilter-zoom-out 0)", "out-of-range" },
	{ "(editfilter-zoom-out -1.5)", "out-of-range" },
	{ "(editfilter-set-clipboard! #f)", "wrong-type-arg" },
	{ "(editfilter-set-clipboard! '())", "wrong-type-arg" },
	{ "(editfilter-set-clipboard! (filter-new (plugin-get \"mix\")))",
	  "wrong-type-arg" },
	{ "(editfilter-set-clipboard! deleted)", "glame-error" },
	/* Too few or too many */
	{ "(editfilter-new)", "wrong-number-of-args" },
	{ "(editfilter-new net 1)", "wrong-number-of-args" },
	{ "(editfilter-network 1)", "wrong-number-of-args" },
	{ "(editfilter-redraw 1)", "wrong-number-of-args" },
	{ "(editfilter-view-all 1)", "wrong-number-of-args" },
	{ "(editfilter-zoom-in 1 2)", "wrong-number-of-args" },
	{ "(editfilter-zoom-out 1 2)", "wrong-number-of-args" },
	{ "(editfilter-get-selection 1)", "wrong-number-of-args" },
	{ "(editfilter-delete-selection 1)", "wrong-number-of-args" },
	{ "(editfilter-delete-focused 1)", "wrong-number-of-args" },
	{ "(editfilter-copy-selection 1)", "wrong-number-of-args" },
	{ "(editfilter-paste 1)", "wrong-number-of-args" },
	{ "(editfilter-group-selection 1)", "wrong-number-of-args" },
	{ "(editfilter-ungroup-selection 1)", "wrong-number-of-args" },
	{ "(editfilter-collapse-selection 1)", "wrong-number-of-args" },
	{ "(editfilter-expand-selected 1)", "wrong-number-of-args" },
	{ "(editfilter-clipboard 1)", "wrong-number-of-args" },
	{ "(editfilter-set-clipboard!)", "wrong-number-of-args" },
	{ "(editfilter-set-clipboard! net 1)", "wrong-number-of-args" },
};

static void expect_mistakes(void)
{
	guint i;

	scm_c_eval_string("(begin (define deleted (filter-new))"
			  " (filter-delete deleted))");
	for (i = 0; i < G_N_ELEMENTS(mistakes); i++) {
		expect(mistakes[i].code, mistakes[i].error);
	}
}

static void expect_no_window(void)
{
	guint i;

	g_assert_null(glame_network_window_active());
	for (i = 0; i < G_N_ELEMENTS(calls); i++) {
		expect(calls[i], "#f");
	}
	g_assert_null(glame_network_get_clipboard());
	expect_mistakes();
	g_assert_null(glame_network_window_active());
}

static void test_no_window(GtkWindow *window)
{
	/* ~/.glame.scm and the console use this module. */
	expect("(defined? 'editfilter-new (resolve-module '(guile-user)))",
	       "#t");
	define_net();
	expect_no_window();

	/* The closed one does not count. */
	gtk_window_close(GTK_WINDOW(open_window("net")));
	expect_no_window();
}

static void test_wrong_arguments(GtkWindow *window)
{
	define_net();
	open_window("net");
	/* Nothing was copied yet. */
	expect("(editfilter-clipboard)", "glame-error");
	toggle("middle");
	expect_mistakes();
	expect_selection("(\"middle\")");
	expect_nodes("(\"dest\" \"middle\" \"other\" \"source\")");
	expect("(editfilter-clipboard)", "glame-error");
	discard_all();
}


/* Windows.
 */

static gboolean is_active(gpointer window)
{
	return (gpointer)glame_network_window_active() == window;
}

static void test_new(GtkWindow *window)
{
	GlameNetworkWindow *first, *second;

	define_net();
	first = open_window("net");
	expect("(equal? net (editfilter-network))", "#f");
	expect_nodes("(\"dest\" \"middle\" \"other\" \"source\")");
	run("(filter-delete (node \"source\"))");
	expect_nodes("(\"dest\" \"middle\" \"other\")");
	expect("(length (filter-nodes net))", "4");

	/* An empty one, with the network of a plugin next to it */
	second = open_window("(filter-new)");
	expect_nodes("()");
	run("(begin (filter-add-node (editfilter-network)"
	    " (filter-new (plugin-get \"echo2\")) \"echo\") (if #f #f))");
	expect_nodes("(\"echo\")");
	discard(open_window("(filter-new (plugin-get \"echo2\"))"));

	/* The one that the user used last, also while another window has the
	 * focus, for example the console. */
	g_assert_true(is_active(second));
	gtk_window_present(GTK_WINDOW(first));
	ui_wait_until(is_active, first);
	gtk_window_present(window);
	settle();
	expect_nodes("(\"dest\" \"middle\" \"other\")");
	discard(first);
	expect_nodes("(\"echo\")");
	discard_all();
}

/* The network belongs to the window, whatever happens to its handles. */
static void test_network(GtkWindow *window)
{
	GlameNetworkWindow *network;

	/* Also one that no Scheme code has opened */
	define_net();
	glame_network_window_edit(GTK_WIDGET(window), filter_creat(NULL),
				  NULL, NULL);
	network = glame_network_window_active();
	expect("(begin (do ((i 0 (+ i 1))) ((= i 1000)) (editfilter-network))"
	       " (gc) (filter-nodes (editfilter-network)))", "()");
	settle();
	g_assert_true(is_active(network));
	expect("(filter-delete (editfilter-network))", "glame-error");
	expect("(filter-add-node net (editfilter-network) \"x\")",
	       "glame-error");
	g_assert_true(is_active(network));

	scm_c_eval_string("(define shown (editfilter-network))");
	expect("(equal? shown (editfilter-network))", "#t");
	discard(network);
	expect("(object->string shown)", "\"#<deleted filter>\"");
}


static gboolean is_deleted(gpointer net)
{
	return *(filter_t **)net == NULL;
}

static void forget_deleted(glsig_handler_t *handler, long sig, va_list va)
{
	*(filter_t **)glsig_handler_private(handler) = NULL;
}

/* Closes the window while the network runs for ten hours. The action, or NULL,
 * comes right before that, and the code right after. */
static void close_running(const char *launch, const char *action,
			  const char *code)
{
	GlameNetworkWindow *network = open_window("endless");
	filter_t *net = glame_network_window_get_net(network);

	glsig_add_handler(filter_emitter(net), GLSIG_FILTER_DELETED,
			  forget_deleted, &net);
	scm_c_eval_string("(define shown (editfilter-network))");
	run(launch);
	g_assert_true(FILTER_IS_LAUNCHED(net));
	if (action) {
		gtk_widget_activate_action(GTK_WIDGET(network), action, NULL);
	}
	gtk_window_destroy(GTK_WINDOW(network));
	/* Nobody waited for it. */
	g_assert_nonnull(net);
	run(code);
	ui_wait_until(is_deleted, &net);
	expect("(object->string shown)", "\"#<deleted filter>\"");
	expect("(filter-start context)", "glame-error");
	run("(filter-terminate context)");
}

/* Closing the window stops a network that a script has started. */
static void test_close_running(GtkWindow *window)
{
	scm_c_eval_string(
		"(begin"
		" (define endless (filter-new))"
		" (define (add plugin)"
		"   (filter-add-node endless (filter-new (plugin-get plugin))"
		"                    plugin))"
		" (define source (add \"sine\"))"
		" (define repeat (add \"repeat\"))"
		" (define dest (add \"drop\"))"
		" (for-each (lambda (param)"
		"             (if (string=? (param-label param) \"duration\")"
		"                 (param-set! param 36000)))"
		"           (filter-params repeat))"
		" (filter-connect source \"out\" repeat \"in\")"
		" (filter-connect repeat \"out\" dest \"in\")"
		" (define context #f)"
		" (define (launch)"
		"   (set! context (filter-launch (editfilter-network)))))");
	close_running("(begin (launch) (filter-start context))", NULL,
		      "(if #f #f)");
	/* Launched, but not started */
	close_running("(launch)", NULL, "(if #f #f)");
	/* The script stops it, too. */
	close_running("(begin (launch) (filter-start context))", NULL,
		      "(filter-terminate context)");
	/* The user tries to run it, too, which fails. */
	close_running("(begin (launch) (filter-start context))", "editor.run",
		      "(if #f #f)");
}


/* That of a node belongs to the network around it. */
static void test_inner_network(GtkWindow *window)
{
	GlameNetworkWindow *outer;

	define_net();
	outer = open_window("net");
	toggle("source");
	toggle("middle");
	run("(editfilter-collapse-selection)");
	gtk_widget_grab_focus(find_node("Collapsed"));
	gtk_widget_activate_action(GTK_WIDGET(get_view()), "network.open",
				   NULL);
	g_assert_false(is_active(outer));
	expect_nodes("(\"middle\" \"source\")");
	run("(filter-delete (editfilter-network))");
	settle();
	g_assert_true(is_active(outer));
	expect_nodes("(\"dest\" \"other\")");
	discard_all();
}


/* The view.
 */

static double get_width(const char *name)
{
	graphene_rect_t area;

	/* Lays it out again. */
	ui_save_png(GTK_WINDOW(glame_network_window_active()),
		    "network-script.png");
	g_assert_true(gtk_widget_compute_bounds(
			      find_node(name), GTK_WIDGET(get_view()), &area));

	return area.size.width;
}

static void test_zoom(GtkWindow *window)
{
	double width;

	define_net();
	discard(open_window("net"));
	open_window("net");
	width = get_width("source");
	run("(editfilter-zoom-in)");
	g_assert_cmpfloat_with_epsilon(get_width("source"), width * 1.5, 1);
	run("(editfilter-zoom-out)");
	g_assert_cmpfloat_with_epsilon(get_width("source"), width, 1);
	/* From default-accels */
	run("(editfilter-zoom-in 4.0)");
	g_assert_cmpfloat_with_epsilon(get_width("source"), width * 4, 1);
	run("(editfilter-zoom-out 4.0)");
	g_assert_cmpfloat_with_epsilon(get_width("source"), width, 1);
	run("(editfilter-zoom-out 3/2)");
	g_assert_cmpfloat_with_epsilon(get_width("source"), width / 1.5, 1);

	/* The limits */
	run("(editfilter-zoom-in +inf.0)");
	g_assert_cmpfloat_with_epsilon(get_width("source"), width * 5, 1);
	run("(editfilter-zoom-out +inf.0)");
	g_assert_cmpfloat_with_epsilon(get_width("source"), width * 0.1, 1);

	run("(editfilter-view-all)");
	g_assert_cmpfloat_with_epsilon(get_width("source"), width, 1);
	discard_all();
}

/* An error sends no signal. */
static void test_redraw(GtkWindow *window)
{
	filter_t *net;

	define_net();
	net = glame_network_window_get_net(open_window("net"));
	filter_set_error(filter_get_node(net, "source"), "broken");
	g_assert_false(gtk_widget_has_css_class(find_node("source"), "error"));
	run("(editfilter-redraw)");
	g_assert_true(gtk_widget_has_css_class(find_node("source"), "error"));
	discard_all();
}


/* The selection.
 */

static void test_selection(GtkWindow *window)
{
	define_net();
	open_window("net");
	expect_selection("()");

	/* Nothing to do: the user would only hear the bell. */
	run("(editfilter-delete-selection)");
	run("(editfilter-group-selection)");
	run("(editfilter-ungroup-selection)");
	run("(editfilter-collapse-selection)");
	run("(editfilter-expand-selected)");
	expect_nodes("(\"dest\" \"middle\" \"other\" \"source\")");

	/* In the order of filter-nodes, not of the clicks */
	toggle("dest");
	toggle("source");
	expect_selection("(\"dest\" \"source\")");
	expect("(equal? (editfilter-get-selection) (filter (lambda (node)"
	       " (member (filter-name node) '(\"source\" \"dest\")))"
	       " (filter-nodes (editfilter-network))))", "#t");

	/* A group is selected as a whole, until it is dissolved. */
	run("(editfilter-group-selection)");
	toggle("dest");
	expect_selection("()");
	toggle("dest");
	expect_selection("(\"dest\" \"source\")");
	run("(editfilter-ungroup-selection)");
	toggle("dest");
	expect_selection("(\"source\")");

	run("(editfilter-delete-selection)");
	expect_selection("()");
	expect_nodes("(\"dest\" \"middle\" \"other\")");
	discard_all();
}

/* The pipe with the focus is not in the selection. */
static void test_delete_keeps_pipe(GtkWindow *window)
{
	GtkWidget *pipe;

	define_net();
	open_window("net");
	toggle("other");
	pipe = gtk_widget_get_first_child(GTK_WIDGET(get_view()));
	g_assert_false(GLAME_IS_NETWORK_NODE(pipe));
	gtk_widget_grab_focus(pipe);
	run("(editfilter-delete-selection)");
	expect_nodes("(\"dest\" \"middle\" \"source\")");
	expect("(map (lambda (name) (apply + (map (lambda (port)"
	       " (length (port-pipes port))) (filter-ports (node name)))))"
	       " '(\"source\" \"middle\" \"dest\"))", "(1 2 1)");
	discard_all();
}

static void test_collapse(GtkWindow *window)
{
	define_net();
	open_window("net");
	toggle("source");
	run("(editfilter-collapse-selection)");
	/* Only a single network can be expanded. */
	run("(editfilter-expand-selected)");
	expect_nodes("(\"dest\" \"middle\" \"other\" \"source\")");
	toggle("middle");
	run("(editfilter-collapse-selection)");
	expect_nodes("(\"Collapsed\" \"dest\" \"other\")");
	expect_selection("(\"Collapsed\")");
	expect("(names (filter-nodes (car (editfilter-get-selection))))",
	       "(\"middle\" \"source\")");
	run("(editfilter-expand-selected)");
	expect_nodes("(\"dest\" \"middle\" \"other\" \"source\")");
	expect_selection("(\"middle\" \"source\")");
	discard_all();
}

/* As for the user, nothing happens meanwhile. */
static void test_dialog(GtkWindow *window)
{
	GlameNetworkWindow *network;

	define_net();
	network = open_window("net");
	toggle("source");
	toggle("middle");
	gtk_widget_activate_action(GTK_WIDGET(get_view()), "network.add", NULL);
	g_assert_nonnull(adw_application_window_get_visible_dialog(
				 ADW_APPLICATION_WINDOW(network)));
	run("(editfilter-delete-selection)");
	run("(editfilter-collapse-selection)");
	expect_nodes("(\"dest\" \"middle\" \"other\" \"source\")");
	expect_selection("(\"middle\" \"source\")");
	discard_all();
}

/* As if the network was running */
static void test_running(GtkWindow *window)
{
	filter_t *net, *node;

	define_net();
	net = glame_network_window_get_net(open_window("net"));
	run("(filter-delete (node \"other\"))");
	toggle("source");
	toggle("middle");
	filter_foreach_node(net, node) {
		node->state = STATE_LAUNCHED;
	}
	run("(editfilter-delete-selection)");
	run("(editfilter-collapse-selection)");
	expect_nodes("(\"dest\" \"middle\" \"source\")");
	filter_foreach_node(net, node) {
		node->state = STATE_UNDEFINED;
	}
	run("(editfilter-delete-selection)");
	expect_nodes("(\"dest\")");
	discard_all();
}


/* The clipboard.
 */

/* From default-accels */
#define COPY \
	"(let* ((selection (editfilter-get-selection))" \
	"       (subnet (filter-collapse \"Clipboard\" selection)))" \
	"  (editfilter-set-clipboard! (filter-new subnet))" \
	"  (filter-expand subnet)" \
	"  (filter-delete subnet))"
#define PASTE \
	"(let ((copy (filter-new (editfilter-clipboard))))" \
	"  (filter-add-node (editfilter-network) copy \"foo\")" \
	"  (filter-expand copy)" \
	"  (filter-delete copy)" \
	"  (editfilter-redraw))"

static void test_clipboard(GtkWindow *window)
{
	define_net();
	open_window("net");
	toggle("source");
	toggle("middle");
	run(COPY);
	expect_nodes("(\"dest\" \"middle\" \"other\" \"source\")");
	expect("(names (filter-nodes (editfilter-clipboard)))",
	       "(\"middle\" \"source\")");

	/* All windows share it, with the menus. */
	open_window("(filter-new)");
	run(PASTE);
	expect_nodes("(\"middle\" \"source\")");
	g_assert_nonnull(find_node("middle"));
	run(PASTE);
	expect("(length (filter-nodes (editfilter-network)))", "4");
	gtk_widget_activate_action(GTK_WIDGET(get_view()), "network.paste",
				   NULL);
	expect("(length (filter-nodes (editfilter-network)))", "6");

	/* Neither the argument nor the result is the clipboard itself. */
	run("(editfilter-set-clipboard! net)");
	run("(filter-delete (editfilter-clipboard))");
	run("(filter-delete net)");
	expect("(names (filter-nodes (editfilter-clipboard)))",
	       "(\"dest\" \"middle\" \"other\" \"source\")");

	/* The nodes that were pasted last are selected. */
	gtk_widget_activate_action(GTK_WIDGET(get_view()), "network.copy",
				   NULL);
	expect("(names (filter-nodes (editfilter-clipboard)))",
	       "(\"middle-2\" \"source-2\")");
	discard_all();
}

static GtkWidget *find_pipe(void)
{
	GtkWidget *pipe = gtk_widget_get_first_child(GTK_WIDGET(get_view()));

	while (pipe && !GLAME_IS_NETWORK_PIPE(pipe)) {
		pipe = gtk_widget_get_next_sibling(pipe);
	}

	return pipe;
}

/* Those of the default shortcuts. */
static void test_shortcuts(GtkWindow *window)
{
	GtkWidget *pipe;

	define_net();
	open_window("net");
	toggle("middle");
	run("(editfilter-copy-selection)");
	expect_selection("(\"middle\")");
	expect_nodes("(\"dest\" \"middle\" \"other\" \"source\")");
	run("(editfilter-paste)");
	expect("(length (filter-nodes (editfilter-network)))", "5");
	/* The new one is selected, and not on top of the other one. */
	expect("(length (editfilter-get-selection))", "1");
	expect("(equal? (get-property (car (editfilter-get-selection))"
	       " \"canvas_x\") \"150\")", "#f");
	run("(editfilter-delete-focused)");
	expect_nodes("(\"dest\" \"middle\" \"other\" \"source\")");

	/* A pipe with the focus, and not the selection */
	toggle("middle");
	pipe = find_pipe();
	g_assert_true(gtk_widget_grab_focus(pipe));
	g_object_add_weak_pointer(G_OBJECT(pipe), (gpointer *)&pipe);
	run("(editfilter-delete-focused)");
	expect_nodes("(\"dest\" \"middle\" \"other\" \"source\")");
	expect_selection("(\"middle\")");
	settle();
	g_assert_null(pipe);
	g_assert_nonnull(find_pipe());
	discard_all();
}

void add_tests(void)
{
	ui_add_test("/network-script/no-window", test_no_window);
	ui_add_test("/network-script/wrong-arguments", test_wrong_arguments);
	ui_add_test("/network-script/new", test_new);
	ui_add_test("/network-script/network", test_network);
	ui_add_test("/network-script/close-running", test_close_running);
	ui_add_test("/network-script/inner-network", test_inner_network);
	ui_add_test("/network-script/zoom", test_zoom);
	ui_add_test("/network-script/redraw", test_redraw);
	ui_add_test("/network-script/selection", test_selection);
	ui_add_test("/network-script/delete-keeps-pipe", test_delete_keeps_pipe);
	ui_add_test("/network-script/collapse", test_collapse);
	ui_add_test("/network-script/dialog", test_dialog);
	ui_add_test("/network-script/running", test_running);
	ui_add_test("/network-script/clipboard", test_clipboard);
	ui_add_test("/network-script/shortcuts", test_shortcuts);
}
