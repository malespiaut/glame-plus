/*
 * glame_apply.c - the dialog that applies a filter
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <glib/gi18n.h>
#include "edit_net.h"
#include "glame_apply.h"
#include "glame_param.h"
#include "glame_wave_window.h"

typedef enum {
	WORK_PREVIEW,
	WORK_APPLY
} work_kind_t;

/* Belongs to the job. */
typedef struct {
	edit_net_t net;
	work_kind_t kind;
	filter_t *effect;	/* to delete afterwards, or NULL */
} work_t;

struct _GlameApply {
	AdwDialog parent_instance;

	AdwNavigationView *view;
	GtkEditable *search;
	GtkListBox *list;

	AdwNavigationPage *filter_page;
	AdwBanner *banner;
	AdwPreferencesPage *settings;
	AdwPreferencesGroup *panel;	/* of the filter, or NULL */
	AdwPreferencesGroup *options;
	AdwSwitchRow *keep_length;
	AdwSwitchRow *loop;
	GtkButton *preview;
	GtkProgressBar *progress;
	GtkWidget *cancel;
	GtkWidget *help;

	gpsm_item_t *tracks;
	long start, length;
	plugin_t *plugin;
	filter_t *effect;
	GlameJob *job;		/* NULL if nothing runs */
	work_t *work;		/* of the job */
};

G_DEFINE_FINAL_TYPE(GlameApply, glame_apply, ADW_TYPE_DIALOG)

static guint applied_signal;


/* The list of filters.
 */

static plugin_t *row_plugin(gpointer row)
{
	return g_object_get_data(row, "plugin");
}

static const char *plugin_title(plugin_t *plugin)
{
	const char *label = plugin_query(plugin, PLUGIN_LABEL);

	return label ? label : plugin_name(plugin);
}

static const char *row_category(gpointer row)
{
	return plugin_query(row_plugin(row), PLUGIN_CATEGORY);
}

static int compare_rows(GtkListBoxRow *a, GtkListBoxRow *b, gpointer data)
{
	int order = g_ascii_strcasecmp(row_category(a), row_category(b));

	return order ? order : g_ascii_strcasecmp(plugin_title(row_plugin(a)),
						  plugin_title(row_plugin(b)));
}

static gboolean matches_search(GtkListBoxRow *row, gpointer data)
{
	const char *text = gtk_editable_get_text(GLAME_APPLY(data)->search);
	plugin_t *plugin = row_plugin(row);
	const char *help = plugin_query(plugin, PLUGIN_DESCRIPTION);
	char *all = g_strjoin(" ", plugin_title(plugin), plugin_name(plugin),
			      row_category(row), help ? help : "", NULL);
	gboolean matches = !*text || g_str_match_string(text, all, TRUE);

	g_free(all);

	return matches;
}

/* Puts the category above its first filter. */
static void update_header(GtkListBoxRow *row, GtkListBoxRow *before,
			  gpointer data)
{
	const char *category = row_category(row);
	GtkWidget *label;

	if (before
	    && g_ascii_strcasecmp(category, row_category(before)) == 0) {
		gtk_list_box_row_set_header(row, NULL);
		return;
	}
	label = gtk_label_new(category);
	gtk_label_set_xalign(GTK_LABEL(label), 0.0);
	gtk_widget_add_css_class(label, "heading");
	gtk_widget_set_margin_top(label, 18);
	gtk_widget_set_margin_bottom(label, 6);
	gtk_widget_set_margin_start(label, 12);
	gtk_list_box_row_set_header(row, label);
}

static void add_filters(GlameApply *self)
{
	const int nr_tracks = gpsm_grp_nritems(self->tracks);
	plugin_t *plugin = NULL;

	while ((plugin = plugin_next(plugin))) {
		const char *help = plugin_query(plugin, PLUGIN_DESCRIPTION);
		GtkWidget *row;

		if (!edit_net_accepts(plugin, nr_tracks)) {
			continue;
		}
		row = adw_action_row_new();
		g_object_set_data(G_OBJECT(row), "plugin", plugin);
		adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row),
						   FALSE);
		adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row),
					      plugin_title(plugin));
		adw_action_row_set_subtitle(ADW_ACTION_ROW(row),
					    help ? help : "");
		gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), TRUE);
		gtk_list_box_append(self->list, row);
	}
}


