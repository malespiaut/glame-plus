/*
 * glame_network_view.c - a canvas with the nodes and pipes of a network
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <glib/gi18n.h>
#include "glame_forward.h"
#include "glame_network_node.h"
#include "glame_network_pipe.h"
#include "glame_network_view.h"

/* Free space around the nodes. */
#define MARGIN 30

struct _GlameNetworkView {
	GtkWidget parent_instance;

	filter_t *net;		/* NULL once deleted */
	glame_forward_t *forward;

	/* By GtkOrientation. */
	GtkAdjustment *adjustments[2];
	GtkScrollablePolicy policies[2];
	graphene_rect_t bounds;	/* of the nodes, when last allocated */
	gboolean is_placed;	/* the first position is chosen */

	GtkWidget *dragged;
	gboolean is_moving;	/* a click does not move the node */
	/* From the scroll position to the node, when the drag began. If it
	 * began at a port, the place of the pointer in the view. */
	double drag_x, drag_y;

	GtkWidget *source;	/* the port to connect, of any direction */
	GtkWidget *target;	/* the port under the pointer */
	gboolean is_drawing;	/* a pipe from the source to the pointer */
	graphene_point_t pointer;

	gboolean is_clicked;	/* what gets the focus */
};

/* In the order of GtkOrientation. */
enum {
	PROP_HADJUSTMENT = 1,
	PROP_VADJUSTMENT,
	PROP_HSCROLL_POLICY,
	PROP_VSCROLL_POLICY
};

G_DEFINE_FINAL_TYPE_WITH_CODE(GlameNetworkView, glame_network_view,
			      GTK_TYPE_WIDGET,
			      G_IMPLEMENT_INTERFACE(GTK_TYPE_SCROLLABLE, NULL))

static double scroll_x(GlameNetworkView *self)
{
	return gtk_adjustment_get_value(
		self->adjustments[GTK_ORIENTATION_HORIZONTAL]);
}

static double scroll_y(GlameNetworkView *self)
{
	return gtk_adjustment_get_value(
		self->adjustments[GTK_ORIENTATION_VERTICAL]);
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

/* Highlights the source and the ports that accept a pipe from there. */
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
			}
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

	return focused && gtk_widget_is_ancestor(focused, GTK_WIDGET(self))
		? focused : NULL;
}

