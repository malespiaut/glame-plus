/*
 * glame_network_pipe.c - a connection in a GlameNetworkView
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <glib/gi18n.h>
#include "glame_network_node.h"
#include "glame_network_pipe.h"
#include "glconfig.h"

#define LINE_WIDTH 2
#define SELECTED_LINE_WIDTH 4
#define GRAB_DISTANCE 6

/* Keeps the parameters away from the pointer. Without a compositor, even the
 * shadow of the popover, about 20 pixels, takes the pointer from the pipe. */
#define POINTER_SIZE 48

/* How far a curve leaves its ports before it turns. */
#define MIN_BEND 40

struct _GlameNetworkPipe {
	GtkWidget parent_instance;

	filter_pipe_t *pipe;
	filter_port_t *source;	/* that the label names */
	filter_port_t *dest;

	GskPath *path;		/* in the parent, NULL until placed */
	graphene_point_t origin;	/* of the widget in the parent */

	GtkWidget *popover;
	GtkLabel *text;
	GdkRectangle pointer;
	guint timeout;		/* shows the parameters or hides a message */
};

G_DEFINE_FINAL_TYPE(GlameNetworkPipe, glame_network_pipe, GTK_TYPE_WIDGET)


/* The curve.
 */

GskPath *glame_network_pipe_curve(const graphene_point_t *start,
				  const graphene_point_t *end)
{
	GskPathBuilder *builder = gsk_path_builder_new();
	float bend = MAX((end->x - start->x) / 2, MIN_BEND);

	gsk_path_builder_move_to(builder, start->x, start->y);
	gsk_path_builder_cubic_to(builder, start->x + bend, start->y,
				  end->x - bend, end->y, end->x, end->y);

	return gsk_path_builder_free_to_path(builder);
}

void glame_network_pipe_place(GlameNetworkPipe *self,
			      const graphene_point_t *start,
			      const graphene_point_t *end)
{
	GtkWidget *widget = GTK_WIDGET(self);
	GskStroke *stroke = gsk_stroke_new(2 * GRAB_DISTANCE);
	GtkAllocation area;
	graphene_rect_t bounds;

	g_clear_pointer(&self->path, gsk_path_unref);
	self->path = glame_network_pipe_curve(start, end);
	gsk_path_get_stroke_bounds(self->path, stroke, &bounds);
	gsk_stroke_free(stroke);

	graphene_rect_round_extents(&bounds, &bounds);
	self->origin = bounds.origin;
	area = (GtkAllocation){ bounds.origin.x, bounds.origin.y,
				bounds.size.width, bounds.size.height };

	/* GTK wants this before each allocation. */
	gtk_widget_measure(widget, GTK_ORIENTATION_HORIZONTAL, -1,
			   NULL, NULL, NULL, NULL);
	gtk_widget_size_allocate(widget, &area, -1);
	gtk_widget_queue_draw(widget);
}

/* point is in the parent. Returns FALSE if it is not near the curve. */
static gboolean get_distance(GlameNetworkPipe *self,
			     const graphene_point_t *point, float *distance)
{
	GskPathPoint nearest;

	return self->path
		&& gtk_widget_get_child_visible(GTK_WIDGET(self))
		&& gsk_path_get_closest_point(self->path, point,
					      GRAB_DISTANCE, &nearest,
					      distance);
}

static gboolean contains(GtkWidget *widget, double x, double y)
{
	GlameNetworkPipe *self = GLAME_NETWORK_PIPE(widget);
	graphene_point_t point = GRAPHENE_POINT_INIT(x + self->origin.x,
						     y + self->origin.y);
	GtkWidget *other;
	float distance, other_distance;

	if (!get_distance(self, &point, &distance)) {
		return FALSE;
	}
	for (other = gtk_widget_get_first_child(gtk_widget_get_parent(widget));
	     other; other = gtk_widget_get_next_sibling(other)) {
		if (GLAME_IS_NETWORK_PIPE(other)
		    && get_distance(GLAME_NETWORK_PIPE(other), &point,
				    &other_distance)
		    && other_distance < distance) {
			return FALSE;
		}
	}

	return TRUE;
}

static void draw_curve(GtkWidget *widget, GtkSnapshot *snapshot)
{
	GlameNetworkPipe *self = GLAME_NETWORK_PIPE(widget);
	GskStroke *stroke;
	GdkRGBA color;

	if (!self->path) {
		return;
	}
	stroke = gsk_stroke_new(gtk_widget_get_state_flags(widget)
				& GTK_STATE_FLAG_FOCUSED
				? SELECTED_LINE_WIDTH : LINE_WIDTH);
	gtk_widget_get_color(widget, &color);
	gtk_snapshot_translate(snapshot,
			       &GRAPHENE_POINT_INIT(-self->origin.x,
						    -self->origin.y));
	gtk_snapshot_append_stroke(snapshot, self->path, stroke, &color);
	gsk_stroke_free(stroke);
}

