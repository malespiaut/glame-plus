/*
 * glame_knob.c - a dial for a number
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <math.h>
#include "glame_knob.h"

#define DIAL_SIZE 40
#define TEXT_GAP 6		/* between the two limits */
#define DRAG_LENGTH 150.0	/* pixels from one limit to the other */
#define SWEEP 270.0		/* degrees */

typedef enum {
	TEXT_VALUE,
	TEXT_LOWER,
	TEXT_UPPER,
	N_TEXTS
} text_t;

typedef enum {
	MOVE_STEP_UP,
	MOVE_STEP_DOWN,
	MOVE_PAGE_UP,
	MOVE_PAGE_DOWN,
	MOVE_LOWER,
	MOVE_UPPER
} move_t;

struct _GlameKnob {
	GtkWidget parent_instance;

	GtkAdjustment *adjustment;
	glame_knob_format_t *format;
	gpointer data;
	PangoLayout *texts[N_TEXTS];
	double drag_start;	/* the value when the drag began */
};

static void range_init(GtkAccessibleRangeInterface *interface);

/* Without the interface, a screen reader gets no value. */
G_DEFINE_FINAL_TYPE_WITH_CODE(GlameKnob, glame_knob, GTK_TYPE_WIDGET,
			      G_IMPLEMENT_INTERFACE(GTK_TYPE_ACCESSIBLE_RANGE,
						    range_init))


/* The texts. The format may run Scheme, so do not call it while drawing.
 */

static void set_text(GlameKnob *self, text_t text, double value)
{
	char *string = self->format(value, self->data);

	pango_layout_set_text(self->texts[text], string, -1);
	g_free(string);
}

static void value_changed(GlameKnob *self)
{
	GtkAccessible *accessible = GTK_ACCESSIBLE(self);
	double value = gtk_adjustment_get_value(self->adjustment);

	set_text(self, TEXT_VALUE, value);
	gtk_accessible_update_property(accessible,
		GTK_ACCESSIBLE_PROPERTY_VALUE_NOW, value,
		GTK_ACCESSIBLE_PROPERTY_VALUE_TEXT,
		pango_layout_get_text(self->texts[TEXT_VALUE]), -1);
	gtk_widget_queue_resize(GTK_WIDGET(self));
}

static void limits_changed(GlameKnob *self)
{
	double lower = gtk_adjustment_get_lower(self->adjustment);
	double upper = gtk_adjustment_get_upper(self->adjustment);

	set_text(self, TEXT_LOWER, lower);
	set_text(self, TEXT_UPPER, upper);
	gtk_accessible_update_property(GTK_ACCESSIBLE(self),
		GTK_ACCESSIBLE_PROPERTY_VALUE_MIN, lower,
		GTK_ACCESSIBLE_PROPERTY_VALUE_MAX, upper, -1);
	gtk_widget_queue_resize(GTK_WIDGET(self));
}


/* Drawing.
 */

static void glame_knob_measure(GtkWidget *widget, GtkOrientation orientation,
			       int for_size, int *minimum, int *natural,
			       int *minimum_baseline, int *natural_baseline)
{
	GlameKnob *self = GLAME_KNOB(widget);
	int width[N_TEXTS], height[N_TEXTS];
	int i;

	for (i = 0; i < N_TEXTS; i++) {
		pango_layout_get_pixel_size(self->texts[i],
					    &width[i], &height[i]);
	}
	if (orientation == GTK_ORIENTATION_HORIZONTAL) {
		*minimum = width[TEXT_LOWER] + TEXT_GAP + width[TEXT_UPPER];
		*minimum = MAX(*minimum, width[TEXT_VALUE]);
		*minimum = MAX(*minimum, DIAL_SIZE);
	} else {
		*minimum = height[TEXT_VALUE] + DIAL_SIZE + height[TEXT_LOWER];
	}
	*natural = *minimum;
}

/* Returns where the direction for a part of the sweep meets a circle. */
static graphene_point_t dial_point(graphene_point_t center, double radius,
				   double fraction)
{
	double angle = (fraction * SWEEP - SWEEP / 2) * G_PI / 180;

	return GRAPHENE_POINT_INIT(center.x + radius * sin(angle),
				   center.y - radius * cos(angle));
}

/* Draws the arc from the lower limit to a part of the sweep. */
static void draw_arc(GtkSnapshot *snapshot, graphene_point_t center,
		     double radius, double fraction, const GdkRGBA *color)
{
	graphene_point_t start = dial_point(center, radius, 0.0);
	graphene_point_t end = dial_point(center, radius, fraction);
	GskPathBuilder *builder = gsk_path_builder_new();
	GskStroke *stroke = gsk_stroke_new(4);
	GskPath *path;

	gsk_path_builder_move_to(builder, start.x, start.y);
	gsk_path_builder_svg_arc_to(builder, radius, radius, 0,
				    fraction * SWEEP > 180, TRUE,
				    end.x, end.y);
	path = gsk_path_builder_free_to_path(builder);
	gtk_snapshot_append_stroke(snapshot, path, stroke, color);
	gsk_path_unref(path);
	gsk_stroke_free(stroke);
}

