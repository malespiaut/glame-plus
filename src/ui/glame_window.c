/*
 * glame_window.c
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <glib/gi18n.h>
#include "glame_window.h"
#include "glame_about.h"
#include "glame_accel.h"
#include "glame_export.h"
#include "glame_help.h"
#include "glame_import.h"
#include "glame_network_file.h"
#include "glame_network_window.h"
#include "glame_preferences.h"
#include "glame_swapfile_page.h"
#include "glame_tree.h"
#include "glame_tree_actions.h"
#include "glame_wave_window.h"

struct _GlameWindow {
	AdwApplicationWindow parent_instance;

	GtkStack *stack;
	GlameSwapfilePage *swapfile_page;
	GlameTree *tree;
	GFile *import_folder;	/* of the last import, or NULL */
	GListStore *waiting;	/* files to import, see import_waiting() */
	GtkMenuButton *menu_button;
	GMenu *project_section;

	GActionGroup *tree_actions;
	char *accel_problem;	/* with ~/.glame-accels, or NULL */
};

G_DEFINE_FINAL_TYPE(GlameWindow, glame_window, ADW_TYPE_APPLICATION_WINDOW)

static const char *move_actions[] = {
	"win.cut", "win.paste-before", "win.paste-into", "win.paste-after"
};

static const char *editor_actions[] = {
	"win.edit-file", "win.record-wave", "win.new-network",
	"win.open-network", "win.load-plugin"
};

static gboolean is_opening(GlameWindow *self)
{
	return glame_swapfile_page_state(self->swapfile_page)
		== GLAME_SWAPFILE_OPENING;
}

/* Runs again when the swapfile is open and when a dialog has closed. */
static void import_waiting(GlameWindow *self)
{
	GlameItem *root;

	if (!self->waiting
	    || g_list_model_get_n_items(G_LIST_MODEL(self->waiting)) == 0
	    || glame_swapfile_page_state(self->swapfile_page)
	    != GLAME_SWAPFILE_OPEN
	    || adw_application_window_get_visible_dialog(
		    ADW_APPLICATION_WINDOW(self))) {
		return;
	}
	root = glame_item_get((gpsm_item_t *)gpsm_root());
	adw_dialog_present(ADW_DIALOG(glame_import_new(
		G_LIST_MODEL(self->waiting), root)), GTK_WIDGET(self));
	g_object_unref(root);
	g_list_store_remove_all(self->waiting);
}

void glame_window_import(GlameWindow *self, GFile **files, int n_files)
{
	g_list_store_splice(self->waiting, g_list_model_get_n_items(
				    G_LIST_MODEL(self->waiting)), 0,
			    (gpointer *)files, n_files);
	import_waiting(self);
}

/* They run Scheme code, which must not disturb the opening of the swapfile. */
static void add_shortcuts(GlameWindow *self)
{
	AdwDialog *dialog;

	glame_accel_install(ADW_APPLICATION_WINDOW(self),
			    GTK_WIDGET(self->tree), GLAME_ACCEL_PROJECT);
	if (!self->accel_problem) {
		return;
	}
	dialog = adw_alert_dialog_new(_("Cannot Read All of ~/.glame-accels"),
				      self->accel_problem);
	adw_alert_dialog_add_response(ADW_ALERT_DIALOG(dialog), "close",
				      _("_Close"));
	adw_dialog_present(dialog, GTK_WIDGET(self));
	g_clear_pointer(&self->accel_problem, g_free);
}

static void swapfile_state_changed(GlameWindow *self)
{
	guint i;

	if (is_opening(self)) {
		return;
	}
	/* The user closed it meanwhile, see below. */
	if (!gtk_widget_get_visible(GTK_WIDGET(self))) {
		gtk_window_destroy(GTK_WINDOW(self));
		return;
	}
	if (glame_swapfile_page_state(self->swapfile_page)
	    == GLAME_SWAPFILE_OPEN) {
		glame_tree_set_root(self->tree, gpsm_root());
		gtk_widget_action_set_enabled(GTK_WIDGET(self),
					      "win.preferences", TRUE);
		gtk_widget_action_set_enabled(GTK_WIDGET(self),
					      "win.console", TRUE);
		gtk_widget_action_set_enabled(GTK_WIDGET(self),
					      "win.rename", TRUE);
		gtk_widget_action_set_enabled(GTK_WIDGET(self),
					      "win.export", TRUE);
		gtk_widget_action_set_enabled(GTK_WIDGET(self),
					      "win.import", TRUE);
		gtk_widget_action_set_enabled(GTK_WIDGET(self),
					      "win.import-into-group", TRUE);
		for (i = 0; i < G_N_ELEMENTS(move_actions); i++) {
			gtk_widget_action_set_enabled(GTK_WIDGET(self),
						      move_actions[i], TRUE);
		}
		for (i = 0; i < G_N_ELEMENTS(editor_actions); i++) {
			gtk_widget_action_set_enabled(GTK_WIDGET(self),
						      editor_actions[i], TRUE);
		}
		/* After the actions: the focus goes to a button of one. */
		gtk_stack_set_visible_child(self->stack,
					    GTK_WIDGET(self->tree));
		gtk_widget_insert_action_group(GTK_WIDGET(self), "tree",
					       self->tree_actions);
		add_shortcuts(self);
		import_waiting(self);
	}
}