/* The settings.
 */

static void show_error(GlameApply *self, const char *error)
{
	adw_banner_set_title(self->banner, error);
	adw_banner_set_revealed(self->banner, TRUE);
}

static void update_buttons(GlameApply *self)
{
	const gboolean applies = self->job && self->work->kind == WORK_APPLY;

	if (applies) {
		gtk_widget_grab_focus(self->cancel);
	}
	/* The network of the preview follows the parameters. */
	gtk_widget_set_sensitive(GTK_WIDGET(self->settings), !applies);
	gtk_widget_set_sensitive(GTK_WIDGET(self->loop), !self->job);
	gtk_widget_action_set_enabled(GTK_WIDGET(self), "apply.apply",
				      !self->job);
	gtk_widget_action_set_enabled(GTK_WIDGET(self), "apply.preview",
				      !applies);
	gtk_button_set_label(self->preview, self->job && !applies
			     ? _("_Stop") : _("_Preview"));
	if (!self->job) {
		gtk_progress_bar_set_fraction(self->progress, 0.0);
	}
}

/* Stops what runs, and forgets it. Its network still needs the effect. */
static void drop_job(GlameApply *self)
{
	if (!self->job) {
		return;
	}
	g_signal_handlers_disconnect_by_data(self->job, self);
	glame_job_cancel(self->job);
	self->work->effect = g_steal_pointer(&self->effect);
	self->work = NULL;
	g_clear_object(&self->job);
}

static void drop_effect(GlameApply *self)
{
	drop_job(self);
	filter_delete(g_steal_pointer(&self->effect));
}

static void show_filter(GlameApply *self, plugin_t *plugin)
{
	drop_effect(self);
	if (self->panel) {
		adw_preferences_page_remove(self->settings, self->panel);
		self->panel = NULL;
	}
	self->plugin = plugin;
	if (!(self->effect = filter_instantiate(plugin))) {
		return;
	}

	/* The page can only append. */
	g_object_ref(self->options);
	adw_preferences_page_remove(self->settings, self->options);
	self->panel = ADW_PREFERENCES_GROUP(glame_param_panel_new(
		filter_paramdb(self->effect)));
	adw_preferences_page_add(self->settings, self->panel);
	adw_preferences_page_add(self->settings, self->options);
	g_object_unref(self->options);

	adw_navigation_page_set_title(self->filter_page, plugin_title(plugin));
	gtk_widget_set_visible(self->help,
			       plugin_query(plugin, PLUGIN_GUI_HELP_PATH)
			       != NULL);
	adw_banner_set_revealed(self->banner, FALSE);
	update_buttons(self);
	adw_navigation_view_push(self->view, self->filter_page);
}

static void row_activated(GlameApply *self, GtkListBoxRow *row)
{
	show_filter(self, row_plugin(row));
}

/* Enter takes the first filter that was found. */
static void search_activated(GlameApply *self)
{
	GtkListBoxRow *row;
	int i;

	for (i = 0; (row = gtk_list_box_get_row_at_index(self->list, i)); i++) {
		if (gtk_widget_get_child_visible(GTK_WIDGET(row))) {
			show_filter(self, row_plugin(row));
			return;
		}
	}
}


/* Preview and apply.
 */

static double get_position(gpointer data)
{
	const edit_net_t *net = &((work_t *)data)->net;

	return (double)(edit_net_position(net) - net->start) / net->length;
}

static void free_work(gpointer data)
{
	work_t *work = data;

	edit_net_cleanup(&work->net);
	filter_delete(work->effect);
	g_free(work);
}