static void size_allocate(GtkWidget *widget, int width, int height,
			  int baseline)
{
	gtk_popover_present(
		GTK_POPOVER(GLAME_NETWORK_PIPE(widget)->popover));
}


/* The parameters, while the pointer rests on the pipe.
 */

static void append_rate(GString *text, int rate)
{
	g_string_append_c(text, '\n');
	g_string_append_printf(text, _("Samplerate: %d"), rate);
}

/* From -pi/2, left, to pi/2, right. */
static void append_position(GString *text, float position)
{
	g_string_append_c(text, '\n');
	g_string_append_printf(text, _("Position: %.2f"), position);
}

static void append_format(GString *text, filter_pipe_t *pipe)
{
	switch (filterpipe_type(pipe)) {
	case FILTER_PIPETYPE_SAMPLE:
		append_rate(text, filterpipe_sample_rate(pipe));
		append_position(text, filterpipe_sample_hangle(pipe));
		break;
	case FILTER_PIPETYPE_FFT:
		append_rate(text, filterpipe_fft_rate(pipe));
		append_position(text, filterpipe_fft_hangle(pipe));
		g_string_append_c(text, '\n');
		g_string_append_printf(text, _("FFT blocksize: %i"),
				       filterpipe_fft_bsize(pipe));
		g_string_append_c(text, '\n');
		g_string_append_printf(text, _("FFT oversampling: %i"),
				       filterpipe_fft_osamp(pipe));
		break;
	case FILTER_PIPETYPE_SSP:
		append_rate(text, filterpipe_ssp_rate(pipe));
		g_string_append_c(text, '\n');
		g_string_append_printf(text, _("SSP blocksize: %i"),
				       filterpipe_ssp_bsize(pipe));
		break;
	}
}

static void append_params(GString *text, const char *title,
			  filter_paramdb_t *params)
{
	filter_param_t *param;

	if (filterparamdb_nrparams(params) == 0) {
		return;
	}
	g_string_append_c(text, '\n');
	g_string_append(text, title);
	filterparamdb_foreach_param(params, param) {
		glame_network_append_value(text, param);
	}
}

/* Returns the names of both ends. */
static char *get_name(GlameNetworkPipe *self)
{
	GString *source = g_string_new(NULL);
	GString *dest = g_string_new(NULL);
	char *name;

	glame_network_append_text(source,
				  filter_name(filterport_filter(self->source)));
	g_string_append_c(source, ' ');
	glame_network_append_text(source, filterport_label(self->source));
	glame_network_append_text(dest,
				  filter_name(filterport_filter(self->dest)));
	g_string_append_c(dest, ' ');
	glame_network_append_text(dest, filterport_label(self->dest));
	name = g_strdup_printf(_("Pipe from %s to %s"), source->str,
			       dest->str);
	g_string_free(source, TRUE);
	g_string_free(dest, TRUE);

	return name;
}

static void show_text(GlameNetworkPipe *self, const char *text,
		      const GdkRectangle *place)
{
	gtk_label_set_text(self->text, text);
	gtk_popover_set_pointing_to(GTK_POPOVER(self->popover), place);
	gtk_popover_popup(GTK_POPOVER(self->popover));
}

static gboolean hide_text(gpointer data)
{
	GlameNetworkPipe *self = data;

	self->timeout = 0;
	gtk_popover_popdown(GTK_POPOVER(self->popover));

	return G_SOURCE_REMOVE;
}

void glame_network_pipe_show_text(GlameNetworkPipe *self, const char *text)
{
	GtkWidget *widget = GTK_WIDGET(self);
	/* The curve goes through the center. */
	GdkRectangle center = { gtk_widget_get_width(widget) / 2,
				gtk_widget_get_height(widget) / 2, 1, 1 };

	g_clear_handle_id(&self->timeout, g_source_remove);
	show_text(self, text, &center);
	self->timeout = g_timeout_add_seconds(GLAME_NETWORK_MESSAGE_SECONDS,
					      hide_text, self);
}

