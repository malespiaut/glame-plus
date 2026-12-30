/*
 * glame_operation.c - the operations on a selection or a whole group
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <math.h>
#include <string.h>
#include <glib/gi18n.h>
#include "glame_channel.h"
#include "glame_help.h"
#include "glame_operation.h"
#include "glame_wave_window.h"
#include "gpsmop.h"

#define MUTED_GAIN -100.0

/* What the rows for the volume can show. The last digit is the step. */
#define FACTOR_DIGITS 5
#define DECIBEL_DIGITS 2

typedef enum {
	NORMALIZE,
	MIXER,
	RESAMPLE,
	NR_DIALOGS,
	NO_DIALOG = NR_DIALOGS
} kind_t;

static const char *const dialog_plugins[NR_DIALOGS] = {
	"normalize", "mixer", "resample"
};

/* The items of the combo boxes in glame_operation.ui */
typedef enum {
	MODE_PEAK,
	MODE_VOLUME,
	MODE_FREQUENCY
} normalize_mode_t;

typedef enum {
	WORK_APPLY,
	WORK_ANALYZE,
	WORK_PREVIEW
} work_kind_t;

struct _GlameOperation {
	AdwDialog parent_instance;

	GtkWidget *cancel;
	AdwBanner *banner;
	AdwPreferencesPage *page;
	GtkButton *preview_button;
	GtkProgressBar *progress;

	AdwPreferencesGroup *normalize_group;
	AdwComboRow *mode;
	AdwSpinRow *factor;
	AdwSpinRow *decibels;
	AdwSpinRow *frequency;
	AdwActionRow *loudness;

	AdwPreferencesGroup *mixer_group;
	AdwComboRow *output;

	AdwPreferencesGroup *resample_group;
	AdwSpinRow *rate;

	kind_t kind;
	gpsm_grp_t *tracks;
	long start, length;
	gboolean possible;
	double level;		/* what factor and decibels show */
	GlameChannel **channels;	/* one for each track */

	GlameJob *job;		/* NULL if nothing runs */
	work_kind_t work;	/* of the job, which owns these: */
	gpsmop_task_t *task;
	gpsmop_preview_t *preview;
};

G_DEFINE_FINAL_TYPE(GlameOperation, glame_operation, ADW_TYPE_DIALOG)

static kind_t find_kind(plugin_t *plugin)
{
	int i = 0;

	while (i < NR_DIALOGS
	       && g_strcmp0(plugin_name(plugin), dialog_plugins[i]) != 0) {
		i++;
	}

	return i;
}

static const char *plugin_title(plugin_t *plugin)
{
	const char *label = plugin_query(plugin, PLUGIN_LABEL);

	return label ? label : plugin_name(plugin);
}

gboolean glame_operation_takes_all(const char *plugin)
{
	return g_str_equal(plugin, dialog_plugins[RESAMPLE]);
}


/* The menu.
 */

static int compare_plugins(gconstpointer a, gconstpointer b)
{
	return g_ascii_strcasecmp(plugin_title(*(plugin_t **)a),
				  plugin_title(*(plugin_t **)b));
}

/* Returns the title with an access key that is not in keys, and adds it there.
 * Other underscores of the title stay visible. */
static char *menu_label(plugin_t *plugin, GString *keys)
{
	const char *title = plugin_title(plugin);
	GString *label = g_string_new(NULL);
	gboolean has_key = FALSE;

	for (; *title; title++) {
		const char key = g_ascii_tolower(*title);

		if (*title == '_') {
			g_string_append_c(label, '_');
		} else if (!has_key && g_ascii_isalnum(key)
			   && !strchr(keys->str, key)) {
			g_string_append_c(label, '_');
			g_string_append_c(keys, key);
			has_key = TRUE;
		}
		g_string_append_c(label, *title);
	}
	if (find_kind(plugin) != NO_DIALOG) {
		g_string_append(label, "…");
	}

	return g_string_free(label, FALSE);
}