static void job_finished(GlameApply *self)
{
	GlameJob *job = g_steal_pointer(&self->job);
	work_t *work = g_steal_pointer(&self->work);
	const GError *error = glame_job_get_error(job);
	gboolean applied = FALSE;
	char *text;

	if (error) {
		if (!g_error_matches(error, G_IO_ERROR,
				     G_IO_ERROR_CANCELLED)) {
			text = g_strdup_printf(_("The filter failed: %s"),
					       error->message);
			show_error(self, text);
			g_free(text);
		}
	} else if (work->kind == WORK_APPLY) {
		applied = edit_net_apply_finish(&work->net,
			adw_switch_row_get_active(self->keep_length)
			? APPLY_KEEP_LENGTH : APPLY_CHANGE_LENGTH) == 0;
		if (!applied) {
			show_error(self, _("Nothing was changed. Maybe there "
					   "is no space left on the disk."));
		}
	}
	g_object_unref(job);

	update_buttons(self);
	if (applied) {
		g_signal_emit(self, applied_signal, 0);
		adw_dialog_close(ADW_DIALOG(self));
	}
}

static edit_net_error_t build_net(GlameApply *self, work_t *work)
{
	if (work->kind == WORK_APPLY) {
		return edit_net_apply(&work->net, self->tracks, self->start,
				      self->length, self->effect);
	}

	return edit_net_preview(&work->net, self->tracks, self->start,
				self->length, self->effect,
				adw_switch_row_get_active(self->loop)
				? EDIT_NET_LOOP : 0);
}

static void start_work(GlameApply *self, work_kind_t kind)
{
	GlameWaveWindow *window = GLAME_WAVE_WINDOW(
		gtk_widget_get_root(GTK_WIDGET(self)));
	edit_net_error_t error;
	work_t *work;

	adw_banner_set_revealed(self->banner, FALSE);
	if (!glame_wave_window_can_run(window)) {
		show_error(self, _("Another window works on this wave. Try "
				   "again when it has finished."));
		return;
	}
	work = g_new0(work_t, 1);
	work->kind = kind;
	error = build_net(self, work);
	if (error != EDIT_NET_OK) {
		free_work(work);
		show_error(self, error == EDIT_NET_NO_OUTPUT
			   ? _("There is no sound system for playback. Choose "
			       "one in the preferences, on the page “Audio”.")
			   : _("The filter does not work with these tracks."));
		return;
	}

	self->work = work;
	self->job = glame_job_new_network(work->net.net, kind == WORK_APPLY
					  ? GLAME_BULK_BUFSIZE
					  : _GLAME_WBUFSIZE,
					  get_position, work, free_work);
	g_object_bind_property(self->job, "fraction", self->progress,
			       "fraction", G_BINDING_DEFAULT);
	g_signal_connect_object(self->job, "finished",
				G_CALLBACK(job_finished), self,
				G_CONNECT_SWAPPED);
	glame_wave_window_run(window, g_object_ref(self->job),
			      kind == WORK_APPLY ? GLAME_RUN_EDIT
						 : GLAME_RUN_READ);
	update_buttons(self);
}

static void preview_action(GtkWidget *widget, const char *name,
			   GVariant *parameter)
{
	GlameApply *self = GLAME_APPLY(widget);

	if (self->job) {
		glame_job_cancel(self->job);
	} else if (self->effect) {
		start_work(self, WORK_PREVIEW);
	}
}

static void apply_action(GtkWidget *widget, const char *name,
			 GVariant *parameter)
{
	GlameApply *self = GLAME_APPLY(widget);

	if (self->effect) {
		start_work(self, WORK_APPLY);
	}
}

static void cancel_action(GtkWidget *widget, const char *name,
			  GVariant *parameter)
{
	adw_dialog_close(ADW_DIALOG(widget));
}


/* Help.
 */

static void help_opened(GObject *launcher, GAsyncResult *result, gpointer data)
{
	GlameApply *self = data;
	GError *error = NULL;
	char *text;

	if (!gtk_uri_launcher_launch_finish(GTK_URI_LAUNCHER(launcher), result,
					    &error)) {
		/* For example "info:glame#Echo" */
		text = g_strdup_printf(
			_("Cannot open %s: %s"),
			gtk_uri_launcher_get_uri(GTK_URI_LAUNCHER(launcher)),
			error->message);
		show_error(self, text);
		g_free(text);
		g_error_free(error);
	}
	g_object_unref(self);
}

