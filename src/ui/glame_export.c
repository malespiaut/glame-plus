/*
 * glame_export.c - the export dialog
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <glib/gi18n.h>
#include <stdlib.h>
#include "export.h"
#include "glame_export.h"
#include "glame_help.h"
#include "glame_job.h"
#include "glame_param.h"
#include "glconfig.h"
#include "glplugin.h"

#define WRITE_MP3 "write_mp3_file"
#define WRITE_OGG "write_oggvorbis_file"

#define POLL_MICROSECONDS 10000

#define FOLDER_KEY "export/folder"
#define TYPE_KEY "export/type"
#define COMPRESSION_KEY "export/compression"
#define FORMAT_KEY "export/format"
#define RENDER_KEY "export/render"

/* Settings that are parameters of a filter, which knows the choices. */
static const struct {
	const char *key;
	const char *plugin;
	const char *param;
	size_t offset;		/* in export_settings_t */
} encoders[] = {
	{ "export/mp3_bitrate", WRITE_MP3, "lame encoding bitrate",
	  G_STRUCT_OFFSET(export_settings_t, mp3_bitrate) },
	{ "export/mp3_mode", WRITE_MP3, "lame mode",
	  G_STRUCT_OFFSET(export_settings_t, mp3_mode) },
	{ "export/mp3_quality", WRITE_MP3, "lame encoding quality",
	  G_STRUCT_OFFSET(export_settings_t, mp3_quality) },
	{ "export/ogg_quality", WRITE_OGG, "vorbis encoding quality",
	  G_STRUCT_OFFSET(export_settings_t, ogg_quality) },
};

/* In the order of export_tags. The title and the number of the track belong to
 * one item only, so they have no key and are not remembered. */
static const struct {
	const char *row;
	const char *key;
} tags[EXPORT_NR_TAGS] = {
	{ "tag_title", NULL },
	{ "tag_artist", "export/artist" },
	{ "tag_album", "export/album" },
	{ "tag_year", "export/year" },
	{ "tag_comment", "export/comment" },
	{ "tag_track", NULL },
	{ "tag_genre", "export/genre" },
};

/* In the order of export_render_t. */
static const char *const render_names[] = {
	N_("Original"), N_("Mono"), N_("Stereo")
};

/* Belongs to the job. */
typedef struct {
	export_t *exp;		/* NULL once finished */
} work_t;

struct _GlameExport {
	AdwDialog parent_instance;

	AdwWindowTitle *title;
	GtkWidget *cancel;
	AdwBanner *banner;
	GtkWidget *page;
	AdwComboRow *type;
	AdwComboRow *compression;
	AdwComboRow *format;
	AdwComboRow *render;
	GtkWidget *encoder_group;
	GtkWidget *tag_group;
	GtkEditable *tags[EXPORT_NR_TAGS];
	GtkProgressBar *progress;

	/* NULL if the plugin is missing */
	filter_t *encoders[G_N_ELEMENTS(encoders)];
	GtkWidget *encoder_rows[G_N_ELEMENTS(encoders)];
	gboolean updating;	/* the choices of the rows */

	GlameItem *item;
	long start;
	long length;
	char *name;		/* of the file, without the extension */

	GlameJob *job;		/* NULL if there is no export */
	work_t *work;
	gboolean cancelled;
};

static guint started_signal;
static guint exported_signal;

G_DEFINE_FINAL_TYPE(GlameExport, glame_export, ADW_TYPE_DIALOG)


/* The rows. They only offer what the engine can write.
 */

static const char *selected_text(AdwComboRow *row)
{
	GtkStringObject *item = adw_combo_row_get_selected_item(row);

	return item ? gtk_string_object_get_string(item) : NULL;
}

static const export_type_t *selected_type(GlameExport *self)
{
	return &export_types()[adw_combo_row_get_selected(self->type)];
}

static gboolean has_choices(AdwComboRow *row, GtkStringList *list)
{
	GtkStringList *old = GTK_STRING_LIST(adw_combo_row_get_model(row));
	guint n = g_list_model_get_n_items(G_LIST_MODEL(list));
	guint i;

	if (g_list_model_get_n_items(G_LIST_MODEL(old)) != n) {
		return FALSE;
	}
	for (i = 0; i < n; i++) {
		if (!g_str_equal(gtk_string_list_get_string(old, i),
				 gtk_string_list_get_string(list, i))) {
			return FALSE;
		}
	}

	return TRUE;
}

