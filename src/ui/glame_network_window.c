/*
 * glame_network_window.c - a window of the network editor
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <stdlib.h>
#include <glib/gi18n.h>
#include "glame_accel.h"
#include "glame_forward.h"
#include "glame_job.h"
#include "glame_network_dialogs.h"
#include "glame_network_file.h"
#include "glame_network_window.h"
#include "glame_help.h"
#include "glame_plugin_name.h"
#include "glame_wave_window.h"
#include "glmid.h"
#include "glscript.h"
#include "network_utils.h"

/* Belongs to the job, or to free_run(). */
typedef struct {
	GlameNetworkWindow *window;	/* NULL once closed */
	filter_t *net;
	gpsm_grp_t *tracks;		/* or NULL */
	filter_launchcontext_t *context;	/* of a script, to stop it */
} run_t;

struct _GlameNetworkWindow {
	AdwApplicationWindow parent_instance;

	GtkScrolledWindow *scrolled;
	GtkButton *run_button;
	GtkWidget *save_button;

	filter_t *net;		/* NULL once deleted */
	glame_forward_t *forward;

	/* Only if the network is not a node of another one. */
	gboolean is_owner;
	gpsm_grp_t *tracks;	/* or NULL */
	char *filename;		/* or NULL */
	char *saved;		/* the network as it was saved or opened */
	gboolean is_closing;	/* once it is saved */
	GlameJob *job;		/* NULL if it does not run */
	run_t *run;
};

G_DEFINE_FINAL_TYPE(GlameNetworkWindow, glame_network_window,
		    ADW_TYPE_APPLICATION_WINDOW)

GlameNetworkView *glame_network_window_get_view(GlameNetworkWindow *self)
{
	return GLAME_NETWORK_VIEW(gtk_scrolled_window_get_child(
		self->scrolled));
}

static void properties_clicked(GlameNetworkWindow *self)
{
	gtk_widget_activate_action(GTK_WIDGET(
					   glame_network_window_get_view(self)),
				   "network.network-properties", NULL);
}


/* An empty network cannot run, and is no plugin. */
static gboolean refuse_empty(GlameNetworkWindow *self)
{
	if (filter_nrnodes(self->net) > 0) {
		return FALSE;
	}
	glame_show_error(GTK_WIDGET(self), _("The network is empty."));

	return TRUE;
}


/* Running.
 */

static void show_run_state(GlameNetworkWindow *self)
{
	gtk_button_set_icon_name(self->run_button, self->job
				 ? "media-playback-stop-symbolic"
				 : "media-playback-start-symbolic");
	gtk_widget_set_tooltip_text(GTK_WIDGET(self->run_button), self->job
				    ? _("Stop") : _("Run"));
}

static void clear_errors(filter_t *net)
{
	filter_t *node;

	filter_foreach_node(net, node) {
		filter_clear_error(node);
		clear_errors(node);
	}
}

static gboolean is_inside(filter_t *net, filter_t *outer)
{
	while (net && net != outer) {
		net = net->net;
	}

	return net != NULL;
}

/* Shows the errors here and in the windows of the networks inside. Returns
 * FALSE if there are none. */
static gboolean show_node_errors(GlameNetworkWindow *self)
{
	GList *item = gtk_application_get_windows(
		gtk_window_get_application(GTK_WINDOW(self)));

	for (; item; item = item->next) {
		GlameNetworkWindow *window = item->data;

		if (GLAME_IS_NETWORK_WINDOW(window) && window != self
		    && is_inside(window->net, self->net)) {
			glame_network_view_show_error(
				glame_network_window_get_view(window));
		}
	}

	return glame_network_view_show_error(
		glame_network_window_get_view(self));
}

static gboolean stop_script_run(glame_task_t *task, gpointer data,
				GError **error)
{
	filter_launchcontext_t *context = ((run_t *)data)->context;

	filter_terminate(context);
	filter_launchcontext_unref(&context);

	return TRUE;
}

/* A script may have launched the network. Then this happens once it has
 * stopped. */
static void free_run(gpointer data)
{
	run_t *run = data;

	run->context = run->net->launch_context;
	if (run->context) {
		filter_launchcontext_ref(run->context);
		g_object_unref(glame_job_new(stop_script_run, run, free_run));
		return;
	}
	filter_delete(run->net);
	if (run->tracks) {
		gpsm_item_destroy((gpsm_item_t *)run->tracks);
	}
	g_free(run);
}

static run_t *new_run(GlameNetworkWindow *window, filter_t *net,
		      gpsm_grp_t *tracks)
{
	run_t *run = g_new0(run_t, 1);

	run->window = window;
	run->net = net;
	run->tracks = tracks;

	return run;
}

