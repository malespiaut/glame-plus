/*
 * glame_network_view.c - a canvas with the nodes and pipes of a network
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <math.h>
#include <glib/gi18n.h>
#include "glame_accel.h"
#include "glame_add_node.h"
#include "glame_forward.h"
#include "glame_help.h"
#include "glame_network_dialogs.h"
#include "glame_network_menu.h"
#include "glame_network_node.h"
#include "glame_network_pipe.h"
#include "glame_network_view.h"
#include "glame_network_window.h"
#include "glame_param.h"
#include "glame_redirect.h"
#include "glconfig.h"

/* Free space around the nodes. */
#define MARGIN 30

/* One step, as in the old editor, and the limits. */
#define ZOOM_STEP 1.5
#define MIN_ZOOM 0.1
#define MAX_ZOOM 5.0

/* A key moves the selection this far. In pixels. */
#define KEY_STEP 10

/* For one step of the zoom. */
#define TOUCHPAD_PIXELS 50.0

/* From a node to a GSList with the numbers of its groups, outermost first. */
#define GROUPS_KEY "glame-groups"

struct _GlameNetworkView {
	GtkWidget parent_instance;

	filter_t *net;		/* NULL once deleted */
	glame_forward_t *forward;

	/* By GtkOrientation. */
	GtkAdjustment *adjustments[2];
	GtkScrollablePolicy policies[2];
	double zoom;		/* pixels for each unit of the network */
	graphene_rect_t bounds;	/* of the nodes, when last allocated */
	gboolean is_placed;	/* the first position is chosen */

	GtkWidget *dragged;
	gboolean is_moving;	/* a click does not move the node */
	gboolean is_adding;	/* a modifier key keeps the selection */
	gboolean is_boxing;	/* selects from box to the pointer */
	graphene_point_t box;	/* from the scroll origin */
	/* From the scroll position to the node, when the drag began. If it
	 * did not begin at a node, the place of the pointer in the view. */
	double drag_x, drag_y;

	GtkWidget *source;	/* the port to connect, of any direction */
	GtkWidget *target;	/* the port under the pointer */
	gboolean is_drawing;	/* a pipe from the source to the pointer */
	graphene_point_t pointer;
	gboolean has_pointer;	/* it is over the view */

	gboolean is_clicked;	/* what gets the focus */

	GtkWidget *popup;	/* the context menu, or NULL */
	guint popup_idle;	/* removes it */
	GtkWidget *popup_target;	/* that its actions are for */
	graphene_point_t popup_place;
	graphene_point_t new_place;	/* in the network, of a new node */
};

/* In the order of GtkOrientation. */
enum {
	PROP_HADJUSTMENT = 1,
	PROP_VADJUSTMENT,
	PROP_HSCROLL_POLICY,
	PROP_VSCROLL_POLICY
};

/* Copied nodes and the pipes between them, for all windows. Or NULL. */
static filter_t *clipboard;

typedef enum {
	SELECT,
	UNSELECT
} select_t;

typedef enum {
	ALL_NODES,
	SELECTED_NODES
} nodes_t;

G_DEFINE_FINAL_TYPE_WITH_CODE(GlameNetworkView, glame_network_view,
			      GTK_TYPE_WIDGET,
			      G_IMPLEMENT_INTERFACE(GTK_TYPE_SCROLLABLE, NULL))

/* Whole pixels keep the text sharp, if the zoom does not scale it anyway. */
static double get_scroll(GlameNetworkView *self, GtkOrientation orientation)
{
	double value = gtk_adjustment_get_value(
		self->adjustments[orientation]);

	return self->zoom == 1 ? round(value) : value;
}

static double scroll_x(GlameNetworkView *self)
{
	return get_scroll(self, GTK_ORIENTATION_HORIZONTAL);
}

static double scroll_y(GlameNetworkView *self)
{
	return get_scroll(self, GTK_ORIENTATION_VERTICAL);
}


/* The nodes and pipes of the network. The pipes come first, below the nodes.
 */

static void mark_ports(GlameNetworkView *self);

/* Returns child, or the first one of this type after it. */
static GtkWidget *skip_to(GtkWidget *child, GType type)
{
	while (child && !G_TYPE_CHECK_INSTANCE_TYPE(child, type)) {
		child = gtk_widget_get_next_sibling(child);
	}

	return child;
}

static GtkWidget *first_child(GlameNetworkView *self, GType type)
{
	return skip_to(gtk_widget_get_first_child(GTK_WIDGET(self)), type);
}

static GtkWidget *next_child(GtkWidget *child, GType type)
{
	return skip_to(gtk_widget_get_next_sibling(child), type);
}

static GtkWidget *find_node(GlameNetworkView *self, filter_t *filter)
{
	GtkWidget *node = first_child(self, GLAME_TYPE_NETWORK_NODE);

	while (node && glame_network_node_get_filter(GLAME_NETWORK_NODE(node))
	       != filter) {
		node = next_child(node, GLAME_TYPE_NETWORK_NODE);
	}

	return node;
}

/* Returns the widget of a port of one of the nodes. */
static GtkWidget *find_port(GlameNetworkView *self, filter_port_t *port)
{
	GtkWidget *node = find_node(self, filterport_filter(port));

	return node ? glame_network_node_find_port(GLAME_NETWORK_NODE(node),
						   port) : NULL;
}

static gboolean has_filter(filter_t *net, filter_t *filter)
{
	filter_t *node;

	filter_foreach_node(net, node) {
		if (node == filter) {
			return TRUE;
		}
	}

	return FALSE;
}

/* Removes the nodes that are not in the network, or all if there is none. */
static void remove_nodes(GlameNetworkView *self)
{
	GtkWidget *node = first_child(self, GLAME_TYPE_NETWORK_NODE);

	while (node) {
		GtkWidget *next = next_child(node, GLAME_TYPE_NETWORK_NODE);
		filter_t *filter = glame_network_node_get_filter(
			GLAME_NETWORK_NODE(node));

		if (!self->net || !has_filter(self->net, filter)) {
			gtk_widget_unparent(node);
		}
		node = next;
	}
}

static void sync_nodes(GlameNetworkView *self)
{
	GtkWidget *above = NULL;
	filter_t *filter;

	remove_nodes(self);

	/* The network has its newest node first. Put that one on top. */
	filter_foreach_node(self->net, filter) {
		GtkWidget *node = find_node(self, filter);

		if (node) {
			glame_network_node_sync(GLAME_NETWORK_NODE(node));
			continue;
		}
		node = glame_network_node_new(filter);
		g_signal_connect_swapped(node, "changed",
					 G_CALLBACK(mark_ports), self);
		gtk_widget_insert_before(node, GTK_WIDGET(self), above);
		above = node;
	}
}

static GtkWidget *find_pipe(GlameNetworkView *self, filter_pipe_t *pipe)
{
	GtkWidget *widget = first_child(self, GLAME_TYPE_NETWORK_PIPE);

	while (widget && glame_network_pipe_get_pipe(
		       GLAME_NETWORK_PIPE(widget)) != pipe) {
		widget = next_child(widget, GLAME_TYPE_NETWORK_PIPE);
	}

	return widget;
}

static gboolean has_pipe(filter_t *net, filter_pipe_t *wanted)
{
	filter_t *node;
	filter_pipe_t *pipe;

	filter_foreach_node(net, node) {
		glame_list_foreach(&node->connections, filter_pipe_t, list,
				   pipe) {
			if (pipe == wanted) {
				return TRUE;
			}
		}
	}

	return FALSE;
}

/* Like remove_nodes(). */
static void remove_pipes(GlameNetworkView *self)
{
	GtkWidget *widget = first_child(self, GLAME_TYPE_NETWORK_PIPE);

	while (widget) {
		GtkWidget *next = next_child(widget, GLAME_TYPE_NETWORK_PIPE);
		filter_pipe_t *pipe = glame_network_pipe_get_pipe(
			GLAME_NETWORK_PIPE(widget));

		if (!self->net || !has_pipe(self->net, pipe)) {
			gtk_widget_unparent(widget);
		}
		widget = next;
	}
}

static void sync_pipes(GlameNetworkView *self)
{
	filter_t *node;
	filter_pipe_t *pipe;

	remove_pipes(self);

	filter_foreach_node(self->net, node) {
		glame_list_foreach(&node->connections, filter_pipe_t, list,
				   pipe) {
			GtkWidget *widget = find_pipe(self, pipe);

			if (widget) {
				glame_network_pipe_sync(
					GLAME_NETWORK_PIPE(widget));
				continue;
			}
			gtk_widget_insert_after(glame_network_pipe_new(pipe),
						GTK_WIDGET(self), NULL);
		}
	}
	/* The others at the same port move. */
	gtk_widget_queue_allocate(GTK_WIDGET(self));
}


/* The selection. A group is always selected as a whole.
 */

static gboolean is_selected(GtkWidget *node)
{
	return (gtk_widget_get_state_flags(node) & GTK_STATE_FLAG_SELECTED)
		!= 0;
}

