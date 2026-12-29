/* The console evaluates Scheme code and shows output from all threads.
 *
 * Each test starts the application again. The first one creates the swapfile
 * that the others open. */

#include <stdlib.h>
#include <unistd.h>
#include <gc/gc.h>
#include "glame_console.h"
#include "glame_swapfile_page.h"
#include "glame_window.h"
#include "glconfig.h"
#include "glscript.h"
#include "gpsm.h"
#include "ui_test.h"

#define LINES "100000"
#define LAST_LINE "\n99999\n"
#define MAX_OUTPUT 200000

static GtkWidget *console;

static GtkWidget *find_console(void)
{
	GListModel *windows = gtk_window_get_toplevels();
	GtkWidget *found = NULL;
	GtkWidget *window;
	guint i;

	for (i = 0; i < g_list_model_get_n_items(windows); i++) {
		window = g_list_model_get_item(windows, i);
		g_object_unref(window);
		if (GLAME_IS_CONSOLE(window)) {
			g_assert_null(found);
			found = window;
		}
	}
	g_assert_nonnull(found);

	return found;
}

static gboolean is_open(gpointer page)
{
	return glame_swapfile_page_state(page) == GLAME_SWAPFILE_OPEN;
}

static gpointer get_child(const char *name)
{
	return gtk_widget_get_template_child(console, GLAME_TYPE_CONSOLE, name);
}

static void open_console(GtkWindow *window)
{
	GtkWidget *focus;
	gpointer page = gtk_widget_get_template_child(GTK_WIDGET(window),
		GLAME_TYPE_WINDOW, "swapfile_page");

	console = find_console();
	/* Not before the swapfile is open. */
	if (!is_open(page)) {
		gtk_widget_activate_action(GTK_WIDGET(window), "win.console",
					   NULL);
		g_assert_false(gtk_widget_get_visible(console));
	}
	if (glame_swapfile_page_state(page) == GLAME_SWAPFILE_WELCOME) {
		gtk_widget_activate_action(page, "swapfile.create", NULL);
	}
	ui_wait_until(is_open, page);

	gtk_widget_activate_action(GTK_WIDGET(window), "win.console", NULL);
	g_assert_true(gtk_widget_get_visible(console));
	/* The user can type at once. */
	focus = gtk_window_get_focus(GTK_WINDOW(console));
	g_assert_nonnull(focus);
	g_assert_true(gtk_widget_is_ancestor(focus, get_child("entry")));
}

static GtkTextBuffer *get_buffer(void)
{
	return gtk_text_view_get_buffer(get_child("view"));
}

static char *get_output(void)
{
	char *text;

	g_object_get(get_buffer(), "text", &text, NULL);

	return text;
}

static void type(const char *command)
{
	gtk_editable_set_text(get_child("entry"), command);
}

/* Types a command and presses Enter. */
static void enter(const char *command)
{
	type(command);
	g_signal_emit_by_name(get_child("entry"), "activate");
	g_assert_cmpstr(gtk_editable_get_text(get_child("entry")), ==, "");
}

static void clear(void)
{
	gtk_widget_activate_action(console, "console.clear", NULL);
	g_assert_cmpint(gtk_text_buffer_get_char_count(get_buffer()), ==, 0);
}

static gboolean is_at_end(gpointer adjustment)
{
	return gtk_adjustment_get_value(adjustment)
		+ gtk_adjustment_get_page_size(adjustment)
		>= gtk_adjustment_get_upper(adjustment) - 1;
}

static gboolean output_ends(gpointer end)
{
	char *output = get_output();
	gboolean found = g_str_has_suffix(output, end);

	g_free(output);

	return found;
}

static gboolean output_contains(gpointer text)
{
	char *output = get_output();
	gboolean found = strstr(output, text) != NULL;

	g_free(output);

	return found;
}

static void expect_output(const char *expected)
{
	char *output;

	ui_wait_until(output_ends, (gpointer)expected);
	output = get_output();
	g_assert_cmpstr(output, ==, expected);
	g_free(output);
}

/* Expects that the command prints this, and nothing else. */
static void expect(const char *command, const char *output)
{
	char *expected = g_strdup_printf("glame> %s\n%s", command, output);

	clear();
	enter(command);
	expect_output(expected);
	g_free(expected);
}

static void expect_works(void)
{
	expect("(+ 1 2)", "3\n");
}

