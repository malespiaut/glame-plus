/*
 * glame_preferences.c - the preferences dialog
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <errno.h>
#include <glib/gi18n.h>
#include "glame_job.h"
#include "glame_preferences.h"
#include "glame_help.h"
#include "glame_swapfile_page.h"
#include "glconfig.h"
#include "glplugin.h"
#include "swapfile.h"

#define CACHE_KEY "swapfile/maxvm"
#define MEGABYTE (1024*1024)

/* The rows are named like the entries here in the template. */
typedef struct {
	const char *row;
	const char *key;
	long value;		/* the default */
	long lower;		/* the lowest valid number */
	long upper;		/* the highest valid number */
} setting_t;

static const setting_t numbers[] = {
	{ "undo", "swapfile/maxundo", 5, 1, 32 },
	{ "cache", CACHE_KEY, 256*MEGABYTE, 32, 512 },
	{ "popup_delay", "edit_filter/popupTimeout", 200, 50, 1000 },
	{ "input_rate", "audio_io/input_rate", GLAME_DEFAULT_SAMPLERATE,
	  11025, 48000 },
	{ "buffer_size", "filter/wbufsize", 1024, 64, 4096 },
};

static const setting_t switches[] = {
	{ "one_button", "edit_filter/macMode", 0 },
	{ "scroll", "waveedit/scroll", 1 },
};

/* Recording and playback. */
typedef struct {
	const char *plugin_row;
	const char *device_row;
	const char *plugin_key;
	const char *device_key;
	const char *generic;	/* the plugin that finds one itself */
	const char *suffix;	/* of the names of the other plugins */
} audio_t;

static const audio_t audio[] = {
	{ "input_plugin", "input_device", "audio_io/input_plugin",
	  "audio_io/input_dev", "audio_in", "_audio_in" },
	{ "output_plugin", "output_device", "audio_io/output_plugin",
	  "audio_io/output_dev", "audio_out", "_audio_out" },
};

struct _GlamePreferences {
	AdwPreferencesDialog parent_instance;

	AdwActionRow *location;
	GtkWidget *browse;
	GtkWidget *numbers[G_N_ELEMENTS(numbers)];
	GtkWidget *switches[G_N_ELEMENTS(switches)];
	AdwComboRow *plugins[G_N_ELEMENTS(audio)];
	AdwEntryRow *devices[G_N_ELEMENTS(audio)];

	char *path;		/* of the swapfile that the job creates */
	GlameJob *job;
	gboolean closing;	/* once the job has succeeded */
};

G_DEFINE_FINAL_TYPE(GlamePreferences, glame_preferences,
		    ADW_TYPE_PREFERENCES_DIALOG)

static void save(void)
{
	glame_config_sync();
	glame_config_apply();
}


/* Numbers and switches.
 */

static void number_changed(AdwSpinRow *row, GParamSpec *pspec,
			   const setting_t *setting)
{
	GtkAdjustment *adjustment = adw_spin_row_get_adjustment(row);
	long value;

	/* What was configured may be outside the range, but a new value may
	 * not. */
	value = CLAMP((long)gtk_adjustment_get_value(adjustment),
		      setting->lower, setting->upper);
	gtk_adjustment_set_lower(adjustment, setting->lower);
	gtk_adjustment_set_upper(adjustment, setting->upper);
	gtk_adjustment_set_value(adjustment, value);

	if (g_str_equal(setting->key, CACHE_KEY)) {
		glame_config_set_cache(value);
	} else {
		glame_config_set_long(setting->key, value);
	}
	save();
}

static void init_number(GtkWidget *row, const setting_t *setting)
{
	GtkAdjustment *adjustment =
		adw_spin_row_get_adjustment(ADW_SPIN_ROW(row));
	long value = glame_config_get_long_with_default(setting->key,
							setting->value);

	if (g_str_equal(setting->key, CACHE_KEY)) {
		value /= MEGABYTE;
	}
	/* Show a value outside the range as it is. */
	gtk_adjustment_set_lower(adjustment, MIN(value, setting->lower));
	gtk_adjustment_set_upper(adjustment, MAX(value, setting->upper));
	gtk_adjustment_set_value(adjustment, value);
	/* A long subtitle would leave too little space for four digits. */
	gtk_editable_set_width_chars(GTK_EDITABLE(row), 5);
	g_signal_connect(row, "notify::value", G_CALLBACK(number_changed),
			 (gpointer)setting);
}

static void switch_changed(AdwSwitchRow *row, GParamSpec *pspec,
			   const setting_t *setting)
{
	glame_config_set_long(setting->key, adw_switch_row_get_active(row));
	save();
}

static void init_switch(GtkWidget *row, const setting_t *setting)
{
	adw_switch_row_set_active(ADW_SWITCH_ROW(row),
		glame_config_get_long_with_default(setting->key,
						   setting->value) != 0);
	g_signal_connect(row, "notify::active", G_CALLBACK(switch_changed),
			 (gpointer)setting);
}


