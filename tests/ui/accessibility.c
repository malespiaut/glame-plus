/* What screen readers get from the widgets that GLAME draws itself. */

#include "glame_knob.h"
#include "glame_curve.h"
#include "glame_import.h"
#include "glame_network_node.h"
#include "glame_network_pipe.h"
#include "glame_network_view.h"
#include "glame_operation.h"
#include "glame_param.h"
#include "glame_plugin_name.h"
#include "glame_preferences.h"
#include "glame_properties.h"
#include "glame_redirect.h"
#include "glame_wave_view.h"
#include "glame_wave_window.h"
#include "gpsm.h"
#include "swapfile.h"
#include "ui_test.h"

#define RATE 44100

/* Replaced functions
 */

static char *announced;

/* The accessibility backend for tests crashes here. */
void __wrap_gtk_accessible_announce(GtkAccessible *self, const char *message,
				    GtkAccessibleAnnouncementPriority priority)
{
	g_free(announced);
	announced = g_strdup(message);
}


/* Returns the widget number n of this type, or NULL. */
static GtkWidget *find(GtkWidget *widget, GType type, int *n)
{
	GtkWidget *child, *found;

	if (G_TYPE_CHECK_INSTANCE_TYPE(widget, type) && (*n)-- == 0) {
		return widget;
	}
	for (child = gtk_widget_get_first_child(widget); child;
	     child = gtk_widget_get_next_sibling(child)) {
		found = find(child, type, n);
		if (found) {
			return found;
		}
	}

	return NULL;
}

static gpointer get(gpointer widget, GType type, int n)
{
	GtkWidget *found = find(widget, type, &n);

	g_assert_nonnull(found);

	return found;
}

static gpointer show(GtkWindow *parent, GtkWidget *child)
{
	GtkWidget *window = gtk_window_new();

	gtk_window_set_transient_for(GTK_WINDOW(window), parent);
	gtk_window_set_child(GTK_WINDOW(window), child);
	gtk_window_present(GTK_WINDOW(window));

	return window;
}

static gboolean is_mapped(gpointer widget)
{
	return gtk_widget_get_mapped(widget);
}

/* Before its content is mapped, libadwaita 1.5 cannot close a dialog. */
static void present(AdwDialog *dialog, GtkWindow *window)
{
	adw_dialog_present(dialog, GTK_WIDGET(window));
	ui_wait_until(is_mapped, adw_dialog_get_child(dialog));
}

static void expect_label(gpointer widget, const char *label)
{
	gtk_test_accessible_assert_property(widget,
		GTK_ACCESSIBLE_PROPERTY_LABEL, label);
}

static void expect_description(gpointer widget, const char *text)
{
	gtk_test_accessible_assert_property(widget,
		GTK_ACCESSIBLE_PROPERTY_DESCRIPTION, text);
}


static void test_knob(GtkWindow *window)
{
	filter_t *filter = filter_creat(NULL);
	filter_param_t *param = filterparamdb_add_param_long(
		filter_paramdb(filter), "depth", FILTER_PARAMTYPE_LONG, 5,
		FILTERPARAM_END);
	GtkWidget *shown;
	gpointer knob;

	filterparam_set_property(param, FILTERPARAM_WIDGET, "knob");
	filterparam_set_range(param, 0.0, 20.0, 1.0, 4.0);
	shown = show(window, glame_param_panel_new(filter_paramdb(filter)));
	knob = get(shown, GLAME_TYPE_KNOB, 0);

	gtk_test_accessible_assert_role(knob, GTK_ACCESSIBLE_ROLE_SLIDER);
	expect_label(knob, "depth");
	gtk_test_accessible_assert_property(knob,
		GTK_ACCESSIBLE_PROPERTY_VALUE_MIN, 0.0);
	gtk_test_accessible_assert_property(knob,
		GTK_ACCESSIBLE_PROPERTY_VALUE_MAX, 20.0);
	gtk_test_accessible_assert_property(knob,
		GTK_ACCESSIBLE_PROPERTY_VALUE_NOW, 5.0);
	ui_press_key(knob, GDK_KEY_Up, 0);
	gtk_test_accessible_assert_property(knob,
		GTK_ACCESSIBLE_PROPERTY_VALUE_NOW, 6.0);
	gtk_test_accessible_assert_property(knob,
		GTK_ACCESSIBLE_PROPERTY_VALUE_TEXT, "6");

	/* GTK passes the value on only for this interface. */
	g_assert_true(GTK_IS_ACCESSIBLE_RANGE(knob));
	g_assert_true(GTK_ACCESSIBLE_RANGE_GET_IFACE(knob)
		      ->set_current_value(knob, 7.0));
	g_assert_cmpint(filterparam_val_long(param), ==, 7);

	gtk_window_destroy(GTK_WINDOW(shown));
	filter_delete(filter);
}