/* Expects this in an error message, and that the console still works. */
static void expect_error(const char *command, const char *message)
{
	char *output;

	clear();
	enter(command);
	ui_wait_until(output_ends, "\n");
	output = get_output();
	g_test_message("%s", output);
	g_assert_nonnull(strstr(output, message));
	/* Only the message, not a result. */
	g_assert_null(strstr(output, "\n#f\n"));
	g_free(output);
	expect_works();
}


static void test_result(GtkWindow *window)
{
	open_console(window);
	expect("(* 6 7)", "42\n");
	expect("(define answer 42)", "");
	expect("(list answer \"text\" #f)", "(42 text #f)\n");
	/* The procedures of GLAME. */
	expect("(filter? (net-new))", "#t\n");

	/* Nothing to evaluate. */
	clear();
	type("  ");
	g_signal_emit_by_name(get_child("entry"), "activate");
	expect("answer", "42\n");
}

static void test_display(GtkWindow *window)
{
	open_console(window);
	expect("(display \"without newline\")", "without newline");
	expect("(begin (display 1) (newline) (display 2 (current-error-port))"
	       " 3)", "1\n23\n");
	enter("(use-modules (ice-9 threads))");
	expect("(call-with-new-thread (lambda () (display \"thread\")))"
	       "(if #f #f)", "thread");
}

static void test_error(GtkWindow *window)
{
	open_console(window);
	expect_error("(car 'no-pair)", "Wrong type");
	expect_error("(no-such-procedure)",
		     "Unbound variable: no-such-procedure");
	expect_error("(+ 1", "end of");
	expect_error("(throw 'glame-error \"some reason\")", "some reason");
	ui_save_png(GTK_WINDOW(console), "console.png");
}

static void test_non_ascii(GtkWindow *window)
{
	open_console(window);
	expect("(display \"né à Zürich, 日本 🎵\")", "né à Zürich, 日本 🎵");
	expect("(define größe 7) größe", "7\n");
	expect_error("(throw 'glame-error \"é日🎵\")", "é日🎵");

	/* Bytes that are no text do not harm it. */
	expect("(begin (use-modules (rnrs io ports) (rnrs bytevectors))"
	       " (put-bytevector (current-output-port) #vu8(65 255 0 195))"
	       " (display \"B\"))", "A\357\277\275\357\277\275\357\277\275B");
}

/* The latest output is there, from the start of a line. */
static void expect_limited(void)
{
	char *output, *end;
	long first;

	ui_wait_until(output_ends, LAST_LINE);
	output = get_output();
	g_assert_cmpint(strlen(output), <=, MAX_OUTPUT);
	g_assert_cmpint(strlen(output), >, MAX_OUTPUT - 10);
	ui_wait_until(is_at_end,
		      gtk_scrollable_get_vadjustment(get_child("view")));
	first = strtol(output, &end, 10);
	/* All of them have five digits. */
	g_assert_cmpint(first, >=, 10000);
	g_assert_cmpint(*end, ==, '\n');
	g_free(output);

	/* One more line, which replaces an old one. */
	enter("(display \"10000\\n\")");
	ui_wait_until(output_ends, "\n10000\n");
	ui_save_png(GTK_WINDOW(console), "console-many-lines.png");
	expect_works();
}

static void test_many_lines(GtkWindow *window)
{
	open_console(window);
	enter("(define (count) (do ((i 0 (+ i 1))) ((= i " LINES "))"
	      " (display i) (newline)))");
	enter("(count)");
	expect_limited();

	/* While the main loop runs. */
	enter("(use-modules (ice-9 threads))");
	enter("(begin (call-with-new-thread count) (if #f #f))");
	expect_limited();

	/* Text that has no lines. */
	enter("(make-string 1000000 #\\x)");
	ui_wait_until(output_ends, "x\n");
	g_assert_cmpint(gtk_text_buffer_get_char_count(get_buffer()), ==,
			MAX_OUTPUT);
	expect_works();
}

static void expect_entry(const char *action, const char *expected)
{
	gtk_widget_activate_action(console, action, NULL);
	g_assert_cmpstr(gtk_editable_get_text(get_child("entry")), ==,
			expected);
}

