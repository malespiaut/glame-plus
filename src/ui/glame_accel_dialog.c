/*
 * glame_accel_dialog.c - the dialog that shows and changes keyboard shortcuts
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <glib/gi18n.h>
#include "glame_accel.h"
#include "glame_accel_dialog.h"
#include "glame_network_view.h"
#include "glame_network_window.h"
#include "glame_tree.h"
#include "glame_wave_view.h"
#include "glame_wave_window.h"

struct _GlameAccelDialog {
	AdwDialog parent_instance;

	AdwNavigationView *view;
	AdwPreferencesPage *page;
	GtkWidget *add;
	GtkWidget *reset;
	AdwPreferencesGroup *groups[GLAME_ACCEL_N_SCOPES];	/* or NULL */
	GPtrArray *rows;
	glame_accel_mode_t mode;

	AdwComboRow *scope;
	GtkToggleButton *key;		/* pressed: waits for a key */
	GtkEditable *desc;
	GtkTextBuffer *code;
	GtkLabel *warning;
	GtkWidget *save;
	GtkWidget *remove;
	glame_accel_t *old;		/* what the form changes, or NULL */
	glame_accel_t accel;		/* only the key and its modifiers */
};

G_DEFINE_FINAL_TYPE(GlameAccelDialog, glame_accel_dialog, ADW_TYPE_DIALOG)

static const char *const titles[] = {
	[GLAME_ACCEL_PROJECT] = N_("Project Window"),
	[GLAME_ACCEL_WAVE] = N_("Wave Editor"),
	[GLAME_ACCEL_NETWORK] = N_("Network Editor")
};

static void show_error(GlameAccelDialog *self, GError *error)
{
	AdwAlertDialog *dialog = ADW_ALERT_DIALOG(adw_alert_dialog_new(
		_("Cannot Save the Shortcuts"), error->message));

	adw_alert_dialog_add_response(dialog, "close", _("_Close"));
	adw_dialog_present(ADW_DIALOG(dialog), GTK_WIDGET(self));
	g_error_free(error);
}


/* The form.
 */

static glame_accel_scope_t get_scope(GlameAccelDialog *self)
{
	return adw_combo_row_get_selected(self->scope);
}

/* Returns the text without the space around it. */
static char *get_code(GlameAccelDialog *self)
{
	char *text;

	g_object_get(self->code, "text", &text, NULL);

	return g_strstrip(text);
}

static gboolean is_old(GlameAccelDialog *self, const glame_accel_t *accel)
{
	return self->old && accel->key == self->old->key
		&& accel->state == self->old->state
		&& accel->mask == self->old->mask;
}

/* Returns what the user should know about the key, or NULL. */
static char *find_conflict(GlameAccelDialog *self)
{
	GListModel *list = glame_accel_get_list(get_scope(self));
	guint i;

	for (i = 0; i < g_list_model_get_n_items(list); i++) {
		GtkShortcut *shortcut = g_list_model_get_item(list, i);
		const glame_accel_t *accel = glame_accel_get(shortcut);

		g_object_unref(shortcut);
		if (!is_old(self, accel)
		    && glame_accel_overlap(accel, &self->accel)) {
			return g_strdup_printf(
				_("“%s” has this key. If you save, this "
				  "shortcut replaces it."),
				accel->desc ? _(accel->desc) : accel->code);
		}
	}
	if (glame_accel_is_bound(get_scope(self), &self->accel)) {
		return g_strdup(_("This window already does something else with "
				  "this key. Your shortcut comes first."));
	}

	return NULL;
}

static void update_form(GlameAccelDialog *self)
{
	const gboolean waits = gtk_toggle_button_get_active(self->key);
	const gboolean has_key = self->accel.key != 0;
	char *warning = has_key ? find_conflict(self) : NULL;
	char *code = get_code(self);
	char *label = gtk_accelerator_get_label(self->accel.key,
						self->accel.state);

	gtk_button_set_label(GTK_BUTTON(self->key), waits ? _("Press a Key…")
			     : has_key ? label : _("Choose…"));
	gtk_label_set_text(self->warning, warning ? warning : "");
	gtk_widget_set_visible(GTK_WIDGET(self->warning), warning != NULL);
	gtk_widget_set_sensitive(self->save, has_key && !waits && *code);
	g_free(label);
	g_free(code);
	g_free(warning);
}