/* Audio plugins and devices.
 */

/* Returns the text for a name in the list of plugins. */
static char *plugin_label(GtkStringObject *item)
{
	const char *name = gtk_string_object_get_string(item);
	const char *suffix = strstr(name, "_audio_");

	/* The names without the suffix are abbreviations, such as "alsa". */
	return suffix ? g_ascii_strup(name, suffix - name)
		: g_strdup(_("Automatic"));
}

static const char *selected_plugin(AdwComboRow *row)
{
	return gtk_string_object_get_string(
		GTK_STRING_OBJECT(adw_combo_row_get_selected_item(row)));
}

static void set_device(AdwEntryRow *row, const char *device)
{
	/* This is no edit by the user, who would have to apply it. */
	adw_entry_row_set_show_apply_button(row, FALSE);
	gtk_editable_set_text(GTK_EDITABLE(row), device);
	adw_entry_row_set_show_apply_button(row, TRUE);
}

/* Without a device, saves the default one of the selected plugin. */
static void save_device(GlamePreferences *self, int i, const char *device)
{
	if (!*device) {
		device = glame_config_default_device(
			selected_plugin(self->plugins[i]));
	}
	set_device(self->devices[i], device);
	glame_config_set_string(audio[i].device_key, device);
	save();
}

static void plugin_changed(GlamePreferences *self, GParamSpec *pspec,
			   AdwComboRow *row)
{
	int i = row == self->plugins[0] ? 0 : 1;

	glame_config_set_string(audio[i].plugin_key, selected_plugin(row));
	/* The old device belongs to the old plugin. */
	save_device(self, i, "");
}

static void device_applied(GlamePreferences *self, AdwEntryRow *row)
{
	char *device = g_strdup(gtk_editable_get_text(GTK_EDITABLE(row)));

	save_device(self, row == self->devices[0] ? 0 : 1,
		    g_strstrip(device));
	g_free(device);
}

static void init_audio(GlamePreferences *self, int i)
{
	GtkStringList *list = gtk_string_list_new(NULL);
	char *name = glame_config_get_string_with_default(
		audio[i].plugin_key, audio[i].generic);
	char *device = glame_config_get_string_with_default(
		audio[i].device_key, glame_config_default_device(name));
	/* The name can also have hyphens. */
	plugin_t *configured = plugin_get(name);
	plugin_t *plugin = NULL;
	guint selected = 0;

	/* If the configured plugin is missing, GLAME uses the first one. */
	gtk_string_list_append(list, audio[i].generic);
	while ((plugin = plugin_next(plugin))) {
		if (!g_str_has_suffix(plugin->name, audio[i].suffix)) {
			continue;
		}
		gtk_string_list_append(list, plugin->name);
		if (plugin == configured) {
			selected = g_list_model_get_n_items(
				G_LIST_MODEL(list)) - 1;
		}
	}

	adw_combo_row_set_model(self->plugins[i], G_LIST_MODEL(list));
	adw_combo_row_set_selected(self->plugins[i], selected);
	set_device(self->devices[i], device);
	g_signal_connect_object(self->plugins[i], "notify::selected",
				G_CALLBACK(plugin_changed), self,
				G_CONNECT_SWAPPED);
	g_signal_connect_object(self->devices[i], "apply",
				G_CALLBACK(device_applied), self,
				G_CONNECT_SWAPPED);

	g_object_unref(list);
	free(device);
	free(name);
}


/* The swapfile. Creating it now tells at once if the place is good.
 */

static void show_location(GlamePreferences *self)
{
	char *path, *name;

	if (glame_config_get_string("swapfile/defaultpath", &path) == -1) {
		return;
	}
	name = g_filename_display_name(path);
	adw_action_row_set_subtitle(self->location, name);
	g_free(name);
	free(path);
}

/* In the thread of the job. The code of the error is what was in errno. */
static gboolean create_swapfile(glame_task_t *task, gpointer path,
				GError **error)
{
	int err = 0;

	if (!g_utf8_validate(path, -1, NULL)) {
		/* The configuration could not store this name. */
		err = EILSEQ;
	} else if (swapfile_creat(path, 0) == -1
		   && (errno != EEXIST || swapfile_check(path) == -1)) {
		err = errno;
	}
	if (err == 0) {
		return TRUE;
	}
	g_set_error_literal(error, g_quark_from_static_string("glame-errno"),
			    err, g_strerror(err));

	return FALSE;
}

static void swapfile_created(GlamePreferences *self, GlameJob *job)
{
	const GError *error = glame_job_get_error(job);

	adw_dialog_set_can_close(ADW_DIALOG(self), TRUE);
	if (error) {
		adw_preferences_dialog_add_toast(
			ADW_PREFERENCES_DIALOG(self),
			adw_toast_new(glame_swapfile_error_text(error->code)));
	} else {
		glame_config_set_string("swapfile/defaultpath", self->path);
		glame_config_sync();
		show_location(self);
	}
	gtk_widget_set_sensitive(self->browse, TRUE);
	g_clear_object(&self->job);
	if (self->closing && !error) {
		adw_dialog_close(ADW_DIALOG(self));
	}
	self->closing = FALSE;
}