static void show_result(GlameNetworkWindow *self)
{
	const GError *error = glame_job_get_error(self->job);

	/* Filters can complain because they had to stop. */
	if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
		clear_errors(self->net);
	}
	if (!show_node_errors(self)
	    && error && !g_error_matches(error, G_IO_ERROR,
					 G_IO_ERROR_CANCELLED)) {
		glame_show_error(GTK_WIDGET(self), error->message);
	}
}

/* The network has stopped, for whatever reason. */
static void run_ended(gpointer data)
{
	run_t *run = data;
	GlameNetworkWindow *self = run->window;
	int changed = net_notify_changes(run->net);

	if (run->tracks && changed) {
		glame_wave_window_changed(run->tracks);
	} else if (run->tracks) {
		gpsm_op_forget((gpsm_item_t *)run->tracks);
	}
	if (self) {
		show_result(self);
		g_clear_object(&self->job);
		self->run = NULL;
		show_run_state(self);
		g_free(run);
	} else {
		free_run(run);
	}
}

static void run(GlameNetworkWindow *self)
{
	if (refuse_empty(self)) {
		return;
	}
	if (self->tracks && !glame_wave_window_can_use(self->tracks)) {
		glame_show_error(GTK_WIDGET(self),
				 _("The tracks are in use. Try again later."));
		return;
	}
	if (self->tracks
	    && gpsm_op_prepare((gpsm_item_t *)self->tracks) == -1) {
		glame_show_error(GTK_WIDGET(self),
				 _("The tracks cannot be saved for undo. Maybe "
				   "there is no space left on the disk."));
		return;
	}
	clear_errors(self->net);
	show_node_errors(self);

	self->run = new_run(self, self->net, self->tracks);
	self->job = glame_job_new_network(self->net, _GLAME_WBUFSIZE, NULL,
					  self->run, run_ended);
	if (self->tracks) {
		glame_wave_window_use(self->tracks, NULL,
				      g_object_ref(self->job), GLAME_RUN_EDIT);
	}
	show_run_state(self);
}

static void run_or_stop(GlameNetworkWindow *self)
{
	if (self->job) {
		glame_job_cancel(self->job);
	} else {
		run(self);
	}
}


/* Saving.
 */

static void show_file(GlameNetworkWindow *self)
{
	char *name = self->filename
		? g_filename_display_basename(self->filename)
		: g_strdup(_("New Network"));

	gtk_window_set_title(GTK_WINDOW(self), name);
	g_free(name);
}

static void remember_saved(GlameNetworkWindow *self)
{
	free(self->saved);
	self->saved = filter_to_string(self->net);
}

gboolean glame_network_window_unsaved(GlameNetworkWindow *self)
{
	char *text;
	gboolean has_changes;

	if (!self->is_owner || !self->net) {
		return FALSE;
	}
	text = filter_to_string(self->net);
	/* Without a text, nobody knows what has changed. */
	has_changes = text ? g_strcmp0(text, self->saved) != 0
		: self->saved || filter_nrnodes(self->net) > 0;
	free(text);

	return has_changes;
}

static void show_save_error(GlameNetworkWindow *self, const char *reason)
{
	char *text = g_strdup_printf(_("The network was not saved: %s"),
				     reason);

	glame_show_error(GTK_WIDGET(self), text);
	g_free(text);
}

/* The network must have a name and a category. */
static gboolean write_network(GlameNetworkWindow *self, filter_t *net,
			      const char *filename)
{
	char *script = glame_network_script(net);
	GError *error = NULL;

	if (!script) {
		show_save_error(self, g_strerror(ENOMEM));
		return FALSE;
	}
	glame_network_file_write(filename, script, &error);
	free(script);
	if (error) {
		show_save_error(self, error->message);
		g_error_free(error);
		return FALSE;
	}

	return TRUE;
}

static void save(GlameNetworkWindow *self)
{
	if (!write_network(self, self->net, self->filename)) {
		return;
	}
	remember_saved(self);
	if (self->is_closing) {
		gtk_window_destroy(GTK_WINDOW(self));
	}
}

static void set_plugin(filter_t *net, GObject *dialog)
{
	filter_set_property(net, NETWORK_NAME,
			    g_object_get_data(dialog, NETWORK_NAME));
	filter_set_property(net, NETWORK_CATEGORY,
			    g_object_get_data(dialog, NETWORK_CATEGORY));
}

