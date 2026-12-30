/* The context menus of the network editor, and what they open. */

#include "glame_add_node.h"
#include "glame_network_node.h"
#include "glame_network_pipe.h"
#include "glame_network_view.h"
#include "glame_network_window.h"
#include "glame_redirect.h"
#include "glconfig.h"
#include "glscript.h"
#include "ui_test.h"

/* Replaced functions
 */

static guint button = GDK_BUTTON_SECONDARY;

guint __wrap_gtk_gesture_single_get_current_button(GtkGestureSingle *gesture)
{
	return button;
}

static char *launched;
static gboolean can_launch;

void __wrap_gtk_file_launcher_launch(GtkFileLauncher *launcher,
				     GtkWindow *parent,
				     GCancellable *cancellable,
				     GAsyncReadyCallback callback,
				     gpointer data)
{
	GTask *task = g_task_new(launcher, cancellable, callback, data);

	g_free(launched);
	launched = g_file_get_path(gtk_file_launcher_get_file(launcher));
	if (can_launch) {
		g_task_return_boolean(task, TRUE);
	} else {
		g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_FAILED,
					"No application");
	}
	g_object_unref(task);
}

gboolean __wrap_gtk_file_launcher_launch_finish(GtkFileLauncher *launcher,
						GAsyncResult *result,
						GError **error)
{
	return g_task_propagate_boolean(G_TASK(result), error);
}


/* Widgets
 */

static gboolean is_mapped(gpointer widget)
{
	return gtk_widget_get_mapped(widget);
}

static gboolean is_null(gpointer pointer)
{
	return *(gpointer *)pointer == NULL;
}

static void settle(void)
{
	while (g_main_context_iteration(NULL, FALSE)) {
	}
}

/* Returns the first widget of a type with this text in a property, or any if
 * text is NULL. */
static GtkWidget *find_widget(GtkWidget *widget, const char *type,
			      const char *property, const char *text)
{
	GtkWidget *child, *found = NULL;

	if (g_type_is_a(G_OBJECT_TYPE(widget), g_type_from_name(type))) {
		char *value = NULL;

		if (text) {
			g_object_get(widget, property, &value, NULL);
		}
		if (g_strcmp0(value, text) == 0) {
			g_free(value);
			return widget;
		}
		g_free(value);
	}
	for (child = gtk_widget_get_first_child(widget); child && !found;
	     child = gtk_widget_get_next_sibling(child)) {
		found = find_widget(child, type, property, text);
	}

	return found;
}

static GtkWidget *find_row(GtkWidget *widget, const char *title)
{
	return find_widget(widget, "AdwPreferencesRow", "title", title);
}

/* A network in its own window.
 */

typedef struct {
	filter_t *net;
	SCM handle;		/* Scheme deletes the network without it. */
	GtkWindow *window;
	GtkWidget *view;
} fixture_t;

static GtkWindow *find_window(filter_t *net)
{
	GList *item = gtk_application_get_windows(
		GTK_APPLICATION(g_application_get_default()));
	GtkWindow *found = NULL;

	for (; item; item = item->next) {
		if (GLAME_IS_NETWORK_WINDOW(item->data)
		    && g_str_equal(gtk_window_get_title(item->data),
				   filter_name(net) ? filter_name(net) : "")) {
			g_assert_null(found);
			found = item->data;
		}
	}

	return found;
}

static void open_window(fixture_t *fixture, GtkWindow *parent, filter_t *net)
{
	fixture->net = net;
	fixture->handle = scm_gc_protect_object(filter2scm(net));
	glame_network_window_open(GTK_WIDGET(parent), net);
	fixture->window = find_window(net);
	fixture->view = find_widget(GTK_WIDGET(fixture->window),
				    "GlameNetworkView", NULL, NULL);
	ui_wait_until(is_mapped, fixture->view);
	ui_save_png(fixture->window, "menu-network.png");
}

static filter_t *add(filter_t *net, const char *plugin, const char *name,
		     const char *x, const char *y)
{
	filter_t *filter = filter_instantiate(plugin_get(plugin));

	g_assert_nonnull(filter);
	g_assert_cmpint(filter_add_node(net, filter, name), ==, 0);
	filter_set_property(filter, "canvas_x", x);
	filter_set_property(filter, "canvas_y", y);

	return filter;
}

static filter_pipe_t *connect_nodes(filter_t *from, filter_t *to)
{
	filter_pipe_t *pipe = filterport_connect(
		filterportdb_get_port(filter_portdb(from), "out"),
		filterportdb_get_port(filter_portdb(to), "in"));

	g_assert_nonnull(pipe);

	return pipe;
}

/* sine a, sine b and sine c, with a and b in the mixer m. */
static void show(fixture_t *fixture, GtkWindow *parent)
{
	filter_t *net = filter_creat(NULL);
	filter_t *m = add(net, "mix", "m", "200", "50");

	connect_nodes(add(net, "sine", "a", "0", "0"), m);
	connect_nodes(add(net, "sine", "b", "0", "120"), m);
	add(net, "sine", "c", "200", "200");
	open_window(fixture, parent, net);
}

/* Closes the window, which follows the network. */
static void finish(fixture_t *fixture)
{
	GtkWindow *window = fixture->window;

	g_object_add_weak_pointer(G_OBJECT(window), (gpointer *)&window);
	filter_delete(fixture->net);
	scm_gc_unprotect_object(fixture->handle);
	ui_wait_until(is_null, &window);
}

