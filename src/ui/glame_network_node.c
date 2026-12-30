/*
 * glame_network_node.c - a filter in a GlameNetworkView
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <stdlib.h>
#include <glib/gi18n.h>
#include "glame_forward.h"
#include "glame_network_node.h"
#include "glconfig.h"

#define DEFAULT_ICON "default.png"

/* Keeps a position from a damaged file inside the range of an int. */
#define MAX_POSITION 1e6

/* Keeps the values away from the node. Without a compositor, even the shadow of
 * the popover, about 25 pixels, hides the name and takes the pointer from it. */
#define POPOVER_OFFSET 30

struct _GlameNetworkNode {
	GtkWidget parent_instance;

	GtkWidget *inputs;
	GtkWidget *outputs;
	GtkImage *icon;
	GtkWidget *lock;
	GtkWidget *error;
	GtkLabel *name;
	GtkPopover *popover;
	GtkLabel *values;

	filter_t *filter;
	glame_forward_t *forward;
	guint timeout;		/* shows the values or hides a message */
};

G_DEFINE_FINAL_TYPE(GlameNetworkNode, glame_network_node, GTK_TYPE_WIDGET)

static guint changed_signal;

/* From a widget to its filter_port_t. */
#define PORT_KEY "glame-port"

/* GTK only takes UTF-8. A path or a LADSPA label can be anything. */
void glame_network_append_text(GString *string, const char *text)
{
	char *valid = g_utf8_make_valid(text, -1);

	g_string_append(string, valid);
	g_free(valid);
}


/* Icon, name and ports.
 */

static void show_icon(GlameNetworkNode *self)
{
	const char *directory = g_getenv("GLAME_PIXMAP_PATH");
	const char *name = NULL;
	char *path;

	if (!directory) {
		directory = PKGPIXMAPSDIR;
	}
	if (self->filter->plugin) {
		name = plugin_query(self->filter->plugin, PLUGIN_PIXMAP);
	}

	/* Leaves an absolute path as it is. */
	path = g_canonicalize_filename(name ? name : DEFAULT_ICON, directory);
	if (!g_file_test(path, G_FILE_TEST_IS_REGULAR)) {
		g_free(path);
		path = g_build_filename(directory, DEFAULT_ICON, NULL);
	}
	gtk_image_set_from_file(self->icon, path);
	g_free(path);
}

gboolean glame_network_is_external(filter_port_t *port)
{
	filter_t *filter = filterport_filter(port);
	filter_port_t *external;

	/* Another thread removed it, and that signal is on its way. */
	if (!filter->net) {
		return FALSE;
	}

	filterportdb_foreach_port(filter_portdb(filter->net), external) {
		const char *node = filterport_get_property(external,
			FILTERPORT_MAP_NODE);
		const char *label = filterport_get_property(external,
			FILTERPORT_MAP_LABEL);

		if (filterport_is_input(external) == filterport_is_input(port)
		    && g_strcmp0(node, filter_name(filter)) == 0
		    && g_strcmp0(label, filterport_label(port)) == 0) {
			return TRUE;
		}
	}

	return FALSE;
}

static GtkWidget *new_port(filter_port_t *port)
{
	/* AdwBin and GtkBox refuse the focus for themselves. */
	GtkWidget *widget = g_object_new(GTK_TYPE_DRAWING_AREA,
		"css-name", "networkport",
		"accessible-role", GTK_ACCESSIBLE_ROLE_BUTTON,
		"focusable", TRUE, "vexpand", TRUE, NULL);

	g_object_set_data(G_OBJECT(widget), PORT_KEY, port);
	gtk_widget_add_css_class(widget, filterport_is_input(port)
				 ? "input" : "output");

	return widget;
}

static void sync_port(GtkWidget *widget, filter_port_t *port)
{
	const char *description = filterport_get_property(port,
		FILTERPORT_DESCRIPTION);
	gboolean is_input = filterport_is_input(port);
	GString *text = g_string_new(NULL);
	char *label;

	if (filterport_get_property(port, "!CONTROL")) {
		gtk_widget_add_css_class(widget, "control");
	}
	if (glame_network_is_external(port)) {
		gtk_widget_add_css_class(widget, "external");
	} else {
		gtk_widget_remove_css_class(widget, "external");
	}

	glame_network_append_text(text, filterport_label(port));
	label = g_strdup_printf(is_input ? _("Input %s") : _("Output %s"),
				text->str);
	gtk_accessible_update_property(GTK_ACCESSIBLE(widget),
				       GTK_ACCESSIBLE_PROPERTY_LABEL, label,
				       -1);
	g_free(label);

	if (description && *description) {
		g_string_append(text, ": ");
		glame_network_append_text(text, description);
	}
	if (filterport_get_property(port, "!CONTROL")) {
		g_string_append_printf(text, "\n%s",
				       _("Control port"));
	}
	if (glame_network_is_external(port)) {
		g_string_append_printf(text, "\n%s",
				       _("The network offers this port"));
	}
	/* This is also the description for screen readers. */
	gtk_widget_set_tooltip_text(widget, text->str);
	g_string_free(text, TRUE);
}