static void test_history(GtkWindow *window)
{
	int i;

	open_console(window);
	type("none");
	expect_entry("console.previous", "none");
	expect_entry("console.next", "none");

	enter("1");
	enter("(car 2)");
	type("new");
	expect_entry("console.previous", "(car 2)");
	expect_entry("console.previous", "1");
	expect_entry("console.previous", "1");
	expect_entry("console.next", "(car 2)");
	expect_entry("console.next", "new");
	expect_entry("console.next", "new");

	/* A changed old command takes the place of the new one. */
	expect_entry("console.previous", "(car 2)");
	type("(car 3)");
	expect_entry("console.next", "(car 3)");
	expect_entry("console.previous", "(car 2)");
	type("(car 4)");
	expect_entry("console.previous", "1");
	type("5");
	/* The oldest one */
	expect_entry("console.previous", "1");
	expect_entry("console.next", "(car 2)");
	expect_entry("console.next", "5");

	for (i = 0; i < 200; i++) {
		enter("3");
	}
	for (i = 0; i < 200; i++) {
		expect_entry("console.previous", "3");
	}
}

static int fail_at_start_f(filter_t *n)
{
	FILTER_ERROR_RETURN("no input");
}

static int fail_later_f(filter_t *n)
{
	FILTER_AFTER_INIT;
	/* So that filter-wait reports it, not filter-start. */
	usleep(200000);
	FILTER_ERROR_STOP("no space");

	FILTER_BEFORE_STOPCLEANUP;
	FILTER_BEFORE_CLEANUP;

	FILTER_RETURN;
}

/* Defines a network with one filter for the Scheme code. */
static void define_net(const char *name, int (*f)(filter_t *))
{
	filter_t *net = filter_creat(NULL);
	filter_t *node = filter_creat(NULL);

	node->f = f;
	g_assert_cmpint(filter_add_node(net, node, "bad"), ==, 0);
	scm_c_define(name, filter2scm(net));
}

static void test_filter_errors(GtkWindow *window)
{
	open_console(window);
	define_net("no-start", fail_at_start_f);
	define_net("no-end", fail_later_f);
	expect_error("(net-run no-start)", "\nbad: no input\n");
	expect_error("(net-run no-end)", "\nbad: no space\n");

	/* The network may be gone before its context. */
	enter("(define (wait context) (catch 'glame-error"
	      " (lambda () (filter-wait context))"
	      " (lambda args (display \"failed\\n\"))))");
	expect("(let ((context (filter-launch no-end)))"
	       " (filter-start context) (wait context)"
	       " (filter-delete no-end) (wait context))",
	       "bad: no space\nfailed\nfailed\n");
}

/* A command cannot return into an earlier one. */
static void test_continuation(GtkWindow *window)
{
	open_console(window);
	enter("(define k #f)");
	expect("(begin (call/cc (lambda (c) (set! k c))) (display \"resumed\")"
	       " 1)", "resumed1\n");
	expect_error("(k 1)", "continuation barrier");

	/* Within a command it works. */
	expect("(let ((n 0)) (call/cc (lambda (c) (set! k c)))"
	       " (set! n (+ n 1)) (if (< n 3) (k 1) n))", "3\n");
}

static void test_closed_ports(GtkWindow *window)
{
	open_console(window);
	/* Printing the result fails, and then printing that error. */
	expect_error("(close-port (current-output-port))", "#<closed");

	enter("(define p (open-output-file \"/dev/null\"))");
	enter("(begin (set-current-error-port p) (close-port p))");
	expect_error("(car 1)", "Wrong type");
	expect_error("(begin (close-port (current-error-port)) (car 1))",
		     "Wrong type");

	/* Without an error. */
	enter("(begin (close-port (current-output-port)) (if #f #f))");
	expect_works();
	enter("(define p (open-output-file \"/dev/null\"))");
	enter("(begin (set-current-output-port p) (close-port p))");
	expect_works();

	/* Open, but the disk is full. */
	enter("(set-current-error-port (open-file \"/dev/full\" \"w0\"))");
	expect_error("(car 1)", "Wrong type");

	/* Other code prints its errors there. */
	enter("(begin (close-port (current-error-port)) (if #f #f))");
	clear();
	glame_gh_safe_eval_str("(car 'other)");
	ui_wait_until(output_contains, "other");

	/* Redirected output stays redirected. */
	enter("(set-current-output-port (open-output-file \"/dev/null\"))");
	expect("(display 1)", "");
	enter("(close-port (current-output-port))");
	expect_works();
}

/* Queues code for the main thread, as Guile does for a signal handler. */
static void queue_async(const char *procedure)
{
	scm_system_async_mark(scm_c_eval_string(procedure));
}

/* Queues code that the main loop runs after a garbage collection. */
static void run_async(const char *procedure)
{
	queue_async(procedure);
	GC_gcollect();
}

