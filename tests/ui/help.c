/* Every link to the manual opens a page that exists. */

#include "glame_add_node.h"
#include "glame_apply.h"
#include "glame_console.h"
#include "glame_export.h"
#include "glame_help.h"
#include "glame_import.h"
#include "glame_network_dialogs.h"
#include "glame_network_view.h"
#include "glame_network_window.h"
#include "glame_operation.h"
#include "glame_plugin_name.h"
#include "glame_preferences.h"
#include "glame_properties.h"
#include "glame_redirect.h"
#include "glame_swapfile_page.h"
#include "glame_wave_window.h"
#include "glame_window.h"
#include "glplugin.h"
#include "ui_test.h"

/* The name of the last page, without its directory */
static char *opened;

void __wrap_gtk_file_launcher_launch(GtkFileLauncher *launcher,
				     GtkWindow *parent,
				     GCancellable *cancellable,
				     GAsyncReadyCallback callback,
				     gpointer data);
gboolean __wrap_gtk_file_launcher_launch_finish(GtkFileLauncher *launcher,
						GAsyncResult *result,
						GError **error);

void __wrap_gtk_file_launcher_launch(GtkFileLauncher *launcher,
				     GtkWindow *parent,
				     GCancellable *cancellable,
				     GAsyncReadyCallback callback,
				     gpointer data)
{
	GTask *task = g_task_new(launcher, cancellable, callback, data);
	GFile *page = gtk_file_launcher_get_file(launcher);

	if (!g_file_query_exists(page, NULL)) {
		g_error("%s is missing", g_file_peek_path(page));
	}
	g_free(opened);
	opened = g_file_get_basename(page);
	g_task_return_boolean(task, TRUE);
	g_object_unref(task);
}

gboolean __wrap_gtk_file_launcher_launch_finish(GtkFileLauncher *launcher,
						GAsyncResult *result,
						GError **error)
{
	return g_task_propagate_boolean(G_TASK(result), error);
}

static void settle(void)
{
	while (g_main_context_iteration(NULL, FALSE)) {
	}
}

static void expect_opened(const char *page)
{
	settle();
	g_assert_cmpstr(opened, ==, page);
	g_clear_pointer(&opened, g_free);
}

static gboolean is_open(gpointer page)
{
	return glame_swapfile_page_state(page) == GLAME_SWAPFILE_OPEN;
}

static void open_project(GtkWindow *window)
{
	gpointer page = gtk_widget_get_template_child(
		GTK_WIDGET(window), GLAME_TYPE_WINDOW, "swapfile_page");

	if (glame_swapfile_page_state(page) == GLAME_SWAPFILE_WELCOME) {
		gtk_widget_activate_action(page, "swapfile.create", NULL);
	}
	ui_wait_until(is_open, page);
}


/* Every plugin.
 */

static void test_plugins(GtkWindow *window)
{
	plugin_t *plugin = NULL;
	int count = 0;

	while ((plugin = plugin_next(plugin))) {
		const char *node = plugin_query(plugin, PLUGIN_GUI_HELP_PATH);

		if (node) {
			g_test_message("%s: %s", plugin_name(plugin), node);
			glame_help_open(GTK_WIDGET(window), node);
			g_assert_nonnull(opened);
			g_clear_pointer(&opened, g_free);
			count++;
		}
	}
	g_assert_cmpint(count, >, 30);
	settle();
}


/* Every window and dialog.
 */

/* Opens the pages of all items for help in a menu. Returns their number. */
static int open_items(GtkWidget *window, GMenuModel *menu)
{
	int i, count = 0;

	for (i = 0; i < g_menu_model_get_n_items(menu); i++) {
		GMenuModel *section = g_menu_model_get_item_link(menu, i,
			G_MENU_LINK_SECTION);
		char *action = NULL;
		GVariant *target;

		if (section) {
			count += open_items(window, section);
			g_object_unref(section);
		}
		g_menu_model_get_item_attribute(menu, i,
						G_MENU_ATTRIBUTE_ACTION, "s",
						&action);
		if (g_strcmp0(action, "help.open") == 0) {
			target = g_menu_model_get_item_attribute_value(menu, i,
				G_MENU_ATTRIBUTE_TARGET, NULL);
			g_assert_true(gtk_widget_activate_action_variant(
				window, action, target));
			g_assert_nonnull(opened);
			g_clear_pointer(&opened, g_free);
			g_variant_unref(target);
			count++;
		}
		g_free(action);
	}

	return count;
}