static void save_copy(GlameNetworkWindow *self, GObject *dialog,
		      const char *filename)
{
	filter_t *copy = filter_creat(self->net);

	set_plugin(copy, dialog);
	write_network(self, copy, filename);
	filter_delete(copy);
}

static void file_chosen(GObject *dialog, GAsyncResult *result, gpointer data)
{
	GWeakRef *window = data;
	GlameNetworkWindow *self = g_weak_ref_get(window);
	GFile *file = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(dialog),
						  result, NULL);
	char *filename = file ? g_file_get_path(file) : NULL;

	/* The window may have been closed meanwhile. */
	if (file && self && self->net) {
		if (!filename) {
			show_save_error(self, _("This is not a local file"));
		} else if (self->is_owner) {
			g_free(self->filename);
			self->filename = g_steal_pointer(&filename);
			show_file(self);
			set_plugin(self->net, dialog);
			save(self);
		} else {
			save_copy(self, dialog, filename);
		}
	}
	g_free(filename);
	g_clear_object(&file);
	g_clear_object(&self);
	g_weak_ref_clear(window);
	g_free(window);
}

static void choose_file(GlameNetworkWindow *self, GlamePluginName *form)
{
	GtkFileDialog *dialog = gtk_file_dialog_new();
	const char *name = glame_plugin_name_get_name(form);
	char *basename = g_strdup_printf("%s.scm", name);
	/* With a reference, closing the window would not stop the network. */
	GWeakRef *window = g_new(GWeakRef, 1);

	g_object_set_data_full(G_OBJECT(dialog), NETWORK_NAME, g_strdup(name),
			       g_free);
	g_object_set_data_full(G_OBJECT(dialog), NETWORK_CATEGORY,
			       g_strdup(glame_plugin_name_category(form)),
			       g_free);
	gtk_file_dialog_set_title(dialog, _("Save Network"));
	if (self->filename) {
		GFile *file = g_file_new_for_path(self->filename);

		gtk_file_dialog_set_initial_file(dialog, file);
		g_object_unref(file);
	} else {
		GFile *folder = glame_network_file_get_folder();

		gtk_file_dialog_set_initial_folder(dialog, folder);
		gtk_file_dialog_set_initial_name(dialog, g_strdelimit(
			basename, G_DIR_SEPARATOR_S, '_'));
		g_object_unref(folder);
	}
	g_weak_ref_init(window, self);
	gtk_file_dialog_save(dialog, GTK_WINDOW(self), NULL, file_chosen,
			     window);
	g_object_unref(dialog);
	g_free(basename);
	adw_dialog_close(ADW_DIALOG(form));
}

static void show_save_form(GlameNetworkWindow *self)
{
	GlamePluginName *form;

	if (refuse_empty(self)) {
		return;
	}
	form = glame_plugin_name_new(_("Save Network"), _("_Save…"),
				     self->net);
	g_signal_connect_object(form, "applied", G_CALLBACK(choose_file), self,
				G_CONNECT_SWAPPED);
	adw_dialog_present(ADW_DIALOG(form), GTK_WIDGET(self));
}

/* A file of an older version does not tell the category. */
static void save_or_ask(GlameNetworkWindow *self)
{
	if (refuse_empty(self)) {
		return;
	}
	if (self->filename && filter_get_property(self->net, NETWORK_NAME)
	    && filter_get_property(self->net, NETWORK_CATEGORY)) {
		save(self);
	} else {
		show_save_form(self);
	}
}


/* Registering.
 */

/* Registers a copy: nobody can change a network that is a plugin. */
static void register_plugin(GlameNetworkWindow *self, GlamePluginName *form)
{
	filter_t *copy = filter_creat(self->net);
	plugin_t *plugin = glame_create_plugin(
		copy, glame_plugin_name_get_name(form));

	if (!plugin) {
		filter_delete(copy);
		glame_plugin_name_show_error(form,
			_("There is already a plugin with this name."));
		return;
	}
	/* Plugins stay until GLAME quits. */
	plugin_set(plugin, PLUGIN_CATEGORY,
		   g_strdup(glame_plugin_name_category(form)));
	adw_dialog_close(ADW_DIALOG(form));
}

static void show_register_form(GlameNetworkWindow *self)
{
	GlamePluginName *form;

	if (refuse_empty(self)) {
		return;
	}
	form = glame_plugin_name_new(_("Register as Plugin"), _("_Register"),
				     self->net);
	g_signal_connect_object(form, "applied", G_CALLBACK(register_plugin),
				self, G_CONNECT_SWAPPED);
	adw_dialog_present(ADW_DIALOG(form), GTK_WIDGET(self));
}