static GtkWidget *skip_to_selected(GtkWidget *node)
{
	while (node && !is_selected(node)) {
		node = next_child(node, GLAME_TYPE_NETWORK_NODE);
	}

	return node;
}

static GtkWidget *first_selected(GlameNetworkView *self)
{
	return skip_to_selected(first_child(self, GLAME_TYPE_NETWORK_NODE));
}

static GtkWidget *next_selected(GtkWidget *node)
{
	return skip_to_selected(next_child(node, GLAME_TYPE_NETWORK_NODE));
}

static void select_node(GtkWidget *node, select_t how)
{
	if (how == SELECT) {
		gtk_widget_set_state_flags(node, GTK_STATE_FLAG_SELECTED,
					   FALSE);
	} else {
		gtk_widget_unset_state_flags(node, GTK_STATE_FLAG_SELECTED);
	}
	gtk_accessible_update_state(GTK_ACCESSIBLE(node),
				    GTK_ACCESSIBLE_STATE_SELECTED,
				    how == SELECT, -1);
}

/* Returns the number of the outermost group, or NULL. */
static gpointer get_group(GtkWidget *node)
{
	GSList *groups = g_object_get_data(G_OBJECT(node), GROUPS_KEY);

	return groups ? groups->data : NULL;
}

/* Selects a node with its group. */
static void select_group(GlameNetworkView *self, GtkWidget *node, select_t how)
{
	gpointer group = get_group(node);
	GtkWidget *other = first_child(self, GLAME_TYPE_NETWORK_NODE);

	select_node(node, how);
	for (; group && other;
	     other = next_child(other, GLAME_TYPE_NETWORK_NODE)) {
		if (get_group(other) == group) {
			select_node(other, how);
		}
	}
}

static void toggle_group(GlameNetworkView *self, GtkWidget *node)
{
	select_group(self, node, is_selected(node) ? UNSELECT : SELECT);
}

static void select_none(GlameNetworkView *self)
{
	GtkWidget *node = first_selected(self);

	for (; node; node = next_selected(node)) {
		select_node(node, UNSELECT);
	}
}

static void select_only(GlameNetworkView *self, GtkWidget *node)
{
	select_none(self);
	select_group(self, node, SELECT);
}

gboolean glame_network_view_selected(GlameNetworkView *self,
				     filter_t *node)
{
	GtkWidget *widget = find_node(self, node);

	return widget && is_selected(widget);
}

static GPtrArray *get_selection(GlameNetworkView *self)
{
	GPtrArray *filters = g_ptr_array_new();
	GtkWidget *node = first_selected(self);

	for (; node; node = next_selected(node)) {
		g_ptr_array_add(filters, glame_network_node_get_filter(
					GLAME_NETWORK_NODE(node)));
	}

	return filters;
}


/* Connecting two ports, with the pointer or the keyboard.
 */

/* In the order of filter_refusal_t. */
static const char *const refusals[] = {
	NULL,
	N_("A pipe goes from an output to an input"),
	N_("A node cannot be connected to itself"),
	N_("The nodes are not in the same network"),
	N_("The network is running"),
	N_("The ports carry different kinds of data"),
	N_("The output is already connected"),
	N_("The input is already connected"),
	N_("The input needs the same samplerate from all pipes"),
	N_("The filter does not accept this connection")
};

static filter_refusal_t get_refusal(GtkWidget *source, GtkWidget *target)
{
	filter_port_t *from = glame_network_node_get_port(source);
	filter_port_t *to = glame_network_node_get_port(target);

	return filterport_is_output(from) ? filterport_refusal(from, to)
		: filterport_refusal(to, from);
}

/* The network may have lost the port. GTK can keep it for longer. */
static GtkWidget *get_source(GlameNetworkView *self)
{
	return self->source
		&& gtk_widget_is_ancestor(self->source, GTK_WIDGET(self))
		? self->source : NULL;
}

/* Highlights the source and the ports that accept a pipe from there. For
 * screen readers, the others are disabled. */
static void mark_ports(GlameNetworkView *self)
{
	GtkWidget *source = get_source(self);
	GtkWidget *node = first_child(self, GLAME_TYPE_NETWORK_NODE);

	for (; node; node = next_child(node, GLAME_TYPE_NETWORK_NODE)) {
		filter_t *filter = glame_network_node_get_filter(
			GLAME_NETWORK_NODE(node));
		filter_port_t *port;

		filterportdb_foreach_port(filter_portdb(filter), port) {
			GtkWidget *widget = glame_network_node_find_port(
				GLAME_NETWORK_NODE(node), port);
			gboolean refuses = FALSE;

			/* From another thread, its signal is on its way. */
			if (!widget) {
				continue;
			}
			gtk_widget_remove_css_class(widget, "source");
			gtk_widget_remove_css_class(widget, "accepting");
			if (source == widget) {
				gtk_widget_add_css_class(widget, "source");
			} else if (source && get_refusal(source, widget)
				   == FILTER_REFUSAL_NONE) {
				gtk_widget_add_css_class(widget, "accepting");
			} else {
				refuses = source != NULL;
			}
			gtk_accessible_update_state(GTK_ACCESSIBLE(widget),
				GTK_ACCESSIBLE_STATE_DISABLED, refuses, -1);
		}
	}
}

static void begin_pipe(GlameNetworkView *self, GtkWidget *source)
{
	g_set_weak_pointer(&self->source, source);
	self->is_drawing = FALSE;
	mark_ports(self);
}

static void end_pipe(GlameNetworkView *self)
{
	g_clear_weak_pointer(&self->source);
	g_clear_weak_pointer(&self->target);
	self->is_drawing = FALSE;
	mark_ports(self);
	gtk_widget_queue_draw(GTK_WIDGET(self));
}

static GlameNetworkNode *get_node(GtkWidget *port)
{
	return GLAME_NETWORK_NODE(gtk_widget_get_ancestor(
		port, GLAME_TYPE_NETWORK_NODE));
}

static void show_refusal(GtkWidget *target, filter_refusal_t refusal)
{
	if (refusal != FILTER_REFUSAL_NONE) {
		glame_network_node_show_text(get_node(target), target,
					     _(refusals[refusal]));
	}
}

static void hide_refusal(GlameNetworkView *self)
{
	GlameNetworkNode *node = self->target ? get_node(self->target) : NULL;

	if (node) {
		glame_network_node_popdown(node);
	}
}

static void announce(GlameNetworkView *self, const char *text)
{
	gtk_accessible_announce(GTK_ACCESSIBLE(self), text,
				GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_MEDIUM);
}

/* Connects the source, or shows why not. */
static gboolean connect_to(GlameNetworkView *self, GtkWidget *target)
{
	GtkWidget *source = get_source(self);
	filter_port_t *from = glame_network_node_get_port(source);
	filter_port_t *to = glame_network_node_get_port(target);
	filter_refusal_t refusal = get_refusal(source, target);

	if (refusal == FILTER_REFUSAL_NONE) {
		filter_pipe_t *pipe = filterport_is_output(from)
			? filterport_connect(from, to)
			: filterport_connect(to, from);

		if (pipe) {
			announce(self, _("Connected"));
			return TRUE;
		}
		refusal = FILTER_REFUSAL_FILTER;
	}
	show_refusal(target, refusal);
	announce(self, _(refusals[refusal]));
	gtk_widget_error_bell(GTK_WIDGET(self));

	return FALSE;
}

static GtkWidget *get_focused(GlameNetworkView *self)
{
	GtkRoot *root = gtk_widget_get_root(GTK_WIDGET(self));
	GtkWidget *focused = root ? gtk_root_get_focus(root) : NULL;

	/* The menu has the focus while it is open. */
	if (self->popup) {
		focused = self->popup_target;
	}

	return focused && gtk_widget_is_ancestor(focused, GTK_WIDGET(self))
		? focused : NULL;
}

/* Returns the node with the focus, or NULL. */
static GtkWidget *get_focused_node(GlameNetworkView *self)
{
	GtkWidget *focused = get_focused(self);

	return focused && GLAME_IS_NETWORK_NODE(focused) ? focused : NULL;
}

/* The first port with the focus is the source, the second one the target. A
 * node is selected instead. */
static void connect_focused(GlameNetworkView *self)
{
	GtkWidget *port = get_focused(self);
	GtkWidget *source = get_source(self);

	if (port && GLAME_IS_NETWORK_NODE(port)) {
		select_only(self, port);
		return;
	}
	if (!port || !glame_network_node_get_port(port)) {
		return;
	}
	if (!source) {
		begin_pipe(self, port);
		announce(self, _("Choose the other port"));
		return;
	}
	if (port == source || connect_to(self, port)) {
		end_pipe(self);
	}
}

/* Without a pipe, the focus goes to the view, for the menu of the canvas. */
static gboolean cancel_pipe(GtkWidget *widget, GVariant *args, gpointer data)
{
	GlameNetworkView *self = GLAME_NETWORK_VIEW(widget);

	if (!get_source(self)) {
		return !gtk_widget_is_focus(widget)
			&& gtk_widget_grab_focus(widget);
	}
	hide_refusal(self);
	end_pipe(self);

	return GDK_EVENT_STOP;
}