/* Without accel, for a new shortcut. */
static void show_form(GlameAccelDialog *self, glame_accel_scope_t scope,
		      const glame_accel_t *accel)
{
	guint i, n_scopes = 0;

	for (i = 0; i < GLAME_ACCEL_N_SCOPES; i++) {
		n_scopes += self->groups[i] != NULL;
	}
	g_clear_pointer(&self->old, glame_accel_free);
	self->accel = (glame_accel_t){ .mask = GLAME_ACCEL_MASK };
	if (accel) {
		self->old = glame_accel_copy(accel);
		self->accel = *self->old;
	}
	adw_combo_row_set_selected(self->scope, scope);
	gtk_widget_set_sensitive(GTK_WIDGET(self->scope),
				 !accel && n_scopes > 1);
	gtk_toggle_button_set_active(self->key, FALSE);
	gtk_editable_set_text(self->desc, accel && accel->desc
			      ? _(accel->desc) : "");
	gtk_text_buffer_set_text(self->code, accel ? accel->code : "", -1);
	gtk_widget_set_visible(self->remove, accel != NULL);
	update_form(self);
	adw_navigation_view_push_by_tag(self->view, "form");
}

/* Every key can be a shortcut, also those that usually move the focus. */
static gboolean key_pressed(GtkEventControllerKey *controller, guint key,
			    guint keycode, GdkModifierType state,
			    GlameAccelDialog *self)
{
	GdkEvent *event = gtk_event_controller_get_current_event(
		GTK_EVENT_CONTROLLER(controller));

	if (!gtk_toggle_button_get_active(self->key)) {
		return GDK_EVENT_PROPAGATE;
	}
	/* A disabled key looks like any other disabled key. */
	if (key == GDK_KEY_VoidSymbol
	    || (event && gdk_key_event_is_modifier(event))) {
		return GDK_EVENT_STOP;
	}
	state &= GLAME_ACCEL_MASK;
	if (key != GDK_KEY_Escape || state) {
		/* Not the one of Caps Lock */
		self->accel.key = state & GDK_SHIFT_MASK ? key
			: gdk_keyval_to_lower(key);
		self->accel.state = state;
		self->accel.mask = GLAME_ACCEL_MASK;
	}
	gtk_toggle_button_set_active(self->key, FALSE);

	return GDK_EVENT_STOP;
}

static void change(GlameAccelDialog *self, const glame_accel_t *new)
{
	GError *error = NULL;

	if (!glame_accel_change(get_scope(self), self->old, new, &error)) {
		show_error(self, error);
		return;
	}
	adw_navigation_view_pop(self->view);
}

static void save_clicked(GlameAccelDialog *self)
{
	const char *desc = gtk_editable_get_text(self->desc);
	const char *old = self->old ? self->old->desc : NULL;
	glame_accel_t new = self->accel;

	/* The file keeps the original text, which can be translated. */
	new.desc = g_strdup(old && g_str_equal(desc, _(old)) ? old
			    : *desc ? desc : NULL);
	new.code = get_code(self);
	change(self, &new);
	g_free(new.desc);
	g_free(new.code);
}

static void remove_clicked(GlameAccelDialog *self)
{
	change(self, NULL);
}


/* The list.
 */

static void row_activated(AdwActionRow *row, GtkShortcut *shortcut)
{
	GlameAccelDialog *self = GLAME_ACCEL_DIALOG(gtk_widget_get_ancestor(
		GTK_WIDGET(row), GLAME_TYPE_ACCEL_DIALOG));
	guint scope = 0;

	while (!self->groups[scope]
	       || !gtk_widget_is_ancestor(GTK_WIDGET(row), GTK_WIDGET(
					  self->groups[scope]))) {
		scope++;
	}
	show_form(self, scope, glame_accel_get(shortcut));
}