/* The menu button is somewhere in the header bar. */
static GMenuModel *find_menu(GtkWidget *widget)
{
	GtkWidget *child;
	GMenuModel *menu;

	if (GTK_IS_MENU_BUTTON(widget)
	    && gtk_menu_button_get_primary(GTK_MENU_BUTTON(widget))) {
		return gtk_menu_button_get_menu_model(GTK_MENU_BUTTON(widget));
	}
	for (child = gtk_widget_get_first_child(widget); child;
	     child = gtk_widget_get_next_sibling(child)) {
		if ((menu = find_menu(child))) {
			return menu;
		}
	}

	return NULL;
}

static void check_window(GtkWindow *window, const char *page, int items)
{
	settle();
	ui_type_key(window, GDK_KEY_F1, 0);
	expect_opened(page);
	g_assert_cmpint(open_items(GTK_WIDGET(window),
				   find_menu(GTK_WIDGET(window))), ==, items);
	settle();
}

/* A dialog gets the focus a little after it appears. */
static gboolean has_dialog(gpointer window)
{
	AdwDialog *dialog = adw_application_window_get_visible_dialog(window);
	GtkWidget *focus = gtk_window_get_focus(window);

	return dialog && focus
		&& gtk_widget_is_ancestor(focus, GTK_WIDGET(dialog));
}

static void check_dialog(GtkWindow *window, gpointer dialog, const char *page)
{
	if (dialog) {
		adw_dialog_present(dialog, GTK_WIDGET(window));
	}
	ui_wait_until(has_dialog, window);
	ui_type_key(window, GDK_KEY_F1, 0);
	expect_opened(page);
	adw_dialog_force_close(adw_application_window_get_visible_dialog(
		ADW_APPLICATION_WINDOW(window)));
	settle();
}

static GtkWindow *active_window(void)
{
	settle();

	return gtk_application_get_active_window(
		GTK_APPLICATION(g_application_get_default()));
}

static GtkWindow *find_console(void)
{
	GListModel *windows = gtk_window_get_toplevels();
	GtkWindow *window = NULL;
	guint i;

	/* The list of toplevels keeps the window. */
	for (i = 0; !GLAME_IS_CONSOLE(window); i++) {
		window = g_list_model_get_item(windows, i);
		g_assert_nonnull(window);
		g_object_unref(window);
	}

	return window;
}

static gpsm_grp_t *new_tracks(void)
{
	gpsm_grp_t *group = gpsm_newgrp("group");

	gpsm_grp_append(group, (gpsm_item_t *)gpsm_newswfile("track"));

	return group;
}

static GtkWidget *find_help_button(GtkWidget *widget)
{
	GtkWidget *child, *found = NULL;

	if (GTK_IS_BUTTON(widget) && g_strcmp0(gtk_button_get_label(
		GTK_BUTTON(widget)), "_Help") == 0) {
		return widget;
	}
	for (child = gtk_widget_get_first_child(widget); child && !found;
	     child = gtk_widget_get_next_sibling(child)) {
		found = find_help_button(child);
	}

	return found;
}

static void check_nodes(GtkWindow *window, GPtrArray *filters,
			gboolean has_button, const char *page)
{
	GtkWidget *button;

	glame_show_node_params(gtk_window_get_child(window), filters);
	ui_wait_until(has_dialog, window);
	/* Typing changes the first parameter. */
	g_assert_true(GTK_IS_EDITABLE(gtk_window_get_focus(window)));
	button = find_help_button(GTK_WIDGET(
		adw_application_window_get_visible_dialog(
			ADW_APPLICATION_WINDOW(window))));
	g_assert_cmpint(button != NULL, ==, has_button);
	if (button) {
		g_signal_emit_by_name(button, "clicked");
		expect_opened(page);
	}
	check_dialog(window, NULL, page);
}

static filter_t *add_node(filter_t *net, const char *plugin, const char *name)
{
	filter_t *node = filter_instantiate(plugin_get(plugin));

	filter_add_node(net, node, name);

	return node;
}