/* Deletes the pipe with the focus, which goes to its source. */
static void delete_pipe(GlameNetworkView *self, GlameNetworkPipe *widget)
{
	filter_pipe_t *pipe = glame_network_pipe_get_pipe(widget);
	GtkWidget *source = find_port(self,
				      filterpipe_connection_source(pipe));

	filterpipe_delete(pipe);
	if (find_pipe(self, pipe)) {
		const char *text = _("The network is in use, so the pipe "
				     "cannot be deleted");

		glame_network_pipe_show_text(widget, text);
		announce(self, text);
		gtk_widget_error_bell(GTK_WIDGET(self));
		return;
	}
	if (source) {
		gtk_widget_grab_focus(source);
	}
}


/* The context menu. It stays until its action has run.
 */

static void remove_popup(GlameNetworkView *self)
{
	g_clear_handle_id(&self->popup_idle, g_source_remove);
	g_clear_pointer(&self->popup, gtk_widget_unparent);
	g_clear_weak_pointer(&self->popup_target);
}

/* Hiding the menu leaves the focus to the view. Gives it back, unless the
 * action has given it to something else. */
static void restore_focus(GlameNetworkView *self)
{
	GtkRoot *root = gtk_widget_get_root(GTK_WIDGET(self));
	GtkWidget *focus = root ? gtk_root_get_focus(root) : NULL;

	if (self->popup && self->popup_target
	    && (!focus || focus == GTK_WIDGET(self)
		|| gtk_widget_is_ancestor(focus, self->popup))) {
		gtk_widget_grab_focus(self->popup_target);
	}
}

static gboolean popup_idle(gpointer data)
{
	GlameNetworkView *self = data;

	self->popup_idle = 0;
	restore_focus(self);
	remove_popup(self);

	return G_SOURCE_REMOVE;
}

static void popup_closed(GlameNetworkView *self)
{
	if (!self->popup_idle) {
		self->popup_idle = g_idle_add(popup_idle, self);
	}
}

static int count_selected(GlameNetworkView *self)
{
	GtkWidget *node = first_selected(self);
	int n = 0;

	for (; node; node = next_selected(node)) {
		n++;
	}

	return n;
}

static GMenuModel *new_menu(GlameNetworkView *self, GtkWidget *target)
{
	if (GLAME_IS_NETWORK_NODE(target)) {
		return glame_node_menu_new(glame_network_node_get_filter(
						   GLAME_NETWORK_NODE(target)),
					   count_selected(self));
	}
	if (GLAME_IS_NETWORK_PIPE(target)) {
		return glame_pipe_menu_new(glame_network_pipe_get_pipe(
						   GLAME_NETWORK_PIPE(target)));
	}
	if (glame_network_node_get_port(target)) {
		return glame_port_menu_new();
	}

	return glame_canvas_menu_new();
}

/* Shows the menu of a node, a port, a pipe or the view, with the focus. */
static void show_popup(GlameNetworkView *self, GtkWidget *target,
		       const GdkRectangle *place)
{
	GMenuModel *menu;

	/* The entries are for the selection. */
	if (GLAME_IS_NETWORK_NODE(target)) {
		if (!is_selected(target)) {
			select_only(self, target);
		}
		glame_network_node_popdown(GLAME_NETWORK_NODE(target));
	} else if (GLAME_IS_NETWORK_PIPE(target)) {
		select_none(self);
	}

	remove_popup(self);
	menu = new_menu(self, target);
	self->popup = gtk_popover_menu_new_from_model(menu);
	g_object_unref(menu);
	g_set_weak_pointer(&self->popup_target, target);
	gtk_widget_set_parent(self->popup, GTK_WIDGET(self));
	gtk_widget_set_halign(self->popup, GTK_ALIGN_START);
	gtk_popover_set_has_arrow(GTK_POPOVER(self->popup), FALSE);
	gtk_popover_set_pointing_to(GTK_POPOVER(self->popup), place);
	g_signal_connect_swapped(self->popup, "closed",
				 G_CALLBACK(popup_closed), self);
	gtk_popover_popup(GTK_POPOVER(self->popup));
}


/* Following the network.
 */

static void sync_network(GlameNetworkView *self)
{
	sync_nodes(self);
	sync_pipes(self);
	mark_ports(self);
}

void glame_network_view_redraw(GlameNetworkView *self)
{
	if (self->net) {
		sync_network(self);
	}
}

gboolean glame_network_view_show_error(GlameNetworkView *self)
{
	GtkWidget *node = first_child(self, GLAME_TYPE_NETWORK_NODE);
	GtkWidget *failed = NULL;

	for (; node; node = next_child(node, GLAME_TYPE_NETWORK_NODE)) {
		glame_network_node_sync(GLAME_NETWORK_NODE(node));
		if (glame_network_node_show_error(GLAME_NETWORK_NODE(node))) {
			failed = node;
		}
	}
	/* This also scrolls to it. */
	if (failed) {
		gtk_widget_grab_focus(failed);
	}

	return failed != NULL;
}

static void forget_network(GlameNetworkView *self)
{
	g_clear_pointer(&self->forward, glame_forward_free);
	self->net = NULL;
	remove_popup(self);
	remove_pipes(self);
	remove_nodes(self);
	end_pipe(self);
}

static void network_signal(glsig_handler_t *handler, long sig, va_list va)
{
	GlameNetworkView *self = glsig_handler_private(handler);

	if (sig == GLSIG_FILTER_DELETED) {
		forget_network(self);
		return;
	}
	sync_network(self);
}


/* Scrolling and layout.
 */

static graphene_rect_t get_node_area(GtkWidget *node)
{
	graphene_rect_t area;
	GtkRequisition size;
	double x, y;

	glame_network_node_get_pos(GLAME_NETWORK_NODE(node), &x, &y);
	gtk_widget_get_preferred_size(node, NULL, &size);
	graphene_rect_init(&area, x, y, size.width, size.height);

	return area;
}

/* Returns the area of nodes in the network, which is empty without nodes. */
static graphene_rect_t get_extent(GlameNetworkView *self, nodes_t nodes)
{
	GtkWidget *node = first_child(self, GLAME_TYPE_NETWORK_NODE);
	graphene_rect_t extent = *graphene_rect_zero();
	gboolean is_first = TRUE;

	for (; node; node = next_child(node, GLAME_TYPE_NETWORK_NODE)) {
		graphene_rect_t area;

		if (nodes == SELECTED_NODES && !is_selected(node)) {
			continue;
		}
		area = get_node_area(node);
		if (is_first) {
			extent = area;
			is_first = FALSE;
		}
		graphene_rect_union(&extent, &area, &extent);
	}

	return extent;
}

/* Returns what the user can scroll to, in pixels. */
static graphene_rect_t get_bounds(GlameNetworkView *self)
{
	graphene_rect_t bounds = get_extent(self, ALL_NODES);

	if (bounds.size.width == 0) {
		return bounds;
	}
	graphene_rect_scale(&bounds, self->zoom, self->zoom, &bounds);
	graphene_rect_inset(&bounds, -MARGIN, -MARGIN);

	return bounds;
}

static void scrolled(GlameNetworkView *self)
{
	gtk_widget_queue_allocate(GTK_WIDGET(self));
}

/* Scrolls to value, and makes the range large enough for it. */
static void scroll_to(GlameNetworkView *self, GtkOrientation orientation,
		      double value, double start, double end, double page)
{
	GtkAdjustment *adjustment = self->adjustments[orientation];

	g_signal_handlers_block_by_func(adjustment, scrolled, self);
	gtk_adjustment_configure(adjustment, value, MIN(start, value),
				 MAX(end, value + page),
				 page * 0.1, page * 0.9, page);
	g_signal_handlers_unblock_by_func(adjustment, scrolled, self);
}

/* Makes the nodes reachable, but never moves what the user looks at. Only the
 * first time, choose what to show: all nodes, or the top left. */
static void set_range(GlameNetworkView *self, GtkOrientation orientation,
		      double start, double length, double page)
{
	double value = gtk_adjustment_get_value(
		self->adjustments[orientation]);

	if (!self->is_placed) {
		value = round(start + MIN(0.0, (length - page) / 2));
	}
	scroll_to(self, orientation, value, start, start + length, page);
}

static gboolean has_page(GlameNetworkView *self, GtkOrientation orientation,
			 int page)
{
	return gtk_adjustment_get_page_size(self->adjustments[orientation])
		== page;
}

/* Sets the middle of the outer edge of a port. */
static gboolean get_edge(GlameNetworkView *self, GtkWidget *port,
			 graphene_rect_t *bounds, graphene_point_t *edge)
{
	if (!gtk_widget_compute_bounds(port, GTK_WIDGET(self), bounds)) {
		return FALSE;
	}
	graphene_rect_get_center(bounds, edge);
	edge->x = bounds->origin.x;
	if (filterport_is_output(glame_network_node_get_port(port))) {
		edge->x += bounds->size.width;
	}

	return TRUE;
}

/* Sets where a pipe ends at one of its ports. All pipes there share the
 * height, because two of them can connect the same ports. */