static void test_curve(GtkWindow *window)
{
	filter_t *filter = filter_creat(NULL);
	filter_param_t *param;
	void *null = NULL;
	GtkWidget *shown;
	gpointer curve;

	param = filterparamdb_add_param(filter_paramdb(filter), "wave",
					FILTER_PARAMTYPE_SBUF, &null,
					FILTERPARAM_END);
	shown = show(window, glame_param_panel_new(filter_paramdb(filter)));
	curve = get(shown, GLAME_TYPE_CURVE, 0);

	/* An application would be a window for screen readers. */
	gtk_test_accessible_assert_role(curve, GTK_ACCESSIBLE_ROLE_GROUP);
	expect_label(curve, "wave");
	expect_description(curve, gtk_widget_get_tooltip_text(curve));

	ui_press_key(curve, GDK_KEY_Insert, 0);
	expect_description(curve, "Point 1 of 1: position 0 %, value 0.00");
	ui_press_key(curve, GDK_KEY_Up, 0);
	expect_description(curve, "Point 1 of 1: position 0 %, value 0.02");
	ui_press_key(curve, GDK_KEY_Return, 0);
	expect_description(curve, "Point 2 of 2: position 50 %, value 0.02");
	ui_press_key(curve, GDK_KEY_Page_Up, 0);
	expect_description(curve, "Point 1 of 2: position 0 %, value 0.02");
	g_assert_cmpint(filterparam_set(param, &null), ==, 0);
	expect_description(curve, gtk_widget_get_tooltip_text(curve));

	gtk_window_destroy(GTK_WINDOW(shown));
	filter_delete(filter);
}

/* Screen readers miss a row with the role presentation, and the field in it. */
static void check_numbers(gpointer widget, int expected)
{
	GtkWidget *row;
	int i;

	for (i = 0; i < expected; i++) {
		row = get(widget, ADW_TYPE_SPIN_ROW, i);
		gtk_test_accessible_assert_role(row,
			GTK_ACCESSIBLE_ROLE_LIST_ITEM);
		gtk_test_accessible_assert_role(
			get(row, GTK_TYPE_SPIN_BUTTON, 0),
			GTK_ACCESSIBLE_ROLE_SPIN_BUTTON);
	}
	/* A new row needs a check, too. */
	g_assert_null(find(widget, ADW_TYPE_SPIN_ROW, &i));
}

static void test_number_rows(GtkWindow *window)
{
	const struct {
		GType type;
		int rows;
	} dialogs[] = {
		{ GLAME_TYPE_IMPORT, 1 },
		{ GLAME_TYPE_OPERATION, 4 },
		{ GLAME_TYPE_PREFERENCES, 5 },
		{ GLAME_TYPE_PROPERTIES, 1 },
	};
	filter_t *filter = filter_creat(NULL);
	AdwDialog *dialog;
	GtkWidget *shown;
	guint i;

	for (i = 0; i < G_N_ELEMENTS(dialogs); i++) {
		dialog = g_object_new(dialogs[i].type, NULL);
		present(dialog, window);
		check_numbers(dialog, dialogs[i].rows);
		adw_dialog_force_close(dialog);
	}

	filterparamdb_add_param_long(filter_paramdb(filter), "count",
				     FILTER_PARAMTYPE_LONG, 5,
				     FILTERPARAM_END);
	shown = show(window, glame_param_panel_new(filter_paramdb(filter)));
	check_numbers(shown, 1);
	gtk_window_destroy(GTK_WINDOW(shown));
	filter_delete(filter);
}


static gpsm_grp_t *new_tracks(void)
{
	static int count;
	char *path = g_strdup_printf("%s/swap%i", g_get_home_dir(), count++);
	gpsm_grp_t *group;
	int i;

	g_assert_cmpint(swapfile_creat(path, 0), ==, 0);
	g_assert_cmpint(gpsm_init(path, 5), ==, 0);
	g_free(path);
	group = gpsm_newgrp("group");
	for (i = 0; i < 2; i++) {
		gpsm_swfile_t *track = gpsm_newswfile_with(
			i ? "right" : "left", RATE, 0.0);
		swfd_t fd = sw_open(gpsm_swfile_filename(track), O_RDWR);

		g_assert_cmpint(sw_ftruncate(fd, 2 * RATE * SAMPLE_SIZE), ==,
				0);
		sw_close(fd);
		gpsm_invalidate_swapfile(gpsm_swfile_filename(track));
		g_assert_cmpint(gpsm_item_place(group, (gpsm_item_t *)track, 0,
						i), ==, 0);
	}

	return group;
}

