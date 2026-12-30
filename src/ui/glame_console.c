/*
 * glame_console.c - the window for typing Scheme and reading messages
 *
 * Copyright (C) 2001, 2002 Richard Guenther
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <signal.h>
#include <string.h>
#include <libguile.h>
#include "glame_console.h"
#include "glame_help.h"
#include "glame_window.h"

#define PROMPT "glame> "
#define MAX_HISTORY 128
/* In characters */
#define MAX_OUTPUT 200000

struct _GlameConsole {
	AdwWindow parent_instance;

	GtkTextView *view;
	GtkEditable *entry;
	GtkTextMark *end;

	GPtrArray *history;	/* the oldest command first */
	guint position;		/* in history. Its length: the new command */
	char *edited;		/* the new command, or a changed old one */
};

G_DEFINE_FINAL_TYPE(GlameConsole, glame_console, ADW_TYPE_WINDOW)

static GlameConsole *console;


/* Output on its way to the main thread.
 */

static GMutex lock;		/* protects what follows */
static GString *pending;	/* any bytes, perhaps half of a character */
static gboolean scheduled;	/* show_pending() will run */

/* Returns the length of the text without an incomplete character at its end. */
static gsize complete_length(const GString *text)
{
	const char *end = text->str + text->len;
	const char *last = g_utf8_find_prev_char(text->str, end);

	if (last && *last
	    && g_utf8_get_char_validated(last, end - last) == (gunichar)-2) {
		return last - text->str;
	}

	return text->len;
}

/* Drops the oldest lines, or a part of the only line. */
static void limit_output(GtkTextBuffer *buffer)
{
	int excess = gtk_text_buffer_get_char_count(buffer) - MAX_OUTPUT;
	GtkTextIter start, cut, line;

	if (excess <= 0) {
		return;
	}

	gtk_text_buffer_get_start_iter(buffer, &start);
	gtk_text_buffer_get_iter_at_offset(buffer, &cut, excess);
	line = cut;
	if (gtk_text_iter_forward_line(&line)
	    && !gtk_text_iter_is_end(&line)) {
		cut = line;
	}
	gtk_text_buffer_delete(buffer, &start, &cut);
}

/* The view measures many new lines little by little, and scrolls only as far as
 * it has got. So this follows each time that it has measured more. */
static void height_changed(GtkAdjustment *adjustment)
{
	gtk_adjustment_set_value(adjustment,
				 gtk_adjustment_get_upper(adjustment));
}

/* Runs after GTK has drawn, so endless output does not freeze the window. */
static gboolean show_pending(gpointer data)
{
	GtkTextBuffer *buffer;
	GtkTextIter end;
	gsize length;
	char *text;

	g_mutex_lock(&lock);
	length = complete_length(pending);
	text = g_utf8_make_valid(pending->str, length);
	g_string_erase(pending, 0, length);
	scheduled = FALSE;
	g_mutex_unlock(&lock);

	if (console) {
		buffer = gtk_text_view_get_buffer(console->view);
		gtk_text_buffer_get_end_iter(buffer, &end);
		gtk_text_buffer_insert(buffer, &end, text, -1);
		limit_output(buffer);
		gtk_text_view_scroll_to_mark(console->view, console->end,
					     0.0, FALSE, 0.0, 0.0);
	}
	g_free(text);

	return G_SOURCE_REMOVE;
}

/* Runs in any thread. */
static void write_output(const char *text, gsize length)
{
	g_mutex_lock(&lock);
	g_string_append_len(pending, text, length);
	/* A long evaluation blocks the main thread, but may print a lot. Keep
	 * MAX_OUTPUT characters of up to 4 bytes. */
	if (pending->len > 8 * MAX_OUTPUT) {
		g_string_erase(pending, 0, pending->len - 4 * MAX_OUTPUT);
	}
	if (!scheduled) {
		scheduled = TRUE;
		g_idle_add(show_pending, NULL);
	}
	g_mutex_unlock(&lock);
}


/* The Scheme port.
 */

/* What Scheme used before the console. */
static SCM old_output, old_error, old_warning;

static size_t port_write(SCM port, SCM bytes, size_t start, size_t count)
{
	write_output((const char *)SCM_BYTEVECTOR_CONTENTS(bytes) + start,
		     count);

	return count;
}

static void set_ports(SCM output, SCM error, SCM warning)
{
	scm_set_current_output_port(output);
	scm_set_current_error_port(error);
	scm_set_current_warning_port(warning);
}

static void open_port(void)
{
	static scm_t_port_type *type;
	SCM port;

	if (!type) {
		type = scm_make_port_type("glame-console", NULL, port_write);
	}
	/* Unbuffered, else the output of other threads would not appear. */
	port = scm_c_make_port_with_encoding(type, scm_mode_bits("w0"),
					     scm_from_utf8_symbol("UTF-8"),
					     scm_from_utf8_symbol("substitute"),
					     0);
	set_ports(port, port, port);
}