filter_port_t *glame_network_node_get_port(GtkWidget *widget)
{
	return g_object_get_data(G_OBJECT(widget), PORT_KEY);
}

GtkWidget *glame_network_node_find_port(GlameNetworkNode *self,
					filter_port_t *port)
{
	GtkWidget *widget = gtk_widget_get_first_child(
		filterport_is_input(port) ? self->inputs : self->outputs);

	while (widget && glame_network_node_get_port(widget) != port) {
		widget = gtk_widget_get_next_sibling(widget);
	}

	return widget;
}

static void remove_children(GtkWidget *widget)
{
	GtkWidget *child;

	while ((child = gtk_widget_get_first_child(widget))) {
		gtk_widget_unparent(child);
	}
}

static gboolean has_port(filter_t *filter, filter_port_t *wanted)
{
	filter_port_t *port;

	filterportdb_foreach_port(filter_portdb(filter), port) {
		if (port == wanted) {
			return TRUE;
		}
	}

	return FALSE;
}

/* Removes the ports in box that the filter does not have anymore. */
static void remove_ports(GlameNetworkNode *self, GtkWidget *box)
{
	GtkWidget *widget = gtk_widget_get_first_child(box);

	while (widget) {
		GtkWidget *next = gtk_widget_get_next_sibling(widget);

		if (!has_port(self->filter,
			      glame_network_node_get_port(widget))) {
			gtk_box_remove(GTK_BOX(box), widget);
		}
		widget = next;
	}
}

/* Keeps the widgets, because one can have the focus. The filter has its newest
 * port last. */
static void show_ports(GlameNetworkNode *self)
{
	filter_port_t *port;

	remove_ports(self, self->inputs);
	remove_ports(self, self->outputs);
	filterportdb_foreach_port(filter_portdb(self->filter), port) {
		GtkWidget *widget = glame_network_node_find_port(self, port);

		if (!widget) {
			widget = new_port(port);
			gtk_box_append(GTK_BOX(filterport_is_input(port)
					       ? self->inputs : self->outputs),
				       widget);
		}
		sync_port(widget, port);
	}
}

gboolean glame_network_is_immutable(filter_t *filter)
{
	const char *immutable = filter_get_property(filter, "immutable");

	return immutable && atoi(immutable);
}

/* Appends the errors of the filter, or of those inside of it. A filter that
 * notices late only has the message left. */
static void append_errors(GString *text, filter_t *filter)
{
	filter_t *node;

	if (FILTER_IS_NETWORK(filter)) {
		filter_foreach_node(filter, node) {
			append_errors(text, node);
		}
		return;
	}
	if (filter_has_error(filter) || filter_errstr(filter)) {
		g_string_append(text, text->len > 0 ? "\n" : "");
		g_string_append(text, _("Error: "));
		glame_network_append_text(text, filter_errstr(filter)
					  ? filter_errstr(filter)
					  : _("unknown"));
	}
}

static void sync_state(GlameNetworkNode *self)
{
	const gboolean is_locked = glame_network_is_immutable(self->filter);
	GString *text = g_string_new(NULL);

	append_errors(text, self->filter);
	gtk_widget_set_visible(self->error, text->len > 0);
	gtk_widget_set_visible(self->lock, is_locked);
	if (text->len > 0) {
		gtk_widget_add_css_class(GTK_WIDGET(self), "error");
	} else {
		gtk_widget_remove_css_class(GTK_WIDGET(self), "error");
	}
	if (is_locked) {
		g_string_append(text, text->len > 0 ? "\n" : "");
		g_string_append(text,
				gtk_widget_get_tooltip_text(self->lock));
	}
	gtk_accessible_update_property(GTK_ACCESSIBLE(self),
				       GTK_ACCESSIBLE_PROPERTY_DESCRIPTION,
				       text->str, -1);
	g_string_free(text, TRUE);
}

void glame_network_node_sync(GlameNetworkNode *self)
{
	GString *name = g_string_new(NULL);

	glame_network_append_text(name, filter_name(self->filter));
	gtk_label_set_text(self->name, name->str);
	g_string_free(name, TRUE);

	show_icon(self);
	show_ports(self);
	sync_state(self);
}

static double get_coordinate(GlameNetworkNode *self, const char *property)
{
	const char *value = filter_get_property(self->filter, property);

	return value ? CLAMP(atof(value), -MAX_POSITION, MAX_POSITION) : 0.0;
}