static void help_action(GtkWidget *widget, const char *name,
			GVariant *parameter)
{
	GlameApply *self = GLAME_APPLY(widget);
	const char *node = plugin_query(self->plugin, PLUGIN_GUI_HELP_PATH);
	char *uri = g_strconcat("info:glame#", node, NULL);
	GtkUriLauncher *launcher = gtk_uri_launcher_new(uri);

	gtk_uri_launcher_launch(launcher,
				GTK_WINDOW(gtk_widget_get_root(widget)), NULL,
				help_opened, g_object_ref(self));
	g_object_unref(launcher);
	g_free(uri);
}


/* Life cycle.
 */

static void glame_apply_closed(AdwDialog *dialog)
{
	drop_job(GLAME_APPLY(dialog));
}

static void glame_apply_dispose(GObject *object)
{
	GlameApply *self = GLAME_APPLY(object);

	drop_effect(self);
	if (self->tracks) {
		gpsm_item_destroy(g_steal_pointer(&self->tracks));
	}

	G_OBJECT_CLASS(glame_apply_parent_class)->dispose(object);
}

static void glame_apply_class_init(GlameApplyClass *class)
{
	GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(class);

	G_OBJECT_CLASS(class)->dispose = glame_apply_dispose;
	ADW_DIALOG_CLASS(class)->closed = glame_apply_closed;

	applied_signal = g_signal_new("applied", GLAME_TYPE_APPLY,
				      G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
				      G_TYPE_NONE, 0);

	gtk_widget_class_set_template_from_resource(widget_class,
		"/io/github/malespiaut/Glame/glame_apply.ui");
	gtk_widget_class_bind_template_child(widget_class, GlameApply, view);
	gtk_widget_class_bind_template_child(widget_class, GlameApply, search);
	gtk_widget_class_bind_template_child(widget_class, GlameApply, list);
	gtk_widget_class_bind_template_child(widget_class, GlameApply,
					     filter_page);
	gtk_widget_class_bind_template_child(widget_class, GlameApply, banner);
	gtk_widget_class_bind_template_child(widget_class, GlameApply,
					     settings);
	gtk_widget_class_bind_template_child(widget_class, GlameApply,
					     options);
	gtk_widget_class_bind_template_child(widget_class, GlameApply,
					     keep_length);
	gtk_widget_class_bind_template_child(widget_class, GlameApply, loop);
	gtk_widget_class_bind_template_child(widget_class, GlameApply,
					     preview);
	gtk_widget_class_bind_template_child(widget_class, GlameApply,
					     progress);
	gtk_widget_class_bind_template_child(widget_class, GlameApply, cancel);
	gtk_widget_class_bind_template_child(widget_class, GlameApply, help);
	gtk_widget_class_bind_template_callback(widget_class, row_activated);
	gtk_widget_class_bind_template_callback(widget_class,
						search_activated);
	gtk_widget_class_bind_template_callback(widget_class, drop_job);
	gtk_widget_class_bind_template_callback(widget_class,
						adw_dialog_close);

	gtk_widget_class_install_action(widget_class, "apply.preview", NULL,
					preview_action);
	gtk_widget_class_install_action(widget_class, "apply.apply", NULL,
					apply_action);
	gtk_widget_class_install_action(widget_class, "apply.cancel", NULL,
					cancel_action);
	gtk_widget_class_install_action(widget_class, "apply.help", NULL,
					help_action);
}

static void glame_apply_init(GlameApply *self)
{
	gtk_widget_init_template(GTK_WIDGET(self));
	gtk_list_box_set_sort_func(self->list, compare_rows, NULL, NULL);
	gtk_list_box_set_filter_func(self->list, matches_search, self, NULL);
	gtk_list_box_set_header_func(self->list, update_header, NULL, NULL);
	/* "search-changed" comes later, but Enter must not take a filter that
	 * does not match. */
	g_signal_connect_swapped(self->search, "changed",
				 G_CALLBACK(gtk_list_box_invalidate_filter),
				 self->list);
}

GlameApply *glame_apply_new(gpsm_item_t *tracks, long start, long length)
{
	GlameApply *self = g_object_new(GLAME_TYPE_APPLY, NULL);

	self->tracks = tracks;
	self->start = start;
	self->length = length;
	add_filters(self);

	return self;
}
