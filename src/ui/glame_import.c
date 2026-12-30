/*
 * glame_import.c - the import dialog
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <glib/gi18n.h>
#include "glame_import.h"
#include "glame_help.h"
#include "glame_job.h"
#include "glplugin.h"
#include "gpsmop.h"
#include "import.h"

typedef enum {
	FILE_NEW,		/* nothing is known about it */
	FILE_READY,		/* for the import */
	FILE_IMPORTED,
	FILE_FAILED
} file_state_t;

typedef struct {
	char *path;
	file_state_t state;
	AdwActionRow *row;
	GtkImage *icon;
	/* What the row shows, or NULL */
	char *info;
	char *level;
	char *problem;		/* an error, or a warning after the import */
} import_file_t;

/* Runs for one file after the other. */
typedef enum {
	WORK_INFO,
	WORK_LEVEL,
	WORK_IMPORT
} work_t;

/* What a job gets and returns. */
typedef struct {
	work_t work;
	char *path;
	int rate;		/* or 0 to keep it */
	import_level_t level;

	import_info_t info;
	import_stats_t stats;
	gpsm_grp_t *grp;	/* destroyed with the request, if not taken */
	const char *warning;
} request_t;

struct _GlameImport {
	AdwDialog parent_instance;

	GtkWidget *cancel_button;
	GtkWidget *import_button;
	AdwPreferencesGroup *files_group;
	GtkWidget *options;
	AdwExpanderRow *resample;
	AdwSpinRow *rate;
	AdwSwitchRow *normalize;
	GtkProgressBar *progress;

	GlameItem *target;
	GPtrArray *files;

	GlameJob *job;		/* NULL if nothing runs */
	request_t *request;	/* of the job */
	work_t work;
	guint position;		/* of the file of the job */
	guint done, total;	/* files of this work */
	gboolean cancelled;
};

G_DEFINE_FINAL_TYPE(GlameImport, glame_import, ADW_TYPE_DIALOG)


/* Files and their rows.
 */

static void free_file(gpointer data)
{
	import_file_t *file = data;

	g_free(file->path);
	g_free(file->info);
	g_free(file->level);
	g_free(file->problem);
	g_free(file);
}

static void append_line(GString *text, const char *line)
{
	if (line) {
		g_string_append_printf(text, "%s%s", text->len ? "\n" : "",
				       line);
	}
}

static void update_row(import_file_t *file)
{
	GString *text = g_string_new(NULL);

	append_line(text, file->info);
	append_line(text, file->level);
	append_line(text, file->problem);
	adw_action_row_set_subtitle(file->row, text->str);
	/* GTK 4.24 does not take the description from the subtitle. */
	gtk_accessible_reset_relation(GTK_ACCESSIBLE(file->row),
				      GTK_ACCESSIBLE_RELATION_DESCRIBED_BY);
	gtk_accessible_update_property(GTK_ACCESSIBLE(file->row),
				       GTK_ACCESSIBLE_PROPERTY_DESCRIPTION,
				       text->str, -1);
	g_string_free(text, TRUE);
	if (file->problem) {
		gtk_accessible_announce(GTK_ACCESSIBLE(file->row),
			file->problem,
			GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_MEDIUM);
	}

	if (file->state == FILE_FAILED) {
		gtk_image_set_from_icon_name(file->icon,
					     "dialog-error-symbolic");
		gtk_widget_add_css_class(GTK_WIDGET(file->icon), "error");
	} else if (file->problem) {
		gtk_image_set_from_icon_name(file->icon,
					     "dialog-warning-symbolic");
		gtk_widget_add_css_class(GTK_WIDGET(file->icon), "warning");
	} else if (file->state == FILE_IMPORTED) {
		gtk_image_set_from_icon_name(file->icon,
					     "object-select-symbolic");
		gtk_widget_set_tooltip_text(GTK_WIDGET(file->icon),
					    _("Imported"));
	}
}

static void set_failed(import_file_t *file, const char *reason)
{
	file->state = FILE_FAILED;
	g_free(file->problem);
	file->problem = g_strdup(reason);
}