static void set_coordinate(GlameNetworkNode *self, const char *property,
			   double value)
{
	char *text = g_strdup_printf("%.1f", value);

	filter_set_property(self->filter, property, text);
	g_free(text);
}

void glame_network_node_get_pos(GlameNetworkNode *self, double *x, double *y)
{
	*x = get_coordinate(self, "canvas_x");
	*y = get_coordinate(self, "canvas_y");
}

void glame_network_node_set_pos(GlameNetworkNode *self, double x, double y)
{
	set_coordinate(self, "canvas_x", x);
	set_coordinate(self, "canvas_y", y);
}


/* Parameter values, while the pointer rests on the node.
 */

/* Returns whether a pipe sets the parameter instead of the user. */
static gboolean is_connected(filter_t *filter, filter_param_t *param)
{
	filter_port_t *port = filterportdb_get_port(filter_portdb(filter),
						    filterparam_label(param));

	return port && filterport_get_property(port, "!CONTROL")
		&& filterport_nrpipes(port) > 0;
}

char *glame_network_value_text(filter_param_t *param)
{
	GString *text;
	char *value;

	if (FILTER_PARAM_IS_BUF(param)) {
		return g_strdup(param->u.buf ? _("set") : _("unset"));
	}
	text = g_string_new(NULL);
	value = filterparam_to_string(param);
	glame_network_append_text(text, value ? value : _("unset"));
	free(value);

	return g_string_free(text, FALSE);
}

void glame_network_append_value(GString *text, filter_param_t *param)
{
	char *value = glame_network_value_text(param);

	g_string_append_c(text, '\n');
	glame_network_append_text(text, filterparam_label(param));
	g_string_append(text, ": ");
	g_string_append(text, value);
	g_free(value);
}

static gboolean show_values(gpointer data)
{
	GlameNetworkNode *self = data;
	GString *text = g_string_new(NULL);
	GString *errors = g_string_new(NULL);
	filter_param_t *param;

	self->timeout = 0;

	glame_network_append_text(text, filter_name(self->filter));
	filterparamdb_foreach_param(filter_paramdb(self->filter), param) {
		if (!filterparam_get_property(param, FILTERPARAM_HIDDEN)
		    && !is_connected(self->filter, param)) {
			glame_network_append_value(text, param);
		}
	}
	append_errors(errors, self->filter);
	if (errors->len > 0) {
		g_string_append_printf(text, "\n%s", errors->str);
	}
	g_string_free(errors, TRUE);

	gtk_label_set_text(self->values, text->str);
	g_string_free(text, TRUE);
	gtk_popover_set_pointing_to(self->popover, NULL);
	gtk_popover_popup(self->popover);

	return G_SOURCE_REMOVE;
}

void glame_network_node_popdown(GlameNetworkNode *self)
{
	g_clear_handle_id(&self->timeout, g_source_remove);
	if (self->popover) {
		gtk_popover_popdown(self->popover);
	}
}

static gboolean hide_text(gpointer data)
{
	GlameNetworkNode *self = data;

	self->timeout = 0;
	gtk_popover_popdown(self->popover);

	return G_SOURCE_REMOVE;
}

void glame_network_node_show_text(GlameNetworkNode *self, GtkWidget *widget,
				  const char *text)
{
	graphene_rect_t bounds;

	glame_network_node_popdown(self);
	if (gtk_widget_compute_bounds(widget, GTK_WIDGET(self), &bounds)) {
		GdkRectangle place = { bounds.origin.x, bounds.origin.y,
				       bounds.size.width,
				       bounds.size.height };

		gtk_popover_set_pointing_to(self->popover, &place);
	}
	gtk_label_set_text(self->values, text);
	gtk_popover_popup(self->popover);
	self->timeout = g_timeout_add_seconds(GLAME_NETWORK_MESSAGE_SECONDS,
					      hide_text, self);
}

gboolean glame_network_node_show_error(GlameNetworkNode *self)
{
	GString *text = g_string_new(NULL);
	gboolean has_failed;

	append_errors(text, self->filter);
	has_failed = text->len > 0;
	if (has_failed) {
		glame_network_node_show_text(self, GTK_WIDGET(self), text->str);
	}
	g_string_free(text, TRUE);

	return has_failed;
}

static void pointer_enter(GlameNetworkNode *self)
{
	long delay = glame_config_get_long_with_default(
		"edit_filter/popupTimeout", 200);

	glame_network_node_popdown(self);
	self->timeout = g_timeout_add(MAX(delay, 0), show_values, self);
}


/* Life cycle.
 */

static void forget_filter(GlameNetworkNode *self)
{
	g_clear_pointer(&self->forward, glame_forward_free);
	g_clear_handle_id(&self->timeout, g_source_remove);
	self->filter = NULL;
}