/* Scheme code may close the ports, or replace them and close those. */
static void replace_closed_ports(void)
{
	if (scm_is_true(scm_port_closed_p(scm_current_output_port()))
	    || scm_is_true(scm_port_closed_p(scm_current_error_port()))
	    || scm_is_true(scm_port_closed_p(scm_current_warning_port()))) {
		open_port();
	}
}

static void close_port(void)
{
	set_ports(old_output, old_error, old_warning);
}


/* Evaluation.
 */

static gboolean interruptible;

/* Guile calls this between two steps of the Scheme code. */
static SCM interrupt(SCM s_signal)
{
	if (interruptible) {
		scm_misc_error(NULL, "User interrupt", SCM_EOL);
	}

	return SCM_UNSPECIFIED;
}

static void *evaluate_quietly(void *code)
{
	scm_eval_string(scm_from_utf8_string(code));

	return NULL;
}

static void *evaluate_command(void *command)
{
	SCM result;

	result = scm_eval_string(scm_from_utf8_string(command));
	if (!scm_is_eq(result, SCM_UNSPECIFIED)) {
		scm_display(result, scm_current_output_port());
		scm_newline(scm_current_output_port());
	}

	return NULL;
}

/* Quits like the user does. Guile would exit without saving the project. The
 * main window closes the others, or lets them ask. */
static void close_main_window(void)
{
	GtkApplication *app = GTK_APPLICATION(g_application_get_default());
	GList *item = gtk_application_get_windows(app);

	while (item && !GLAME_IS_WINDOW(item->data)) {
		item = item->next;
	}
	if (item) {
		gtk_window_close(item->data);
	}
}

struct code {
	void *(*run)(void *data);
	void *data;
	gboolean started;
	gboolean failed;
	SCM key, args;		/* the error */
};

static SCM print_error(void *data)
{
	struct code *code = data;

	return scm_handle_by_message_noexit(NULL, code->key, code->args);
}

/* The error port was closed or cannot be written. */
static SCM print_failed(void *code, SCM key, SCM args)
{
	open_port();

	return print_error(code);
}

static void *show_error(void *data)
{
	struct code *code = data;

	if (scm_is_eq(code->key, scm_from_utf8_symbol("quit"))) {
		close_main_window();
	} else {
		scm_internal_catch(SCM_BOOL_T, print_error, code,
				   print_failed, code);
	}

	return NULL;
}

static SCM save_error(void *data, SCM key, SCM args)
{
	struct code *code = data;

	code->failed = TRUE;
	code->key = key;
	code->args = args;

	return SCM_UNSPECIFIED;
}

static void *start_code(void *data)
{
	struct code *code = data;

	code->started = TRUE;

	return code->run(code->data);
}

/* First runs the waiting asyncs, then the code. */
static SCM run_unblocked(void *code)
{
	/* Asyncs may take too long as well. */
	interruptible = TRUE;
	scm_c_call_with_unblocked_asyncs(start_code, code);

	return SCM_UNSPECIFIED;
}

static void *catch_errors(void *code)
{
	scm_internal_catch(SCM_BOOL_T, run_unblocked, code, save_error, code);

	return NULL;
}

/* Runs code that may call Scheme code of the user, and shows its error. Returns
 * FALSE if there was one. Needs glame_console_block_asyncs(). */
static gboolean run_code(void *(*run)(void *data), void *data)
{
	struct code code = { .run = run, .data = data };

	/* An error in an async must not stop the code. */
	while (!code.started) {
		code.failed = FALSE;
		/* A continuation would bring back the C stack of older code,
		 * whose memory GTK has freed. */
		scm_c_with_continuation_barrier(catch_errors, &code);
		interruptible = FALSE;
		if (!code.started) {
			/* Guile forgets to block them again in this case. */
			glame_console_block_asyncs();
		}
		if (code.failed) {
			scm_c_with_continuation_barrier(show_error, &code);
		}
	}
	/* Other code would fail to print its errors. */
	replace_closed_ports();

	return !code.failed
		|| scm_is_eq(code.key, scm_from_utf8_symbol("quit"));
}

void glame_console_block_asyncs(void)
{
	/* Without an end: this stays in effect. */
	scm_dynwind_begin(0);
	scm_dynwind_block_asyncs();
}

static void *do_nothing(void *data)
{
	return NULL;
}

void glame_console_run_asyncs(void)
{
	run_code(do_nothing, NULL);
}

/* Blocks the main loop, because Scheme only runs in the main thread. So the
 * window cannot offer to interrupt it, but SIGINT does, as in cglame. */
static gboolean evaluate(void *(*run)(void *data), char *code)
{
	SCM s_signal = scm_from_int(SIGINT);
	gboolean success;
	SCM old;

	old = scm_sigaction(s_signal,
			    scm_c_make_gsubr("glame-console-interrupt", 1, 0, 0,
					     interrupt), SCM_UNDEFINED);
	success = run_code(run, code);
	scm_sigaction(s_signal, scm_car(old), scm_cdr(old));

	return success;
}