/* The menu is about to open: enable what the user can do now. */
static void menu_toggled(GlameWindow *self)
{
	GlameItem *selected, *focused;

	if (!gtk_menu_button_get_active(self->menu_button)
	    || glame_swapfile_page_state(self->swapfile_page)
	    != GLAME_SWAPFILE_OPEN) {
		return;
	}
	selected = glame_tree_get_selected(self->tree);
	focused = glame_tree_get_focused(self->tree);
	glame_tree_actions_update(self->tree_actions, selected, focused,
				  selected);
	g_clear_object(&selected);
	g_clear_object(&focused);
}

/* The job that opens the swapfile keeps the application running. So only hide
 * the window until it is done. If GLAME is started again before, it shows this
 * window. A new one would open the swapfile twice. */
static gboolean glame_window_close_request(GtkWindow *window)
{
	if (is_opening(GLAME_WINDOW(window))) {
		gtk_widget_set_visible(GTK_WIDGET(window), FALSE);
		return GDK_EVENT_STOP;
	}
	/* This window opens and closes the project, so it is the last one. But
	 * if it has a dialog, only that closes. */
	if (!adw_application_window_get_visible_dialog(
		    ADW_APPLICATION_WINDOW(window))
	    && !glame_wave_window_close_all(
		    gtk_window_get_application(window))) {
		return GDK_EVENT_STOP;
	}

	return GTK_WINDOW_CLASS(glame_window_parent_class)
		->close_request(window);
}

GlameItem *glame_window_get_selected(GlameWindow *self)
{
	return glame_tree_get_selected(self->tree);
}

void glame_window_force_close(GlameWindow *self)
{
	if (is_opening(self)) {
		gtk_widget_set_visible(GTK_WIDGET(self), FALSE);
		return;
	}
	gtk_window_destroy(GTK_WINDOW(self));
}

static void preferences_action(GtkWidget *widget, const char *name,
			       GVariant *parameter)
{
	AdwApplicationWindow *window = ADW_APPLICATION_WINDOW(widget);

	/* The keyboard shortcut also works while a dialog is open. */
	if (adw_application_window_get_visible_dialog(window)) {
		return;
	}
	adw_dialog_present(ADW_DIALOG(glame_preferences_new()), widget);
}

static void console_action(GtkWidget *widget, const char *name,
			   GVariant *parameter)
{
	GtkApplication *app = gtk_window_get_application(GTK_WINDOW(widget));

	glame_app_show_console(GLAME_APPLICATION(app));
}

static void about_action(GtkWidget *widget, const char *name,
			 GVariant *parameter)
{
	glame_about_show(widget);
}

static void rename_action(GtkWidget *widget, const char *name,
			  GVariant *parameter)
{
	/* The keyboard shortcut also works while a dialog is open. */
	if (adw_application_window_get_visible_dialog(
		    ADW_APPLICATION_WINDOW(widget))) {
		return;
	}
	glame_tree_rename(GLAME_WINDOW(widget)->tree);
}

static void export_action(GtkWidget *widget, const char *name,
			  GVariant *parameter)
{
	GlameItem *item;

	/* The keyboard shortcut also works while a dialog is open. */
	if (adw_application_window_get_visible_dialog(
		    ADW_APPLICATION_WINDOW(widget))) {
		return;
	}
	item = glame_tree_get_selected(GLAME_WINDOW(widget)->tree);
	if (!item) {
		gtk_widget_error_bell(widget);
		return;
	}
	adw_dialog_present(ADW_DIALOG(glame_export_new(item, 0, 0)), widget);
	g_object_unref(item);
}