static void filter_signal(glsig_handler_t *handler, long sig, va_list va)
{
	GlameNetworkNode *self = glsig_handler_private(handler);

	if (sig == GLSIG_FILTER_DELETED) {
		forget_filter(self);
		gtk_widget_unparent(GTK_WIDGET(self));
		return;
	}
	/* GTK can keep a node for longer than the view. */
	if (!gtk_widget_get_parent(GTK_WIDGET(self))) {
		return;
	}
	glame_network_node_sync(self);
	/* It may have a new position. */
	gtk_widget_queue_resize(GTK_WIDGET(self));
	g_signal_emit(self, changed_signal, 0);
}

filter_t *glame_network_node_get_filter(GlameNetworkNode *self)
{
	return self->filter;
}

/* Tab goes to the node, then to its ports. GTK leaves out the children of a
 * widget that can have the focus. */
static gboolean move_focus(GtkWidget *widget, GtkDirectionType direction)
{
	GlameNetworkNode *self = GLAME_NETWORK_NODE(widget);
	GtkWidget *ports = gtk_widget_get_parent(self->inputs);
	gboolean is_inside = gtk_widget_get_focus_child(widget) != NULL;

	if (gtk_widget_is_focus(widget)) {
		return direction == GTK_DIR_TAB_FORWARD
			&& gtk_widget_child_focus(ports, direction);
	}
	if ((is_inside || direction == GTK_DIR_TAB_BACKWARD)
	    && gtk_widget_child_focus(ports, direction)) {
		return TRUE;
	}
	if (is_inside && direction != GTK_DIR_TAB_BACKWARD) {
		return FALSE;
	}

	return gtk_widget_grab_focus(widget);
}

static void glame_network_node_unmap(GtkWidget *widget)
{
	glame_network_node_popdown(GLAME_NETWORK_NODE(widget));

	GTK_WIDGET_CLASS(glame_network_node_parent_class)->unmap(widget);
}

static void glame_network_node_dispose(GObject *object)
{
	GlameNetworkNode *self = GLAME_NETWORK_NODE(object);

	forget_filter(self);
	gtk_widget_dispose_template(GTK_WIDGET(self),
				    GLAME_TYPE_NETWORK_NODE);
	remove_children(GTK_WIDGET(self));

	G_OBJECT_CLASS(glame_network_node_parent_class)->dispose(object);
}

static void glame_network_node_class_init(GlameNetworkNodeClass *class)
{
	GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(class);

	G_OBJECT_CLASS(class)->dispose = glame_network_node_dispose;
	widget_class->unmap = glame_network_node_unmap;
	widget_class->focus = move_focus;

	changed_signal = g_signal_new("changed", GLAME_TYPE_NETWORK_NODE,
				      G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
				      G_TYPE_NONE, 0);

	gtk_widget_class_set_css_name(widget_class, "networknode");
	gtk_widget_class_set_accessible_role(widget_class,
					     GTK_ACCESSIBLE_ROLE_GROUP);
	gtk_widget_class_set_template_from_resource(widget_class,
		"/io/github/malespiaut/Glame/glame_network_node.ui");
	gtk_widget_class_bind_template_child(widget_class, GlameNetworkNode,
					     inputs);
	gtk_widget_class_bind_template_child(widget_class, GlameNetworkNode,
					     outputs);
	gtk_widget_class_bind_template_child(widget_class, GlameNetworkNode,
					     icon);
	gtk_widget_class_bind_template_child(widget_class, GlameNetworkNode,
					     lock);
	gtk_widget_class_bind_template_child(widget_class, GlameNetworkNode,
					     error);
	gtk_widget_class_bind_template_child(widget_class, GlameNetworkNode,
					     name);
	gtk_widget_class_bind_template_child(widget_class, GlameNetworkNode,
					     popover);
	gtk_widget_class_bind_template_child(widget_class, GlameNetworkNode,
					     values);
	gtk_widget_class_bind_template_callback(widget_class, pointer_enter);
	gtk_widget_class_bind_template_callback(widget_class,
						glame_network_node_popdown);
}

static void glame_network_node_init(GlameNetworkNode *self)
{
	gtk_widget_init_template(GTK_WIDGET(self));
	gtk_popover_set_offset(self->popover, 0, POPOVER_OFFSET);
}

GtkWidget *glame_network_node_new(filter_t *filter)
{
	GlameNetworkNode *self = g_object_new(GLAME_TYPE_NETWORK_NODE, NULL);

	self->filter = filter;
	self->forward = glame_forward_new(filter_emitter(filter),
					  GLSIG_FILTER_DELETED
					  | GLSIG_FILTER_CHANGED,
					  GLAME_FORWARD_1_ARG,
					  filter_signal, self);
	glame_network_node_sync(self);

	return GTK_WIDGET(self);
}