static gboolean get_pipe_end(GlameNetworkView *self, filter_pipe_t *pipe,
			     filter_port_t *port, graphene_point_t *end)
{
	/* Inside of the node, if that is a network. */
	filter_port_t *inner = filterport_is_output(port)
		? filterpipe_source(pipe) : filterpipe_dest(pipe);
	GtkWidget *widget = find_port(self, port);
	graphene_rect_t bounds;
	filter_pipe_t *other;
	int index = 0, count = 0;

	if (!widget || !get_edge(self, widget, &bounds, end)) {
		return FALSE;
	}
	filterport_foreach_pipe(inner, other) {
		if (filterpipe_connection_source(other) != port
		    && filterpipe_connection_dest(other) != port) {
			continue;
		}
		count++;
		if (other == pipe) {
			index = count;
		}
	}
	end->y = bounds.origin.y
		+ bounds.size.height * index / (count + 1);

	return TRUE;
}

/* The nodes must be in their places. */
static void place_pipes(GlameNetworkView *self)
{
	GtkWidget *widget = first_child(self, GLAME_TYPE_NETWORK_PIPE);

	for (; widget; widget = next_child(widget, GLAME_TYPE_NETWORK_PIPE)) {
		filter_pipe_t *pipe = glame_network_pipe_get_pipe(
			GLAME_NETWORK_PIPE(widget));
		graphene_point_t start, end;
		gboolean has_ends = get_pipe_end(
			self, pipe, filterpipe_connection_source(pipe), &start)
			&& get_pipe_end(
				self, pipe, filterpipe_connection_dest(pipe),
				&end);

		gtk_widget_set_child_visible(widget, has_ends);
		if (has_ends) {
			glame_network_pipe_place(GLAME_NETWORK_PIPE(widget),
						 &start, &end);
		}
	}
}

/* Lets one scroll to everything. */
static void update_ranges(GlameNetworkView *self, int width, int height)
{
	graphene_rect_t bounds = get_bounds(self);

	/* Not while scrolling: the range would change under the slider. */
	if (self->is_placed && graphene_rect_equal(&bounds, &self->bounds)
	    && has_page(self, GTK_ORIENTATION_HORIZONTAL, width)
	    && has_page(self, GTK_ORIENTATION_VERTICAL, height)) {
		return;
	}
	set_range(self, GTK_ORIENTATION_HORIZONTAL,
		  bounds.origin.x, bounds.size.width, width);
	set_range(self, GTK_ORIENTATION_VERTICAL,
		  bounds.origin.y, bounds.size.height, height);
	self->bounds = bounds;
	self->is_placed = TRUE;
}

static void size_allocate(GtkWidget *widget, int width, int height,
			  int baseline)
{
	GlameNetworkView *self = GLAME_NETWORK_VIEW(widget);
	GtkWidget *node;

	if (self->popup) {
		gtk_popover_present(GTK_POPOVER(self->popup));
	}

	update_ranges(self, width, height);

	for (node = first_child(self, GLAME_TYPE_NETWORK_NODE); node;
	     node = next_child(node, GLAME_TYPE_NETWORK_NODE)) {
		graphene_rect_t area = get_node_area(node);
		GskTransform *transform = gsk_transform_translate(
			NULL, &GRAPHENE_POINT_INIT(
				area.origin.x * self->zoom - scroll_x(self),
				area.origin.y * self->zoom - scroll_y(self)));

		transform = gsk_transform_scale(transform, self->zoom,
						self->zoom);
		gtk_widget_allocate(node, area.size.width, area.size.height,
				    -1, transform);
	}
	place_pipes(self);
}

/* Returns what the user drags to select nodes. */
static graphene_rect_t get_box(GlameNetworkView *self)
{
	const double x = self->box.x - scroll_x(self);
	const double y = self->box.y - scroll_y(self);
	graphene_rect_t box = GRAPHENE_RECT_INIT(
		x, y, self->pointer.x - x, self->pointer.y - y);

	return *graphene_rect_normalize(&box);
}

static void draw_box(GlameNetworkView *self, GtkSnapshot *snapshot)
{
	static const float widths[] = { 1, 1, 1, 1 };
	graphene_rect_t box = get_box(self);
	GskRoundedRect outline;
	GdkRGBA color;

	gtk_widget_get_color(GTK_WIDGET(self), &color);
	gsk_rounded_rect_init_from_rect(&outline, &box, 0);
	gtk_snapshot_append_border(snapshot, &outline, widths,
				   (GdkRGBA[]){ color, color, color, color });
	color.alpha *= 0.1;
	gtk_snapshot_append_color(snapshot, &color, &box);
}

/* Draws the box, or the pipe that the pointer pulls out of a port, above all.
 */
static void draw_view(GtkWidget *widget, GtkSnapshot *snapshot)
{
	static const float dash[] = { 6, 4 };
	GlameNetworkView *self = GLAME_NETWORK_VIEW(widget);
	GtkWidget *source = get_source(self);
	graphene_rect_t bounds;
	graphene_point_t edge;
	GskStroke *stroke;
	GskPath *path;
	GdkRGBA color;

	GTK_WIDGET_CLASS(glame_network_view_parent_class)
		->snapshot(widget, snapshot);

	if (self->is_boxing && self->is_moving) {
		draw_box(self, snapshot);
	}
	if (!self->is_drawing || !source
	    || !get_edge(self, source, &bounds, &edge)) {
		return;
	}
	path = filterport_is_output(glame_network_node_get_port(source))
		? glame_network_pipe_curve(&edge, &self->pointer)
		: glame_network_pipe_curve(&self->pointer, &edge);
	stroke = gsk_stroke_new(2);
	gsk_stroke_set_dash(stroke, dash, G_N_ELEMENTS(dash));
	gtk_widget_get_color(widget, &color);
	gtk_snapshot_append_stroke(snapshot, path, stroke, &color);
	gsk_stroke_free(stroke);
	gsk_path_unref(path);
}

/* Returns the area of a child in pixels from the scroll origin. */
static graphene_rect_t get_child_area(GlameNetworkView *self,
				      GtkWidget *child)
{
	graphene_rect_t area;

	if (GLAME_IS_NETWORK_NODE(child)) {
		area = get_node_area(child);
		graphene_rect_scale(&area, self->zoom, self->zoom, &area);
		return area;
	}
	if (!gtk_widget_compute_bounds(child, GTK_WIDGET(self), &area)) {
		return *graphene_rect_zero();
	}
	graphene_rect_offset(&area, scroll_x(self), scroll_y(self));

	return area;
}

static void scroll_to_child(GlameNetworkView *self, GtkWidget *child)
{
	const graphene_rect_t area = get_child_area(self, child);

	gtk_adjustment_clamp_page(
		self->adjustments[GTK_ORIENTATION_HORIZONTAL],
		area.origin.x, area.origin.x + area.size.width);
	gtk_adjustment_clamp_page(
		self->adjustments[GTK_ORIENTATION_VERTICAL],
		area.origin.y, area.origin.y + area.size.height);
}

/* Scrolls to the node or the pipe that gets the focus. Not after a click: what
 * is below the pointer is visible, and must stay there. */
static void set_focus_child(GtkWidget *widget, GtkWidget *child)
{
	GlameNetworkView *self = GLAME_NETWORK_VIEW(widget);

	GTK_WIDGET_CLASS(glame_network_view_parent_class)
		->set_focus_child(widget, child);

	if (child && child != self->popup && self->is_placed
	    && !self->is_clicked) {
		scroll_to_child(self, child);
	}
}


/* Moving the selection.
 */

static void move_selection(GlameNetworkView *self, double dx, double dy)
{
	GtkWidget *node = first_selected(self);

	for (; node; node = next_selected(node)) {
		double x, y;

		glame_network_node_get_pos(GLAME_NETWORK_NODE(node), &x, &y);
		glame_network_node_set_pos(GLAME_NETWORK_NODE(node),
					   x + dx, y + dy);
	}
	gtk_widget_queue_allocate(GTK_WIDGET(self));
}

/* Moves the selection, or the node with the focus if that is not a part of
 * it, by steps of the keyboard. */
static void move_by_key(GlameNetworkView *self, int x, int y)
{
	GtkWidget *node = get_focused_node(self);

	if (node && !is_selected(node)) {
		select_only(self, node);
	}
	move_selection(self, x * KEY_STEP / self->zoom,
		       y * KEY_STEP / self->zoom);
	node = node ? node : first_selected(self);
	if (node && self->is_placed) {
		update_ranges(self, gtk_widget_get_width(GTK_WIDGET(self)),
			      gtk_widget_get_height(GTK_WIDGET(self)));
		scroll_to_child(self, node);
	}
}

static void move_left(GlameNetworkView *self)
{
	move_by_key(self, -1, 0);
}

static void move_right(GlameNetworkView *self)
{
	move_by_key(self, 1, 0);
}

static void move_up(GlameNetworkView *self)
{
	move_by_key(self, 0, -1);
}

static void move_down(GlameNetworkView *self)
{
	move_by_key(self, 0, 1);
}