static void set_info(import_file_t *file, const import_info_t *info)
{
	char *channels = g_strdup_printf(ngettext("%i channel", "%i channels",
						  info->channels),
					 info->channels);
	char *duration = info->frames == 0 ? g_strdup(_("unknown duration"))
		: g_strdup_printf(_("%.1f s"),
				  (double)info->frames / info->rate);

	file->state = FILE_READY;
	file->info = g_strdup_printf(_("%s, %i Hz, %s, %s"), info->format,
				     info->rate, channels, duration);
	g_free(channels);
	g_free(duration);
}

static void set_level(import_file_t *file, const import_stats_t *stats)
{
	g_free(file->level);
	file->level = g_strdup_printf(_("RMS %.4f, DC offset %.4f"),
				      stats->rms, stats->dc_offset);
}

static void add_file(GlameImport *self, GFile *location)
{
	import_file_t *file = g_new0(import_file_t, 1);
	char *path = g_file_get_path(location);
	char *name = path ? g_filename_display_basename(path)
		: g_file_get_parse_name(location);

	file->path = path;
	file->row = ADW_ACTION_ROW(adw_action_row_new());
	adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(file->row),
					   FALSE);
	adw_preferences_row_set_title(ADW_PREFERENCES_ROW(file->row), name);
	file->icon = GTK_IMAGE(gtk_image_new());
	adw_action_row_add_suffix(file->row, GTK_WIDGET(file->icon));
	adw_preferences_group_add(self->files_group, GTK_WIDGET(file->row));
	g_ptr_array_add(self->files, file);
	g_free(name);

	if (!path) {
		set_failed(file, _("Only files on this computer can be "
				   "imported"));
		update_row(file);
	}
}


/* The engine functions, in a job.
 */

static void free_request(gpointer data)
{
	request_t *request = data;

	gpsm_item_destroy((gpsm_item_t *)request->grp);
	g_free(request->path);
	g_free(request);
}

/* In the thread of the job. */
static gboolean job_func(glame_task_t *task, gpointer data, GError **error)
{
	request_t *request = data;
	const char *message = NULL;
	gboolean success = FALSE;

	switch (request->work) {
	case WORK_INFO:
		success = import_get_info(request->path, &request->info,
					  &message) == 0;
		break;
	case WORK_LEVEL:
		success = import_get_stats(request->path, &request->stats,
					   glame_task_progress, task,
					   &message) == 0;
		break;
	case WORK_IMPORT:
		request->grp = import_file(request->path, request->rate,
					   request->level, glame_task_progress,
					   task, &message);
		success = request->grp != NULL;
	}

	if (success) {
		request->warning = message;
	} else if (message) {
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
				    message);
	}

	return success;
}

/* Adds a project below the others, but above the special groups: these need the
 * free rows below them to grow. Returns 0 or -1, like the functions of gpsm. */
static int insert_project(gpsm_item_t *project)
{
	long vpos = 0, special = LONG_MAX;
	gpsm_item_t *item;

	gpsm_grp_foreach_item(gpsm_root(), item) {
		if (gpsm_item_is_special(item)) {
			special = MIN(special, gpsm_item_vposition(item));
		} else {
			/* An empty group also needs a row. */
			vpos = MAX(vpos, gpsm_item_vposition(item)
				   + MAX(1, gpsm_item_vsize(item)));
		}
	}

	/* Inserting would move the special groups, so only do it if one of
	 * them is in the way. */
	if (vpos + gpsm_item_vsize(project) <= special) {
		return gpsm_item_place(gpsm_root(), project, 0, vpos);
	}

	return gpsm_vbox_insert(gpsm_root(), project, 0, vpos);
}

/* Inserts at the end. Returns 0 or -1, like the functions of gpsm. */
static int insert_group(gpsm_grp_t *target, gpsm_item_t *item)
{
	if (target == gpsm_root()) {
		return insert_project(item);
	}
	if (gpsm_grp_is_vbox(target)) {
		return gpsm_vbox_insert(target, item, 0,
					gpsm_item_vsize(target));
	}
	if (gpsm_grp_is_hbox(target)) {
		return gpsm_hbox_insert(target, item,
					gpsm_item_hsize(target), 0);
	}

	return gpsm_grp_add_below(target, item);
}