static filter_t *get_filter(fixture_t *fixture, const char *name)
{
	filter_t *filter = filter_get_node(fixture->net, name);

	g_assert_nonnull(filter);

	return filter;
}

static GtkWidget *find_node(fixture_t *fixture, const char *name)
{
	filter_t *filter = get_filter(fixture, name);
	GtkWidget *node = gtk_widget_get_first_child(fixture->view);

	while (node && (!GLAME_IS_NETWORK_NODE(node)
			|| glame_network_node_get_filter(
				GLAME_NETWORK_NODE(node)) != filter)) {
		node = gtk_widget_get_next_sibling(node);
	}
	g_assert_nonnull(node);

	return node;
}

static GtkWidget *find_port(fixture_t *fixture, const char *name,
			    const char *label)
{
	GtkWidget *port = glame_network_node_find_port(
		GLAME_NETWORK_NODE(find_node(fixture, name)),
		filterportdb_get_port(filter_portdb(get_filter(fixture, name)),
				      label));

	g_assert_nonnull(port);

	return port;
}

static GtkWidget *find_pipe(fixture_t *fixture)
{
	GtkWidget *pipe = find_widget(fixture->view, "GlameNetworkPipe", NULL,
				      NULL);

	g_assert_nonnull(pipe);

	return pipe;
}

static void act(fixture_t *fixture, const char *action)
{
	g_assert_true(gtk_widget_activate_action(fixture->view, action, NULL));
}

/* Selects the nodes of a list that ends with NULL. The last one has the focus.
 */
static void select_nodes(fixture_t *fixture, const char *name, ...)
{
	va_list names;

	gtk_widget_grab_focus(find_node(fixture, name));
	act(fixture, "network.connect");
	va_start(names, name);
	while ((name = va_arg(names, const char *))) {
		gtk_widget_grab_focus(find_node(fixture, name));
		act(fixture, "network.toggle");
	}
	va_end(names);
}


/* Menus
 */

static GtkWidget *get_popup(fixture_t *fixture)
{
	return find_widget(fixture->view, "GtkPopoverMenu", NULL, NULL);
}

static GtkWidget *open_menu(fixture_t *fixture, GtkWidget *target)
{
	GtkWidget *popup;

	gtk_widget_grab_focus(target);
	ui_press_key(fixture->view, GDK_KEY_F10, GDK_SHIFT_MASK);
	popup = get_popup(fixture);
	g_assert_nonnull(popup);
	ui_wait_until(is_mapped, popup);

	return popup;
}

static GtkWidget *find_entry(GtkWidget *popup, const char *text)
{
	return find_widget(popup, "GtkModelButton", "text", text);
}

static gboolean has_no_popup(gpointer fixture)
{
	return get_popup(fixture) == NULL;
}

static void close_menu(fixture_t *fixture)
{
	gtk_popover_popdown(GTK_POPOVER(get_popup(fixture)));
	ui_wait_until(has_no_popup, fixture);
}

/* Opens the menu of target and chooses an entry. */
static void choose(fixture_t *fixture, GtkWidget *target, const char *text)
{
	GtkWidget *entry = find_entry(open_menu(fixture, target), text);

	g_assert_nonnull(entry);
	g_assert_true(gtk_widget_get_sensitive(entry));
	gtk_widget_activate(entry);
	ui_wait_until(has_no_popup, fixture);
}

static void expect_entries(fixture_t *fixture, GtkWidget *target, ...)
{
	GtkWidget *popup = open_menu(fixture, target);
	va_list entries;
	const char *text;

	va_start(entries, target);
	while ((text = va_arg(entries, const char *))) {
		gboolean expected = *text != '!';

		if ((find_entry(popup, expected ? text : text + 1) != NULL)
		    != expected) {
			g_error("Entry %s", text);
		}
	}
	va_end(entries);
	close_menu(fixture);
}


/* Dialogs
 */

static gboolean has_dialog(gpointer window)
{
	AdwDialog *dialog = adw_application_window_get_visible_dialog(window);

	return dialog && gtk_widget_get_mapped(adw_dialog_get_child(dialog));
}

static gboolean has_no_dialog(gpointer window)
{
	return !adw_application_window_get_visible_dialog(window);
}

static GtkWidget *get_dialog(fixture_t *fixture)
{
	ui_wait_until(has_dialog, fixture->window);

	return GTK_WIDGET(adw_application_window_get_visible_dialog(
		ADW_APPLICATION_WINDOW(fixture->window)));
}

static void wait_closed(fixture_t *fixture)
{
	ui_wait_until(has_no_dialog, fixture->window);
}

static void close_dialog(fixture_t *fixture)
{
	adw_dialog_close(ADW_DIALOG(get_dialog(fixture)));
	wait_closed(fixture);
}

static void click(GtkWidget *widget, const char *label)
{
	GtkWidget *found = find_widget(widget, "GtkButton", "label", label);

	if (!found) {
		found = find_widget(widget, "GtkButton", "tooltip-text",
				    label);
	}
	g_assert_nonnull(found);
	g_assert_true(gtk_widget_get_sensitive(found));
	g_signal_emit_by_name(found, "clicked");
}

static void close_alert(fixture_t *fixture, const char *text)
{
	GtkWidget *dialog = get_dialog(fixture);

	g_assert_true(ADW_IS_ALERT_DIALOG(dialog));
	g_assert_cmpstr(adw_alert_dialog_get_body(ADW_ALERT_DIALOG(dialog)),
			==, text);
	close_dialog(fixture);
}