/* The user closes the dialog while the job runs. */
static void close_attempt(AdwDialog *dialog)
{
	GLAME_PREFERENCES(dialog)->closing = TRUE;
}

void glame_preferences_set_folder(GlamePreferences *self, const char *folder)
{
	if (self->job) {
		return;
	}
	g_free(self->path);
	self->path = glame_swapfile_in_folder(folder);
	gtk_widget_set_sensitive(self->browse, FALSE);
	/* It must be there to save the path or to show the error. */
	adw_dialog_set_can_close(ADW_DIALOG(self), FALSE);

	self->job = glame_job_new(create_swapfile, g_strdup(self->path),
				  g_free);
	g_signal_connect_object(self->job, "finished",
				G_CALLBACK(swapfile_created), self,
				G_CONNECT_SWAPPED);
}

static void folder_selected(GObject *dialog, GAsyncResult *result,
			    gpointer data)
{
	GlamePreferences *self = data;
	GFile *file;
	char *folder = NULL;

	file = gtk_file_dialog_select_folder_finish(GTK_FILE_DIALOG(dialog),
						    result, NULL);
	if (file) {
		folder = g_file_get_path(file);
		g_object_unref(file);
	}
	if (folder) {
		glame_preferences_set_folder(self, folder);
	}
	g_free(folder);
	g_object_unref(self);
}

static void browse_action(GtkWidget *widget, const char *name,
			  GVariant *parameter)
{
	GtkFileDialog *dialog = gtk_file_dialog_new();

	gtk_file_dialog_set_title(dialog, _("Folder for the Swapfile"));
	gtk_file_dialog_select_folder(dialog,
				      GTK_WINDOW(gtk_widget_get_root(widget)),
				      NULL, folder_selected,
				      g_object_ref(widget));
	g_object_unref(dialog);
}


static void glame_preferences_finalize(GObject *object)
{
	GlamePreferences *self = GLAME_PREFERENCES(object);

	g_clear_object(&self->job);
	g_free(self->path);

	G_OBJECT_CLASS(glame_preferences_parent_class)->finalize(object);
}

static void glame_preferences_class_init(GlamePreferencesClass *class)
{
	GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(class);
	guint i;

	G_OBJECT_CLASS(class)->finalize = glame_preferences_finalize;
	ADW_DIALOG_CLASS(class)->close_attempt = close_attempt;

	gtk_widget_class_set_template_from_resource(widget_class,
		"/io/github/malespiaut/Glame/glame_preferences.ui");
	gtk_widget_class_bind_template_child(widget_class, GlamePreferences,
					     location);
	gtk_widget_class_bind_template_child(widget_class, GlamePreferences,
					     browse);
	for (i = 0; i < G_N_ELEMENTS(numbers); i++) {
		gtk_widget_class_bind_template_child_full(widget_class,
			numbers[i].row, FALSE,
			G_STRUCT_OFFSET(GlamePreferences, numbers[i]));
	}
	for (i = 0; i < G_N_ELEMENTS(switches); i++) {
		gtk_widget_class_bind_template_child_full(widget_class,
			switches[i].row, FALSE,
			G_STRUCT_OFFSET(GlamePreferences, switches[i]));
	}
	for (i = 0; i < G_N_ELEMENTS(audio); i++) {
		gtk_widget_class_bind_template_child_full(widget_class,
			audio[i].plugin_row, FALSE,
			G_STRUCT_OFFSET(GlamePreferences, plugins[i]));
		gtk_widget_class_bind_template_child_full(widget_class,
			audio[i].device_row, FALSE,
			G_STRUCT_OFFSET(GlamePreferences, devices[i]));
	}
	gtk_widget_class_bind_template_callback(widget_class, plugin_label);
	gtk_widget_class_install_action(widget_class, "preferences.browse",
					NULL, browse_action);
	glame_help_bind(widget_class, "The Preferences Dialog");
}

static void glame_preferences_init(GlamePreferences *self)
{
	guint i;

	gtk_widget_init_template(GTK_WIDGET(self));

	show_location(self);
	for (i = 0; i < G_N_ELEMENTS(numbers); i++) {
		init_number(self->numbers[i], &numbers[i]);
	}
	for (i = 0; i < G_N_ELEMENTS(switches); i++) {
		init_switch(self->switches[i], &switches[i]);
	}
	for (i = 0; i < G_N_ELEMENTS(audio); i++) {
		init_audio(self, i);
	}
}

GlamePreferences *glame_preferences_new(void)
{
	return g_object_new(GLAME_TYPE_PREFERENCES, NULL);
}