static void move_action(GtkWidget *widget, const char *name,
			GVariant *parameter)
{
	GlameTree *tree = GLAME_WINDOW(widget)->tree;

	/* The keyboard shortcuts also work while a dialog is open, and
	 * a text field does not use all of them while renaming. */
	if (GTK_IS_TEXT(gtk_window_get_focus(GTK_WINDOW(widget)))
	    || adw_application_window_get_visible_dialog(
		    ADW_APPLICATION_WINDOW(widget))) {
		return;
	}
	if (g_str_equal(name, "win.cut")) {
		glame_tree_cut(tree);
	} else if (g_str_equal(name, "win.paste-before")) {
		glame_tree_paste(tree, GLAME_PLACE_BEFORE);
	} else if (g_str_equal(name, "win.paste-into")) {
		glame_tree_paste(tree, GLAME_PLACE_INTO);
	} else {
		glame_tree_paste(tree, GLAME_PLACE_AFTER);
	}
}


/* Import.
 */

static void files_chosen(GObject *source, GAsyncResult *result, gpointer data)
{
	GtkFileDialog *dialog = GTK_FILE_DIALOG(source);
	GlameWindow *self = data;
	GListModel *files = gtk_file_dialog_open_multiple_finish(dialog,
								 result, NULL);
	GFile *file;

	if (files) {
		file = g_list_model_get_item(files, 0);
		g_clear_object(&self->import_folder);
		self->import_folder = g_file_get_parent(file);
		g_object_unref(file);
		adw_dialog_present(ADW_DIALOG(glame_import_new(files,
			g_object_get_data(source, "target"))),
			GTK_WIDGET(self));
		g_object_unref(files);
	}
	g_object_unref(self);
}

/* Takes the reference to target. */
static void choose_files(GlameWindow *self, GlameItem *target)
{
	GtkFileDialog *dialog = gtk_file_dialog_new();

	g_object_set_data_full(G_OBJECT(dialog), "target", target,
			       g_object_unref);
	gtk_file_dialog_set_title(dialog, _("Import"));
	gtk_file_dialog_set_initial_folder(dialog, self->import_folder);
	gtk_file_dialog_open_multiple(dialog, GTK_WINDOW(self), NULL,
				      files_chosen, g_object_ref(self));
	g_object_unref(dialog);
}

static void import_action(GtkWidget *widget, const char *name,
			  GVariant *parameter)
{
	choose_files(GLAME_WINDOW(widget),
		     glame_item_get((gpsm_item_t *)gpsm_root()));
}

static void import_into_action(GtkWidget *widget, const char *name,
			       GVariant *parameter)
{
	GlameWindow *self = GLAME_WINDOW(widget);
	GlameItem *group = glame_tree_get_group(self->tree);

	if (!group) {
		gtk_widget_error_bell(widget);
		return;
	}
	choose_files(self, group);
}

static gboolean files_dropped(GlameWindow *self, const GValue *value)
{
	GSList *files, *file;

	if (adw_application_window_get_visible_dialog(
		    ADW_APPLICATION_WINDOW(self))) {
		return FALSE;
	}

	files = gdk_file_list_get_files(g_value_get_boxed(value));
	for (file = files; file; file = file->next) {
		g_list_store_append(self->waiting, file->data);
	}
	g_slist_free(files);
	import_waiting(self);

	return TRUE;
}


/* Waves outside of the project. Only their windows keep them.
 */

static void destroy_group(gpointer group)
{
	gpsm_item_destroy(group);
}

/* The group has the file, unless the user has cancelled the import. */
static void file_imported(GObject *dialog, GlameWindow *self)
{
	gpsm_grp_t *group = g_object_get_data(dialog, "group");
	gpsm_item_t *file;

	gpsm_grp_foreach_item(group, file) {
		glame_wave_window_open(GTK_WIDGET(self), file);
	}
}

static void file_chosen(GObject *source, GAsyncResult *result, gpointer data)
{
	GlameWindow *self = data;
	GFile *file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(source),
						  result, NULL);
	GListStore *files;
	GlameItem *target;
	GlameImport *dialog;
	gpsm_grp_t *group;

	if (file) {
		g_clear_object(&self->import_folder);
		self->import_folder = g_file_get_parent(file);
		files = g_list_store_new(G_TYPE_FILE);
		g_list_store_append(files, file);
		group = gpsm_newgrp("import");
		target = glame_item_get((gpsm_item_t *)group);
		dialog = glame_import_new(G_LIST_MODEL(files), target);
		g_object_set_data_full(G_OBJECT(dialog), "group", group,
				       destroy_group);
		g_signal_connect_object(dialog, "closed",
					G_CALLBACK(file_imported), self, 0);
		adw_dialog_present(ADW_DIALOG(dialog), GTK_WIDGET(self));
		g_object_unref(target);
		g_object_unref(files);
		g_object_unref(file);
	}
	g_object_unref(self);
}