static void draw_pointer(GtkSnapshot *snapshot, graphene_point_t center,
			 double radius, double fraction, const GdkRGBA *color)
{
	graphene_point_t start = dial_point(center, radius * 0.3, fraction);
	graphene_point_t end = dial_point(center, radius * 0.8, fraction);
	GskPathBuilder *builder = gsk_path_builder_new();
	GskStroke *stroke = gsk_stroke_new(3);
	GskPath *path;

	gsk_path_builder_move_to(builder, start.x, start.y);
	gsk_path_builder_line_to(builder, end.x, end.y);
	path = gsk_path_builder_free_to_path(builder);
	gtk_snapshot_append_stroke(snapshot, path, stroke, color);
	gsk_path_unref(path);
	gsk_stroke_free(stroke);
}

static void draw_text(GlameKnob *self, GtkSnapshot *snapshot, text_t text,
		      double x, double y, const GdkRGBA *color)
{
	gtk_snapshot_save(snapshot);
	gtk_snapshot_translate(snapshot, &GRAPHENE_POINT_INIT(x, y));
	gtk_snapshot_append_layout(snapshot, self->texts[text], color);
	gtk_snapshot_restore(snapshot);
}

static void glame_knob_snapshot(GtkWidget *widget, GtkSnapshot *snapshot)
{
	GlameKnob *self = GLAME_KNOB(widget);
	double lower = gtk_adjustment_get_lower(self->adjustment);
	double range = gtk_adjustment_get_upper(self->adjustment) - lower;
	double fraction = 0.0;
	int width = gtk_widget_get_width(widget);
	int text_width, text_height;
	graphene_point_t center;
	GdkRGBA color, track;

	if (range > 0.0) {
		fraction = (gtk_adjustment_get_value(self->adjustment) - lower)
			/ range;
	}
	gtk_widget_get_color(widget, &color);
	track = color;
	track.alpha *= 0.25;

	pango_layout_get_pixel_size(self->texts[TEXT_VALUE],
				    &text_width, &text_height);
	center = GRAPHENE_POINT_INIT(width / 2.0,
				     text_height + DIAL_SIZE / 2.0);
	draw_text(self, snapshot, TEXT_VALUE, (width - text_width) / 2.0, 0,
		  &color);
	draw_arc(snapshot, center, DIAL_SIZE / 2.0 - 4, 1.0, &track);
	draw_arc(snapshot, center, DIAL_SIZE / 2.0 - 4, fraction, &color);
	draw_pointer(snapshot, center, DIAL_SIZE / 2.0 - 4, fraction, &color);

	pango_layout_get_pixel_size(self->texts[TEXT_UPPER],
				    &text_width, NULL);
	draw_text(self, snapshot, TEXT_LOWER, 0, text_height + DIAL_SIZE,
		  &color);
	draw_text(self, snapshot, TEXT_UPPER, width - text_width,
		  text_height + DIAL_SIZE, &color);
}

/* The style can change the font. */
static void glame_knob_css_changed(GtkWidget *widget, GtkCssStyleChange *change)
{
	GlameKnob *self = GLAME_KNOB(widget);
	int i;

	GTK_WIDGET_CLASS(glame_knob_parent_class)->css_changed(widget, change);
	for (i = 0; i < N_TEXTS; i++) {
		pango_layout_context_changed(self->texts[i]);
	}
}


/* Mouse and keyboard.
 */

static void drag_begin(GlameKnob *self, double x, double y,
		       GtkGesture *gesture)
{
	/* The window or list around the knob must not take the drag. */
	gtk_gesture_set_state(gesture, GTK_EVENT_SEQUENCE_CLAIMED);
	gtk_widget_grab_focus(GTK_WIDGET(self));
	self->drag_start = gtk_adjustment_get_value(self->adjustment);
}

static void drag_update(GlameKnob *self, double x, double y)
{
	double range = gtk_adjustment_get_upper(self->adjustment)
		- gtk_adjustment_get_lower(self->adjustment);

	gtk_adjustment_set_value(self->adjustment,
				 self->drag_start - y / DRAG_LENGTH * range);
}

static gboolean move_knob(GtkWidget *widget, GVariant *args, gpointer data)
{
	GtkAdjustment *adjustment = GLAME_KNOB(widget)->adjustment;
	double value = gtk_adjustment_get_value(adjustment);
	double step = gtk_adjustment_get_step_increment(adjustment);
	double page = gtk_adjustment_get_page_increment(adjustment);

	switch ((move_t)g_variant_get_int32(args)) {
	case MOVE_STEP_UP:
		value += step;
		break;
	case MOVE_STEP_DOWN:
		value -= step;
		break;
	case MOVE_PAGE_UP:
		value += page;
		break;
	case MOVE_PAGE_DOWN:
		value -= page;
		break;
	case MOVE_LOWER:
		value = gtk_adjustment_get_lower(adjustment);
		break;
	case MOVE_UPPER:
		value = gtk_adjustment_get_upper(adjustment);
		break;
	}
	gtk_adjustment_set_value(adjustment, value);

	return GDK_EVENT_STOP;
}