void glame_operation_fill_menu(GMenu *menu, const char *action)
{
	GPtrArray *plugins = g_ptr_array_new();
	GString *keys = g_string_new(NULL);
	plugin_t *plugin = NULL;
	guint i;

	while ((plugin = plugin_next(plugin))) {
		if (find_kind(plugin) != NO_DIALOG
		    || plugin_query(plugin, PLUGIN_GPSMOP)) {
			g_ptr_array_add(plugins, plugin);
		}
	}
	g_ptr_array_sort(plugins, compare_plugins);

	g_menu_remove_all(menu);
	for (i = 0; i < plugins->len; i++) {
		char *label;
		GMenuItem *item;

		plugin = g_ptr_array_index(plugins, i);
		label = menu_label(plugin, keys);
		item = g_menu_item_new(label, NULL);
		g_menu_item_set_action_and_target(item, action, "s",
						  plugin_name(plugin));
		g_menu_append_item(menu, item);
		g_object_unref(item);
		g_free(label);
	}
	g_string_free(keys, TRUE);
	g_ptr_array_unref(plugins);
}


/* Jobs.
 */

static gboolean run_task(glame_task_t *job, gpointer task, GError **error)
{
	/* The last part may have finished after the user has cancelled. */
	return gpsmop_task_run(task, glame_task_progress, job) == 0
		&& !glame_task_progress(1.0, job);
}

static void free_task(gpointer task)
{
	gpsmop_task_free(task);
}

static double get_position(gpointer preview)
{
	return gpsmop_preview_position(preview);
}

static void free_preview(gpointer preview)
{
	gpsmop_preview_free(preview);
}

/* Returns the wave editor with the widget, or NULL. */
static GlameWaveWindow *get_owner(GtkWidget *widget)
{
	GtkRoot *root = gtk_widget_get_root(widget);

	return GLAME_IS_WAVE_WINDOW(root) ? GLAME_WAVE_WINDOW(root) : NULL;
}

static long get_length(gpsm_grp_t *tracks, long length)
{
	return length == GLAME_WHOLE_ITEM ? gpsm_item_hsize(tracks) : length;
}

static const char *busy_text(void)
{
	return _("Something else works on these tracks. Try again when it has "
		 "finished.");
}

static const char *failed_text(void)
{
	return _("Nothing was changed. Maybe there is no space left on the "
		 "disk.");
}


/* Operations without a dialog. A small one shows the progress, if there is no
 * wave editor for this and if it takes a while.
 */

#define PATIENCE 300		/* in milliseconds */

typedef struct {
	GtkWidget *parent;	/* weak, or its window would never go */
	char *title;
	gpsm_grp_t *tracks;
	gpsmop_task_t *task;	/* belongs to the job */
	GlameJob *job;
	AdwDialog *dialog;	/* or NULL */
	guint show_id;
} direct_t;

static void show_message(GtkWidget *parent, const char *title,
			 const char *body)
{
	AdwDialog *dialog = adw_alert_dialog_new(NULL, body);

	adw_alert_dialog_format_heading(ADW_ALERT_DIALOG(dialog),
					_("Cannot Apply “%s”"), title);
	adw_alert_dialog_add_response(ADW_ALERT_DIALOG(dialog), "close",
				      _("_Close"));
	adw_dialog_present(dialog, parent);
}

/* The window may be closed while the job stops. */
static gboolean can_show(direct_t *direct)
{
	return direct->parent && gtk_widget_get_mapped(direct->parent);
}

static gboolean show_progress(gpointer data)
{
	direct_t *direct = data;
	GtkWidget *bar;
	AdwDialog *dialog;

	direct->show_id = 0;
	if (!can_show(direct)) {
		return G_SOURCE_REMOVE;
	}
	bar = gtk_progress_bar_new();
	dialog = adw_alert_dialog_new(direct->title, NULL);
	direct->dialog = dialog;
	gtk_accessible_update_property(GTK_ACCESSIBLE(bar),
				       GTK_ACCESSIBLE_PROPERTY_LABEL,
				       _("Progress"), -1);
	g_object_bind_property(direct->job, "fraction", bar, "fraction",
			       G_BINDING_SYNC_CREATE);
	adw_alert_dialog_set_extra_child(ADW_ALERT_DIALOG(dialog), bar);
	adw_alert_dialog_add_response(ADW_ALERT_DIALOG(dialog), "cancel",
				      _("_Cancel"));
	adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog),
					    "cancel");
	g_object_add_weak_pointer(G_OBJECT(dialog),
				  (gpointer *)&direct->dialog);
	g_signal_connect_object(dialog, "response",
				G_CALLBACK(glame_job_cancel), direct->job,
				G_CONNECT_SWAPPED);
	adw_dialog_present(dialog, direct->parent);

	return G_SOURCE_REMOVE;
}