static void edit_file_action(GtkWidget *widget, const char *name,
			     GVariant *parameter)
{
	GlameWindow *self = GLAME_WINDOW(widget);
	GtkFileDialog *dialog = gtk_file_dialog_new();

	gtk_file_dialog_set_title(dialog, _("Edit File"));
	gtk_file_dialog_set_initial_folder(dialog, self->import_folder);
	gtk_file_dialog_open(dialog, GTK_WINDOW(self), NULL, file_chosen,
			     g_object_ref(self));
	g_object_unref(dialog);
}

static void record_wave_action(GtkWidget *widget, const char *name,
			       GVariant *parameter)
{
	gpsm_grp_t *group = glame_new_stereo_group(_("New wave"));

	glame_wave_window_open(widget, (gpsm_item_t *)group);
	gpsm_item_destroy((gpsm_item_t *)group);
}


/* Networks and plugins.
 */

static void new_network_action(GtkWidget *widget, const char *name,
			       GVariant *parameter)
{
	glame_network_window_edit(widget, filter_creat(NULL), NULL, NULL);
}

static void open_network_action(GtkWidget *widget, const char *name,
				GVariant *parameter)
{
	glame_network_file_choose(GTK_WINDOW(widget), GLAME_OPEN_NETWORK);
}

static void load_plugin_action(GtkWidget *widget, const char *name,
			       GVariant *parameter)
{
	glame_network_file_choose(GTK_WINDOW(widget), GLAME_LOAD_PLUGIN);
}


static void glame_window_finalize(GObject *object)
{
	g_clear_object(&GLAME_WINDOW(object)->import_folder);
	g_free(GLAME_WINDOW(object)->accel_problem);

	G_OBJECT_CLASS(glame_window_parent_class)->finalize(object);
}

static void glame_window_dispose(GObject *object)
{
	g_clear_object(&GLAME_WINDOW(object)->tree_actions);
	g_clear_object(&GLAME_WINDOW(object)->waiting);

	G_OBJECT_CLASS(glame_window_parent_class)->dispose(object);
}

static void glame_window_class_init(GlameWindowClass *class)
{
	GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(class);
	guint i;

	G_OBJECT_CLASS(class)->finalize = glame_window_finalize;
	G_OBJECT_CLASS(class)->dispose = glame_window_dispose;
	GTK_WINDOW_CLASS(class)->close_request = glame_window_close_request;

	g_type_ensure(GLAME_TYPE_SWAPFILE_PAGE);
	g_type_ensure(GLAME_TYPE_TREE);
	gtk_widget_class_set_template_from_resource(widget_class,
		"/io/github/malespiaut/Glame/glame_window.ui");
	gtk_widget_class_bind_template_child(widget_class, GlameWindow, stack);
	gtk_widget_class_bind_template_child(widget_class, GlameWindow,
					     swapfile_page);
	gtk_widget_class_bind_template_child(widget_class, GlameWindow, tree);
	gtk_widget_class_bind_template_child(widget_class, GlameWindow,
					     menu_button);
	gtk_widget_class_bind_template_child(widget_class, GlameWindow,
					     project_section);
	gtk_widget_class_bind_template_callback(widget_class, menu_toggled);
	gtk_widget_class_bind_template_callback(widget_class,
						swapfile_state_changed);
	gtk_widget_class_install_action(widget_class, "win.preferences", NULL,
					preferences_action);
	gtk_widget_class_install_action(widget_class, "win.console", NULL,
					console_action);
	gtk_widget_class_install_action(widget_class, "win.about", NULL,
					about_action);
	gtk_widget_class_install_action(widget_class, "win.rename", NULL,
					rename_action);
	gtk_widget_class_install_action(widget_class, "win.export", NULL,
					export_action);
	gtk_widget_class_install_action(widget_class, "win.import", NULL,
					import_action);
	gtk_widget_class_install_action(widget_class, "win.import-into-group",
					NULL, import_into_action);
	gtk_widget_class_install_action(widget_class, "win.edit-file", NULL,
					edit_file_action);
	gtk_widget_class_install_action(widget_class, "win.record-wave", NULL,
					record_wave_action);
	gtk_widget_class_install_action(widget_class, "win.new-network", NULL,
					new_network_action);
	gtk_widget_class_install_action(widget_class, "win.open-network", NULL,
					open_network_action);
	gtk_widget_class_install_action(widget_class, "win.load-plugin", NULL,
					load_plugin_action);
	for (i = 0; i < G_N_ELEMENTS(move_actions); i++) {
		gtk_widget_class_install_action(widget_class, move_actions[i],
						NULL, move_action);
	}
	glame_help_install(widget_class);

	/* Not as accelerators of the application: those come before the text
	 * fields and the user's shortcuts, which can use the same keys. */
	glame_accel_bind(widget_class, GLAME_ACCEL_PROJECT, GDK_KEY_x,
			 GDK_CONTROL_MASK, "win.cut");
	glame_accel_bind(widget_class, GLAME_ACCEL_PROJECT, GDK_KEY_v,
			 GDK_CONTROL_MASK, "win.paste-into");
	glame_accel_bind(widget_class, GLAME_ACCEL_PROJECT, GDK_KEY_v,
			 GDK_CONTROL_MASK | GDK_SHIFT_MASK,
			 "win.paste-before");
	glame_accel_bind(widget_class, GLAME_ACCEL_PROJECT, GDK_KEY_v,
			 GDK_CONTROL_MASK | GDK_ALT_MASK, "win.paste-after");
	glame_accel_bind(widget_class, GLAME_ACCEL_PROJECT, GDK_KEY_comma,
			 GDK_CONTROL_MASK, "win.preferences");
	glame_accel_bind(widget_class, GLAME_ACCEL_PROJECT, GDK_KEY_F2, 0,
			 "win.rename");
	glame_accel_bind(widget_class, GLAME_ACCEL_PROJECT, GDK_KEY_e,
			 GDK_CONTROL_MASK, "win.export");
	glame_accel_bind_to(widget_class, GLAME_ACCEL_PROJECT, GDK_KEY_F1, 0,
			    "help.open", "The Main Window");
}