/* Takes the list. Keeps the selected text if it is in there. */
static void set_choices(AdwComboRow *row, GtkStringList *list)
{
	char *old;
	guint i;

	/* A row that gets a new list while it reports a change by the user
	 * would report the next one, without end. */
	if (has_choices(row, list)) {
		g_object_unref(list);
		return;
	}

	old = g_strdup(selected_text(row));
	adw_combo_row_set_model(row, G_LIST_MODEL(list));
	for (i = 0; i < g_list_model_get_n_items(G_LIST_MODEL(list)); i++) {
		if (g_str_equal(gtk_string_list_get_string(list, i), old)) {
			adw_combo_row_set_selected(row, i);
			break;
		}
	}
	g_object_unref(list);
	g_free(old);
}

/* Returns whether the selected format can have two channels. */
static gboolean update_formats(GlameExport *self, const export_type_t *type)
{
	const export_compression_t *compression;
	GtkStringList *list = gtk_string_list_new(NULL);
	int i;

	for (i = 0; i < type->nr_compressions; i++) {
		gtk_string_list_append(list, type->compressions[i].name);
	}
	set_choices(self->compression, list);
	compression = &type->compressions[
		adw_combo_row_get_selected(self->compression)];

	list = gtk_string_list_new(NULL);
	for (i = 0; export_formats[i].name; i++) {
		if (compression->formats & (1 << i)) {
			gtk_string_list_append(list, export_formats[i].name);
		}
	}
	set_choices(self->format, list);

	for (i = 0; export_formats[i].name; i++) {
		if (g_str_equal(export_formats[i].name,
				selected_text(self->format))) {
			break;
		}
	}

	return (compression->stereo_formats & (1 << i)) != 0;
}

static void update_rows(GlameExport *self)
{
	const export_type_t *type = selected_type(self);
	gboolean has_formats = type->nr_compressions > 0;
	gboolean stereo = TRUE;
	GtkStringList *list;
	guint i;

	if (self->updating) {
		return;
	}
	self->updating = TRUE;

	if (has_formats) {
		stereo = update_formats(self, type);
	}
	list = gtk_string_list_new(NULL);
	for (i = 0; i < (stereo ? 3 : 2); i++) {
		gtk_string_list_append(list, _(render_names[i]));
	}
	set_choices(self->render, list);

	gtk_widget_set_visible(GTK_WIDGET(self->compression), has_formats);
	gtk_widget_set_visible(GTK_WIDGET(self->format), has_formats);
	/* The mode of the encoder says it. */
	gtk_widget_set_visible(GTK_WIDGET(self->render),
			       !g_str_equal(type->plugin, WRITE_MP3));
	gtk_widget_set_visible(self->encoder_group, !has_formats);
	gtk_widget_set_visible(self->tag_group, !has_formats);
	for (i = 0; i < G_N_ELEMENTS(encoders); i++) {
		if (self->encoder_rows[i]) {
			gtk_widget_set_visible(self->encoder_rows[i],
				g_str_equal(type->plugin, encoders[i].plugin));
		}
	}

	self->updating = FALSE;
}


/* The settings of the last export are in the configuration.
 */

static void init_types(GlameExport *self)
{
	GtkStringList *list = gtk_string_list_new(NULL);
	const export_type_t *type, *types = export_types();
	char *name = glame_config_get_string_with_default(TYPE_KEY, "wave");
	guint selected = 0;

	for (type = types; type->name; type++) {
		gtk_string_list_take(list, g_strdup_printf("%s (.%s)",
			type->name, type->extension));
		if (g_str_equal(type->name, name)) {
			selected = type - types;
		}
	}
	adw_combo_row_set_model(self->type, G_LIST_MODEL(list));
	adw_combo_row_set_selected(self->type, selected);
	g_object_unref(list);
	free(name);
}

/* update_rows() keeps this choice if it is possible. */
static void init_choice(AdwComboRow *row, const char *text)
{
	const char *strings[] = { text, NULL };
	GtkStringList *list = gtk_string_list_new(strings);

	adw_combo_row_set_model(row, G_LIST_MODEL(list));
	g_object_unref(list);
}

static void load_choice(AdwComboRow *row, const char *key)
{
	char *text = glame_config_get_string_with_default(key, "");

	init_choice(row, text);
	free(text);
}