static graphene_point_t get_center(GlameNetworkView *self)
{
	graphene_rect_t extent = get_extent(self, SELECTED_NODES);
	graphene_point_t center;

	graphene_rect_get_center(&extent, &center);

	return center;
}

/* point is in the network. */
static void center_selection(GlameNetworkView *self,
			     const graphene_point_t *point)
{
	graphene_point_t center = get_center(self);

	move_selection(self, point->x - center.x, point->y - center.y);
}

/* Selects new nodes, and puts them around point. */
static void show_new_nodes(GlameNetworkView *self, GPtrArray *filters,
			   const graphene_point_t *point)
{
	GtkWidget *node = NULL;
	guint i;

	select_none(self);
	for (i = 0; i < filters->len; i++) {
		node = find_node(self, g_ptr_array_index(filters, i));
		select_node(node, SELECT);
	}
	center_selection(self, point);
	/* A network can be empty. */
	gtk_widget_grab_focus(node ? node : GTK_WIDGET(self));
}


/* Dragging nodes, pipes out of ports, or a box around nodes. The gesture
 * belongs to the view, because the coordinates inside of a node move along with
 * it.
 */

/* Moves the end of the new pipe, and shows if it cannot end there. */
static void point_at(GlameNetworkView *self, double x, double y)
{
	GtkWidget *source = get_source(self);
	GtkWidget *target = gtk_widget_pick(GTK_WIDGET(self), x, y,
					    GTK_PICK_DEFAULT);

	graphene_point_init(&self->pointer, x, y);
	self->is_drawing = TRUE;
	gtk_widget_queue_draw(GTK_WIDGET(self));

	if (target && (target == source
		       || !glame_network_node_get_port(target))) {
		target = NULL;
	}
	if (target == self->target) {
		return;
	}
	hide_refusal(self);
	g_set_weak_pointer(&self->target, target);
	if (target) {
		show_refusal(target, get_refusal(source, target));
	}
}

static void focus_clicked(GlameNetworkView *self, GtkWidget *widget)
{
	self->is_clicked = TRUE;
	gtk_widget_grab_focus(widget);
	self->is_clicked = FALSE;
}

static void drag_begin(GlameNetworkView *self, double x, double y,
		       GtkGesture *gesture)
{
	GtkWidget *picked = gtk_widget_pick(GTK_WIDGET(self), x, y,
					    GTK_PICK_DEFAULT);
	GtkWidget *node = NULL;
	const GdkModifierType state
		= gtk_event_controller_get_current_event_state(
			GTK_EVENT_CONTROLLER(gesture));
	double node_x, node_y;

	if (picked) {
		node = gtk_widget_get_ancestor(picked,
					       GLAME_TYPE_NETWORK_NODE);
	}
	g_clear_weak_pointer(&self->dragged);
	self->is_boxing = FALSE;
	self->is_moving = FALSE;
	self->is_adding = (state & (GDK_SHIFT_MASK | GDK_CONTROL_MASK)) != 0;
	if (picked && GLAME_IS_NETWORK_PIPE(picked)) {
		/* So that it is clear what gets deleted. */
		select_none(self);
		focus_clicked(self, picked);
		return;
	}
	if (!node) {
		focus_clicked(self, GTK_WIDGET(self));
		self->is_boxing = TRUE;
		self->drag_x = x;
		self->drag_y = y;
		graphene_point_init(&self->box, x + scroll_x(self),
				    y + scroll_y(self));
		return;
	}
	if (glame_network_node_get_port(picked)) {
		focus_clicked(self, picked);
		self->drag_x = x;
		self->drag_y = y;
		begin_pipe(self, picked);
		self->is_drawing = TRUE;
		graphene_point_init(&self->pointer, x, y);
		gtk_gesture_set_state(gesture, GTK_EVENT_SEQUENCE_CLAIMED);
		return;
	}
	if (self->is_adding) {
		toggle_group(self, node);
	} else if (!is_selected(node)) {
		select_only(self, node);
	}
	g_set_weak_pointer(&self->dragged, node);

	/* Raise it. This may scroll. */
	gtk_widget_insert_before(node, GTK_WIDGET(self), NULL);
	gtk_widget_grab_focus(node);
	glame_network_node_popdown(GLAME_NETWORK_NODE(node));

	glame_network_node_get_pos(GLAME_NETWORK_NODE(node), &node_x, &node_y);
	self->drag_x = node_x * self->zoom - scroll_x(self);
	self->drag_y = node_y * self->zoom - scroll_y(self);
}

/* Moves the dragged node to x, y, and the rest of the selection along. */
static void drag_selection(GlameNetworkView *self, double x, double y)
{
	double old_x, old_y;

	glame_network_node_get_pos(GLAME_NETWORK_NODE(self->dragged),
				   &old_x, &old_y);
	/* As it is stored, or the nodes would drift apart. */
	move_selection(self, round((x - old_x) * 10) / 10,
		       round((y - old_y) * 10) / 10);
}

static void drag_update(GlameNetworkView *self, double x, double y,
			GtkGesture *gesture)
{
	if (self->is_drawing && get_source(self)) {
		point_at(self, self->drag_x + x, self->drag_y + y);
		return;
	}
	/* The network may have lost it meanwhile. GTK can keep it for longer. */
	if (!self->is_boxing
	    && (!self->dragged || !gtk_widget_get_parent(self->dragged)
		|| !is_selected(self->dragged))) {
		return;
	}
	self->is_moving = self->is_moving
		|| gtk_drag_check_threshold(GTK_WIDGET(self), 0, 0, x, y);
	if (!self->is_moving) {
		return;
	}
	gtk_gesture_set_state(gesture, GTK_EVENT_SEQUENCE_CLAIMED);
	if (self->is_boxing) {
		graphene_point_init(&self->pointer, self->drag_x + x,
				    self->drag_y + y);
		gtk_widget_queue_draw(GTK_WIDGET(self));
		return;
	}
	drag_selection(self, (self->drag_x + scroll_x(self) + x) / self->zoom,
		       (self->drag_y + scroll_y(self) + y) / self->zoom);
}

/* Selects all nodes that the box touches. A click has no box. */
static void select_box(GlameNetworkView *self)
{
	GtkWidget *node = first_child(self, GLAME_TYPE_NETWORK_NODE);
	graphene_rect_t box = get_box(self);

	if (!self->is_adding) {
		select_none(self);
	}
	for (; node && self->is_moving;
	     node = next_child(node, GLAME_TYPE_NETWORK_NODE)) {
		graphene_rect_t area;

		if (gtk_widget_compute_bounds(node, GTK_WIDGET(self), &area)
		    && graphene_rect_intersection(&area, &box, NULL)) {
			select_group(self, node, SELECT);
		}
	}
}

static void drag_end(GlameNetworkView *self, double x, double y)
{
	if (self->is_boxing) {
		select_box(self);
		self->is_boxing = FALSE;
		gtk_widget_queue_draw(GTK_WIDGET(self));
		return;
	}
	if (self->dragged && !self->is_moving && !self->is_adding
	    && gtk_widget_get_parent(self->dragged)) {
		/* A click, not a drag of the whole selection. */
		select_only(self, self->dragged);
	}
	if (!self->is_drawing) {
		return;
	}
	if (get_source(self)) {
		point_at(self, self->drag_x + x, self->drag_y + y);
		if (self->target) {
			connect_to(self, self->target);
		}
	}
	end_pipe(self);
}

/* Comes before "drag-end", which then does nothing. */
static void drag_cancel(GlameNetworkView *self)
{
	self->is_boxing = FALSE;
	g_clear_weak_pointer(&self->dragged);
	end_pipe(self);
}

/* Shows the menu of what is below the pointer. */
static void pressed(GtkGestureClick *click, int n_press, double x, double y,
		    GlameNetworkView *self)
{
	const guint button = gtk_gesture_single_get_current_button(
		GTK_GESTURE_SINGLE(click));
	const GdkRectangle place = { x, y, 1, 1 };
	GtkWidget *target = gtk_widget_pick(GTK_WIDGET(self), x, y,
					    GTK_PICK_DEFAULT);

	if (button != GDK_BUTTON_SECONDARY
	    && (button != GDK_BUTTON_PRIMARY || n_press != 2
		|| !glame_config_get_long_with_default("edit_filter/macMode",
						       0))) {
		return;
	}
	if (target && !GLAME_IS_NETWORK_PIPE(target)
	    && !glame_network_node_get_port(target)) {
		target = gtk_widget_get_ancestor(target,
						 GLAME_TYPE_NETWORK_NODE);
	}
	if (!target) {
		target = GTK_WIDGET(self);
	}
	drag_cancel(self);
	focus_clicked(self, target);
	graphene_point_init(&self->popup_place, x, y);
	show_popup(self, target, &place);
	gtk_gesture_set_state(GTK_GESTURE(click), GTK_EVENT_SEQUENCE_CLAIMED);
}


/* Zoom.
 */

/* Returns where the user is: at the menu, at the pointer, or in the middle. */
static graphene_point_t get_middle(GlameNetworkView *self)
{
	if (self->popup) {
		return self->popup_place;
	}
	return self->has_pointer ? self->pointer : GRAPHENE_POINT_INIT(
		gtk_widget_get_width(GTK_WIDGET(self)) / 2.0,
		gtk_widget_get_height(GTK_WIDGET(self)) / 2.0);
}