static void direct_finished(GlameJob *job, direct_t *direct)
{
	const GError *error = glame_job_get_error(job);

	g_clear_handle_id(&direct->show_id, g_source_remove);
	if (direct->dialog) {
		AdwDialog *dialog = direct->dialog;

		g_clear_weak_pointer(&direct->dialog);
		g_signal_handlers_disconnect_by_data(dialog, job);
		adw_dialog_force_close(dialog);
	}
	if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
		/* As the user wants it. */
	} else if (error || gpsmop_task_commit(direct->task) == -1) {
		if (can_show(direct)) {
			show_message(direct->parent, direct->title,
				     failed_text());
		}
	} else {
		glame_wave_window_changed(direct->tracks);
	}

	gpsm_item_destroy((gpsm_item_t *)direct->tracks);
	g_clear_weak_pointer(&direct->parent);
	g_free(direct->title);
	g_free(direct);
}

/* Takes the tracks. */
static void start_direct(GtkWidget *parent, plugin_t *plugin,
			 gpsm_grp_t *tracks, long start, long length)
{
	GlameWaveWindow *owner = get_owner(parent);
	const gboolean busy = !glame_wave_window_can_use(tracks);
	gpsmop_task_t *task = busy ? NULL : gpsmop_plugin_task(plugin,
		(gpsm_item_t *)tracks, start, get_length(tracks, length));
	direct_t *direct;

	if (!task) {
		show_message(parent, plugin_title(plugin),
			     busy ? busy_text() : failed_text());
		gpsm_item_destroy((gpsm_item_t *)tracks);
		return;
	}
	direct = g_new0(direct_t, 1);
	g_set_weak_pointer(&direct->parent, parent);
	direct->title = g_strdup(plugin_title(plugin));
	direct->tracks = tracks;
	direct->task = task;
	direct->job = glame_job_new(run_task, task, free_task);
	g_signal_connect(direct->job, "finished", G_CALLBACK(direct_finished),
			 direct);
	/* The project closes after the window. */
	g_signal_connect_object(gtk_widget_get_root(parent), "destroy",
				G_CALLBACK(glame_job_cancel), direct->job,
				G_CONNECT_SWAPPED);
	if (!owner) {
		direct->show_id = g_timeout_add(PATIENCE, show_progress,
						direct);
	}
	glame_wave_window_use(tracks, owner, direct->job, GLAME_RUN_EDIT);
}


/* The dialog.
 */

static void show_error(GlameOperation *self, const char *error)
{
	adw_banner_set_title(self->banner, error);
	adw_banner_set_revealed(self->banner, TRUE);
	/* Screen readers do not notice a banner. */
	gtk_accessible_announce(GTK_ACCESSIBLE(self), error,
				GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_MEDIUM);
}

static void update_buttons(GlameOperation *self)
{
	const gboolean previews = self->job && self->work == WORK_PREVIEW;
	const gboolean busy = self->job && !previews;
	GtkWidget *widget = GTK_WIDGET(self);

	if (busy) {
		gtk_widget_grab_focus(self->cancel);
	}
	/* The preview follows the values. */
	gtk_widget_set_sensitive(GTK_WIDGET(self->page), !busy);
	gtk_widget_action_set_enabled(widget, "operation.apply",
				      self->possible && !self->job);
	gtk_widget_action_set_enabled(widget, "operation.analyze",
				      !self->job);
	gtk_widget_action_set_enabled(widget, "operation.preview",
				      self->possible && !busy);
	gtk_button_set_label(self->preview_button,
			     previews ? _("_Stop") : _("_Preview"));
	gtk_progress_bar_set_show_text(self->progress, previews);
	if (!self->job) {
		gtk_progress_bar_set_fraction(self->progress, 0.0);
	}
}

/* Shows the time of a preview. */
static void fraction_changed(GlameOperation *self)
{
	const int rate = gpsm_group_common_samplerate(self->tracks);
	long samples = get_length(self->tracks, self->length);
	long seconds;
	char *text;

	if (!self->job || self->work != WORK_PREVIEW) {
		return;
	}
	samples = MIN(samples, gpsm_item_hsize(self->tracks) - self->start);
	seconds = gtk_progress_bar_get_fraction(self->progress)
		* samples / rate;
	text = g_strdup_printf("%li:%02li", seconds / 60, seconds % 60);
	gtk_progress_bar_set_text(self->progress, text);
	g_free(text);
}