static double get_number(filter_t *filter, const char *label)
{
	return filterparam_val_double(filterparamdb_get_param(
		filter_paramdb(filter), label));
}

/* Types into the row of a parameter. */
static void set_row(GtkWidget *dialog, const char *title, double value)
{
	GtkWidget *row = find_row(dialog, title);

	g_assert_true(ADW_IS_SPIN_ROW(row));
	adw_spin_row_set_value(ADW_SPIN_ROW(row), value);
}


/* The menu of the canvas
 */

static void test_canvas(GtkWindow *window)
{
	fixture_t fixture;
	GtkWidget *dialog, *entry;
	filter_t *added;

	show(&fixture, window);
	choose(&fixture, fixture.view, "Add Node…");
	dialog = get_dialog(&fixture);
	g_assert_true(GLAME_IS_ADD_NODE(dialog));
	ui_save_png(fixture.window, "menu-add.png");
	/* By category, and by search. */
	g_assert_true(ui_has_label(dialog, "Synthesis"));
	g_assert_true(ui_has_label(dialog, "Routing"));
	entry = find_widget(dialog, "GtkSearchEntry", NULL, NULL);
	/* An empty list does not take the focus. */
	gtk_editable_set_text(GTK_EDITABLE(entry), "no such filter");
	gtk_widget_grab_focus(entry);
	gtk_widget_child_focus(dialog, GTK_DIR_TAB_FORWARD);
	g_assert_true(gtk_widget_is_ancestor(
		gtk_window_get_focus(fixture.window), entry));
	gtk_editable_set_text(GTK_EDITABLE(entry), "volume_adjust");
	ui_save_png(fixture.window, "menu-search.png");
	g_signal_emit_by_name(entry, "activate");
	wait_closed(&fixture);
	added = get_filter(&fixture, "volume_adjust");
	g_assert_cmpint(filter_nrnodes(fixture.net), ==, 5);
	g_assert_true(gtk_window_get_focus(fixture.window)
		      == find_node(&fixture, "volume_adjust"));
	ui_save_png(fixture.window, "menu-added.png");

	/* Again, by a click on the row. */
	ui_press_key(fixture.view, GDK_KEY_Insert, 0);
	dialog = get_dialog(&fixture);
	g_signal_emit_by_name(find_widget(dialog, "GtkListBox", NULL, NULL),
			      "row-activated",
			      find_row(dialog, "Volume Adjust"));
	wait_closed(&fixture);
	g_assert_cmpint(filter_nrnodes(fixture.net), ==, 6);

	/* A copy arrives with its parameters. */
	filterparam_set_double(filterparamdb_get_param(filter_paramdb(added),
						       "factor"), 0.25);
	choose(&fixture, find_node(&fixture, "volume_adjust"), "Copy");
	choose(&fixture, fixture.view, "Paste");
	g_assert_cmpint(filter_nrnodes(fixture.net), ==, 7);
	added = glame_network_node_get_filter(GLAME_NETWORK_NODE(
		gtk_window_get_focus(fixture.window)));
	/* The plugin converts it to decibels and back. */
	g_assert_cmpfloat_with_epsilon(get_number(added, "factor"), 0.25,
				       1e-5);

	choose(&fixture, fixture.view, "Network Properties");
	get_dialog(&fixture);
	close_dialog(&fixture);
	finish(&fixture);
}


/* The menu of a node
 */

static void test_node_edit(GtkWindow *window)
{
	fixture_t fixture;
	filter_t *net;

	show(&fixture, window);
	expect_entries(&fixture, find_node(&fixture, "a"), "Properties",
		       "Redirect Parameter…", "Copy", "Delete", "About Node",
		       "Help", "!Group", "!Collapse", "!Expand", "!Open Down",
		       NULL);
	/* A node without parameters. */
	add(fixture.net, "one2n", "none", "300", "0");
	expect_entries(&fixture, find_node(&fixture, "none"), "!Properties",
		       "!Redirect Parameter…", "About Node", NULL);
	filter_delete(get_filter(&fixture, "none"));

	/* The menu of a node outside the selection is for that node. */
	select_nodes(&fixture, "a", "b", NULL);
	choose(&fixture, find_node(&fixture, "c"), "Delete");
	g_assert_null(filter_get_node(fixture.net, "c"));
	g_assert_cmpint(filter_nrnodes(fixture.net), ==, 3);

	/* Grouped nodes are selected together. */
	select_nodes(&fixture, "a", "b", NULL);
	choose(&fixture, find_node(&fixture, "b"), "Group");
	select_nodes(&fixture, "a", NULL);
	expect_entries(&fixture, find_node(&fixture, "a"), "Ungroup", NULL);
	choose(&fixture, find_node(&fixture, "a"), "Ungroup");
	select_nodes(&fixture, "a", NULL);
	expect_entries(&fixture, find_node(&fixture, "a"), "!Ungroup", NULL);

	select_nodes(&fixture, "a", "m", NULL);
	choose(&fixture, find_node(&fixture, "m"), "Collapse");
	g_assert_cmpint(filter_nrnodes(fixture.net), ==, 2);
	net = get_filter(&fixture, "Collapsed");
	g_assert_cmpint(filter_nrnodes(net), ==, 2);
	expect_entries(&fixture, find_node(&fixture, "Collapsed"), "Expand",
		       "Open Down", "About Node", "Help", "!Collapse", NULL);
	choose(&fixture, find_node(&fixture, "Collapsed"), "Expand");
	g_assert_cmpint(filter_nrnodes(fixture.net), ==, 3);
	g_assert_cmpint(filterport_nrpipes(filterportdb_get_port(
		filter_portdb(get_filter(&fixture, "m")), "in")), ==, 2);

	/* Delete is for the whole selection. */
	select_nodes(&fixture, "a", "b", NULL);
	choose(&fixture, find_node(&fixture, "a"), "Delete");
	g_assert_cmpint(filter_nrnodes(fixture.net), ==, 1);
	finish(&fixture);
}

