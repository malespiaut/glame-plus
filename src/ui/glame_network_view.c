/*
 * glame_network_view.c - a canvas with the nodes of a filter network
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "glame_forward.h"
#include "glame_network_node.h"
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
	/* From the scroll position to the node, when the drag began. */
	double drag_x, drag_y;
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


/* The nodes of the network.
 */

static GtkWidget *find_node(GlameNetworkView *self, filter_t *filter)
{
	GtkWidget *node = gtk_widget_get_first_child(GTK_WIDGET(self));

	while (node && glame_network_node_get_filter(GLAME_NETWORK_NODE(node))
	       != filter) {
		node = gtk_widget_get_next_sibling(node);
	}

	return node;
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
	GtkWidget *node = gtk_widget_get_first_child(GTK_WIDGET(self));

	while (node) {
		GtkWidget *next = gtk_widget_get_next_sibling(node);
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
		gtk_widget_insert_before(node, GTK_WIDGET(self), above);
		above = node;
	}
}

static void forget_network(GlameNetworkView *self)
{
	g_clear_pointer(&self->forward, glame_forward_free);
	self->net = NULL;
	remove_nodes(self);
}

static void network_signal(glsig_handler_t *handler, long sig, va_list va)
{
	GlameNetworkView *self = glsig_handler_private(handler);

	if (sig == GLSIG_FILTER_DELETED) {
		forget_network(self);
		return;
	}
	sync_nodes(self);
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
	GtkWidget *node = gtk_widget_get_first_child(GTK_WIDGET(self));
	graphene_rect_t bounds, area;

	if (!node) {
		return *graphene_rect_zero();
	}
	bounds = get_node_area(node);
	while ((node = gtk_widget_get_next_sibling(node))) {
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

	for (node = gtk_widget_get_first_child(widget); node;
	     node = gtk_widget_get_next_sibling(node)) {
		graphene_rect_t area = get_node_area(node);
		GtkAllocation allocation = {
			area.origin.x - scroll_x(self),
			area.origin.y - scroll_y(self),
			area.size.width, area.size.height };

		gtk_widget_size_allocate(node, &allocation, -1);
	}
}

/* Scrolls to the node that gets the focus. */
static void set_focus_child(GtkWidget *widget, GtkWidget *child)
{
	GlameNetworkView *self = GLAME_NETWORK_VIEW(widget);
	graphene_rect_t area;

	GTK_WIDGET_CLASS(glame_network_view_parent_class)
		->set_focus_child(widget, child);

	if (!child || !self->is_placed) {
		return;
	}
	area = get_node_area(child);
	gtk_adjustment_clamp_page(
		self->adjustments[GTK_ORIENTATION_HORIZONTAL],
		area.origin.x, area.origin.x + area.size.width);
	gtk_adjustment_clamp_page(
		self->adjustments[GTK_ORIENTATION_VERTICAL],
		area.origin.y, area.origin.y + area.size.height);
}


/* Dragging nodes. The gesture belongs to the view, because the coordinates
 * inside of a node move along with it.
 */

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
	if (!node || glame_network_node_is_port(picked)) {
		g_clear_weak_pointer(&self->dragged);
		gtk_gesture_set_state(gesture, GTK_EVENT_SEQUENCE_DENIED);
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

	object_class->set_property = set_property;
	object_class->get_property = get_property;
	object_class->dispose = glame_network_view_dispose;
	object_class->finalize = glame_network_view_finalize;
	widget_class->size_allocate = size_allocate;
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
}

static void glame_network_view_init(GlameNetworkView *self)
{
	GtkGesture *drag = gtk_gesture_drag_new();

	g_signal_connect_swapped(drag, "drag-begin", G_CALLBACK(drag_begin),
				 self);
	g_signal_connect_swapped(drag, "drag-update", G_CALLBACK(drag_update),
				 self);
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
	sync_nodes(self);

	return GTK_WIDGET(self);
}