/* Keeps the pixel at offset from the start of the view in its place. */
static void zoom_axis(GlameNetworkView *self, GtkOrientation orientation,
		      double factor, double offset)
{
	GtkAdjustment *adjustment = self->adjustments[orientation];

	scroll_to(self, orientation,
		  (gtk_adjustment_get_value(adjustment) + offset) * factor
		  - offset,
		  gtk_adjustment_get_lower(adjustment) * factor,
		  gtk_adjustment_get_upper(adjustment) * factor,
		  gtk_adjustment_get_page_size(adjustment));
}

/* Keeps what is under the pointer there, or else what is in the middle. */
void glame_network_view_zoom_by(GlameNetworkView *self, double factor)
{
	double zoom = CLAMP(self->zoom * factor, MIN_ZOOM, MAX_ZOOM);
	const graphene_point_t middle = get_middle(self);

	/* The steps back to 100 % have rounding errors. */
	if (fabs(zoom - 1) < 1e-6) {
		zoom = 1;
	}
	factor = zoom / self->zoom;
	self->zoom = zoom;
	zoom_axis(self, GTK_ORIENTATION_HORIZONTAL, factor, middle.x);
	zoom_axis(self, GTK_ORIENTATION_VERTICAL, factor, middle.y);
	gtk_widget_queue_allocate(GTK_WIDGET(self));
}

static gboolean scroll(GtkEventControllerScroll *controller, double dx,
		       double dy, GlameNetworkView *self)
{
	GdkModifierType state = gtk_event_controller_get_current_event_state(
		GTK_EVENT_CONTROLLER(controller));

	if (!(state & GDK_CONTROL_MASK)) {
		return GDK_EVENT_PROPAGATE;
	}
	if (gtk_event_controller_scroll_get_unit(controller)
	    != GDK_SCROLL_UNIT_WHEEL) {
		dy /= TOUCHPAD_PIXELS;
	}
	glame_network_view_zoom_by(self, pow(ZOOM_STEP, -dy));

	return GDK_EVENT_STOP;
}

static void pointer_moved(GlameNetworkView *self, double x, double y)
{
	graphene_point_init(&self->pointer, x, y);
	self->has_pointer = TRUE;
}

static void pointer_left(GlameNetworkView *self)
{
	self->has_pointer = FALSE;
}


/* Actions for the selection. Without one, they do nothing.
 */

/* Shows why something is not possible, at a node if there is one. */
static void refuse(GlameNetworkView *self, GtkWidget *node, const char *text)
{
	if (node) {
		glame_network_node_show_text(GLAME_NETWORK_NODE(node), node,
					     text);
	}
	announce(self, text);
	gtk_widget_error_bell(GTK_WIDGET(self));
}

static void refuse_in_use(GlameNetworkView *self)
{
	refuse(self, first_selected(self),
	       _("The network is in use and cannot be changed"));
}

filter_t *glame_network_get_clipboard(void)
{
	return clipboard;
}

void glame_network_set_clipboard(filter_t *net)
{
	filter_delete(clipboard);
	clipboard = net;
}

static void copy_selection(GlameNetworkView *self)
{
	GPtrArray *filters = get_selection(self);
	filter_t *copy;

	if (filters->len > 0) {
		g_ptr_array_add(filters, NULL);
		copy = filter_copy_nodes((filter_t **)filters->pdata);
		if (copy) {
			glame_network_set_clipboard(copy);
		} else {
			refuse(self, first_selected(self),
			       _("The nodes cannot be copied"));
		}
	}
	g_ptr_array_unref(filters);
}

/* Returns the point in the network at get_middle(). */
static graphene_point_t get_place(GlameNetworkView *self)
{
	graphene_point_t middle = get_middle(self);

	return GRAPHENE_POINT_INIT((middle.x + scroll_x(self)) / self->zoom,
				   (middle.y + scroll_y(self)) / self->zoom);
}

static GPtrArray *get_nodes(filter_t *net)
{
	GPtrArray *nodes = g_ptr_array_new();
	filter_t *node;

	filter_foreach_node(net, node) {
		g_ptr_array_add(nodes, node);
	}

	return nodes;
}

/* Puts the nodes at the pointer, or into the middle of the view. */
static void paste(GlameNetworkView *self)
{
	graphene_point_t place = get_place(self);
	GPtrArray *nodes;
	filter_t *copy;

	if (!clipboard || !self->net) {
		gtk_widget_error_bell(GTK_WIDGET(self));
		return;
	}
	if (!(copy = filter_creat(clipboard))) {
		refuse(self, NULL, _("The nodes cannot be copied"));
		return;
	}
	if (filter_add_node(self->net, copy, "Clipboard") == -1) {
		filter_delete(copy);
		refuse_in_use(self);
		return;
	}
	nodes = get_nodes(copy);
	filter_expand(copy);
	filter_delete(copy);

	show_new_nodes(self, nodes, &place);
	g_ptr_array_unref(nodes);
}

static void delete_selection(GlameNetworkView *self)
{
	GPtrArray *filters = get_selection(self);
	guint i;

	for (i = 0; i < filters->len; i++) {
		filter_delete(g_ptr_array_index(filters, i));
	}
	if (first_selected(self)) {
		refuse_in_use(self);
	} else if (filters->len > 0) {
		/* The focus went with the nodes. */
		gtk_widget_grab_focus(GTK_WIDGET(self));
	}
	g_ptr_array_unref(filters);
}

/* Puts the nodes into one group more. */
static void group_selection(GlameNetworkView *self)
{
	static guint last_group;
	GtkWidget *first = first_selected(self);
	GtkWidget *node = first;

	/* Not a single node, or a group that already is one. */
	while (node && (node == first
			|| (get_group(node)
			    && get_group(node) == get_group(first)))) {
		node = next_selected(node);
	}
	if (!node) {
		return;
	}
	last_group++;
	for (node = first; node; node = next_selected(node)) {
		GSList *groups = g_object_steal_data(G_OBJECT(node),
						     GROUPS_KEY);

		groups = g_slist_prepend(groups, GUINT_TO_POINTER(last_group));
		g_object_set_data_full(G_OBJECT(node), GROUPS_KEY, groups,
				       (GDestroyNotify)g_slist_free);
	}
}

/* Groups inside of a group stay. */
static void ungroup_selection(GlameNetworkView *self)
{
	GtkWidget *node = first_selected(self);

	for (; node; node = next_selected(node)) {
		GSList *groups = g_object_steal_data(G_OBJECT(node),
						     GROUPS_KEY);

		groups = g_slist_delete_link(groups, groups);
		g_object_set_data_full(G_OBJECT(node), GROUPS_KEY, groups,
				       (GDestroyNotify)g_slist_free);
	}
}

static void collapse_selection(GlameNetworkView *self)
{
	GPtrArray *filters = get_selection(self);
	graphene_point_t center = get_center(self);

	if (filters->len > 1) {
		filter_t *net;

		g_ptr_array_add(filters, NULL);
		/* Not translated: saved networks use it as a variable. */
		net = filter_collapse("Collapsed",
				      (filter_t **)filters->pdata);
		if (net) {
			g_ptr_array_set_size(filters, 0);
			g_ptr_array_add(filters, net);
			show_new_nodes(self, filters, &center);
		} else {
			refuse_in_use(self);
		}
	}
	g_ptr_array_unref(filters);
}

/* Replaces the selected node, if it is a network. */
static void expand_selected(GlameNetworkView *self)
{
	GtkWidget *node = first_selected(self);
	graphene_point_t center = get_center(self);
	GPtrArray *nodes;
	filter_t *net;

	if (!node || next_selected(node)) {
		return;
	}
	net = glame_network_node_get_filter(GLAME_NETWORK_NODE(node));
	if (!FILTER_IS_NETWORK(net)) {
		refuse(self, node, _("Only a network can be expanded"));
		return;
	}
	nodes = get_nodes(net);
	if (filter_expand(net) == -1) {
		refuse_in_use(self);
	} else {
		filter_delete(net);
		show_new_nodes(self, nodes, &center);
	}
	g_ptr_array_unref(nodes);
}

/* Deletes the pipe with the focus, or else the selection. */
static void delete_focused(GlameNetworkView *self)
{
	GtkWidget *focused = get_focused(self);

	if (focused && GLAME_IS_NETWORK_PIPE(focused)) {
		delete_pipe(self, GLAME_NETWORK_PIPE(focused));
		return;
	}
	delete_selection(self);
}

static void toggle_focused(GlameNetworkView *self)
{
	GtkWidget *focused = get_focused(self);

	if (focused && GLAME_IS_NETWORK_NODE(focused)) {
		toggle_group(self, focused);
	}
}

static void zoom_in(GlameNetworkView *self)
{
	glame_network_view_zoom_by(self, ZOOM_STEP);
}

static void zoom_out(GlameNetworkView *self)
{
	glame_network_view_zoom_by(self, 1 / ZOOM_STEP);
}