static void test_open_down(GtkWindow *window)
{
	fixture_t fixture;
	GtkWindow *inner;
	GtkWidget *view;

	show(&fixture, window);
	select_nodes(&fixture, "a", "m", NULL);
	act(&fixture, "network.collapse");
	choose(&fixture, find_node(&fixture, "Collapsed"), "Open Down");
	inner = find_window(get_filter(&fixture, "Collapsed"));
	g_assert_nonnull(inner);
	view = find_widget(GTK_WIDGET(inner), "GlameNetworkView", NULL, NULL);
	ui_wait_until(is_mapped, view);
	ui_save_png(inner, "menu-open-down.png");
	g_assert_nonnull(find_widget(view, "GlameNetworkPipe", NULL, NULL));

	/* Once is enough. find_window() checks that. */
	choose(&fixture, find_node(&fixture, "Collapsed"), "Open Down");
	g_assert_true(find_window(get_filter(&fixture, "Collapsed"))
		      == inner);

	/* The window goes with the network, for example when it expands. */
	g_object_add_weak_pointer(G_OBJECT(inner), (gpointer *)&inner);
	choose(&fixture, find_node(&fixture, "Collapsed"), "Expand");
	ui_wait_until(is_null, &inner);
	finish(&fixture);
}

static void test_about(GtkWindow *window)
{
	fixture_t fixture;
	GtkWidget *dialog;

	show(&fixture, window);
	choose(&fixture, find_node(&fixture, "a"), "About Node");
	dialog = get_dialog(&fixture);
	ui_save_png(fixture.window, "menu-about.png");
	g_assert_true(ui_has_label(dialog, plugin_query(
		get_filter(&fixture, "a")->plugin, PLUGIN_DESCRIPTION)));
	g_assert_nonnull(find_row(dialog, "out"));
	g_assert_nonnull(find_row(dialog, "frequency"));
	close_dialog(&fixture);

	/* A collapsed network has no plugin. */
	select_nodes(&fixture, "a", "b", NULL);
	act(&fixture, "network.collapse");
	choose(&fixture, find_node(&fixture, "Collapsed"), "About Node");
	dialog = get_dialog(&fixture);
	g_assert_true(ui_has_label(dialog,
				   "This item does not have a description"));
	close_dialog(&fixture);

	can_launch = TRUE;
	choose(&fixture, find_node(&fixture, "Collapsed"), "Help");
	settle();
	g_assert_true(g_str_has_suffix(launched, "/Plugin-Collection.html"));
	can_launch = FALSE;
	choose(&fixture, find_node(&fixture, "c"), "Help");
	settle();
	g_assert_true(g_str_has_suffix(launched, "/Generating-Waves.html"));
	close_alert(&fixture, "No application");
	g_clear_pointer(&launched, g_free);
	finish(&fixture);
}


/* Properties
 */

static void test_properties(GtkWindow *window)
{
	fixture_t fixture;
	GtkWidget *dialog;

	show(&fixture, window);
	choose(&fixture, find_node(&fixture, "a"), "Properties");
	dialog = get_dialog(&fixture);
	set_row(dialog, "frequency", 880);
	ui_save_png(fixture.window, "menu-properties.png");
	g_assert_cmpfloat(get_number(get_filter(&fixture, "a"), "frequency"),
			  ==, 880);
	g_assert_cmpfloat(get_number(get_filter(&fixture, "b"), "frequency"),
			  !=, 880);
	close_dialog(&fixture);

	/* A locked node. */
	filter_set_property(get_filter(&fixture, "a"), "immutable", "1");
	expect_entries(&fixture, find_node(&fixture, "a"), "!Properties",
		       "Redirect Parameter…", NULL);
	gtk_widget_grab_focus(find_node(&fixture, "a"));
	ui_press_key(fixture.view, GDK_KEY_Return, GDK_ALT_MASK);
	g_assert_true(has_no_dialog(fixture.window));

	/* The dialog of the others leaves it out. */
	select_nodes(&fixture, "a", "b", "c", NULL);
	choose(&fixture, find_node(&fixture, "a"), "Properties");
	set_row(get_dialog(&fixture), "frequency", 220);
	g_assert_cmpfloat(get_number(get_filter(&fixture, "a"), "frequency"),
			  ==, 880);
	g_assert_cmpfloat(get_number(get_filter(&fixture, "b"), "frequency"),
			  ==, 220);
	g_assert_cmpfloat(get_number(get_filter(&fixture, "c"), "frequency"),
			  ==, 220);
	close_dialog(&fixture);
	finish(&fixture);
}