static void dialog_changed(GlameWindow *self)
{
	GtkWidget *focus;

	import_waiting(self);
	/* A closed dialog gives the focus back. After the first import that is
	 * the page without projects, which is gone. */
	focus = gtk_window_get_focus(GTK_WINDOW(self));
	if (focus && !gtk_widget_get_mapped(focus)) {
		gtk_window_set_focus(GTK_WINDOW(self), NULL);
		gtk_widget_child_focus(GTK_WIDGET(self->tree),
				       GTK_DIR_TAB_FORWARD);
	}
}

static void glame_window_init(GlameWindow *self)
{
	GtkDropTarget *drop_target;
	guint i;

	self->waiting = g_list_store_new(G_TYPE_FILE);
	gtk_widget_init_template(GTK_WIDGET(self));
	g_signal_connect(self, "notify::visible-dialog",
			 G_CALLBACK(dialog_changed), NULL);
	self->tree_actions = glame_tree_actions_new(GTK_WIDGET(self));
	self->accel_problem = glame_accel_load();
	g_menu_append_submenu(self->project_section, _("Gro_up or Track"),
			      glame_tree_get_item_menu(self->tree));

	drop_target = gtk_drop_target_new(GDK_TYPE_FILE_LIST, GDK_ACTION_COPY);
	g_signal_connect_object(drop_target, "drop", G_CALLBACK(files_dropped),
				self, G_CONNECT_SWAPPED);
	gtk_widget_add_controller(GTK_WIDGET(self->tree),
				  GTK_EVENT_CONTROLLER(drop_target));

	/* Applying preferences and Scheme code would disturb the thread that
	 * opens the swapfile. */
	gtk_widget_action_set_enabled(GTK_WIDGET(self), "win.preferences",
				      FALSE);
	gtk_widget_action_set_enabled(GTK_WIDGET(self), "win.console", FALSE);
	gtk_widget_action_set_enabled(GTK_WIDGET(self), "win.rename", FALSE);
	gtk_widget_action_set_enabled(GTK_WIDGET(self), "win.export", FALSE);
	gtk_widget_action_set_enabled(GTK_WIDGET(self), "win.import", FALSE);
	gtk_widget_action_set_enabled(GTK_WIDGET(self),
				      "win.import-into-group", FALSE);
	for (i = 0; i < G_N_ELEMENTS(move_actions); i++) {
		gtk_widget_action_set_enabled(GTK_WIDGET(self),
					      move_actions[i], FALSE);
	}
	for (i = 0; i < G_N_ELEMENTS(editor_actions); i++) {
		gtk_widget_action_set_enabled(GTK_WIDGET(self),
					      editor_actions[i], FALSE);
	}
}

GlameWindow *glame_window_new(GlameApplication *app)
{
	return g_object_new(GLAME_TYPE_WINDOW, "application", app, NULL);
}