gboolean glame_console_run(char *code)
{
	return evaluate(evaluate_quietly, code);
}


/* The command line.
 */

static void show_command(GlameConsole *self, const char *command)
{
	gtk_editable_set_text(self->entry, command);
	gtk_editable_set_position(self->entry, -1);
}

static void add_to_history(GlameConsole *self, const char *command)
{
	g_ptr_array_add(self->history, g_strdup(command));
	if (self->history->len > MAX_HISTORY) {
		g_ptr_array_remove_index(self->history, 0);
	}
	self->position = self->history->len;
}

static void entry_activated(GlameConsole *self)
{
	char *command = g_strdup(gtk_editable_get_text(self->entry));

	if (*g_strstrip(command)) {
		add_to_history(self, command);
		show_command(self, "");

		write_output(PROMPT, strlen(PROMPT));
		write_output(command, strlen(command));
		write_output("\n", 1);
		evaluate(evaluate_command, command);
	}
	g_free(command);
}

static const char *get_from_history(GlameConsole *self)
{
	return self->position == self->history->len
		? self->edited
		: g_ptr_array_index(self->history, self->position);
}

/* The user has typed or changed the command. Down brings it back. */
static void keep_edited(GlameConsole *self)
{
	const char *command = gtk_editable_get_text(self->entry);

	if (g_strcmp0(command, get_from_history(self)) != 0) {
		g_free(self->edited);
		self->edited = g_strdup(command);
	}
}

static void previous_action(GtkWidget *widget, const char *name,
			    GVariant *parameter)
{
	GlameConsole *self = GLAME_CONSOLE(widget);

	keep_edited(self);
	if (self->position > 0) {
		self->position--;
	}
	show_command(self, get_from_history(self));
}

static void next_action(GtkWidget *widget, const char *name,
			GVariant *parameter)
{
	GlameConsole *self = GLAME_CONSOLE(widget);

	keep_edited(self);
	if (self->position < self->history->len) {
		self->position++;
	}
	show_command(self, get_from_history(self));
}

static void clear_action(GtkWidget *widget, const char *name,
			 GVariant *parameter)
{
	GlameConsole *self = GLAME_CONSOLE(widget);

	g_mutex_lock(&lock);
	g_string_truncate(pending, 0);
	g_mutex_unlock(&lock);
	gtk_text_buffer_set_text(gtk_text_view_get_buffer(self->view), "", 0);
	gtk_widget_grab_focus(GTK_WIDGET(self->entry));
}


static void glame_console_dispose(GObject *object)
{
	if (console) {
		close_port();
		console = NULL;
	}
	gtk_widget_dispose_template(GTK_WIDGET(object), GLAME_TYPE_CONSOLE);

	G_OBJECT_CLASS(glame_console_parent_class)->dispose(object);
}

static void glame_console_finalize(GObject *object)
{
	GlameConsole *self = GLAME_CONSOLE(object);

	g_ptr_array_unref(self->history);
	g_free(self->edited);

	G_OBJECT_CLASS(glame_console_parent_class)->finalize(object);
}

static void glame_console_class_init(GlameConsoleClass *class)
{
	GObjectClass *object_class = G_OBJECT_CLASS(class);
	GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(class);

	object_class->dispose = glame_console_dispose;
	object_class->finalize = glame_console_finalize;

	gtk_widget_class_set_template_from_resource(widget_class,
		"/io/github/malespiaut/Glame/glame_console.ui");
	gtk_widget_class_bind_template_child(widget_class, GlameConsole, view);
	gtk_widget_class_bind_template_child(widget_class, GlameConsole, entry);
	gtk_widget_class_bind_template_callback(widget_class, height_changed);
	gtk_widget_class_bind_template_callback(widget_class, entry_activated);
	gtk_widget_class_install_action(widget_class, "console.previous", NULL,
					previous_action);
	gtk_widget_class_install_action(widget_class, "console.next", NULL,
					next_action);
	gtk_widget_class_install_action(widget_class, "console.clear", NULL,
					clear_action);
	glame_help_bind(widget_class, "Console Frontend");
}

static void glame_console_init(GlameConsole *self)
{
	GtkTextBuffer *buffer;
	GtkTextIter end;

	g_assert(!console);
	gtk_widget_init_template(GTK_WIDGET(self));

	buffer = gtk_text_view_get_buffer(self->view);
	gtk_text_buffer_get_end_iter(buffer, &end);
	self->end = gtk_text_buffer_create_mark(buffer, NULL, &end, FALSE);
	self->history = g_ptr_array_new_with_free_func(g_free);

	if (!pending) {
		pending = g_string_new(NULL);
	}
	console = self;
	old_output = scm_current_output_port();
	old_error = scm_current_error_port();
	old_warning = scm_current_warning_port();
	open_port();
}

GlameConsole *glame_console_new(void)
{
	return g_object_new(GLAME_TYPE_CONSOLE, NULL);
}