static void test_linked(GtkWindow *window)
{
	fixture_t fixture;
	GtkWidget *dialog;
	const char *names[] = { "a", "b", "c" };
	int i;

	show(&fixture, window);
	filterparam_set_double(filterparamdb_get_param(filter_paramdb(
		get_filter(&fixture, "b")), "amplitude"), 0.125);
	select_nodes(&fixture, "a", "b", "c", NULL);
	choose(&fixture, find_node(&fixture, "c"), "Properties");
	dialog = get_dialog(&fixture);
	ui_save_png(fixture.window, "menu-linked.png");

	/* Only looking changes nothing. */
	g_assert_cmpfloat(get_number(get_filter(&fixture, "b"), "amplitude"),
			  ==, 0.125);

	set_row(dialog, "frequency", 1234);
	for (i = 0; i < 3; i++) {
		g_assert_cmpfloat(get_number(get_filter(&fixture, names[i]),
					     "frequency"), ==, 1234);
	}
	/* What was not changed stays different. */
	g_assert_cmpfloat(get_number(get_filter(&fixture, "b"), "amplitude"), ==,
			  0.125);
	close_dialog(&fixture);
	settle();

	/* They are independent again. */
	for (i = 0; i < 3; i++) {
		filterparam_set_double(filterparamdb_get_param(filter_paramdb(
			get_filter(&fixture, names[i])), "frequency"),
				       100 + i);
	}
	for (i = 0; i < 3; i++) {
		g_assert_cmpfloat(get_number(get_filter(&fixture, names[i]),
					     "frequency"), ==, 100 + i);
	}
	finish(&fixture);
}

/* Nodes of one network plugin can have different parameters of one name. */
static void test_linked_types(GtkWindow *window)
{
	fixture_t fixture;
	filter_paramdb_t *params;
	char *text;

	show(&fixture, window);
	params = filter_paramdb(get_filter(&fixture, "b"));
	filterparamdb_delete_param(params, "frequency");
	filterparamdb_add_param_string(params, "frequency",
				       FILTER_PARAMTYPE_STRING, "high",
				       FILTERPARAM_END);
	select_nodes(&fixture, "a", "b", "c", NULL);
	act(&fixture, "network.properties");
	set_row(get_dialog(&fixture), "frequency", 1234);
	text = filterparam_to_string(filterparamdb_get_param(params,
							     "frequency"));
	g_assert_cmpstr(text, ==, "\"high\"");
	free(text);
	g_assert_cmpfloat(get_number(get_filter(&fixture, "c"), "frequency"),
			  ==, 1234);
	close_dialog(&fixture);
	finish(&fixture);
}

/* The points of a curve are properties, not part of its value. */
static void test_linked_curves(GtkWindow *window)
{
	filter_t *net = filter_creat(NULL);
	filter_param_t *params[3];
	fixture_t fixture;
	GtkWidget *curve;
	int i;

	for (i = 0; i < 3; i++) {
		char *x = g_strdup_printf("%d", 100 * i);
		char *name = g_strdup_printf("w%d", i);

		params[i] = filterparamdb_get_param(filter_paramdb(
			add(net, "wave", name, x, "0")), "wave");
		g_free(name);
		g_free(x);
	}
	open_window(&fixture, window, net);
	select_nodes(&fixture, "w0", "w1", "w2", NULL);
	act(&fixture, "network.properties");
	curve = find_widget(get_dialog(&fixture), "GlameCurve", NULL, NULL);
	gtk_widget_grab_focus(curve);
	ui_press_key(curve, GDK_KEY_Insert, 0);
	for (i = 0; i < 3; i++) {
		g_assert_nonnull(params[i]->u.buf);
		g_assert_true(params[i]->u.buf == params[0]->u.buf);
		g_assert_nonnull(filterparam_get_property(params[i],
			"curve-control-points-data"));
	}
	close_dialog(&fixture);
	finish(&fixture);
}

/* Nodes of different types each have their own controls. */
static void test_mixed(GtkWindow *window)
{
	fixture_t fixture;
	GtkWidget *dialog;

	show(&fixture, window);
	add(fixture.net, "volume_adjust", "<v>", "100", "200");
	add(fixture.net, "one2n", "none", "300", "0");
	select_nodes(&fixture, "a", "<v>", "none", NULL);
	choose(&fixture, find_node(&fixture, "a"), "Properties");
	dialog = get_dialog(&fixture);
	ui_save_png(fixture.window, "menu-mixed.png");
	g_assert_true(ui_has_label(dialog, "a"));
	g_assert_true(ui_has_label(dialog, "<v>"));
	g_assert_false(ui_has_label(dialog, "none"));
	set_row(dialog, "frequency", 500);
	g_assert_cmpfloat(get_number(get_filter(&fixture, "a"), "frequency"),
			  ==, 500);
	close_dialog(&fixture);
	finish(&fixture);
}


/* Ports, parameters and pipes
 */

static void set_name(GtkWidget *dialog, const char *name)
{
	gtk_editable_set_text(GTK_EDITABLE(find_row(dialog, "External Name")),
			      name);
}

/* The parameter, which gives the name. */
static void choose_param(GtkWidget *dialog, const char *label)
{
	AdwComboRow *row = ADW_COMBO_ROW(find_row(dialog, "Parameter"));
	GtkStringList *labels = GTK_STRING_LIST(adw_combo_row_get_model(row));
	guint i = 0;

	while (g_strcmp0(gtk_string_list_get_string(labels, i), label) != 0) {
		g_assert_cmpuint(i, <, g_list_model_get_n_items(
			G_LIST_MODEL(labels)));
		i++;
	}
	adw_combo_row_set_selected(row, i);
	g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(
		find_row(dialog, "External Name"))), ==, label);
}