/* Centers the nodes, and makes them smaller if they do not fit. */
static void view_all(GlameNetworkView *self)
{
	const graphene_rect_t extent = get_extent(self, ALL_NODES);
	const double width = gtk_widget_get_width(GTK_WIDGET(self));
	const double height = gtk_widget_get_height(GTK_WIDGET(self));

	self->zoom = 1;
	if (width > 0 && extent.size.width > 0) {
		/* One pixel less: a rounding error must not make a scrollbar
		 * appear. */
		self->zoom = MIN((width - 2 * MARGIN - 1) / extent.size.width,
				 (height - 2 * MARGIN - 1)
				 / extent.size.height);
		self->zoom = CLAMP(self->zoom, MIN_ZOOM, 1);
	}
	self->is_placed = FALSE;
	gtk_widget_queue_allocate(GTK_WIDGET(self));
}

/* The menu of what has the focus. */
static void open_menu(GlameNetworkView *self)
{
	GtkWidget *target = get_focused(self);
	graphene_rect_t bounds;
	GdkRectangle place;

	if (!target) {
		target = GTK_WIDGET(self);
	}
	remove_popup(self);
	self->popup_place = get_middle(self);
	place = (GdkRectangle){ self->popup_place.x, self->popup_place.y,
				1, 1 };
	if (target != GTK_WIDGET(self)
	    && gtk_widget_compute_bounds(target, GTK_WIDGET(self), &bounds)) {
		place = (GdkRectangle){ bounds.origin.x, bounds.origin.y,
					bounds.size.width,
					bounds.size.height };
	}
	show_popup(self, target, &place);
}


/* Actions with a dialog or a window.
 */

static void add_plugin(GlameNetworkView *self, plugin_t *plugin)
{
	filter_t *filter;
	GPtrArray *nodes;

	if (!self->net) {
		return;
	}
	if (!(filter = filter_instantiate(plugin))) {
		glame_show_error(GTK_WIDGET(self),
				 _("The node cannot be created"));
		return;
	}
	if (filter_add_node(self->net, filter, plugin_name(plugin)) == -1) {
		filter_delete(filter);
		refuse_in_use(self);
		return;
	}
	nodes = g_ptr_array_new();
	g_ptr_array_add(nodes, filter);
	show_new_nodes(self, nodes, &self->new_place);
	g_ptr_array_unref(nodes);
}

static void add_node(GlameNetworkView *self)
{
	GlameAddNode *dialog;

	if (!self->net) {
		return;
	}
	self->new_place = get_place(self);
	dialog = glame_add_node_new();
	g_signal_connect_object(dialog, "chosen", G_CALLBACK(add_plugin), self,
				G_CONNECT_SWAPPED);
	adw_dialog_present(ADW_DIALOG(dialog), GTK_WIDGET(self));
}

static filter_t *get_focused_filter(GlameNetworkView *self)
{
	GtkWidget *node = get_focused_node(self);

	return node ? glame_network_node_get_filter(GLAME_NETWORK_NODE(node))
		: NULL;
}

/* Shows the parameters of all selected nodes. If the node with the focus is not
 * one of them, shows only those of that one. */
static void show_properties(GlameNetworkView *self)
{
	GtkWidget *node = get_focused_node(self);
	GPtrArray *filters;
	guint i;

	if (node && !is_selected(node)) {
		select_only(self, node);
	}
	filters = get_selection(self);
	for (i = filters->len; i > 0; i--) {
		filter_t *filter = g_ptr_array_index(filters, i - 1);

		if (glame_network_is_immutable(filter)
		    || !glame_param_has_rows(filter_paramdb(filter))) {
			g_ptr_array_remove_index(filters, i - 1);
		}
	}
	if (filters->len > 0) {
		glame_show_node_params(GTK_WIDGET(self), filters);
	} else if (first_selected(self)) {
		refuse(self, first_selected(self),
		       _("There are no parameters to change"));
	}
	g_ptr_array_unref(filters);
}

/* Offers the port with the focus, or a parameter of the node, as one of the
 * network. */
static void redirect_focused(GlameNetworkView *self)
{
	GtkWidget *focused = get_focused(self);
	filter_port_t *port = focused ? glame_network_node_get_port(focused)
		: NULL;
	filter_t *filter = get_focused_filter(self);
	GlameRedirect *dialog;

	if (port && glame_network_is_external(port)) {
		glame_network_node_show_text(get_node(focused), focused,
			_("The network already offers this port"));
		gtk_widget_error_bell(focused);
		return;
	}
	if (port) {
		dialog = glame_redirect_new_port(port);
	} else if (filter && glame_param_has_rows(filter_paramdb(filter))) {
		dialog = glame_redirect_new_param(filter);
	} else {
		return;
	}
	adw_dialog_present(ADW_DIALOG(dialog), GTK_WIDGET(self));
}

static void open_down(GlameNetworkView *self)
{
	filter_t *filter = get_focused_filter(self);

	if (filter && FILTER_IS_NETWORK(filter)) {
		glame_network_window_open(GTK_WIDGET(self), filter);
	}
}

static void show_about(GlameNetworkView *self)
{
	filter_t *filter = get_focused_filter(self);

	if (filter) {
		glame_show_node_about(GTK_WIDGET(self), filter);
	}
}

static void show_help(GlameNetworkView *self)
{
	filter_t *filter = get_focused_filter(self);

	glame_help_open(GTK_WIDGET(self), filter ? glame_filter_help(filter)
			: "The Filternetwork Editor");
}

static filter_pipe_t *get_focused_pipe(GlameNetworkView *self)
{
	GtkWidget *focused = get_focused(self);

	return focused && GLAME_IS_NETWORK_PIPE(focused)
		? glame_network_pipe_get_pipe(GLAME_NETWORK_PIPE(focused))
		: NULL;
}

static void show_source(GlameNetworkView *self)
{
	filter_pipe_t *pipe = get_focused_pipe(self);

	if (pipe) {
		glame_show_pipe_params(GTK_WIDGET(self), pipe,
				       filterpipe_sourceparamdb(pipe),
				       _("Source Properties"));
	}
}

static void show_dest(GlameNetworkView *self)
{
	filter_pipe_t *pipe = get_focused_pipe(self);

	if (pipe) {
		glame_show_pipe_params(GTK_WIDGET(self), pipe,
				       filterpipe_destparamdb(pipe),
				       _("Destination Properties"));
	}
}

static void show_network_params(GlameNetworkView *self)
{
	if (self->net) {
		glame_show_network_params(GTK_WIDGET(self), self->net);
	}
}

static const struct {
	const char *name;
	void (*run)(GlameNetworkView *self);
} actions[] = {
	{ "network.connect", connect_focused },
	{ "network.toggle", toggle_focused },
	{ "network.copy", copy_selection },
	{ "network.paste", paste },
	{ "network.delete", delete_focused },
	{ "network.delete-selection", delete_selection },
	{ "network.group", group_selection },
	{ "network.ungroup", ungroup_selection },
	{ "network.collapse", collapse_selection },
	{ "network.expand", expand_selected },
	{ "network.zoom-in", zoom_in },
	{ "network.zoom-out", zoom_out },
	{ "network.view-all", view_all },
	{ "network.move-left", move_left },
	{ "network.move-right", move_right },
	{ "network.move-up", move_up },
	{ "network.move-down", move_down },
	{ "network.menu", open_menu },
	{ "network.add", add_node },
	{ "network.properties", show_properties },
	{ "network.redirect", redirect_focused },
	{ "network.open", open_down },
	{ "network.about", show_about },
	{ "network.help", show_help },
	{ "network.source-properties", show_source },
	{ "network.dest-properties", show_dest },
	{ "network.network-properties", show_network_params }
};

/* Besides those in default-accels, where the plus needs Shift. */
static const struct {
	guint key;
	GdkModifierType modifiers;
	const char *action;
} keys[] = {
	{ GDK_KEY_Return, 0, "network.connect" },
	{ GDK_KEY_KP_Enter, 0, "network.connect" },
	{ GDK_KEY_space, 0, "network.connect" },
	{ GDK_KEY_space, GDK_CONTROL_MASK, "network.toggle" },
	{ GDK_KEY_c, GDK_CONTROL_MASK, "network.copy" },
	{ GDK_KEY_v, GDK_CONTROL_MASK, "network.paste" },
	{ GDK_KEY_KP_Delete, 0, "network.delete" },
	{ GDK_KEY_BackSpace, 0, "network.delete" },
	{ GDK_KEY_plus, 0, "network.zoom-in" },
	{ GDK_KEY_KP_Add, 0, "network.zoom-in" },
	{ GDK_KEY_KP_Subtract, 0, "network.zoom-out" },
	{ GDK_KEY_Left, GDK_ALT_MASK, "network.move-left" },
	{ GDK_KEY_KP_Left, GDK_ALT_MASK, "network.move-left" },
	{ GDK_KEY_Right, GDK_ALT_MASK, "network.move-right" },
	{ GDK_KEY_KP_Right, GDK_ALT_MASK, "network.move-right" },
	{ GDK_KEY_Up, GDK_ALT_MASK, "network.move-up" },
	{ GDK_KEY_KP_Up, GDK_ALT_MASK, "network.move-up" },
	{ GDK_KEY_Down, GDK_ALT_MASK, "network.move-down" },
	{ GDK_KEY_KP_Down, GDK_ALT_MASK, "network.move-down" },
	{ GDK_KEY_Menu, 0, "network.menu" },
	{ GDK_KEY_F10, GDK_SHIFT_MASK, "network.menu" },
	{ GDK_KEY_Insert, 0, "network.add" },
	{ GDK_KEY_Return, GDK_ALT_MASK, "network.properties" },
	{ GDK_KEY_F1, 0, "network.help" }
};