static filter_param_t *encoder_param(GlameExport *self, int i)
{
	return filterparamdb_get_param(filter_paramdb(self->encoders[i]),
				       encoders[i].param);
}

static void init_encoder(GlameExport *self, int i)
{
	const export_settings_t defaults = EXPORT_SETTINGS_INIT;
	plugin_t *plugin = plugin_get(encoders[i].plugin);
	long value;

	if (!plugin || !(self->encoders[i] = filter_instantiate(plugin))) {
		return;
	}
	value = glame_config_get_long_with_default(encoders[i].key,
		G_STRUCT_MEMBER(int, &defaults, encoders[i].offset));
	filterparam_set(encoder_param(self, i), &value);
	self->encoder_rows[i] = glame_param_new(encoder_param(self, i));
	adw_preferences_group_add(ADW_PREFERENCES_GROUP(self->encoder_group),
				  self->encoder_rows[i]);
}

static void load_settings(GlameExport *self)
{
	long render = glame_config_get_long_with_default(RENDER_KEY,
							 EXPORT_ORIGINAL);
	guint i;

	init_types(self);
	load_choice(self->compression, COMPRESSION_KEY);
	load_choice(self->format, FORMAT_KEY);
	init_choice(self->render,
		    _(render_names[CLAMP(render, EXPORT_ORIGINAL,
					 EXPORT_STEREO)]));
	for (i = 0; i < G_N_ELEMENTS(encoders); i++) {
		init_encoder(self, i);
	}
	for (i = 0; i < EXPORT_NR_TAGS; i++) {
		if (tags[i].key) {
			char *text = glame_config_get_string_with_default(
				tags[i].key, "");

			gtk_editable_set_text(self->tags[i], text);
			free(text);
		}
	}
}

static void get_settings(GlameExport *self, export_settings_t *settings)
{
	const export_type_t *type = selected_type(self);
	guint i;

	settings->type = type->name;
	settings->start = self->start;
	settings->length = self->length;
	if (type->nr_compressions > 0) {
		settings->compression = selected_text(self->compression);
		settings->format = selected_text(self->format);
	}
	if (!g_str_equal(type->plugin, WRITE_MP3)) {
		settings->render = adw_combo_row_get_selected(self->render);
	}
	for (i = 0; i < G_N_ELEMENTS(encoders); i++) {
		if (self->encoders[i]) {
			G_STRUCT_MEMBER(int, settings, encoders[i].offset) =
				filterparam_val_long(encoder_param(self, i));
		}
	}
	for (i = 0; i < EXPORT_NR_TAGS; i++) {
		settings->tags[i] = gtk_editable_get_text(self->tags[i]);
	}
}

/* What the type does not use stays as it was. */
static void save_settings(const export_settings_t *settings,
			  const char *filename)
{
	const export_type_t *type;
	char *folder = g_path_get_dirname(filename);
	guint i;

	for (type = export_types(); strcmp(type->name, settings->type);) {
		type++;
	}

	glame_config_set_string(TYPE_KEY, settings->type);
	/* The configuration cannot store other names. */
	if (g_utf8_validate(folder, -1, NULL)) {
		glame_config_set_string(FOLDER_KEY, folder);
	}
	if (settings->compression) {
		glame_config_set_string(COMPRESSION_KEY,
					settings->compression);
		glame_config_set_string(FORMAT_KEY, settings->format);
	}
	if (!g_str_equal(type->plugin, WRITE_MP3)) {
		glame_config_set_long(RENDER_KEY, settings->render);
	}
	for (i = 0; i < G_N_ELEMENTS(encoders); i++) {
		if (g_str_equal(type->plugin, encoders[i].plugin)) {
			glame_config_set_long(encoders[i].key,
				G_STRUCT_MEMBER(int, settings,
						encoders[i].offset));
		}
	}
	for (i = 0; i < EXPORT_NR_TAGS && !settings->compression; i++) {
		if (tags[i].key) {
			glame_config_set_string(tags[i].key,
						settings->tags[i]);
		}
	}
	glame_config_sync();
	g_free(folder);
}


/* The export.
 */

static void show_error(GlameExport *self, const char *error)
{
	char *text = g_strdup_printf(_("Cannot export: %s"), error);

	adw_banner_set_title(self->banner, text);
	adw_banner_set_revealed(self->banner, TRUE);
	/* Screen readers do not notice a banner. */
	gtk_accessible_announce(GTK_ACCESSIBLE(self), text,
				GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_MEDIUM);
	g_free(text);
}