static void test_redirect(GtkWindow *window)
{
	fixture_t fixture, outer;
	GtkWidget *dialog, *apply;
	filter_t *net, *inside;
	filter_param_t *param;

	show(&fixture, window);
	choose(&fixture, find_port(&fixture, "m", "out"), "Redirect Port…");
	dialog = get_dialog(&fixture);
	g_assert_true(GLAME_IS_REDIRECT(dialog));
	g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(
		find_row(dialog, "External Name"))), ==, "m_out");
	ui_save_png(fixture.window, "menu-redirect-port.png");
	set_name(dialog, "result");
	click(dialog, "_Redirect");
	wait_closed(&fixture);
	g_assert_true(gtk_widget_has_css_class(
		find_port(&fixture, "m", "out"), "external"));

	/* Once is enough. */
	choose(&fixture, find_port(&fixture, "m", "out"), "Redirect Port…");
	g_assert_true(has_no_dialog(fixture.window));
	g_assert_cmpint(filterportdb_nrports(filter_portdb(fixture.net)), ==,
			1);

	/* Another port cannot take the same name. */
	choose(&fixture, find_port(&fixture, "c", "out"), "Redirect Port…");
	dialog = get_dialog(&fixture);
	apply = find_widget(dialog, "GtkButton", "label", "_Redirect");
	g_assert_true(gtk_widget_get_sensitive(apply));
	set_name(dialog, "result");
	g_assert_false(gtk_widget_get_sensitive(apply));
	g_assert_true(ui_has_label(dialog,
				   "The network already has this name."));
	ui_save_png(fixture.window, "menu-redirect-used.png");
	set_name(dialog, "");
	g_assert_false(gtk_widget_get_sensitive(apply));
	close_dialog(&fixture);

	choose(&fixture, find_node(&fixture, "a"), "Redirect Parameter…");
	dialog = get_dialog(&fixture);
	choose_param(dialog, "amplitude");
	choose_param(dialog, "frequency");
	set_name(dialog, "pitch");
	ui_save_png(fixture.window, "menu-redirect-param.png");
	click(dialog, "_Redirect");
	wait_closed(&fixture);

	/* The network as a node in another one has both. */
	net = filter_creat(NULL);
	inside = filter_creat(fixture.net);
	g_assert_nonnull(inside);
	filter_add_node(net, inside, "inside");
	filter_set_property(inside, "canvas_x", "0");
	add(net, "null", "sink", "200", "0");
	/* find_window() tells windows by the title. */
	filter_delete(fixture.net);
	settle();
	scm_gc_unprotect_object(fixture.handle);
	open_window(&outer, window, net);
	ui_save_png(outer.window, "menu-as-node.png");
	g_assert_nonnull(filterport_connect(
		filterportdb_get_port(filter_portdb(inside), "result"),
		filterportdb_get_port(filter_portdb(
			get_filter(&outer, "sink")), "in")));
	g_assert_true(gtk_widget_get_mapped(find_port(&outer, "inside",
						      "result")));
	choose(&outer, find_node(&outer, "inside"), "Properties");
	dialog = get_dialog(&outer);
	set_row(dialog, "pitch", 333);
	ui_save_png(outer.window, "menu-as-node-properties.png");
	g_assert_cmpfloat(get_number(filter_get_node(inside, "a"),
				     "frequency"), ==, 333);
	g_assert_cmpfloat(get_number(filter_get_node(inside, "b"),
				     "frequency"), !=, 333);
	param = filterparamdb_get_param(filter_paramdb(inside), "pitch");
	g_assert_nonnull(filterparam_get_property(param,
						  FILTERPARAM_DESCRIPTION));
	close_dialog(&outer);
	finish(&outer);
}

/* Each parameter keeps its name, if the network does not have it yet. */
static void test_redirect_all(GtkWindow *window)
{
	fixture_t fixture;
	filter_paramdb_t *db;
	GtkWidget *dialog;

	show(&fixture, window);
	db = filter_paramdb(fixture.net);
	choose(&fixture, find_node(&fixture, "a"), "Redirect Parameter…");
	click(get_dialog(&fixture), "Redirect _All Parameters");
	wait_closed(&fixture);
	g_assert_nonnull(filterparamdb_get_param(db, "frequency"));
	g_assert_nonnull(filterparamdb_get_param(db, "amplitude"));
	g_assert_nonnull(filterparamdb_get_param(db, "rate"));

	filterparamdb_delete_param(db, "rate");
	choose(&fixture, find_node(&fixture, "b"), "Redirect Parameter…");
	dialog = get_dialog(&fixture);
	click(dialog, "Redirect _All Parameters");
	g_assert_true(ui_has_label(dialog, "The network already has these "
				   "names: position, amplitude, frequency"));
	g_assert_cmpstr(filterparam_get_property(filterparamdb_get_param(
		db, "rate"), FILTERPARAM_MAP_NODE), ==, "b");
	g_assert_cmpstr(filterparam_get_property(filterparamdb_get_param(
		db, "frequency"), FILTERPARAM_MAP_NODE), ==, "a");
	close_dialog(&fixture);
	finish(&fixture);
}