static void test_wave_view(GtkWindow *window)
{
	static const char *toggles[] = { "Active", "Record", "Mute", "Solo" };
	gpsm_grp_t *group = new_tracks();
	gpsm_item_t *tracks[] = {
		gpsm_grp_first(group),
		gpsm_grp_next(group, gpsm_grp_first(group)),
	};
	gpointer view = glame_wave_view_new(group);
	GtkWidget *shown = show(window, view);
	gpointer toggle, header;
	guint i;

	gtk_test_accessible_assert_role(view, GTK_ACCESSIBLE_ROLE_GROUP);
	expect_label(view, "Waveform");
	expect_description(view, "Marker: 0:00.000\nSelection: none");
	glame_wave_view_set_marker(view, RATE);
	expect_description(view, "Marker: 0:01.000\nSelection: none");
	glame_wave_view_set_selection(view, 0, RATE);
	expect_description(view, "Marker: 0:01.000\n"
			   "Selection: 0:00.000 \u2013 0:01.000");
	/* Playback does not interrupt. */
	glame_wave_view_play_marker(view, 0);
	expect_description(view, "Marker: 0:01.000\n"
			   "Selection: 0:00.000 \u2013 0:01.000");
	ui_press_key(view, GDK_KEY_End, GDK_CONTROL_MASK);
	expect_description(view, "Marker: 0:02.000\n"
			   "Selection: 0:00.000 \u2013 0:01.000");

	for (i = 0; i < 4; i++) {
		toggle = get(view, GTK_TYPE_TOGGLE_BUTTON, 4 + i);
		gtk_test_accessible_assert_role(toggle,
			GTK_ACCESSIBLE_ROLE_TOGGLE_BUTTON);
		expect_label(toggle, toggles[i]);
		/* A shape shows its state, not only a shade. */
		g_assert_true(gtk_widget_has_css_class(toggle, "marked"));
	}
	gtk_test_accessible_assert_state(toggle, GTK_ACCESSIBLE_STATE_PRESSED,
					 GTK_ACCESSIBLE_TRISTATE_FALSE);
	gtk_toggle_button_set_active(toggle, TRUE);
	gtk_test_accessible_assert_state(toggle, GTK_ACCESSIBLE_STATE_PRESSED,
					 GTK_ACCESSIBLE_TRISTATE_TRUE);

	header = gtk_widget_get_parent(toggle);
	gtk_test_accessible_assert_role(header, GTK_ACCESSIBLE_ROLE_GROUP);
	expect_label(header, "Track 2: right");
	gpsm_item_set_label(tracks[1], "bass");
	expect_label(header, "Track 2: bass");
	gpsm_item_destroy(tracks[0]);
	expect_label(header, "Track 1: bass");

	gtk_window_destroy(GTK_WINDOW(shown));
	gpsm_item_destroy((gpsm_item_t *)group);
	gpsm_close();
}

/* The main part of a split button must not have the name of its menu. */
static void test_split_buttons(GtkWindow *window)
{
	gpsm_grp_t *group = new_tracks();
	GtkWidget *editor;

	glame_wave_window_open(GTK_WIDGET(window), (gpsm_item_t *)group);
	editor = GTK_WIDGET(glame_wave_window_get_active());
	ui_save_png(GTK_WINDOW(editor), "accessibility-wave.png");
	expect_label(get(editor, ADW_TYPE_SPLIT_BUTTON, 0), "Play");
	expect_label(get(editor, ADW_TYPE_SPLIT_BUTTON, 1), "Record");

	gtk_window_destroy(GTK_WINDOW(editor));
	gpsm_item_destroy((gpsm_item_t *)group);
	gpsm_close();
}


static filter_t *add_node(filter_t *net, const char *plugin, const char *name,
			  const char *x)
{
	filter_t *node = filter_instantiate(plugin_get(plugin));

	g_assert_cmpint(filter_add_node(net, node, name), ==, 0);
	filter_set_property(node, "canvas_x", x);
	filter_set_property(node, "canvas_y", "0");

	return node;
}