static void set_running(GlameExport *self, gboolean running)
{
	if (running) {
		gtk_widget_grab_focus(self->cancel);
	}
	gtk_widget_set_sensitive(self->page, !running);
	gtk_widget_set_visible(GTK_WIDGET(self->progress), running);
	gtk_widget_action_set_enabled(GTK_WIDGET(self), "export.save",
				      !running);
}

/* In the thread of the job. */
static gboolean run_export(glame_task_t *task, gpointer data, GError **error)
{
	work_t *work = data;

	while (!export_is_ready(work->exp)) {
		if (glame_task_progress(export_progress(work->exp), task)) {
			export_stop(work->exp);
			return FALSE;
		}
		g_usleep(POLL_MICROSECONDS);
	}

	return TRUE;
}

static void free_work(gpointer data)
{
	work_t *work = data;

	if (work->exp) {
		export_cancel(work->exp);
	}
	g_free(work);
}

/* Only this replaces the file, so cancelling works up to here. */
static void job_finished(GlameExport *self)
{
	const char *error = NULL;

	if (!self->cancelled) {
		error = export_finish(g_steal_pointer(&self->work->exp));
	}
	g_clear_object(&self->job);
	set_running(self, FALSE);
	if (error) {
		show_error(self, error);
	} else if (!self->cancelled) {
		g_signal_emit(self, exported_signal, 0);
		adw_dialog_close(ADW_DIALOG(self));
	}
}

void glame_export_run(GlameExport *self, const char *filename)
{
	export_settings_t settings = EXPORT_SETTINGS_INIT;
	gpsm_item_t *item = glame_item_get_gpsm(self->item);
	const char *error;
	export_t *exp;

	if (self->job) {
		return;
	}
	adw_banner_set_revealed(self->banner, FALSE);
	if (!item) {
		show_error(self, _("The group or track is gone"));
		return;
	}
	get_settings(self, &settings);
	exp = export_start(item, filename, &settings, &error);
	if (!exp) {
		show_error(self, error);
		return;
	}
	save_settings(&settings, filename);
	g_signal_emit(self, started_signal, 0);

	self->cancelled = FALSE;
	self->work = g_new0(work_t, 1);
	self->work->exp = exp;
	self->job = glame_job_new(run_export, self->work, free_work);
	g_object_bind_property(self->job, "fraction", self->progress,
			       "fraction", G_BINDING_SYNC_CREATE);
	g_signal_connect_object(self->job, "finished",
				G_CALLBACK(job_finished), self,
				G_CONNECT_SWAPPED);
	set_running(self, TRUE);
}

static void cancel_action(GtkWidget *widget, const char *name,
			  GVariant *parameter)
{
	GlameExport *self = GLAME_EXPORT(widget);

	if (!self->job) {
		adw_dialog_close(ADW_DIALOG(self));
		return;
	}
	self->cancelled = TRUE;
	glame_job_cancel(self->job);
}

static void glame_export_closed(AdwDialog *dialog)
{
	/* This cancels the job. */
	g_clear_object(&GLAME_EXPORT(dialog)->job);
}


/* The file.
 */

/* For the next try, maybe with another type. */
static void keep_name(GlameExport *self, GFile *file)
{
	char *name = g_file_get_basename(file);
	char *suffix = g_strconcat(".", selected_type(self)->extension, NULL);

	if (g_str_has_suffix(name, suffix)) {
		name[strlen(name) - strlen(suffix)] = '\0';
	}
	g_free(self->name);
	self->name = g_filename_display_name(name);
	g_free(suffix);
	g_free(name);
}

static void file_selected(GObject *dialog, GAsyncResult *result,
			  gpointer data)
{
	GlameExport *self = data;
	GFile *file = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(dialog),
						  result, NULL);
	char *filename = file ? g_file_get_path(file) : NULL;

	/* The dialog may have been closed meanwhile. */
	if (file && gtk_widget_get_root(GTK_WIDGET(self))) {
		keep_name(self, file);
		if (filename) {
			glame_export_run(self, filename);
		} else {
			show_error(self, _("This is not a local file"));
		}
	}
	g_free(filename);
	g_clear_object(&file);
	g_object_unref(self);
}