/* Stops what runs, and forgets it. */
static void drop_job(GlameOperation *self)
{
	if (self->job) {
		g_signal_handlers_disconnect_by_data(self->job, self);
		glame_job_cancel(self->job);
		g_clear_object(&self->job);
	}
}


/* Normalize.
 */

static normalize_mode_t get_mode(GlameOperation *self)
{
	return adw_combo_row_get_selected(self->mode);
}

/* As gpsmop_normalize() wants it. */
static long get_frequency(GlameOperation *self)
{
	return get_mode(self) == MODE_FREQUENCY
		? lround(adw_spin_row_get_value(self->frequency)) : 0;
}

static void clear_loudness(GlameOperation *self)
{
	adw_action_row_set_subtitle(self->loudness, "");
}

static void mode_changed(GlameOperation *self)
{
	const normalize_mode_t mode = get_mode(self);

	gtk_widget_set_sensitive(GTK_WIDGET(self->factor), mode != MODE_PEAK);
	gtk_widget_set_sensitive(GTK_WIDGET(self->decibels),
				 mode != MODE_PEAK);
	gtk_widget_set_sensitive(GTK_WIDGET(self->frequency),
				 mode == MODE_FREQUENCY);
	clear_loudness(self);
}

/* A row loses digits when it leaves the focus. That is not a change. */
static gboolean is_shown(AdwSpinRow *row, double value, int digits)
{
	return fabs(adw_spin_row_get_value(row) - value)
		<= 0.51 * pow(10.0, -digits);
}

static void show_level(GlameOperation *self)
{
	const double decibels = 20.0 * log10(self->level);

	if (!is_shown(self->factor, self->level, FACTOR_DIGITS)) {
		adw_spin_row_set_value(self->factor, self->level);
	}
	if (!is_shown(self->decibels, decibels, DECIBEL_DIGITS)) {
		adw_spin_row_set_value(self->decibels, decibels);
	}
}

static void factor_changed(GlameOperation *self)
{
	if (!is_shown(self->factor, self->level, FACTOR_DIGITS)) {
		self->level = adw_spin_row_get_value(self->factor);
		show_level(self);
	}
}

static void decibels_changed(GlameOperation *self)
{
	if (!is_shown(self->decibels, 20.0 * log10(self->level),
		      DECIBEL_DIGITS)) {
		self->level = pow(10.0, adw_spin_row_get_value(self->decibels)
				  / 20.0);
		show_level(self);
	}
}

static char *loudness_text(gpsm_item_t *track, double loudness)
{
	char *decibels = loudness > 0.0
		? g_strdup_printf(_("%.2f dB"), 20.0 * log10(loudness))
		: g_strdup(_("silence"));
	/* For example "left: 0.50000 (-6.02 dB)" */
	char *text = g_strdup_printf(_("%s: %.5f (%s)"),
				     gpsm_item_label(track), loudness,
				     decibels);

	g_free(decibels);

	return text;
}

/* One line for each track, and one for the loudest. */
static void show_loudness(GlameOperation *self)
{
	const double *loudness = gpsmop_loudness(self->task);
	GString *text = g_string_new(NULL);
	gpsm_item_t *track, *loudest = NULL;
	double highest = 0.0;
	char *line;
	int i = 0;

	gpsm_grp_foreach_item(self->tracks, track) {
		line = loudness_text(track, loudness[i]);
		g_string_append_printf(text, "%s\n", line);
		g_free(line);
		if (!loudest || loudness[i] > highest) {
			loudest = track;
			highest = loudness[i];
		}
		i++;
	}
	g_string_append_printf(text, _("Loudest: %s"),
			       gpsm_item_label(loudest));
	adw_action_row_set_subtitle(self->loudness, text->str);
	g_string_free(text, TRUE);
}


/* The mixer.
 */