/* A screen reader can also set the value. */
static gboolean set_current_value(GtkAccessibleRange *range, double value)
{
	gtk_adjustment_set_value(GLAME_KNOB(range)->adjustment, value);

	return TRUE;
}

static void range_init(GtkAccessibleRangeInterface *interface)
{
	interface->set_current_value = set_current_value;
}


static void glame_knob_dispose(GObject *object)
{
	GlameKnob *self = GLAME_KNOB(object);

	g_clear_object(&self->adjustment);

	G_OBJECT_CLASS(glame_knob_parent_class)->dispose(object);
}

static void glame_knob_finalize(GObject *object)
{
	GlameKnob *self = GLAME_KNOB(object);
	int i;

	for (i = 0; i < N_TEXTS; i++) {
		g_object_unref(self->texts[i]);
	}

	G_OBJECT_CLASS(glame_knob_parent_class)->finalize(object);
}

static void glame_knob_class_init(GlameKnobClass *class)
{
	static const struct {
		guint key;
		guint keypad;
		move_t move;
	} keys[] = {
		{ GDK_KEY_Up, GDK_KEY_KP_Up, MOVE_STEP_UP },
		{ GDK_KEY_Right, GDK_KEY_KP_Right, MOVE_STEP_UP },
		{ GDK_KEY_Down, GDK_KEY_KP_Down, MOVE_STEP_DOWN },
		{ GDK_KEY_Left, GDK_KEY_KP_Left, MOVE_STEP_DOWN },
		{ GDK_KEY_Page_Up, GDK_KEY_KP_Page_Up, MOVE_PAGE_UP },
		{ GDK_KEY_Page_Down, GDK_KEY_KP_Page_Down, MOVE_PAGE_DOWN },
		{ GDK_KEY_Home, GDK_KEY_KP_Home, MOVE_LOWER },
		{ GDK_KEY_End, GDK_KEY_KP_End, MOVE_UPPER },
	};
	GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(class);
	guint i;

	G_OBJECT_CLASS(class)->dispose = glame_knob_dispose;
	G_OBJECT_CLASS(class)->finalize = glame_knob_finalize;
	widget_class->measure = glame_knob_measure;
	widget_class->snapshot = glame_knob_snapshot;
	widget_class->css_changed = glame_knob_css_changed;

	gtk_widget_class_set_css_name(widget_class, "knob");
	gtk_widget_class_set_accessible_role(widget_class,
					     GTK_ACCESSIBLE_ROLE_SLIDER);
	for (i = 0; i < G_N_ELEMENTS(keys); i++) {
		gtk_widget_class_add_binding(widget_class, keys[i].key, 0,
					     move_knob, "i", keys[i].move);
		gtk_widget_class_add_binding(widget_class, keys[i].keypad, 0,
					     move_knob, "i", keys[i].move);
	}
}

static void glame_knob_init(GlameKnob *self)
{
	GtkGesture *drag = gtk_gesture_drag_new();
	int i;

	for (i = 0; i < N_TEXTS; i++) {
		self->texts[i] = gtk_widget_create_pango_layout(
			GTK_WIDGET(self), NULL);
	}
	gtk_widget_set_focusable(GTK_WIDGET(self), TRUE);
	gtk_widget_add_css_class(GTK_WIDGET(self), "caption");
	gtk_widget_add_css_class(GTK_WIDGET(self), "numeric");

	g_signal_connect_swapped(drag, "drag-begin", G_CALLBACK(drag_begin),
				 self);
	g_signal_connect_swapped(drag, "drag-update", G_CALLBACK(drag_update),
				 self);
	gtk_widget_add_controller(GTK_WIDGET(self), GTK_EVENT_CONTROLLER(drag));
}

GtkWidget *glame_knob_new(GtkAdjustment *adjustment,
			  glame_knob_format_t *format, gpointer data)
{
	GlameKnob *self = g_object_new(GLAME_TYPE_KNOB, NULL);

	self->adjustment = g_object_ref_sink(adjustment);
	self->format = format;
	self->data = data;
	g_signal_connect_object(adjustment, "value-changed",
				G_CALLBACK(value_changed), self,
				G_CONNECT_SWAPPED);
	g_signal_connect_object(adjustment, "changed",
				G_CALLBACK(limits_changed), self,
				G_CONNECT_SWAPPED);
	limits_changed(self);
	value_changed(self);

	return GTK_WIDGET(self);
}