static void test_network(GtkWindow *window)
{
	filter_t *net = filter_creat(NULL);
	filter_t *sine = add_node(net, "sine", "tone", "0");
	filter_t *mix = add_node(net, "mix", "mixer", "200");
	gpointer view, node, target, name, source, input, output;
	GtkWidget *shown, *scrolled = gtk_scrolled_window_new();
	GtkWidget *icon;
	filter_port_t *port;

	view = glame_network_view_new(net);
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scrolled), view);
	shown = show(window, scrolled);
	gtk_window_set_default_size(GTK_WINDOW(shown), 500, 300);
	ui_save_png(GTK_WINDOW(shown), "accessibility-network.png");
	gtk_test_accessible_assert_role(view, GTK_ACCESSIBLE_ROLE_GROUP);
	expect_label(view, "Network");

	node = get(view, GLAME_TYPE_NETWORK_NODE, 0);
	target = get(view, GLAME_TYPE_NETWORK_NODE, 1);
	name = gtk_widget_get_template_child(node, GLAME_TYPE_NETWORK_NODE,
					     "name");
	gtk_test_accessible_assert_role(node, GTK_ACCESSIBLE_ROLE_GROUP);
	gtk_test_accessible_assert_relation(node,
		GTK_ACCESSIBLE_RELATION_LABELLED_BY, name, NULL);
	g_assert_cmpstr(gtk_label_get_text(name), ==, "tone");
	expect_description(node, "");

	/* A failed node says so, and has an icon besides the colour. */
	icon = GTK_WIDGET(gtk_widget_get_template_child(node,
		GLAME_TYPE_NETWORK_NODE, "error"));
	g_assert_false(gtk_widget_get_visible(icon));
	sine->glerrno = -1;
	glame_network_node_sync(node);
	g_assert_true(gtk_widget_get_visible(icon));
	g_assert_true(gtk_test_accessible_has_property(node,
		GTK_ACCESSIBLE_PROPERTY_DESCRIPTION));
	ui_save_png(GTK_WINDOW(shown), "accessibility-failed.png");

	/* A control port has another shape, and its tooltip, which GTK also
	 * gives to screen readers, says what it is. */
	port = filterportdb_add_port(filter_portdb(mix), "gain",
				     FILTER_PORTTYPE_SAMPLE,
				     FILTER_PORTFLAG_INPUT, FILTERPORT_END);
	filterport_set_property(port, "!CONTROL", "true");
	glame_network_node_sync(target);
	g_assert_cmpstr(gtk_widget_get_tooltip_text(
				glame_network_node_find_port(target, port)), ==,
			"gain\nControl port");
	ui_save_png(GTK_WINDOW(shown), "accessibility-control.png");

	source = glame_network_node_find_port(node,
		filterportdb_get_port(filter_portdb(sine),
				      PORTNAME_OUT));
	input = glame_network_node_find_port(target,
		filterportdb_get_port(filter_portdb(mix),
				      PORTNAME_IN));
	output = glame_network_node_find_port(target,
		filterportdb_get_port(filter_portdb(mix),
				      PORTNAME_OUT));
	gtk_test_accessible_assert_role(source, GTK_ACCESSIBLE_ROLE_BUTTON);
	expect_label(source, "Output out");
	expect_label(input, "Input in");

	/* While the user connects, only some ports are possible. */
	gtk_widget_grab_focus(source);
	gtk_widget_activate_action(view, "network.connect", NULL);
	g_assert_cmpstr(announced, ==, "Choose the other port");
	ui_save_png(GTK_WINDOW(shown), "accessibility-connecting.png");
	gtk_test_accessible_assert_state(input, GTK_ACCESSIBLE_STATE_DISABLED,
					 FALSE);
	gtk_test_accessible_assert_state(output, GTK_ACCESSIBLE_STATE_DISABLED,
					 TRUE);
	gtk_widget_grab_focus(input);
	gtk_widget_activate_action(view, "network.connect", NULL);
	g_assert_cmpstr(announced, ==, "Connected");
	gtk_test_accessible_assert_state(output, GTK_ACCESSIBLE_STATE_DISABLED,
					 FALSE);
	gtk_test_accessible_assert_role(get(view, GLAME_TYPE_NETWORK_PIPE, 0),
					GTK_ACCESSIBLE_ROLE_IMG);
	expect_label(get(view, GLAME_TYPE_NETWORK_PIPE, 0),
		     "Pipe from tone out to mixer in");

	gtk_window_destroy(GTK_WINDOW(shown));
	filter_delete(net);
}