static void test_network_params(GtkWindow *window)
{
	fixture_t fixture;
	GtkWidget *dialog;

	show(&fixture, window);
	choose(&fixture, find_port(&fixture, "m", "out"), "Redirect Port…");
	click(get_dialog(&fixture), "_Redirect");
	wait_closed(&fixture);
	choose(&fixture, find_node(&fixture, "a"), "Redirect Parameter…");
	dialog = get_dialog(&fixture);
	choose_param(dialog, "frequency");
	click(dialog, "_Redirect");
	wait_closed(&fixture);

	/* The button in the header opens the same dialog as the menu. */
	click(GTK_WIDGET(fixture.window), "Network Properties");
	dialog = get_dialog(&fixture);
	g_assert_nonnull(find_row(dialog, "m_out"));
	g_assert_nonnull(find_row(dialog, "frequency"));
	ui_save_png(fixture.window, "menu-network-properties.png");

	click(dialog, "Delete frequency");
	g_assert_null(filterparamdb_get_param(filter_paramdb(fixture.net),
					      "frequency"));
	settle();
	g_assert_null(find_row(dialog, "frequency"));
	click(dialog, "Delete m_out");
	g_assert_cmpint(filterportdb_nrports(filter_portdb(fixture.net)), ==,
			0);
	settle();
	g_assert_null(find_row(dialog, "m_out"));
	g_assert_false(gtk_widget_has_css_class(
		find_port(&fixture, "m", "out"), "external"));
	ui_save_png(fixture.window, "menu-network-empty.png");
	close_dialog(&fixture);
	finish(&fixture);
}

static void test_pipe(GtkWindow *window)
{
	fixture_t fixture;
	filter_pipe_t *pipe;
	GtkWidget *dialog;

	show(&fixture, window);
	/* "a" and "b" have no parameters for their pipes, the mixer has. */
	expect_entries(&fixture, find_pipe(&fixture), "!Source Properties",
		       "Destination Properties", "Delete", NULL);
	pipe = glame_network_pipe_get_pipe(GLAME_NETWORK_PIPE(
		find_pipe(&fixture)));
	choose(&fixture, find_pipe(&fixture), "Destination Properties");
	dialog = get_dialog(&fixture);
	ui_save_png(fixture.window, "menu-pipe.png");
	set_row(dialog, "gain", 0.5);
	g_assert_cmpfloat(filterparam_val_double(filterparamdb_get_param(
		filterpipe_destparamdb(pipe), "gain")), ==, 0.5);
	close_dialog(&fixture);

	filterparamdb_add_param_double(filterpipe_sourceparamdb(pipe), "angle",
				      FILTER_PARAMTYPE_DOUBLE, 0,
				      FILTERPARAM_END);
	choose(&fixture, find_pipe(&fixture), "Source Properties");
	set_row(get_dialog(&fixture), "angle", 2);
	g_assert_cmpfloat(filterparam_val_double(filterparamdb_get_param(
		filterpipe_sourceparamdb(pipe), "angle")), ==, 2);
	close_dialog(&fixture);

	choose(&fixture, find_pipe(&fixture), "Delete");
	g_assert_cmpint(filterport_nrpipes(filterportdb_get_port(
		filter_portdb(get_filter(&fixture, "m")), "in")), ==, 1);
	g_assert_cmpint(filter_nrnodes(fixture.net), ==, 4);
	finish(&fixture);
}


/* What can go wrong
 */

/* Dialogs close when what they show goes away. */
static void test_deleted(GtkWindow *window)
{
	const char *actions[] = {
		"network.properties", "network.redirect", "network.about"
	};
	fixture_t fixture;
	guint i;

	for (i = 0; i < G_N_ELEMENTS(actions); i++) {
		show(&fixture, window);
		select_nodes(&fixture, "a", "b", NULL);
		act(&fixture, actions[i]);
		get_dialog(&fixture);
		filter_delete(get_filter(&fixture, "b"));
		wait_closed(&fixture);
		finish(&fixture);
	}

	show(&fixture, window);
	gtk_widget_grab_focus(find_port(&fixture, "c", "out"));
	act(&fixture, "network.redirect");
	get_dialog(&fixture);
	filter_delete(get_filter(&fixture, "c"));
	wait_closed(&fixture);

	gtk_widget_grab_focus(find_pipe(&fixture));
	act(&fixture, "network.dest-properties");
	get_dialog(&fixture);
	filter_delete(get_filter(&fixture, "m"));
	wait_closed(&fixture);

	/* A menu without its node does nothing. */
	open_menu(&fixture, find_node(&fixture, "a"));
	filter_delete(get_filter(&fixture, "a"));
	act(&fixture, "network.about");
	act(&fixture, "network.delete");
	g_assert_true(has_no_dialog(fixture.window));
	close_menu(&fixture);

	/* The whole network, with a menu and with a dialog. */
	open_menu(&fixture, fixture.view);
	finish(&fixture);
	show(&fixture, window);
	act(&fixture, "network.network-properties");
	get_dialog(&fixture);
	finish(&fixture);
}