static void test_nodes(GtkWindow *window)
{
	filter_t *net = filter_creat(NULL);
	filter_t *inner = filter_creat(NULL);
	filter_t *echo = add_node(net, "echo", "echo");
	filter_t *sine = add_node(net, "sine", "sine");
	GPtrArray *filters = g_ptr_array_new();
	filter_pipe_t *pipe;
	GtkWidget *parent;
	GtkWindow *other;

	open_project(window);
	filter_add_node(net, inner, "inner");
	glame_network_window_edit(GTK_WIDGET(window), net, NULL, NULL);
	other = active_window();
	parent = gtk_window_get_child(other);

	g_ptr_array_add(filters, echo);
	check_nodes(other, filters, TRUE, "Echo.html");
	g_ptr_array_add(filters, add_node(net, "echo", "second"));
	check_nodes(other, filters, TRUE, "Echo.html");
	/* Different filters have no page in common. */
	g_ptr_array_add(filters, sine);
	check_nodes(other, filters, FALSE, "The-Filternetwork-Editor.html");
	g_ptr_array_unref(filters);

	glame_show_node_about(parent, echo);
	check_dialog(other, NULL, "Echo.html");
	/* A network has no plugin. */
	glame_show_node_about(parent, inner);
	check_dialog(other, NULL, "Plugin-Collection.html");

	/* The other dialogs of the editor */
	pipe = filterport_connect(
		filterportdb_get_port(filter_portdb(sine), PORTNAME_OUT),
		filterportdb_get_port(filter_portdb(echo), PORTNAME_IN));
	g_assert_nonnull(pipe);
	glame_show_pipe_params(parent, pipe, filterpipe_sourceparamdb(pipe),
			       "Source");
	check_dialog(other, NULL, "The-Filternetwork-Editor.html");
	glame_show_network_params(parent, net);
	check_dialog(other, NULL, "The-Filternetwork-Editor.html");
	check_dialog(other, glame_add_node_new(),
		     "The-Filternetwork-Editor.html");
	check_dialog(other, glame_redirect_new_param(echo),
		     "The-Filternetwork-Editor.html");
	check_dialog(other, glame_plugin_name_new("Save", "Save", net),
		     "The-Filternetwork-Editor.html");
	gtk_window_destroy(other);
}

static void test_windows(GtkWindow *window)
{
	GListStore *files = g_list_store_new(G_TYPE_FILE);
	gpsm_grp_t *group;
	GlameItem *item;
	GtkWindow *other;
	filter_t *net;

	open_project(window);
	check_window(window, "The-Main-Window.html", 2);
	check_dialog(window, glame_preferences_new(),
		     "The-Preferences-Dialog.html");

	item = glame_item_get((gpsm_item_t *)gpsm_root());
	check_dialog(window, glame_import_new(G_LIST_MODEL(files), item),
		     "The-Import-Dialog.html");
	g_object_unref(item);
	g_object_unref(files);

	group = new_tracks();
	item = glame_item_get((gpsm_item_t *)group);
	check_dialog(window, glame_export_new(item, 0, 0),
		     "The-Export-Dialog.html");
	check_dialog(window, glame_properties_new(item),
		     "The-Main-Window.html");
	g_object_unref(item);
	glame_wave_window_open(GTK_WIDGET(window), (gpsm_item_t *)group);
	gpsm_item_destroy((gpsm_item_t *)group);

	other = active_window();
	g_assert_true(GLAME_IS_WAVE_WINDOW(other));
	check_window(other, "The-Wave-Editor.html", 1);
	check_dialog(other, glame_apply_new((gpsm_item_t *)new_tracks(), 0, 0),
		     "The-Apply-Filter-Dialog.html");
	glame_operation_start(GTK_WIDGET(other), "normalize",
			      (gpsm_item_t *)new_tracks(), 0, 0);
	check_dialog(other, NULL, "Normalize.html");
	gtk_window_destroy(other);

	net = filter_creat(NULL);
	filter_add_node(net, filter_instantiate(plugin_get("sine")), "sine");
	glame_network_window_edit(GTK_WIDGET(window), net, NULL, NULL);
	other = active_window();
	g_assert_true(GLAME_IS_NETWORK_WINDOW(other));
	check_window(other, "The-Filternetwork-Editor.html", 1);
	/* To the node */
	gtk_widget_child_focus(GTK_WIDGET(other), GTK_DIR_TAB_FORWARD);
	ui_type_key(other, GDK_KEY_F1, 0);
	expect_opened("Generating-Waves.html");
	gtk_window_destroy(other);

	glame_app_show_console(GLAME_APPLICATION(
		g_application_get_default()));
	settle();
	other = find_console();
	ui_type_key(other, GDK_KEY_F1, 0);
	expect_opened("Console-Frontend.html");
}

void add_tests(void)
{
	ui_add_test("/help/plugins", test_plugins);
	ui_add_test("/help/windows", test_windows);
	ui_add_test("/help/nodes", test_nodes);
}