/* Types a text and expects that the user learns why it is refused. The text
 * inside of the row has the focus, so that is where screen readers look. */
static void expect_error(gpointer widget, const char *text, const char *error)
{
	GtkEditable *row = get(widget, ADW_TYPE_ENTRY_ROW, 0);
	GtkAccessible *focus = GTK_ACCESSIBLE(gtk_editable_get_delegate(row));
	GtkLabel *label;
	int i = 0;

	gtk_editable_set_text(row, text);
	gtk_test_accessible_assert_role(focus, GTK_ACCESSIBLE_ROLE_TEXT_BOX);
	gtk_test_accessible_assert_state(focus, GTK_ACCESSIBLE_STATE_INVALID,
					 error ? GTK_ACCESSIBLE_INVALID_TRUE
					 : GTK_ACCESSIBLE_INVALID_FALSE);
	if (!error) {
		return;
	}
	do {
		label = get(widget, GTK_TYPE_LABEL, i++);
	} while (!g_str_equal(gtk_label_get_text(label), error));
	g_assert_true(gtk_widget_get_visible(GTK_WIDGET(label)));
	/* Older versions of GTK cannot pass on this relation. */
	if (gtk_check_version(4, 16, 0)) {
		expect_description(focus, error);
	} else {
		gtk_test_accessible_assert_relation(focus,
			GTK_ACCESSIBLE_RELATION_ERROR_MESSAGE, label, NULL);
	}
}

static int refuse(filter_param_t *param, const void *value)
{
	return g_str_equal(*(char *const *)value, "bad") ? -1 : 0;
}

static void test_refused_text(GtkWindow *window)
{
	gpsm_grp_t *group = new_tracks();
	GlameItem *item = glame_item_get((gpsm_item_t *)group);
	filter_t *net = filter_creat(NULL);
	filter_t *sine = add_node(net, "sine", "tone", "0");
	filter_port_t *port = filterportdb_get_port(filter_portdb(sine),
						    PORTNAME_OUT);
	filter_param_t *param;
	AdwDialog *dialog;
	GtkWidget *shown;

	dialog = ADW_DIALOG(glame_plugin_name_new("Name", "Apply", net));
	present(dialog, window);
	expect_error(dialog, "short", NULL);
	expect_error(dialog, "a name that has more than 31 bytes",
		     "This name is too long.");
	expect_error(dialog, "short", NULL);
	adw_dialog_force_close(dialog);

	dialog = ADW_DIALOG(glame_redirect_new_port(port));
	present(dialog, window);
	g_assert_nonnull(filterportdb_add_port(filter_portdb(net), "used",
		FILTER_PORTTYPE_SAMPLE, FILTER_PORTFLAG_OUTPUT,
		FILTERPORT_END));
	expect_error(dialog, "used", "The network already has this name.");
	expect_error(dialog, "unused", NULL);
	adw_dialog_force_close(dialog);

	dialog = ADW_DIALOG(glame_properties_new(item));
	present(dialog, window);
	expect_error(dialog, GPSM_GRP_DELETED_LABEL,
		     "GLAME uses this name itself.");
	expect_error(dialog, "brass", NULL);
	expect_error(dialog, " ", "The name cannot be empty.");
	gpsm_item_destroy((gpsm_item_t *)group);
	expect_error(dialog, "brass", "This item no longer exists.");
	adw_dialog_force_close(dialog);
	g_object_unref(item);

	param = filterparamdb_add_param_string(filter_paramdb(net), "device",
		FILTER_PARAMTYPE_STRING, "good", FILTERPARAM_END);
	param->set = refuse;
	shown = show(window, glame_param_panel_new(filter_paramdb(net)));
	expect_error(shown, "bad", "Not accepted");
	ui_save_png(GTK_WINDOW(shown), "accessibility-refused.png");
	expect_error(shown, "better", NULL);
	gtk_window_destroy(GTK_WINDOW(shown));

	filter_delete(net);
	gpsm_close();
}

void add_tests(void)
{
	/* GTK reads this for the first widget. */
	g_setenv("GTK_A11Y", "test", TRUE);
	ui_add_test("/accessibility/knob", test_knob);
	ui_add_test("/accessibility/curve", test_curve);
	ui_add_test("/accessibility/number-rows", test_number_rows);
	ui_add_test("/accessibility/wave-view", test_wave_view);
	ui_add_test("/accessibility/split-buttons", test_split_buttons);
	ui_add_test("/accessibility/network", test_network);
	ui_add_test("/accessibility/refused-text", test_refused_text);
}