static gboolean is_app_closed(gpointer app)
{
	return !gtk_application_get_windows(app);
}

/* Signal handlers may run between two commands. */
static void test_async(GtkWindow *window)
{
	open_console(window);
	clear();
	queue_async("(lambda () (throw 'timeout))");
	/* This runs Scheme code without a handler for errors. */
	glame_config_get_long_with_default("swapfile/maxundo", 5);
	enter("(+ 1 1)");
	ui_wait_until(output_ends, "\n2\n");
	g_assert_true(output_contains("timeout"));

	run_async("(lambda () (close-port (current-error-port))"
		  " (throw 'no-port))");
	ui_wait_until(output_contains, "no-port");
	expect_works();

	/* The second one runs while Guile throws the error of the first one,
	 * and replaces it. */
	queue_async("(lambda () (close-port (current-error-port))"
		    " (throw 'first))");
	queue_async("(lambda () (throw 'second))");
	clear();
	enter("(+ 1 1)");
	ui_wait_until(output_ends, "2\n");

	enter("(define k #f)");
	enter("(call/cc (lambda (c) (set! k c)))");
	run_async("(lambda () (k 1))");
	ui_wait_until(output_contains, "continuation barrier");
	expect_works();

	/* Like test_quit(). */
	g_object_ref(window);
	run_async("(lambda () (quit))");
	ui_wait_until(is_app_closed, g_application_get_default());
}

static void test_interrupt(GtkWindow *window)
{
	struct sigaction before, after;

	g_assert_cmpint(sigaction(SIGINT, NULL, &before), ==, 0);
	open_console(window);
	expect_error("(begin (kill (getpid) SIGINT) (let loop () (loop)))",
		     "User interrupt");
	g_assert_cmpint(sigaction(SIGINT, NULL, &after), ==, 0);
	/* Else Ctrl+C would no longer quit GLAME. */
	g_assert_true(after.sa_handler == before.sa_handler);

	/* Also when it is a waiting signal handler that takes too long. The
	 * command still runs. */
	clear();
	queue_async("(lambda () (kill (getpid) SIGINT) (let loop () (loop)))");
	enter("(+ 1 1)");
	ui_wait_until(output_ends, "\n2\n");
	g_assert_true(output_contains("User interrupt"));
	expect_works();
}

static void test_close(GtkWindow *window)
{
	open_console(window);
	enter("(display \"kept\")");
	gtk_window_close(GTK_WINDOW(console));
	g_assert_false(gtk_widget_get_visible(console));

	open_console(window);
	expect_output("glame> (display \"kept\")\nkept");
	/* The end of the test closes the main window. The console must not keep
	 * the application running. */
}

/* Closes the application like the user does, so that it saves the project. */
static void test_quit(GtkWindow *window)
{
	open_console(window);
	gpsm_item_place(gpsm_root(), (gpsm_item_t *)gpsm_newgrp("project"),
			0, 0);
	/* For run_body() in ui_test.c, which closes it again. */
	g_object_ref(window);
	enter("(quit)");
	g_assert_null(gtk_application_get_windows(
		GTK_APPLICATION(g_application_get_default())));
}

static void test_after_quit(GtkWindow *window)
{
	open_console(window);
	g_assert_cmpint(gpsm_grp_nritems(gpsm_root()), ==, 1);
}

/* From the start, asyncs wait for the console. */
static void check_blocked(void)
{
	scm_c_eval_string("(define async-ran #f)");
	queue_async("(lambda () (set! async-ran #t))");
	glame_config_get_long_with_default("swapfile/maxundo", 5);
	g_assert_true(scm_is_false(scm_c_eval_string("async-ran")));
}

void add_tests(void)
{
	check_blocked();

	ui_add_test("/console/result", test_result);
	ui_add_test("/console/display", test_display);
	ui_add_test("/console/error", test_error);
	ui_add_test("/console/non-ascii", test_non_ascii);
	ui_add_test("/console/many-lines", test_many_lines);
	ui_add_test("/console/history", test_history);
	ui_add_test("/console/filter-errors", test_filter_errors);
	ui_add_test("/console/continuation", test_continuation);
	ui_add_test("/console/closed-ports", test_closed_ports);
	ui_add_test("/console/async", test_async);
	ui_add_test("/console/interrupt", test_interrupt);
	ui_add_test("/console/close", test_close);
	ui_add_test("/console/quit", test_quit);
	ui_add_test("/console/after-quit", test_after_quit);
}