/* The keys reach every menu. */
static void test_keyboard(GtkWindow *window)
{
	fixture_t fixture;
	GtkWidget *targets[4];
	guint i;

	show(&fixture, window);
	targets[0] = find_node(&fixture, "a");
	targets[1] = find_port(&fixture, "a", "out");
	targets[2] = find_pipe(&fixture);
	targets[3] = fixture.view;
	for (i = 0; i < G_N_ELEMENTS(targets); i++) {
		gtk_widget_grab_focus(targets[i]);
		ui_press_key(fixture.view, GDK_KEY_Menu, 0);
		g_assert_nonnull(get_popup(&fixture));
		ui_wait_until(is_mapped, get_popup(&fixture));
		g_assert_nonnull(find_entry(get_popup(&fixture),
			i == 0 ? "About Node" : i == 1 ? "Redirect Port…"
			: i == 2 ? "Destination Properties" : "Add Node…"));
		close_menu(&fixture);
		/* The focus comes back. */
		g_assert_true(gtk_window_get_focus(fixture.window)
			      == targets[i]);
	}

	/* Also after a dialog. */
	choose(&fixture, targets[0], "About Node");
	get_dialog(&fixture);
	close_dialog(&fixture);
	settle();
	g_assert_true(gtk_window_get_focus(fixture.window) == targets[0]);

	/* From a node to the canvas. */
	gtk_widget_grab_focus(targets[0]);
	ui_press_key(fixture.view, GDK_KEY_Escape, 0);
	g_assert_true(gtk_window_get_focus(fixture.window) == fixture.view);

	/* Alt+Return, for the node with the focus. */
	gtk_widget_grab_focus(targets[0]);
	ui_press_key(fixture.view, GDK_KEY_Return, GDK_ALT_MASK);
	get_dialog(&fixture);
	close_dialog(&fixture);
	finish(&fixture);
}

static GtkGesture *find_click(GtkWidget *view)
{
	GListModel *controllers = gtk_widget_observe_controllers(view);
	GtkGesture *found = NULL;
	guint i;

	for (i = 0; i < g_list_model_get_n_items(controllers); i++) {
		gpointer item = g_list_model_get_item(controllers, i);

		if (GTK_IS_GESTURE_CLICK(item)) {
			found = item;
		}
		g_object_unref(item);
	}
	g_object_unref(controllers);
	g_assert_nonnull(found);

	return found;
}

static void press(fixture_t *fixture, GtkWidget *widget, guint press_button,
		  int n_press)
{
	graphene_rect_t bounds;
	double x = gtk_widget_get_width(fixture->view) - 1;
	double y = 1;

	if (widget) {
		g_assert_true(gtk_widget_compute_bounds(widget, fixture->view,
							&bounds));
		x = bounds.origin.x + bounds.size.width / 2;
		y = bounds.origin.y + bounds.size.height / 2;
	}
	button = press_button;
	g_signal_emit_by_name(find_click(fixture->view), "pressed", n_press,
			      x, y);
}

static void test_mouse(GtkWindow *window)
{
	fixture_t fixture;
	GtkWidget *place;
	int mac, i;

	show(&fixture, window);
	for (mac = 0; mac < 2; mac++) {
		glame_config_set_long("edit_filter/macMode", mac);
		for (i = 0; i < 3; i++) {
			place = i == 0 ? find_node(&fixture, "c") : i == 1
				? find_port(&fixture, "c", "out") : NULL;
			press(&fixture, place, GDK_BUTTON_PRIMARY, 1);
			g_assert_null(get_popup(&fixture));
			press(&fixture, place, GDK_BUTTON_MIDDLE, 2);
			g_assert_null(get_popup(&fixture));
			press(&fixture, place, GDK_BUTTON_PRIMARY, 2);
			g_assert_true(!!get_popup(&fixture) == mac);
			if (mac) {
				close_menu(&fixture);
			}
			press(&fixture, place, GDK_BUTTON_SECONDARY, 1);
			g_assert_nonnull(get_popup(&fixture));
			g_assert_nonnull(find_entry(get_popup(&fixture),
				i == 0 ? "About Node" : i == 1
				? "Redirect Port…" : "Add Node…"));
			close_menu(&fixture);
		}
	}
	glame_config_set_long("edit_filter/macMode", 0);

	/* A new node arrives where the menu was. */
	press(&fixture, NULL, GDK_BUTTON_SECONDARY, 1);
	gtk_widget_activate(find_entry(get_popup(&fixture), "Add Node…"));
	place = get_dialog(&fixture);
	gtk_editable_set_text(GTK_EDITABLE(find_widget(
		place, "GtkSearchEntry", NULL, NULL)), "volume_adjust");
	g_signal_emit_by_name(find_widget(place, "GtkSearchEntry", NULL,
					  NULL), "activate");
	wait_closed(&fixture);
	g_assert_cmpint(atoi(filter_get_property(
		get_filter(&fixture, "volume_adjust"), "canvas_x")), >, 300);
	finish(&fixture);
}

void add_tests(void)
{
	ui_add_test("/network-menu/canvas", test_canvas);
	ui_add_test("/network-menu/node", test_node_edit);
	ui_add_test("/network-menu/open-down", test_open_down);
	ui_add_test("/network-menu/about", test_about);
	ui_add_test("/network-menu/properties", test_properties);
	ui_add_test("/network-menu/linked", test_linked);
	ui_add_test("/network-menu/linked-types", test_linked_types);
	ui_add_test("/network-menu/linked-curves", test_linked_curves);
	ui_add_test("/network-menu/mixed", test_mixed);
	ui_add_test("/network-menu/redirect", test_redirect);
	ui_add_test("/network-menu/redirect-all", test_redirect_all);
	ui_add_test("/network-menu/network", test_network_params);
	ui_add_test("/network-menu/pipe", test_pipe);
	ui_add_test("/network-menu/deleted", test_deleted);
	ui_add_test("/network-menu/keyboard", test_keyboard);
	ui_add_test("/network-menu/mouse", test_mouse);
}