static GtkWidget *new_row(GlameAccelDialog *self, GtkShortcut *shortcut)
{
	const glame_accel_t *accel = glame_accel_get(shortcut);
	char *key = gtk_accelerator_get_label(accel->key, accel->state);
	char *code = g_strdelimit(g_strdup(accel->code), "\n\t", ' ');
	GtkWidget *label = gtk_label_new(key);
	GtkWidget *row = adw_action_row_new();

	/* First, and alone: the labels only follow when all is set. */
	g_object_set(row, "use-markup", FALSE, NULL);
	g_object_set(row, "title", accel->desc ? _(accel->desc)
		     : _("No description"), "subtitle", code,
		     "subtitle-lines", 1, NULL);
	gtk_widget_add_css_class(label, "dim-label");
	adw_action_row_add_suffix(ADW_ACTION_ROW(row), label);
	if (self->mode == GLAME_ACCEL_EDIT) {
		gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), TRUE);
		g_signal_connect_object(row, "activated",
					G_CALLBACK(row_activated), shortcut,
					0);
	}
	g_free(code);
	g_free(key);

	return row;
}

static void fill_list(GlameAccelDialog *self)
{
	guint i, j;

	for (i = 0; i < self->rows->len; i++) {
		GtkWidget *row = g_ptr_array_index(self->rows, i);

		adw_preferences_group_remove(ADW_PREFERENCES_GROUP(
			gtk_widget_get_ancestor(row,
						ADW_TYPE_PREFERENCES_GROUP)),
			row);
	}
	g_ptr_array_set_size(self->rows, 0);
	for (i = 0; i < GLAME_ACCEL_N_SCOPES; i++) {
		GListModel *list = glame_accel_get_list(i);

		for (j = 0; self->groups[i]
		     && j < g_list_model_get_n_items(list); j++) {
			GtkShortcut *shortcut = g_list_model_get_item(list, j);
			GtkWidget *row = new_row(self, shortcut);

			adw_preferences_group_add(self->groups[i], row);
			g_ptr_array_add(self->rows, row);
			g_object_unref(shortcut);
		}
	}
}

static void add_clicked(GlameAccelDialog *self)
{
	guint scope = 0;

	while (!self->groups[scope]) {
		scope++;
	}
	show_form(self, scope, NULL);
}

static void reset(GlameAccelDialog *self)
{
	GError *error = NULL;
	guint i;

	for (i = 0; i < GLAME_ACCEL_N_SCOPES && !error; i++) {
		if (self->groups[i]) {
			glame_accel_reset(i, &error);
		}
	}
	if (error) {
		show_error(self, error);
	}
}

static void reset_clicked(GlameAccelDialog *self)
{
	AdwAlertDialog *dialog = ADW_ALERT_DIALOG(adw_alert_dialog_new(
		_("Reset Shortcuts?"),
		_("The shortcuts in this list become those that GLAME comes "
		  "with. Your own are lost.")));

	adw_alert_dialog_add_responses(dialog, "cancel", _("_Cancel"),
				       "reset", _("_Reset"), NULL);
	adw_alert_dialog_set_response_appearance(dialog, "reset",
						 ADW_RESPONSE_DESTRUCTIVE);
	adw_alert_dialog_set_default_response(dialog, "cancel");
	adw_alert_dialog_set_close_response(dialog, "cancel");
	g_signal_connect_object(dialog, "response::reset", G_CALLBACK(reset),
				self, G_CONNECT_SWAPPED);
	adw_dialog_present(ADW_DIALOG(dialog), GTK_WIDGET(self));
}


/* Life cycle.
 */

static void glame_accel_dialog_finalize(GObject *object)
{
	GlameAccelDialog *self = GLAME_ACCEL_DIALOG(object);

	g_ptr_array_unref(self->rows);
	g_clear_pointer(&self->old, glame_accel_free);

	G_OBJECT_CLASS(glame_accel_dialog_parent_class)->finalize(object);
}