/* Actions.
 */

static const struct {
	const char *name;
	void (*run)(GlameNetworkWindow *self);
	guint key;
	GdkModifierType modifiers;
} actions[] = {
	{ "editor.run", run_or_stop, GDK_KEY_F5, 0 },
	{ "editor.save", save_or_ask, GDK_KEY_s, GDK_CONTROL_MASK },
	{ "editor.save-as", show_save_form, GDK_KEY_s,
	  GDK_CONTROL_MASK | GDK_SHIFT_MASK },
	{ "editor.register", show_register_form },
};

static void run_action(GtkWidget *widget, const char *name,
		       GVariant *parameter)
{
	GlameNetworkWindow *self = GLAME_NETWORK_WINDOW(widget);
	guint i = 0;

	/* The keyboard shortcuts also work while a dialog is open. */
	if (adw_application_window_get_visible_dialog(
		    ADW_APPLICATION_WINDOW(self))) {
		return;
	}
	while (!g_str_equal(actions[i].name, name)) {
		i++;
	}
	self->is_closing = FALSE;
	actions[i].run(self);
}


/* Closing.
 */

static void save_and_close(GlameNetworkWindow *self)
{
	self->is_closing = TRUE;
	save_or_ask(self);
}

static void ask_to_save(GlameNetworkWindow *self)
{
	AdwAlertDialog *dialog = ADW_ALERT_DIALOG(adw_alert_dialog_new(
		_("Save Changes?"),
		_("If you do not save the network, your changes are lost.")));

	adw_alert_dialog_add_responses(dialog, "cancel", _("_Cancel"),
				       "discard", _("_Discard"),
				       "save", _("_Save"), NULL);
	adw_alert_dialog_set_response_appearance(dialog, "discard",
						 ADW_RESPONSE_DESTRUCTIVE);
	adw_alert_dialog_set_response_appearance(dialog, "save",
						 ADW_RESPONSE_SUGGESTED);
	adw_alert_dialog_set_default_response(dialog, "save");
	adw_alert_dialog_set_close_response(dialog, "cancel");
	g_signal_connect_object(dialog, "response::discard",
				G_CALLBACK(gtk_window_destroy), self,
				G_CONNECT_SWAPPED);
	g_signal_connect_object(dialog, "response::save",
				G_CALLBACK(save_and_close), self,
				G_CONNECT_SWAPPED);
	adw_dialog_present(ADW_DIALOG(dialog), GTK_WIDGET(self));
}

static gboolean glame_network_window_close_request(GtkWindow *window)
{
	GlameNetworkWindow *self = GLAME_NETWORK_WINDOW(window);

	/* If there is a dialog, only that closes. */
	if (!adw_application_window_get_visible_dialog(
		    ADW_APPLICATION_WINDOW(self))
	    && glame_network_window_unsaved(self)) {
		ask_to_save(self);
		return GDK_EVENT_STOP;
	}

	return GTK_WINDOW_CLASS(glame_network_window_parent_class)
		->close_request(window);
}


/* Life cycle.
 */

static void forget_network(GlameNetworkWindow *self)
{
	g_clear_pointer(&self->forward, glame_forward_free);
	self->net = NULL;
}

static void deleted_signal(glsig_handler_t *handler, long sig, va_list va)
{
	GlameNetworkWindow *self = glsig_handler_private(handler);

	forget_network(self);
	gtk_window_destroy(GTK_WINDOW(self));
}

static void glame_network_window_dispose(GObject *object)
{
	GlameNetworkWindow *self = GLAME_NETWORK_WINDOW(object);
	filter_t *net = self->net;

	forget_network(self);
	if (self->job) {
		/* run_ended() deletes the network. */
		self->run->window = NULL;
		glame_job_cancel(self->job);
		g_clear_object(&self->job);
	} else if (self->is_owner && net) {
		/* This also closes the windows of its nodes. */
		free_run(new_run(NULL, net, self->tracks));
	}
	self->tracks = NULL;

	G_OBJECT_CLASS(glame_network_window_parent_class)->dispose(object);
}

static void glame_network_window_finalize(GObject *object)
{
	GlameNetworkWindow *self = GLAME_NETWORK_WINDOW(object);

	g_free(self->filename);
	free(self->saved);

	G_OBJECT_CLASS(glame_network_window_parent_class)->finalize(object);
}