static void take_group(GlameImport *self, import_file_t *file)
{
	gpsm_item_t *target = glame_item_get_gpsm(self->target);

	if (!target) {
		set_failed(file, _("The group for the import is gone"));
		return;
	}
	if (insert_group((gpsm_grp_t *)target,
			 (gpsm_item_t *)self->request->grp) == -1) {
		set_failed(file, _("There is no place for it in the group"));
		return;
	}
	self->request->grp = NULL;
	file->state = FILE_IMPORTED;
	file->problem = g_strdup(self->request->warning);
}


/* Work on all files.
 */

static guint count_files(GlameImport *self, file_state_t state)
{
	guint i, count = 0;

	for (i = 0; i < self->files->len; i++) {
		import_file_t *file = g_ptr_array_index(self->files, i);

		count += file->state == state;
	}

	return count;
}

static gboolean all_imported(GlameImport *self)
{
	guint i;

	for (i = 0; i < self->files->len; i++) {
		import_file_t *file = g_ptr_array_index(self->files, i);

		if (file->state != FILE_IMPORTED || file->problem) {
			return FALSE;
		}
	}

	return TRUE;
}

static void update_progress(GlameImport *self)
{
	double fraction = self->job ? glame_job_get_fraction(self->job) : 0.0;

	gtk_progress_bar_set_fraction(self->progress,
		(self->done + fraction) / MAX(self->total, 1));
}

static void update_buttons(GlameImport *self)
{
	gboolean busy = self->job != NULL;
	gboolean ready = !busy && count_files(self, FILE_READY) > 0;

	gtk_widget_action_set_enabled(GTK_WIDGET(self), "import.start", ready);
	gtk_widget_action_set_enabled(GTK_WIDGET(self), "import.measure",
				      ready);
	gtk_widget_set_sensitive(self->options, !busy);
	gtk_widget_set_visible(GTK_WIDGET(self->progress), busy);
	gtk_button_set_label(GTK_BUTTON(self->cancel_button),
			     busy || ready ? _("_Cancel") : _("_Close"));
	/* While work runs that can be cancelled, closing does that. */
	adw_dialog_set_can_close(ADW_DIALOG(self),
				 !busy || self->work == WORK_INFO);
}

static void job_finished(GlameImport *self, GlameJob *job);

/* Starts a job for the file at the position or the next one that needs it. */
static void continue_work(GlameImport *self)
{
	file_state_t state = self->work == WORK_INFO ? FILE_NEW : FILE_READY;
	import_file_t *file = NULL;
	request_t *request;

	for (; self->position < self->files->len; self->position++) {
		file = g_ptr_array_index(self->files, self->position);
		if (file->state == state) {
			break;
		}
	}
	if (self->cancelled || self->position == self->files->len) {
		update_buttons(self);
		if (self->work == WORK_IMPORT && all_imported(self)) {
			adw_dialog_close(ADW_DIALOG(self));
		}
		return;
	}

	request = g_new0(request_t, 1);
	request->work = self->work;
	request->path = g_strdup(file->path);
	if (adw_expander_row_get_enable_expansion(self->resample)) {
		request->rate = adw_spin_row_get_value(self->rate);
	}
	request->level = adw_switch_row_get_active(self->normalize)
		? IMPORT_NORMALIZE : IMPORT_KEEP_LEVEL;

	self->request = request;
	self->job = glame_job_new(job_func, request, free_request);
	g_signal_connect_object(self->job, "finished",
				G_CALLBACK(job_finished), self,
				G_CONNECT_SWAPPED);
	g_signal_connect_object(self->job, "notify::fraction",
				G_CALLBACK(update_progress), self,
				G_CONNECT_SWAPPED);
	update_progress(self);
	update_buttons(self);
}

static void start_work(GlameImport *self, work_t work)
{
	self->work = work;
	self->position = 0;
	self->done = 0;
	self->total = count_files(self, work == WORK_INFO ? FILE_NEW
				  : FILE_READY);
	self->cancelled = FALSE;
	continue_work(self);
}

static void job_finished(GlameImport *self, GlameJob *job)
{
	import_file_t *file = g_ptr_array_index(self->files, self->position);
	const GError *error = glame_job_get_error(job);

	if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
		self->cancelled = TRUE;
	} else if (error) {
		set_failed(file, error->message);
	} else if (self->work == WORK_INFO) {
		set_info(file, &self->request->info);
	} else if (self->work == WORK_LEVEL) {
		set_level(file, &self->request->stats);
	} else {
		take_group(self, file);
	}
	update_row(file);

	/* The job frees the request after this. */
	self->request = NULL;
	g_clear_object(&self->job);
	self->position++;
	self->done++;
	continue_work(self);
}