/* Free it after use. If a track is solo, only such tracks sound. */
static gpsmop_channel_t *get_channels(GlameOperation *self)
{
	const int nr = gpsm_grp_nritems(self->tracks);
	gpsmop_channel_t *channels = g_new(gpsmop_channel_t, nr);
	gboolean has_solo = FALSE;
	int i;

	for (i = 0; i < nr; i++) {
		has_solo = has_solo
			|| glame_channel_is_solo(self->channels[i]);
	}
	for (i = 0; i < nr; i++) {
		channels[i] = glame_channel_get(self->channels[i]);
		if (has_solo ? !glame_channel_is_solo(self->channels[i])
			     : glame_channel_is_mute(self->channels[i])) {
			channels[i].gain = MUTED_GAIN;
		}
	}

	return channels;
}

static void channel_changed(GlameOperation *self)
{
	gpsmop_channel_t *channels;

	if (self->job && self->work == WORK_PREVIEW) {
		channels = get_channels(self);
		gpsmop_preview_update(self->preview, channels);
		g_free(channels);
	}
}

static void add_channels(GlameOperation *self)
{
	gpsm_item_t *track;
	int i = 0;

	self->channels = g_new(GlameChannel *, gpsm_grp_nritems(self->tracks));
	gpsm_grp_foreach_item(self->tracks, track) {
		GlameChannel *channel = glame_channel_new(
			(gpsm_swfile_t *)track);

		g_signal_connect_object(channel, "changed",
					G_CALLBACK(channel_changed), self,
					G_CONNECT_SWAPPED);
		adw_preferences_page_add(self->page,
					 ADW_PREFERENCES_GROUP(channel));
		self->channels[i++] = channel;
	}
}


/* Apply, analyze and preview.
 */

static gpsmop_task_t *new_task(GlameOperation *self, work_kind_t work)
{
	gpsm_item_t *item = (gpsm_item_t *)self->tracks;
	const long length = get_length(self->tracks, self->length);
	const double level = get_mode(self) == MODE_PEAK ? 1.0 : self->level;
	gpsmop_channel_t *channels;
	gpsmop_task_t *task;

	if (work == WORK_ANALYZE) {
		return gpsmop_measure_task(item, self->start, length,
					   get_frequency(self));
	}
	if (self->kind == NORMALIZE) {
		return gpsmop_normalize_task(item, self->start, length, level,
					     get_frequency(self));
	}
	if (self->kind == RESAMPLE) {
		return gpsmop_resample_task(item,
			lround(adw_spin_row_get_value(self->rate)));
	}
	channels = get_channels(self);
	task = gpsmop_mix_task(item, self->start, length,
			       adw_combo_row_get_selected(self->output) == 0
			       ? GPSMOP_STEREO : GPSMOP_MONO, channels,
			       gpsm_grp_nritems(self->tracks));
	g_free(channels);

	return task;
}

static gpsmop_preview_t *new_preview(GlameOperation *self)
{
	gpsmop_channel_t *channels = get_channels(self);
	gpsmop_preview_t *preview = gpsmop_preview_new(
		(gpsm_item_t *)self->tracks, self->start,
		get_length(self->tracks, self->length), channels,
		gpsm_grp_nritems(self->tracks));

	g_free(channels);

	return preview;
}

static void job_finished(GlameOperation *self)
{
	GlameJob *job = g_steal_pointer(&self->job);
	const GError *error = glame_job_get_error(job);
	gboolean applied = FALSE;

	if (!error && self->work == WORK_APPLY) {
		applied = gpsmop_task_commit(self->task) == 0;
	} else if (!error && self->work == WORK_ANALYZE) {
		show_loudness(self);
	}
	if (error && self->work == WORK_PREVIEW) {
		if (!g_error_matches(error, G_IO_ERROR,
				     G_IO_ERROR_CANCELLED)) {
			show_error(self, error->message);
		}
	} else if (error || (self->work == WORK_APPLY && !applied)) {
		show_error(self, failed_text());
	}
	g_object_unref(job);

	update_buttons(self);
	if (applied) {
		/* A mix is new, and leaves the tracks as they are. */
		if (self->kind != MIXER) {
			glame_wave_window_changed(self->tracks);
		}
		adw_dialog_close(ADW_DIALOG(self));
	}
}

static GlameJob *new_job(GlameOperation *self, work_kind_t work)
{
	if (work == WORK_PREVIEW) {
		self->preview = new_preview(self);
		return !self->preview ? NULL : glame_job_new_network(
			gpsmop_preview_net(self->preview), _GLAME_WBUFSIZE,
			get_position, self->preview, free_preview);
	}
	self->task = new_task(self, work);

	return self->task ? glame_job_new(run_task, self->task, free_task)
		: NULL;
}