static void run_action(GtkWidget *widget, const char *name,
		       GVariant *parameter)
{
	guint i = 0;

	/* A dialog gives the focus back to what had it before. */
	restore_focus(GLAME_NETWORK_VIEW(widget));
	while (!g_str_equal(actions[i].name, name)) {
		i++;
	}
	actions[i].run(GLAME_NETWORK_VIEW(widget));
}


/* Life cycle.
 */

static void set_adjustment(GlameNetworkView *self, GtkOrientation orientation,
			   GtkAdjustment *adjustment)
{
	GtkAdjustment **current = &self->adjustments[orientation];

	if (adjustment && adjustment == *current) {
		return;
	}
	if (*current) {
		g_signal_handlers_disconnect_by_func(*current, scrolled, self);
		g_object_unref(*current);
	}
	if (!adjustment) {
		adjustment = gtk_adjustment_new(0, 0, 0, 0, 0, 0);
	}
	*current = g_object_ref_sink(adjustment);
	g_signal_connect_swapped(adjustment, "value-changed",
				 G_CALLBACK(scrolled), self);
	gtk_widget_queue_allocate(GTK_WIDGET(self));
}

static void set_property(GObject *object, guint id, const GValue *value,
			 GParamSpec *pspec)
{
	GlameNetworkView *self = GLAME_NETWORK_VIEW(object);

	switch (id) {
	case PROP_HADJUSTMENT:
	case PROP_VADJUSTMENT:
		set_adjustment(self, id - PROP_HADJUSTMENT,
			       g_value_get_object(value));
		break;
	case PROP_HSCROLL_POLICY:
	case PROP_VSCROLL_POLICY:
		self->policies[id - PROP_HSCROLL_POLICY]
			= g_value_get_enum(value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID(object, id, pspec);
	}
}

static void get_property(GObject *object, guint id, GValue *value,
			 GParamSpec *pspec)
{
	GlameNetworkView *self = GLAME_NETWORK_VIEW(object);

	switch (id) {
	case PROP_HADJUSTMENT:
	case PROP_VADJUSTMENT:
		g_value_set_object(value,
				   self->adjustments[id - PROP_HADJUSTMENT]);
		break;
	case PROP_HSCROLL_POLICY:
	case PROP_VSCROLL_POLICY:
		g_value_set_enum(value,
				 self->policies[id - PROP_HSCROLL_POLICY]);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID(object, id, pspec);
	}
}

/* Tab goes from the view to its children, and comes to the view only if there
 * are none. GTK leaves out the children of a widget that can have the focus. */
static gboolean move_focus(GtkWidget *widget, GtkDirectionType direction)
{
	gboolean has_moved;

	if (!gtk_widget_get_first_child(widget)) {
		return !gtk_widget_is_focus(widget)
			&& gtk_widget_grab_focus(widget);
	}
	gtk_widget_set_focusable(widget, FALSE);
	has_moved = GTK_WIDGET_CLASS(glame_network_view_parent_class)
		->focus(widget, direction);
	gtk_widget_set_focusable(widget, TRUE);

	return has_moved;
}

static void glame_network_view_dispose(GObject *object)
{
	GlameNetworkView *self = GLAME_NETWORK_VIEW(object);

	forget_network(self);
	g_clear_weak_pointer(&self->dragged);

	G_OBJECT_CLASS(glame_network_view_parent_class)->dispose(object);
}

static void glame_network_view_finalize(GObject *object)
{
	GlameNetworkView *self = GLAME_NETWORK_VIEW(object);
	int i;

	for (i = 0; i < 2; i++) {
		g_signal_handlers_disconnect_by_func(self->adjustments[i],
						     scrolled, self);
		g_object_unref(self->adjustments[i]);
	}

	G_OBJECT_CLASS(glame_network_view_parent_class)->finalize(object);
}

static void glame_network_view_class_init(GlameNetworkViewClass *class)
{
	GObjectClass *object_class = G_OBJECT_CLASS(class);
	GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(class);
	guint i;

	object_class->set_property = set_property;
	object_class->get_property = get_property;
	object_class->dispose = glame_network_view_dispose;
	object_class->finalize = glame_network_view_finalize;
	widget_class->size_allocate = size_allocate;
	widget_class->snapshot = draw_view;
	widget_class->set_focus_child = set_focus_child;
	widget_class->focus = move_focus;

	g_object_class_override_property(object_class, PROP_HADJUSTMENT,
					 "hadjustment");
	g_object_class_override_property(object_class, PROP_VADJUSTMENT,
					 "vadjustment");
	g_object_class_override_property(object_class, PROP_HSCROLL_POLICY,
					 "hscroll-policy");
	g_object_class_override_property(object_class, PROP_VSCROLL_POLICY,
					 "vscroll-policy");

	gtk_widget_class_set_css_name(widget_class, "networkview");
	gtk_widget_class_set_accessible_role(widget_class,
					     GTK_ACCESSIBLE_ROLE_GROUP);

	for (i = 0; i < G_N_ELEMENTS(actions); i++) {
		gtk_widget_class_install_action(widget_class, actions[i].name,
						NULL, run_action);
	}
	for (i = 0; i < G_N_ELEMENTS(keys); i++) {
		glame_accel_bind(widget_class, GLAME_ACCEL_NETWORK,
				 keys[i].key, keys[i].modifiers,
				 keys[i].action);
	}
	gtk_widget_class_add_binding(widget_class, GDK_KEY_Escape, 0,
				     cancel_pipe, NULL);
}

static void glame_network_view_init(GlameNetworkView *self)
{
	GtkGesture *drag = gtk_gesture_drag_new();
	GtkGesture *click = gtk_gesture_click_new();
	GtkEventController *motion = gtk_event_controller_motion_new();
	GtkEventController *wheel = gtk_event_controller_scroll_new(
		GTK_EVENT_CONTROLLER_SCROLL_VERTICAL);

	self->zoom = 1;
	g_signal_connect_swapped(drag, "drag-begin", G_CALLBACK(drag_begin),
				 self);
	g_signal_connect_swapped(drag, "drag-update", G_CALLBACK(drag_update),
				 self);
	g_signal_connect_swapped(drag, "drag-end", G_CALLBACK(drag_end), self);
	g_signal_connect_swapped(drag, "cancel", G_CALLBACK(drag_cancel),
				 self);
	gtk_widget_add_controller(GTK_WIDGET(self), GTK_EVENT_CONTROLLER(drag));
	/* Any button: with a mouse that has only one, a double click opens the
	 * menu. In a group, dragging does not stop the count of clicks. */
	gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click), 0);
	g_signal_connect(click, "pressed", G_CALLBACK(pressed), self);
	gtk_widget_add_controller(GTK_WIDGET(self),
				  GTK_EVENT_CONTROLLER(click));
	gtk_gesture_group(drag, click);
	g_signal_connect_swapped(motion, "enter", G_CALLBACK(pointer_moved),
				 self);
	g_signal_connect_swapped(motion, "motion", G_CALLBACK(pointer_moved),
				 self);
	g_signal_connect_swapped(motion, "leave", G_CALLBACK(pointer_left),
				 self);
	gtk_widget_add_controller(GTK_WIDGET(self), motion);
	g_signal_connect(wheel, "scroll", G_CALLBACK(scroll), self);
	gtk_widget_add_controller(GTK_WIDGET(self), wheel);

	gtk_accessible_update_property(GTK_ACCESSIBLE(self),
				       GTK_ACCESSIBLE_PROPERTY_LABEL,
				       _("Network"), -1);
	gtk_widget_set_focusable(GTK_WIDGET(self), TRUE);
	gtk_widget_set_overflow(GTK_WIDGET(self), GTK_OVERFLOW_HIDDEN);
	gtk_widget_set_hexpand(GTK_WIDGET(self), TRUE);
	gtk_widget_set_vexpand(GTK_WIDGET(self), TRUE);
}

GtkWidget *glame_network_view_new(filter_t *net)
{
	GlameNetworkView *self = g_object_new(GLAME_TYPE_NETWORK_VIEW, NULL);

	self->net = net;
	self->forward = glame_forward_new(filter_emitter(net),
					  GLSIG_FILTER_DELETED
					  | GLSIG_FILTER_CHANGED,
					  GLAME_FORWARD_1_ARG,
					  network_signal, self);
	sync_network(self);

	return GTK_WIDGET(self);
}