/* Actions.
 */

static void start_action(GtkWidget *widget, const char *name,
			 GVariant *parameter)
{
	GlameImport *self = GLAME_IMPORT(widget);

	/* The user may not have left the text field yet. */
	adw_spin_row_update(self->rate);
	start_work(self, WORK_IMPORT);
}

static void measure_action(GtkWidget *widget, const char *name,
			   GVariant *parameter)
{
	start_work(GLAME_IMPORT(widget), WORK_LEVEL);
}

static void cancel_action(GtkWidget *widget, const char *name,
			  GVariant *parameter)
{
	adw_dialog_close(ADW_DIALOG(widget));
}

static void glame_import_close_attempt(AdwDialog *dialog)
{
	GlameImport *self = GLAME_IMPORT(dialog);

	self->cancelled = TRUE;
	glame_job_cancel(self->job);
}

static void glame_import_dispose(GObject *object)
{
	GlameImport *self = GLAME_IMPORT(object);

	g_clear_object(&self->job);
	g_clear_object(&self->target);
	gtk_widget_dispose_template(GTK_WIDGET(self), GLAME_TYPE_IMPORT);

	G_OBJECT_CLASS(glame_import_parent_class)->dispose(object);
}

static void glame_import_finalize(GObject *object)
{
	g_ptr_array_unref(GLAME_IMPORT(object)->files);

	G_OBJECT_CLASS(glame_import_parent_class)->finalize(object);
}

static void glame_import_class_init(GlameImportClass *class)
{
	GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(class);

	G_OBJECT_CLASS(class)->dispose = glame_import_dispose;
	G_OBJECT_CLASS(class)->finalize = glame_import_finalize;
	ADW_DIALOG_CLASS(class)->close_attempt = glame_import_close_attempt;

	gtk_widget_class_set_template_from_resource(widget_class,
		"/io/github/malespiaut/Glame/glame_import.ui");
	gtk_widget_class_bind_template_child(widget_class, GlameImport,
					     cancel_button);
	gtk_widget_class_bind_template_child(widget_class, GlameImport,
					     import_button);
	gtk_widget_class_bind_template_child(widget_class, GlameImport,
					     files_group);
	gtk_widget_class_bind_template_child(widget_class, GlameImport,
					     options);
	gtk_widget_class_bind_template_child(widget_class, GlameImport,
					     resample);
	gtk_widget_class_bind_template_child(widget_class, GlameImport, rate);
	gtk_widget_class_bind_template_child(widget_class, GlameImport,
					     normalize);
	gtk_widget_class_bind_template_child(widget_class, GlameImport,
					     progress);

	gtk_widget_class_install_action(widget_class, "import.start", NULL,
					start_action);
	gtk_widget_class_install_action(widget_class, "import.measure", NULL,
					measure_action);
	gtk_widget_class_install_action(widget_class, "import.cancel", NULL,
					cancel_action);
	glame_help_bind(widget_class, "The Import Dialog");
}

static void glame_import_init(GlameImport *self)
{
	self->files = g_ptr_array_new_with_free_func(free_file);
	gtk_widget_init_template(GTK_WIDGET(self));

	adw_spin_row_set_range(self->rate, GPSMOP_MIN_RATE, GPSMOP_MAX_RATE);
	adw_spin_row_set_value(self->rate, GLAME_DEFAULT_SAMPLERATE);
	if (!plugin_get("Resample")) {
		gtk_widget_set_sensitive(GTK_WIDGET(self->resample), FALSE);
		adw_expander_row_set_subtitle(self->resample,
			_("The plugin Resample is missing, it needs FFTW 2"));
	}
}

GlameImport *glame_import_new(GListModel *files, GlameItem *target)
{
	GlameImport *self = g_object_new(GLAME_TYPE_IMPORT, NULL);
	guint i;

	self->target = g_object_ref(target);
	for (i = 0; i < g_list_model_get_n_items(files); i++) {
		GFile *file = g_list_model_get_item(files, i);

		add_file(self, file);
		g_object_unref(file);
	}
	start_work(self, WORK_INFO);

	return self;
}