static gboolean show_params(gpointer data)
{
	GlameNetworkPipe *self = data;
	char *name = get_name(self);
	GString *text = g_string_new(name);

	append_format(text, self->pipe);
	append_params(text, _("Source params:"),
		      filterpipe_sourceparamdb(self->pipe));
	append_params(text, _("Dest params:"),
		      filterpipe_destparamdb(self->pipe));

	self->timeout = 0;
	show_text(self, text->str, &self->pointer);
	g_string_free(text, TRUE);
	g_free(name);

	return G_SOURCE_REMOVE;
}

static void popdown(GlameNetworkPipe *self)
{
	g_clear_handle_id(&self->timeout, g_source_remove);
	gtk_popover_popdown(GTK_POPOVER(self->popover));
}

static void pointer_motion(GlameNetworkPipe *self, double x, double y)
{
	self->pointer.x = x - POINTER_SIZE / 2;
	self->pointer.y = y - POINTER_SIZE / 2;
}

static void pointer_enter(GlameNetworkPipe *self, double x, double y)
{
	long delay = glame_config_get_long_with_default(
		"edit_filter/popupTimeout", 200);

	popdown(self);
	pointer_motion(self, x, y);
	self->timeout = g_timeout_add(MAX(delay, 0), show_params, self);
}


/* Life cycle.
 */

filter_pipe_t *glame_network_pipe_get_pipe(GlameNetworkPipe *self)
{
	return self->pipe;
}

void glame_network_pipe_sync(GlameNetworkPipe *self)
{
	char *name;

	/* If they are the same, one may be half deleted, without a label. */
	if (self->source == filterpipe_connection_source(self->pipe)
	    && self->dest == filterpipe_connection_dest(self->pipe)) {
		return;
	}
	self->source = filterpipe_connection_source(self->pipe);
	self->dest = filterpipe_connection_dest(self->pipe);

	name = get_name(self);
	gtk_accessible_update_property(GTK_ACCESSIBLE(self),
				       GTK_ACCESSIBLE_PROPERTY_LABEL, name,
				       -1);
	g_free(name);
}

static void glame_network_pipe_unmap(GtkWidget *widget)
{
	popdown(GLAME_NETWORK_PIPE(widget));

	GTK_WIDGET_CLASS(glame_network_pipe_parent_class)->unmap(widget);
}

static void glame_network_pipe_dispose(GObject *object)
{
	GlameNetworkPipe *self = GLAME_NETWORK_PIPE(object);

	g_clear_handle_id(&self->timeout, g_source_remove);
	g_clear_pointer(&self->popover, gtk_widget_unparent);
	g_clear_pointer(&self->path, gsk_path_unref);

	G_OBJECT_CLASS(glame_network_pipe_parent_class)->dispose(object);
}

static void glame_network_pipe_class_init(GlameNetworkPipeClass *class)
{
	GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(class);

	G_OBJECT_CLASS(class)->dispose = glame_network_pipe_dispose;
	widget_class->contains = contains;
	widget_class->snapshot = draw_curve;
	widget_class->size_allocate = size_allocate;
	widget_class->unmap = glame_network_pipe_unmap;

	gtk_widget_class_set_css_name(widget_class, "networkpipe");
	gtk_widget_class_set_accessible_role(widget_class,
					     GTK_ACCESSIBLE_ROLE_IMG);
}

static void glame_network_pipe_init(GlameNetworkPipe *self)
{
	GtkEventController *motion = gtk_event_controller_motion_new();

	g_signal_connect_swapped(motion, "enter", G_CALLBACK(pointer_enter),
				 self);
	g_signal_connect_swapped(motion, "motion", G_CALLBACK(pointer_motion),
				 self);
	g_signal_connect_swapped(motion, "leave", G_CALLBACK(popdown), self);
	gtk_widget_add_controller(GTK_WIDGET(self), motion);
	gtk_widget_set_focusable(GTK_WIDGET(self), TRUE);

	self->pointer.width = self->pointer.height = POINTER_SIZE;
	self->text = GTK_LABEL(gtk_label_new(NULL));
	self->popover = gtk_popover_new();
	gtk_popover_set_autohide(GTK_POPOVER(self->popover), FALSE);
	gtk_popover_set_child(GTK_POPOVER(self->popover),
			      GTK_WIDGET(self->text));
	gtk_widget_set_can_focus(self->popover, FALSE);
	gtk_widget_set_can_target(self->popover, FALSE);
	gtk_widget_set_parent(self->popover, GTK_WIDGET(self));
}

GtkWidget *glame_network_pipe_new(filter_pipe_t *pipe)
{
	GlameNetworkPipe *self = g_object_new(GLAME_TYPE_NETWORK_PIPE, NULL);

	self->pipe = pipe;
	glame_network_pipe_sync(self);

	return GTK_WIDGET(self);
}