static void save_action(GtkWidget *widget, const char *action,
			GVariant *parameter)
{
	GlameExport *self = GLAME_EXPORT(widget);
	GtkFileDialog *dialog = gtk_file_dialog_new();
	char *name = g_strdup_printf("%s.%s", self->name,
				     selected_type(self)->extension);
	char *path;

	gtk_file_dialog_set_title(dialog, _("Export"));
	gtk_file_dialog_set_accept_label(dialog, _("_Export"));
	gtk_file_dialog_set_initial_name(dialog, name);
	if (glame_config_get_string(FOLDER_KEY, &path) == 0) {
		GFile *folder = g_file_new_for_path(path);

		gtk_file_dialog_set_initial_folder(dialog, folder);
		g_object_unref(folder);
		free(path);
	}
	gtk_file_dialog_save(dialog, GTK_WINDOW(gtk_widget_get_root(widget)),
			     NULL, file_selected, g_object_ref(self));
	g_object_unref(dialog);
	g_free(name);
}


static void glame_export_finalize(GObject *object)
{
	GlameExport *self = GLAME_EXPORT(object);
	guint i;

	for (i = 0; i < G_N_ELEMENTS(encoders); i++) {
		filter_delete(self->encoders[i]);
	}
	g_clear_object(&self->job);
	g_clear_object(&self->item);
	g_free(self->name);

	G_OBJECT_CLASS(glame_export_parent_class)->finalize(object);
}

static void glame_export_class_init(GlameExportClass *class)
{
	GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(class);
	guint i;

	G_OBJECT_CLASS(class)->finalize = glame_export_finalize;
	ADW_DIALOG_CLASS(class)->closed = glame_export_closed;

	started_signal = g_signal_new("started", GLAME_TYPE_EXPORT,
				      G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
				      G_TYPE_NONE, 0);
	exported_signal = g_signal_new("exported", GLAME_TYPE_EXPORT,
				       G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
				       G_TYPE_NONE, 0);

	gtk_widget_class_set_template_from_resource(widget_class,
		"/io/github/malespiaut/Glame/glame_export.ui");
	gtk_widget_class_bind_template_child(widget_class, GlameExport, title);
	gtk_widget_class_bind_template_child(widget_class, GlameExport,
					     cancel);
	gtk_widget_class_bind_template_child(widget_class, GlameExport,
					     banner);
	gtk_widget_class_bind_template_child(widget_class, GlameExport, page);
	gtk_widget_class_bind_template_child(widget_class, GlameExport, type);
	gtk_widget_class_bind_template_child(widget_class, GlameExport,
					     compression);
	gtk_widget_class_bind_template_child(widget_class, GlameExport,
					     format);
	gtk_widget_class_bind_template_child(widget_class, GlameExport,
					     render);
	gtk_widget_class_bind_template_child(widget_class, GlameExport,
					     encoder_group);
	gtk_widget_class_bind_template_child(widget_class, GlameExport,
					     tag_group);
	gtk_widget_class_bind_template_child(widget_class, GlameExport,
					     progress);
	for (i = 0; i < EXPORT_NR_TAGS; i++) {
		gtk_widget_class_bind_template_child_full(widget_class,
			tags[i].row, FALSE,
			G_STRUCT_OFFSET(GlameExport, tags[i]));
	}
	gtk_widget_class_bind_template_callback(widget_class, update_rows);
	gtk_widget_class_install_action(widget_class, "export.save", NULL,
					save_action);
	gtk_widget_class_install_action(widget_class, "export.cancel", NULL,
					cancel_action);
	glame_help_bind(widget_class, "The Export Dialog");
}

static void glame_export_init(GlameExport *self)
{
	/* The rows change one after another. */
	self->updating = TRUE;
	gtk_widget_init_template(GTK_WIDGET(self));
	load_settings(self);
	self->updating = FALSE;
	update_rows(self);
}

GlameExport *glame_export_new(GlameItem *item, long start, long length)
{
	GlameExport *self = g_object_new(GLAME_TYPE_EXPORT, NULL);
	gpsm_item_t *gpsm = glame_item_get_gpsm(item);
	const char *label = gpsm ? gpsm_item_label(gpsm) : "";

	self->item = g_object_ref(item);
	self->start = start;
	self->length = length;
	/* A label may have slashes, but a filename may not. */
	self->name = g_strdelimit(g_strdup(label), "/", '-');
	adw_window_title_set_subtitle(self->title, label);
	if (length) {
		adw_dialog_set_title(ADW_DIALOG(self), _("Export Selection"));
	}
	gtk_editable_set_text(self->tags[0], label);

	return self;
}