/* The first port with the focus is the source, the second one the target. */
static void connect_focused(GtkWidget *widget, const char *action,
			    GVariant *parameter)
{
	GlameNetworkView *self = GLAME_NETWORK_VIEW(widget);
	GtkWidget *port = get_focused(self);
	GtkWidget *source = get_source(self);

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

static gboolean cancel_pipe(GtkWidget *widget, GVariant *args, gpointer data)
{
	GlameNetworkView *self = GLAME_NETWORK_VIEW(widget);

	if (!get_source(self)) {
		return GDK_EVENT_PROPAGATE;
	}
	hide_refusal(self);
	end_pipe(self);

	return GDK_EVENT_STOP;
}

/* Deletes the pipe with the focus, which goes to its source. */
static void delete_focused(GtkWidget *widget, const char *action,
			   GVariant *parameter)
{
	GlameNetworkView *self = GLAME_NETWORK_VIEW(widget);
	GtkWidget *focused = get_focused(self);
	GtkWidget *source;
	filter_pipe_t *pipe;

	if (!focused || !GLAME_IS_NETWORK_PIPE(focused)) {
		return;
	}
	pipe = glame_network_pipe_get_pipe(GLAME_NETWORK_PIPE(focused));
	source = find_port(self, filterpipe_connection_source(pipe));

	filterpipe_delete(pipe);
	if (find_pipe(self, pipe)) {
		const char *text = _("The network is in use, so the pipe "
				     "cannot be deleted");

		glame_network_pipe_show_text(GLAME_NETWORK_PIPE(focused),
					     text);
		announce(self, text);
		gtk_widget_error_bell(widget);
		return;
	}
	if (source) {
		gtk_widget_grab_focus(source);
	}
}


/* Following the network.
 */

static void sync_network(GlameNetworkView *self)
{
	sync_nodes(self);
	sync_pipes(self);
	mark_ports(self);
}

static void forget_network(GlameNetworkView *self)
{
	g_clear_pointer(&self->forward, glame_forward_free);
	self->net = NULL;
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

static graphene_rect_t get_bounds(GlameNetworkView *self)
{
	GtkWidget *node = first_child(self, GLAME_TYPE_NETWORK_NODE);
	graphene_rect_t bounds, area;

	if (!node) {
		return *graphene_rect_zero();
	}
	bounds = get_node_area(node);
	while ((node = next_child(node, GLAME_TYPE_NETWORK_NODE))) {
		area = get_node_area(node);
		graphene_rect_union(&bounds, &area, &bounds);
	}
	graphene_rect_inset(&bounds, -MARGIN, -MARGIN);

	return bounds;
}

static void scrolled(GlameNetworkView *self)
{
	gtk_widget_queue_allocate(GTK_WIDGET(self));
}

/* Makes the nodes reachable, but never moves what the user looks at. Only the
 * first time, choose what to show: all nodes, or the top left. */
static void set_range(GlameNetworkView *self, GtkOrientation orientation,
		      double start, double length, double page)
{
	GtkAdjustment *adjustment = self->adjustments[orientation];
	double value = gtk_adjustment_get_value(adjustment);

	if (!self->is_placed) {
		value = start + MIN(0.0, (length - page) / 2);
	}

	g_signal_handlers_block_by_func(adjustment, scrolled, self);
	gtk_adjustment_configure(adjustment, value, MIN(start, value),
				 MAX(start + length, value + page),
				 page * 0.1, page * 0.9, page);
	g_signal_handlers_unblock_by_func(adjustment, scrolled, self);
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

static void size_allocate(GtkWidget *widget, int width, int height,
			  int baseline)
{
	GlameNetworkView *self = GLAME_NETWORK_VIEW(widget);
	graphene_rect_t bounds = get_bounds(self);
	GtkWidget *node;

	/* Not while scrolling: the range would change under the slider. */
	if (!self->is_placed || !graphene_rect_equal(&bounds, &self->bounds)
	    || !has_page(self, GTK_ORIENTATION_HORIZONTAL, width)
	    || !has_page(self, GTK_ORIENTATION_VERTICAL, height)) {
		set_range(self, GTK_ORIENTATION_HORIZONTAL,
			  bounds.origin.x, bounds.size.width, width);
		set_range(self, GTK_ORIENTATION_VERTICAL,
			  bounds.origin.y, bounds.size.height, height);
		self->bounds = bounds;
		self->is_placed = TRUE;
	}

	for (node = first_child(self, GLAME_TYPE_NETWORK_NODE); node;
	     node = next_child(node, GLAME_TYPE_NETWORK_NODE)) {
		graphene_rect_t area = get_node_area(node);
		GtkAllocation allocation = {
			area.origin.x - scroll_x(self),
			area.origin.y - scroll_y(self),
			area.size.width, area.size.height };

		gtk_widget_size_allocate(node, &allocation, -1);
	}
	place_pipes(self);
}

/* Draws the pipe that the pointer pulls out of a port, above all. */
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

/* Returns the area of a child in the network. */
static graphene_rect_t get_child_area(GlameNetworkView *self,
				      GtkWidget *child)
{
	graphene_rect_t area;

	if (GLAME_IS_NETWORK_NODE(child)) {
		return get_node_area(child);
	}
	if (!gtk_widget_compute_bounds(child, GTK_WIDGET(self), &area)) {
		return *graphene_rect_zero();
	}
	graphene_rect_offset(&area, scroll_x(self), scroll_y(self));

	return area;
}

/* Scrolls to the node or the pipe that gets the focus. Not after a click: what
 * is below the pointer is visible, and must stay there. */
static void set_focus_child(GtkWidget *widget, GtkWidget *child)
{
	GlameNetworkView *self = GLAME_NETWORK_VIEW(widget);
	graphene_rect_t area;

	GTK_WIDGET_CLASS(glame_network_view_parent_class)
		->set_focus_child(widget, child);

	if (!child || !self->is_placed || self->is_clicked) {
		return;
	}
	area = get_child_area(self, child);
	gtk_adjustment_clamp_page(
		self->adjustments[GTK_ORIENTATION_HORIZONTAL],
		area.origin.x, area.origin.x + area.size.width);
	gtk_adjustment_clamp_page(
		self->adjustments[GTK_ORIENTATION_VERTICAL],
		area.origin.y, area.origin.y + area.size.height);
}


/* Dragging nodes, or pipes out of ports. The gesture belongs to the view,
 * because the coordinates inside of a node move along with it.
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
	double node_x, node_y;

	if (picked) {
		node = gtk_widget_get_ancestor(picked,
					       GLAME_TYPE_NETWORK_NODE);
	}
	g_clear_weak_pointer(&self->dragged);
	if (!node) {
		if (picked && GLAME_IS_NETWORK_PIPE(picked)) {
			focus_clicked(self, picked);
		}
		gtk_gesture_set_state(gesture, GTK_EVENT_SEQUENCE_DENIED);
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
	g_set_weak_pointer(&self->dragged, node);
	self->is_moving = FALSE;

	/* Raise it. This may scroll. */
	gtk_widget_insert_before(node, GTK_WIDGET(self), NULL);
	gtk_widget_grab_focus(node);
	glame_network_node_popdown(GLAME_NETWORK_NODE(node));

	glame_network_node_get_pos(GLAME_NETWORK_NODE(node), &node_x, &node_y);
	self->drag_x = node_x - scroll_x(self);
	self->drag_y = node_y - scroll_y(self);
}

static void drag_update(GlameNetworkView *self, double x, double y,
			GtkGesture *gesture)
{
	if (self->is_drawing && get_source(self)) {
		point_at(self, self->drag_x + x, self->drag_y + y);
		return;
	}
	/* The network may have lost it meanwhile. GTK can keep it for longer. */
	if (!self->dragged || !gtk_widget_get_parent(self->dragged)) {
		return;
	}
	self->is_moving = self->is_moving
		|| gtk_drag_check_threshold(GTK_WIDGET(self), 0, 0, x, y);
	if (!self->is_moving) {
		return;
	}
	gtk_gesture_set_state(gesture, GTK_EVENT_SEQUENCE_CLAIMED);
	glame_network_node_set_pos(GLAME_NETWORK_NODE(self->dragged),
				   self->drag_x + scroll_x(self) + x,
				   self->drag_y + scroll_y(self) + y);
	gtk_widget_queue_allocate(GTK_WIDGET(self));
}

static void drag_end(GlameNetworkView *self, double x, double y)
{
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
	static const guint connect_keys[] = {
		GDK_KEY_Return, GDK_KEY_KP_Enter, GDK_KEY_space
	};
	static const guint delete_keys[] = {
		GDK_KEY_Delete, GDK_KEY_KP_Delete, GDK_KEY_BackSpace
	};
	guint i;

	object_class->set_property = set_property;
	object_class->get_property = get_property;
	object_class->dispose = glame_network_view_dispose;
	object_class->finalize = glame_network_view_finalize;
	widget_class->size_allocate = size_allocate;
	widget_class->snapshot = draw_view;
	widget_class->set_focus_child = set_focus_child;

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

	gtk_widget_class_install_action(widget_class, "network.connect", NULL,
					connect_focused);
	gtk_widget_class_install_action(widget_class, "network.delete", NULL,
					delete_focused);
	for (i = 0; i < G_N_ELEMENTS(connect_keys); i++) {
		gtk_widget_class_add_binding_action(
			widget_class, connect_keys[i], 0, "network.connect",
			NULL);
	}
	for (i = 0; i < G_N_ELEMENTS(delete_keys); i++) {
		gtk_widget_class_add_binding_action(
			widget_class, delete_keys[i], 0, "network.delete",
			NULL);
	}
	gtk_widget_class_add_binding(widget_class, GDK_KEY_Escape, 0,
				     cancel_pipe, NULL);
}

static void glame_network_view_init(GlameNetworkView *self)
{
	GtkGesture *drag = gtk_gesture_drag_new();

	g_signal_connect_swapped(drag, "drag-begin", G_CALLBACK(drag_begin),
				 self);
	g_signal_connect_swapped(drag, "drag-update", G_CALLBACK(drag_update),
				 self);
	g_signal_connect_swapped(drag, "drag-end", G_CALLBACK(drag_end), self);
	/* Before "drag-end", which then does nothing. */
	g_signal_connect_swapped(drag, "cancel", G_CALLBACK(end_pipe), self);
	gtk_widget_add_controller(GTK_WIDGET(self), GTK_EVENT_CONTROLLER(drag));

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