static void glame_network_window_class_init(GlameNetworkWindowClass *class)
{
	GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(class);
	guint i;

	G_OBJECT_CLASS(class)->dispose = glame_network_window_dispose;
	G_OBJECT_CLASS(class)->finalize = glame_network_window_finalize;
	GTK_WINDOW_CLASS(class)->close_request
		= glame_network_window_close_request;

	gtk_widget_class_set_template_from_resource(widget_class,
		"/io/github/malespiaut/Glame/glame_network_window.ui");
	gtk_widget_class_bind_template_child(widget_class, GlameNetworkWindow,
					     scrolled);
	gtk_widget_class_bind_template_child(widget_class, GlameNetworkWindow,
					     run_button);
	gtk_widget_class_bind_template_child(widget_class, GlameNetworkWindow,
					     save_button);
	gtk_widget_class_bind_template_callback(widget_class,
						properties_clicked);
	for (i = 0; i < G_N_ELEMENTS(actions); i++) {
		gtk_widget_class_install_action(widget_class, actions[i].name,
						NULL, run_action);
		if (actions[i].key) {
			glame_accel_bind(widget_class, GLAME_ACCEL_NETWORK,
					 actions[i].key, actions[i].modifiers,
					 actions[i].name);
		}
	}
	glame_help_install(widget_class);
	glame_accel_bind_to(widget_class, GLAME_ACCEL_NETWORK, GDK_KEY_F1, 0,
			    "help.open", "The Filternetwork Editor");
}

static void glame_network_window_init(GlameNetworkWindow *self)
{
	gtk_widget_init_template(GTK_WIDGET(self));
}

static GlameNetworkWindow *new_window(GtkWidget *parent, filter_t *net)
{
	GtkApplication *app = gtk_window_get_application(
		GTK_WINDOW(gtk_widget_get_root(parent)));
	GlameNetworkWindow *self = g_object_new(GLAME_TYPE_NETWORK_WINDOW,
						"application", app, NULL);
	GtkWidget *view = glame_network_view_new(net);

	self->net = net;
	self->forward = glame_forward_new(filter_emitter(net),
					  GLSIG_FILTER_DELETED,
					  GLAME_FORWARD_1_ARG,
					  deleted_signal, self);
	gtk_scrolled_window_set_child(self->scrolled, view);
	glame_accel_install(ADW_APPLICATION_WINDOW(self), view,
			    GLAME_ACCEL_NETWORK);
	gtk_window_set_focus(GTK_WINDOW(self), view);

	return self;
}

void glame_network_window_open(GtkWidget *parent, filter_t *net)
{
	GtkApplication *app = gtk_window_get_application(
		GTK_WINDOW(gtk_widget_get_root(parent)));
	GlameNetworkWindow *self;
	GList *item;
	char *title;

	for (item = gtk_application_get_windows(app); item;
	     item = item->next) {
		if (GLAME_IS_NETWORK_WINDOW(item->data)
		    && GLAME_NETWORK_WINDOW(item->data)->net == net) {
			gtk_window_present(item->data);
			return;
		}
	}

	self = new_window(parent, net);
	title = g_utf8_make_valid(filter_name(net) ? filter_name(net) : "",
				  -1);
	gtk_window_set_title(GTK_WINDOW(self), title);
	g_free(title);
	gtk_widget_set_visible(GTK_WIDGET(self->run_button), FALSE);
	gtk_widget_set_visible(self->save_button, FALSE);
	gtk_widget_action_set_enabled(GTK_WIDGET(self), "editor.run", FALSE);
	gtk_widget_action_set_enabled(GTK_WIDGET(self), "editor.save", FALSE);
	gtk_window_present(GTK_WINDOW(self));
}

void glame_network_window_edit(GtkWidget *parent, filter_t *net,
			       const char *filename, gpsm_grp_t *tracks)
{
	GlameNetworkWindow *self = new_window(parent, net);

	/* Scheme code can get it with editfilter-network. */
	glscript_keep_filter(net);
	self->is_owner = TRUE;
	self->tracks = tracks;
	self->filename = g_strdup(filename);
	show_file(self);
	remember_saved(self);
	show_run_state(self);
	gtk_window_present(GTK_WINDOW(self));
}

GlameNetworkWindow *glame_network_window_active(void)
{
	GApplication *app = g_application_get_default();
	GList *item = app ? gtk_application_get_windows(GTK_APPLICATION(app))
		: NULL;

	/* The one with the latest focus comes first. */
	while (item && !(GLAME_IS_NETWORK_WINDOW(item->data)
			 && GLAME_NETWORK_WINDOW(item->data)->net)) {
		item = item->next;
	}

	return item ? item->data : NULL;
}

filter_t *glame_network_window_get_net(GlameNetworkWindow *self)
{
	return self->net;
}