static void start_work(GlameOperation *self, work_kind_t work)
{
	const gboolean edits = work == WORK_APPLY && self->kind != MIXER;

	/* The user may not have left the text field yet. */
	adw_spin_row_update(self->factor);
	adw_spin_row_update(self->decibels);
	adw_spin_row_update(self->frequency);
	adw_spin_row_update(self->rate);
	adw_banner_set_revealed(self->banner, FALSE);
	if (!glame_wave_window_can_use(self->tracks)) {
		show_error(self, busy_text());
		return;
	}
	if (!(self->job = new_job(self, work))) {
		show_error(self, work == WORK_PREVIEW
			   ? _("Cannot play. Maybe there is no sound system "
			       "for playback. Choose one in the preferences, "
			       "on the page “Audio”.")
			   : failed_text());
		return;
	}
	self->work = work;
	g_object_bind_property(self->job, "fraction", self->progress,
			       "fraction", G_BINDING_DEFAULT);
	g_signal_connect_object(self->job, "finished",
				G_CALLBACK(job_finished), self,
				G_CONNECT_SWAPPED);
	glame_wave_window_use(self->tracks, get_owner(GTK_WIDGET(self)),
			      g_object_ref(self->job),
			      edits ? GLAME_RUN_EDIT : GLAME_RUN_READ);
	update_buttons(self);
	fraction_changed(self);
}

static void run_action(GtkWidget *widget, const char *name,
		       GVariant *parameter)
{
	GlameOperation *self = GLAME_OPERATION(widget);

	if (g_str_equal(name, "operation.apply")) {
		start_work(self, WORK_APPLY);
	} else if (g_str_equal(name, "operation.analyze")) {
		start_work(self, WORK_ANALYZE);
	} else if (self->job) {
		glame_job_cancel(self->job);
	} else {
		start_work(self, WORK_PREVIEW);
	}
}

static void cancel_action(GtkWidget *widget, const char *name,
			  GVariant *parameter)
{
	adw_dialog_close(ADW_DIALOG(widget));
}

static void help_action(GtkWidget *widget, const char *name,
			GVariant *parameter)
{
	plugin_t *plugin = plugin_get(
		dialog_plugins[GLAME_OPERATION(widget)->kind]);

	glame_help_open(widget, plugin_query(plugin, PLUGIN_GUI_HELP_PATH));
}


/* Life cycle.
 */

static void glame_operation_closed(AdwDialog *dialog)
{
	drop_job(GLAME_OPERATION(dialog));
}

static void glame_operation_dispose(GObject *object)
{
	GlameOperation *self = GLAME_OPERATION(object);

	drop_job(self);
	g_clear_pointer(&self->channels, g_free);
	if (self->tracks) {
		gpsm_item_destroy(
			(gpsm_item_t *)g_steal_pointer(&self->tracks));
	}

	G_OBJECT_CLASS(glame_operation_parent_class)->dispose(object);
}