static void glame_accel_dialog_class_init(GlameAccelDialogClass *class)
{
	GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(class);

	/* Their classes bind the keys that find_conflict() knows. */
	g_type_class_ref(GLAME_TYPE_TREE);
	g_type_class_ref(GLAME_TYPE_WAVE_WINDOW);
	g_type_class_ref(GLAME_TYPE_WAVE_VIEW);
	g_type_class_ref(GLAME_TYPE_NETWORK_WINDOW);
	g_type_class_ref(GLAME_TYPE_NETWORK_VIEW);

	G_OBJECT_CLASS(class)->finalize = glame_accel_dialog_finalize;
	gtk_widget_class_set_template_from_resource(widget_class,
		"/io/github/malespiaut/Glame/glame_accel_dialog.ui");
	gtk_widget_class_bind_template_child(widget_class, GlameAccelDialog,
					     view);
	gtk_widget_class_bind_template_child(widget_class, GlameAccelDialog,
					     page);
	gtk_widget_class_bind_template_child(widget_class, GlameAccelDialog,
					     add);
	gtk_widget_class_bind_template_child(widget_class, GlameAccelDialog,
					     reset);
	gtk_widget_class_bind_template_child(widget_class, GlameAccelDialog,
					     scope);
	gtk_widget_class_bind_template_child(widget_class, GlameAccelDialog,
					     key);
	gtk_widget_class_bind_template_child(widget_class, GlameAccelDialog,
					     desc);
	gtk_widget_class_bind_template_child(widget_class, GlameAccelDialog,
					     code);
	gtk_widget_class_bind_template_child(widget_class, GlameAccelDialog,
					     warning);
	gtk_widget_class_bind_template_child(widget_class, GlameAccelDialog,
					     save);
	gtk_widget_class_bind_template_child(widget_class, GlameAccelDialog,
					     remove);
	gtk_widget_class_bind_template_callback(widget_class, key_pressed);
	gtk_widget_class_bind_template_callback(widget_class, update_form);
	gtk_widget_class_bind_template_callback(widget_class, save_clicked);
	gtk_widget_class_bind_template_callback(widget_class, remove_clicked);
	gtk_widget_class_bind_template_callback(widget_class, add_clicked);
	gtk_widget_class_bind_template_callback(widget_class, reset_clicked);
}

static void glame_accel_dialog_init(GlameAccelDialog *self)
{
	GtkStringList *names = gtk_string_list_new(NULL);
	guint i;

	self->rows = g_ptr_array_new();
	gtk_widget_init_template(GTK_WIDGET(self));
	for (i = 0; i < GLAME_ACCEL_N_SCOPES; i++) {
		gtk_string_list_append(names, _(titles[i]));
	}
	adw_combo_row_set_model(self->scope, G_LIST_MODEL(names));
	g_object_unref(names);
}

void glame_accel_dialog_show(GtkWindow *window, const char *scope,
			     glame_accel_mode_t mode)
{
	GlameAccelDialog *self;
	gboolean can_edit = FALSE;
	guint i;

	if (ADW_IS_APPLICATION_WINDOW(window)
	    && adw_application_window_get_visible_dialog(
		    ADW_APPLICATION_WINDOW(window))) {
		return;
	}
	self = g_object_new(GLAME_TYPE_ACCEL_DIALOG, NULL);
	self->mode = mode;
	for (i = 0; i < GLAME_ACCEL_N_SCOPES; i++) {
		if (*scope && !g_str_equal(scope, glame_accel_scope_name(i))) {
			continue;
		}
		self->groups[i] = ADW_PREFERENCES_GROUP(
			adw_preferences_group_new());
		adw_preferences_group_set_title(self->groups[i],
						_(titles[i]));
		adw_preferences_page_add(self->page, self->groups[i]);
		g_signal_connect_object(glame_accel_get_list(i),
					"items-changed", G_CALLBACK(fill_list),
					self, G_CONNECT_SWAPPED);
		can_edit = mode == GLAME_ACCEL_EDIT;
	}
	/* Not for an unknown scope either */
	gtk_widget_set_visible(self->add, can_edit);
	gtk_widget_set_visible(self->reset, can_edit);
	fill_list(self);
	adw_dialog_present(ADW_DIALOG(self), GTK_WIDGET(window));
}