static void glame_operation_class_init(GlameOperationClass *class)
{
	static const char *const actions[] = {
		"operation.apply", "operation.analyze", "operation.preview"
	};
	GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(class);
	guint i;

	G_OBJECT_CLASS(class)->dispose = glame_operation_dispose;
	ADW_DIALOG_CLASS(class)->closed = glame_operation_closed;

	gtk_widget_class_set_template_from_resource(widget_class,
		"/io/github/malespiaut/Glame/glame_operation.ui");
	gtk_widget_class_bind_template_child(widget_class, GlameOperation,
					     cancel);
	gtk_widget_class_bind_template_child(widget_class, GlameOperation,
					     banner);
	gtk_widget_class_bind_template_child(widget_class, GlameOperation,
					     page);
	gtk_widget_class_bind_template_child(widget_class, GlameOperation,
					     preview_button);
	gtk_widget_class_bind_template_child(widget_class, GlameOperation,
					     progress);
	gtk_widget_class_bind_template_child(widget_class, GlameOperation,
					     normalize_group);
	gtk_widget_class_bind_template_child(widget_class, GlameOperation,
					     mode);
	gtk_widget_class_bind_template_child(widget_class, GlameOperation,
					     factor);
	gtk_widget_class_bind_template_child(widget_class, GlameOperation,
					     decibels);
	gtk_widget_class_bind_template_child(widget_class, GlameOperation,
					     frequency);
	gtk_widget_class_bind_template_child(widget_class, GlameOperation,
					     loudness);
	gtk_widget_class_bind_template_child(widget_class, GlameOperation,
					     mixer_group);
	gtk_widget_class_bind_template_child(widget_class, GlameOperation,
					     output);
	gtk_widget_class_bind_template_child(widget_class, GlameOperation,
					     resample_group);
	gtk_widget_class_bind_template_child(widget_class, GlameOperation,
					     rate);
	gtk_widget_class_bind_template_callback(widget_class, mode_changed);
	gtk_widget_class_bind_template_callback(widget_class, factor_changed);
	gtk_widget_class_bind_template_callback(widget_class,
						decibels_changed);
	gtk_widget_class_bind_template_callback(widget_class, clear_loudness);
	gtk_widget_class_bind_template_callback(widget_class,
						fraction_changed);

	for (i = 0; i < G_N_ELEMENTS(actions); i++) {
		gtk_widget_class_install_action(widget_class, actions[i], NULL,
						run_action);
	}
	gtk_widget_class_install_action(widget_class, "operation.cancel", NULL,
					cancel_action);
	gtk_widget_class_install_action(widget_class, "operation.help", NULL,
					help_action);
	gtk_widget_class_add_binding_action(widget_class, GDK_KEY_F1, 0,
					    "operation.help", NULL);
}

static void glame_operation_init(GlameOperation *self)
{
	self->level = 1.0;
	gtk_widget_init_template(GTK_WIDGET(self));
	adw_spin_row_set_range(self->rate, GPSMOP_MIN_RATE, GPSMOP_MAX_RATE);
	mode_changed(self);
}

/* Tells the user if the operation cannot work with these tracks. */
static void check_possible(GlameOperation *self)
{
	self->possible = FALSE;
	if (self->kind == RESAMPLE
	    && !plugin_query(plugin_get("Resample"), PLUGIN_FILTER)) {
		show_error(self, _("The plugin Resample is missing, it needs "
				   "FFTW 2"));
	} else if (self->kind == MIXER
		   && gpsm_group_common_samplerate(self->tracks) == -1) {
		show_error(self, _("The tracks have different sample rates. "
				   "Resample them first."));
	} else {
		self->possible = TRUE;
	}
}

/* Takes the tracks. */
static GtkWidget *new_dialog(plugin_t *plugin, gpsm_grp_t *tracks, long start,
			     long length)
{
	GlameOperation *self = g_object_new(GLAME_TYPE_OPERATION, "title",
					    plugin_title(plugin), NULL);

	self->kind = find_kind(plugin);
	self->tracks = tracks;
	self->start = start;
	self->length = length;
	gtk_widget_set_visible(GTK_WIDGET(self->normalize_group),
			       self->kind == NORMALIZE);
	gtk_widget_set_visible(GTK_WIDGET(self->mixer_group),
			       self->kind == MIXER);
	gtk_widget_set_visible(GTK_WIDGET(self->preview_button),
			       self->kind == MIXER);
	gtk_widget_set_visible(GTK_WIDGET(self->resample_group),
			       self->kind == RESAMPLE);
	if (self->kind == MIXER) {
		add_channels(self);
	}
	adw_spin_row_set_value(self->rate,
			       gpsm_swfile_samplerate(gpsm_grp_first(tracks)));
	check_possible(self);
	update_buttons(self);

	return GTK_WIDGET(self);
}

void glame_operation_start(GtkWidget *parent, const char *name,
			   gpsm_item_t *item, long start, long length)
{
	plugin_t *plugin = plugin_get(name);
	gpsm_grp_t *tracks = gpsm_collect_swfiles(item);

	if (!tracks) {
		return;
	}
	/* The mixer names its result after them. */
	gpsm_item_set_label((gpsm_item_t *)tracks, gpsm_item_label(item));
	if (find_kind(plugin) == NO_DIALOG) {
		start_direct(parent, plugin, tracks, start, length);
	} else {
		adw_dialog_present(ADW_DIALOG(new_dialog(plugin, tracks, start,
							 length)), parent);
	}
}
