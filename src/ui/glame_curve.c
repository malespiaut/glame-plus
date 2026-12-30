/*
 * glame_curve.c - an editor for one period of a wave
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <math.h>
#include <glib/gi18n.h>
#include "glame_curve.h"

/* points_match() must notice NaN at any optimization level. */
#if __FINITE_MATH_ONLY__
#error "Compile this file with -fno-finite-math-only"
#endif

#define N_SAMPLES 1000		/* in a curve drawn by the user */
#define TOLERANCE 0.01		/* for samples of the same curve */
#define SIZE 200
#define MARGIN 8		/* shows the points at the limits completely */
#define POINT_RADIUS 4
#define GRAB_RADIUS 12
#define REMOVE_DISTANCE 20	/* out of the widget */
#define MIN_GAP 0.001f		/* between two points */
#define STEP_X 0.01f
#define STEP_Y 0.02f

typedef enum {
	EDIT_LEFT,
	EDIT_RIGHT,
	EDIT_UP,
	EDIT_DOWN,
	EDIT_PREVIOUS,
	EDIT_NEXT,
	EDIT_INSERT,
	EDIT_DELETE
} edit_t;

struct _GlameCurve {
	GtkWidget parent_instance;

	GArray *samples;	/* float */
	GArray *points;		/* graphene_point_t, in rising order of x */
	guint selected;		/* valid if there are points */

	gboolean dragging;
	gboolean edited;	/* since the drag began */
	gboolean outside;	/* where the point will be removed */
	graphene_point_t drag_start;	/* in pixels */
};

enum {
	CHANGED,
	N_SIGNALS
};
static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE(GlameCurve, glame_curve, GTK_TYPE_WIDGET)

static graphene_point_t *get_point(GlameCurve *self, guint i)
{
	return &g_array_index(self->points, graphene_point_t, i);
}


/* The natural cubic spline through the points.
 */

/* Sets the second derivative at each point. */
static void solve_spline(const graphene_point_t *points, int n, double *second)
{
	double *factors = g_new0(double, n);
	double ratio, pivot, slopes;
	int i;

	second[0] = second[n - 1] = 0.0;
	for (i = 1; i < n - 1; i++) {
		double before = points[i].x - points[i - 1].x;
		double after = points[i + 1].x - points[i].x;

		ratio = before / (before + after);
		pivot = ratio * second[i - 1] + 2.0;
		slopes = (points[i + 1].y - points[i].y) / after
			- (points[i].y - points[i - 1].y) / before;
		second[i] = (ratio - 1.0) / pivot;
		factors[i] = (6.0 * slopes / (before + after)
			      - ratio * factors[i - 1]) / pivot;
	}
	for (i = n - 2; i > 0; i--) {
		second[i] = second[i] * second[i + 1] + factors[i];
	}
	g_free(factors);
}

static double eval_segment(const graphene_point_t *points,
			   const double *second, double x)
{
	double width = points[1].x - points[0].x;
	double a = (points[1].x - x) / width;
	double b = (x - points[0].x) / width;

	return a * points[0].y + b * points[1].y
		+ ((a * a * a - a) * second[0] + (b * b * b - b) * second[1])
		* width * width / 6.0;
}

/* Fills samples from at least one point. Outside of the points, the first and
 * the last segment go on. */
static void eval_points(const graphene_point_t *points, guint n_points,
			float *samples, guint n_samples)
{
	double *second = g_new(double, n_points);
	guint i, segment = 0;

	solve_spline(points, n_points, second);
	for (i = 0; i < n_samples; i++) {
		double x = i / MAX(n_samples - 1.0, 1.0);
		double y = points[0].y;

		while (segment + 2 < n_points && x > points[segment + 1].x) {
			segment++;
		}
		if (n_points > 1) {
			y = eval_segment(&points[segment], &second[segment], x);
		}
		samples[i] = CLAMP(y, -1.0, 1.0);
	}
	g_free(second);
}

static gboolean points_match(const float *samples, guint n_samples,
			     const graphene_point_t *points, guint n_points)
{
	gboolean match = TRUE;
	float *expected;
	guint i;

	if (n_points == 0 || n_samples == 0) {
		return FALSE;
	}
	/* All others are between these. False for NaN too. */
	if (!(points[0].x >= 0.0f && points[n_points - 1].x <= 1.0f)) {
		return FALSE;
	}
	for (i = 1; i < n_points; i++) {
		if (!(points[i].x > points[i - 1].x)) {
			return FALSE;
		}
	}
	expected = g_new(float, n_samples);
	eval_points(points, n_points, expected, n_samples);
	for (i = 0; i < n_samples && match; i++) {
		match = fabsf(samples[i] - expected[i]) < TOLERANCE;
	}
	g_free(expected);

	return match;
}


/* Shows the points, and tells screen readers about the selected one. */
static void points_changed(GlameCurve *self)
{
	const graphene_point_t *point;
	char *text;

	gtk_widget_queue_draw(GTK_WIDGET(self));
	if (self->points->len == 0) {
		/* As in GTK, the tooltip is the description. */
		text = g_strdup(gtk_widget_get_tooltip_text(GTK_WIDGET(self)));
	} else {
		point = get_point(self, self->selected);
		text = g_strdup_printf(_("Point %u of %u: position %.0f %%, "
					 "value %.2f"), self->selected + 1,
				       self->points->len, point->x * 100,
				       point->y);
	}
	gtk_accessible_update_property(GTK_ACCESSIBLE(self),
		GTK_ACCESSIBLE_PROPERTY_DESCRIPTION, text, -1);
	g_free(text);
}


/* Editing.
 */

static void update_samples(GlameCurve *self)
{
	g_array_set_size(self->samples, N_SAMPLES);
	eval_points(get_point(self, 0), self->points->len,
		    (float *)self->samples->data, N_SAMPLES);
	points_changed(self);
}

/* A point stays between its neighbours. */
static void move_point(GlameCurve *self, float x, float y)
{
	graphene_point_t *point = get_point(self, self->selected);
	float lower = 0.0f, upper = 1.0f;

	if (self->selected > 0) {
		lower = point[-1].x + MIN_GAP;
	}
	if (self->selected + 1 < self->points->len) {
		upper = point[1].x - MIN_GAP;
	}
	/* Points from a network can be too near to each other to move. */
	if (lower <= upper) {
		point->x = CLAMP(x, lower, upper);
	}
	point->y = CLAMP(y, -1.0f, 1.0f);
	update_samples(self);
}

/* Adds a point and selects it. Returns FALSE if there is no space. */
static gboolean insert_point(GlameCurve *self, float x, float y)
{
	graphene_point_t point = GRAPHENE_POINT_INIT(CLAMP(x, 0.0f, 1.0f),
						     CLAMP(y, -1.0f, 1.0f));
	guint i = 0;

	while (i < self->points->len && get_point(self, i)->x < point.x) {
		i++;
	}
	if ((i > 0 && point.x - get_point(self, i - 1)->x < MIN_GAP)
	    || (i < self->points->len
		&& get_point(self, i)->x - point.x < MIN_GAP)) {
		return FALSE;
	}
	g_array_insert_val(self->points, i, point);
	self->selected = i;
	update_samples(self);

	return TRUE;
}

/* The last point stays, because there is no curve without points. */
static gboolean remove_point(GlameCurve *self)
{
	if (self->points->len < 2) {
		return FALSE;
	}
	g_array_remove_index(self->points, self->selected);
	self->selected = MIN(self->selected, self->points->len - 1);
	update_samples(self);

	return TRUE;
}

/* Adds a point on the line, in the middle between the selected point and the
 * next one, or the limit after the last one. */
static gboolean insert_after(GlameCurve *self)
{
	float x = 0.0f, next = 1.0f, y;

	if (self->points->len == 0) {
		return insert_point(self, 0.0f, 0.0f);
	}
	x = get_point(self, self->selected)->x;
	if (self->selected + 1 < self->points->len) {
		next = get_point(self, self->selected + 1)->x;
	} else if (x > 1.0f - 2 * MIN_GAP) {
		/* No space after the last point, so take that before it. */
		next = self->selected > 0
			? get_point(self, self->selected - 1)->x : 0.0f;
	}
	x = (x + next) / 2;
	y = g_array_index(self->samples, float,
			  (guint)(x * (self->samples->len - 1)));

	return insert_point(self, x, y);
}

static gboolean select_point(GlameCurve *self, guint i)
{
	if (i < self->points->len) {
		self->selected = i;
		points_changed(self);
	}

	return FALSE;
}

/* Returns TRUE if the curve has changed. */
static gboolean apply_edit(GlameCurve *self, edit_t edit)
{
	graphene_point_t old, *point;

	if (edit == EDIT_INSERT) {
		return insert_after(self);
	}
	if (self->points->len == 0) {
		return FALSE;
	}

	point = get_point(self, self->selected);
	old = *point;
	switch (edit) {
	case EDIT_LEFT:
		move_point(self, old.x - STEP_X, old.y);
		break;
	case EDIT_RIGHT:
		move_point(self, old.x + STEP_X, old.y);
		break;
	case EDIT_UP:
		move_point(self, old.x, old.y + STEP_Y);
		break;
	case EDIT_DOWN:
		move_point(self, old.x, old.y - STEP_Y);
		break;
	case EDIT_PREVIOUS:
		/* Wraps to a number that is not valid. */
		return select_point(self, self->selected - 1);
	case EDIT_NEXT:
		return select_point(self, self->selected + 1);
	case EDIT_DELETE:
		return remove_point(self);
	case EDIT_INSERT:
		break;
	}

	return !graphene_point_equal(&old, point);
}

static gboolean edit_curve(GtkWidget *widget, GVariant *args, gpointer data)
{
	GlameCurve *self = GLAME_CURVE(widget);

	if (!self->dragging && apply_edit(self, g_variant_get_int32(args))) {
		g_signal_emit(self, signals[CHANGED], 0);
	}

	return GDK_EVENT_STOP;
}


/* The mouse.
 */

static graphene_point_t to_pixels(GlameCurve *self, float x, float y)
{
	int width = gtk_widget_get_width(GTK_WIDGET(self)) - 2 * MARGIN;
	int height = gtk_widget_get_height(GTK_WIDGET(self)) - 2 * MARGIN;

	return GRAPHENE_POINT_INIT(MARGIN + x * width,
				   MARGIN + (1.0f - y) / 2 * height);
}

static graphene_point_t from_pixels(GlameCurve *self, float x, float y)
{
	int width = gtk_widget_get_width(GTK_WIDGET(self)) - 2 * MARGIN;
	int height = gtk_widget_get_height(GTK_WIDGET(self)) - 2 * MARGIN;

	return GRAPHENE_POINT_INIT((x - MARGIN) / MAX(width, 1),
				   1.0f - (y - MARGIN) / MAX(height, 1) * 2);
}

/* Selects the point near the mouse. */
static gboolean grab_point(GlameCurve *self, const graphene_point_t *mouse)
{
	float nearest = GRAB_RADIUS;
	gboolean found = FALSE;
	guint i;

	for (i = 0; i < self->points->len; i++) {
		graphene_point_t *point = get_point(self, i);
		graphene_point_t pixels = to_pixels(self, point->x, point->y);
		float distance = graphene_point_distance(&pixels, mouse,
							 NULL, NULL);

		if (distance <= nearest) {
			nearest = distance;
			self->selected = i;
			found = TRUE;
		}
	}
	points_changed(self);

	return found;
}

static void drag_begin(GlameCurve *self, double x, double y,
		       GtkGesture *gesture)
{
	graphene_point_t mouse = GRAPHENE_POINT_INIT(x, y);
	graphene_point_t *selected;

	/* The window or list around the curve must not take the drag. */
	gtk_gesture_set_state(gesture, GTK_EVENT_SEQUENCE_CLAIMED);
	gtk_widget_grab_focus(GTK_WIDGET(self));

	self->edited = FALSE;
	self->outside = FALSE;
	self->dragging = grab_point(self, &mouse);
	if (!self->dragging) {
		graphene_point_t point = from_pixels(self, x, y);

		self->dragging = insert_point(self, point.x, point.y);
		self->edited = self->dragging;
	}
	if (self->dragging) {
		/* From the point itself, which would jump to the mouse
		 * otherwise. */
		selected = get_point(self, self->selected);
		self->drag_start = to_pixels(self, selected->x, selected->y);
	}
}

static void drag_update(GlameCurve *self, double offset_x, double offset_y)
{
	float x = self->drag_start.x + offset_x;
	float y = self->drag_start.y + offset_y;
	graphene_point_t point = from_pixels(self, x, y);

	if (!self->dragging) {
		return;
	}
	self->outside = self->points->len > 1
		&& (x < -REMOVE_DISTANCE || y < -REMOVE_DISTANCE
		    || x > gtk_widget_get_width(GTK_WIDGET(self))
			+ REMOVE_DISTANCE
		    || y > gtk_widget_get_height(GTK_WIDGET(self))
			+ REMOVE_DISTANCE);
	self->edited = TRUE;
	move_point(self, point.x, point.y);
}

static void drag_end(GlameCurve *self)
{
	if (!self->dragging) {
		return;
	}
	self->dragging = FALSE;
	if (self->outside) {
		self->outside = FALSE;
		remove_point(self);
	}
	if (self->edited) {
		g_signal_emit(self, signals[CHANGED], 0);
	}
}


/* Drawing.
 */

static void glame_curve_measure(GtkWidget *widget, GtkOrientation orientation,
				int for_size, int *minimum, int *natural,
				int *minimum_baseline, int *natural_baseline)
{
	*minimum = *natural = SIZE;
}

static void draw_line(GtkSnapshot *snapshot, GskPathBuilder *builder,
		      float width, const GdkRGBA *color)
{
	GskPath *path = gsk_path_builder_free_to_path(builder);
	GskStroke *stroke = gsk_stroke_new(width);

	gtk_snapshot_append_stroke(snapshot, path, stroke, color);
	gsk_stroke_free(stroke);
	gsk_path_unref(path);
}

static void draw_grid(GlameCurve *self, GtkSnapshot *snapshot,
		      const GdkRGBA *color)
{
	GskPathBuilder *builder = gsk_path_builder_new();
	graphene_point_t start, end;
	int i;

	for (i = 0; i <= 4; i++) {
		start = to_pixels(self, i / 4.0f, -1.0f);
		end = to_pixels(self, i / 4.0f, 1.0f);
		gsk_path_builder_move_to(builder, start.x, start.y);
		gsk_path_builder_line_to(builder, end.x, end.y);
		start = to_pixels(self, 0.0f, i / 2.0f - 1.0f);
		end = to_pixels(self, 1.0f, i / 2.0f - 1.0f);
		gsk_path_builder_move_to(builder, start.x, start.y);
		gsk_path_builder_line_to(builder, end.x, end.y);
	}
	draw_line(snapshot, builder, 1.0f, color);
}

static void draw_samples(GlameCurve *self, GtkSnapshot *snapshot,
			 const GdkRGBA *color)
{
	GskPathBuilder *builder = gsk_path_builder_new();
	/* One for each pixel is enough. */
	int steps = MAX(gtk_widget_get_width(GTK_WIDGET(self)) - 2 * MARGIN, 1);
	int i;

	for (i = 0; i <= steps; i++) {
		float x = (float)i / steps;
		float y = g_array_index(self->samples, float,
			(guint)(x * (self->samples->len - 1)));
		graphene_point_t pixels = to_pixels(self, x,
						    CLAMP(y, -1.0f, 1.0f));

		if (i == 0) {
			gsk_path_builder_move_to(builder, pixels.x, pixels.y);
		} else {
			gsk_path_builder_line_to(builder, pixels.x, pixels.y);
		}
	}
	draw_line(snapshot, builder, 2.0f, color);
}

/* The selected point is a ring around a dot. */
static void draw_point(GlameCurve *self, GtkSnapshot *snapshot, guint i,
		       const GdkRGBA *color)
{
	graphene_point_t *point = get_point(self, i);
	graphene_point_t center = to_pixels(self, point->x, point->y);
	GskPathBuilder *builder = gsk_path_builder_new();
	GskPath *path;

	gsk_path_builder_add_circle(builder, &center, POINT_RADIUS);
	path = gsk_path_builder_free_to_path(builder);
	gtk_snapshot_append_fill(snapshot, path, GSK_FILL_RULE_WINDING, color);
	gsk_path_unref(path);

	if (i == self->selected) {
		builder = gsk_path_builder_new();
		gsk_path_builder_add_circle(builder, &center, POINT_RADIUS + 3);
		draw_line(snapshot, builder, 1.5f, color);
	}
}

static void glame_curve_snapshot(GtkWidget *widget, GtkSnapshot *snapshot)
{
	GlameCurve *self = GLAME_CURVE(widget);
	GdkRGBA color, faint;
	guint i;

	gtk_widget_get_color(widget, &color);
	faint = color;
	faint.alpha *= 0.25;

	draw_grid(self, snapshot, &faint);
	if (self->samples->len > 0) {
		draw_samples(self, snapshot, &color);
	}
	for (i = 0; i < self->points->len; i++) {
		draw_point(self, snapshot, i,
			   self->outside && i == self->selected
			   ? &faint : &color);
	}
}


static void glame_curve_finalize(GObject *object)
{
	GlameCurve *self = GLAME_CURVE(object);

	g_array_unref(self->samples);
	g_array_unref(self->points);

	G_OBJECT_CLASS(glame_curve_parent_class)->finalize(object);
}

static void glame_curve_class_init(GlameCurveClass *class)
{
	static const struct {
		guint key;
		edit_t edit;
	} keys[] = {
		{ GDK_KEY_Left, EDIT_LEFT },
		{ GDK_KEY_KP_Left, EDIT_LEFT },
		{ GDK_KEY_Right, EDIT_RIGHT },
		{ GDK_KEY_KP_Right, EDIT_RIGHT },
		{ GDK_KEY_Up, EDIT_UP },
		{ GDK_KEY_KP_Up, EDIT_UP },
		{ GDK_KEY_Down, EDIT_DOWN },
		{ GDK_KEY_KP_Down, EDIT_DOWN },
		{ GDK_KEY_Page_Up, EDIT_PREVIOUS },
		{ GDK_KEY_KP_Page_Up, EDIT_PREVIOUS },
		{ GDK_KEY_Page_Down, EDIT_NEXT },
		{ GDK_KEY_KP_Page_Down, EDIT_NEXT },
		{ GDK_KEY_Insert, EDIT_INSERT },
		{ GDK_KEY_KP_Insert, EDIT_INSERT },
		{ GDK_KEY_Return, EDIT_INSERT },
		{ GDK_KEY_KP_Enter, EDIT_INSERT },
		{ GDK_KEY_Delete, EDIT_DELETE },
		{ GDK_KEY_KP_Delete, EDIT_DELETE },
	};
	GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(class);
	guint i;

	G_OBJECT_CLASS(class)->finalize = glame_curve_finalize;
	widget_class->measure = glame_curve_measure;
	widget_class->snapshot = glame_curve_snapshot;

	signals[CHANGED] = g_signal_new("changed", GLAME_TYPE_CURVE,
					G_SIGNAL_RUN_LAST, 0, NULL, NULL,
					NULL, G_TYPE_NONE, 0);

	gtk_widget_class_set_css_name(widget_class, "curve");
	gtk_widget_class_set_accessible_role(widget_class,
					     GTK_ACCESSIBLE_ROLE_GROUP);
	for (i = 0; i < G_N_ELEMENTS(keys); i++) {
		gtk_widget_class_add_binding(widget_class, keys[i].key, 0,
					     edit_curve, "i", keys[i].edit);
	}
}

static void glame_curve_init(GlameCurve *self)
{
	GtkGesture *drag = gtk_gesture_drag_new();

	self->samples = g_array_new(FALSE, FALSE, sizeof(float));
	self->points = g_array_new(FALSE, FALSE, sizeof(graphene_point_t));
	gtk_widget_set_focusable(GTK_WIDGET(self), TRUE);

	g_signal_connect_swapped(drag, "drag-begin", G_CALLBACK(drag_begin),
				 self);
	g_signal_connect_swapped(drag, "drag-update", G_CALLBACK(drag_update),
				 self);
	g_signal_connect_swapped(drag, "drag-end", G_CALLBACK(drag_end), self);
	gtk_widget_add_controller(GTK_WIDGET(self), GTK_EVENT_CONTROLLER(drag));
}

GtkWidget *glame_curve_new(void)
{
	return g_object_new(GLAME_TYPE_CURVE, NULL);
}

void glame_curve_set(GlameCurve *self, const float *samples, guint n_samples,
		     const graphene_point_t *points, guint n_points)
{
	if (!points_match(samples, n_samples, points, n_points)) {
		n_points = 0;
	}
	g_array_set_size(self->samples, 0);
	g_array_append_vals(self->samples, samples, n_samples);
	g_array_set_size(self->points, 0);
	g_array_append_vals(self->points, points, n_points);
	self->selected = MIN(self->selected, MAX(n_points, 1) - 1);
	/* The point that the user drags may be gone. */
	self->dragging = FALSE;
	self->outside = FALSE;
	points_changed(self);
}

const float *glame_curve_get_samples(GlameCurve *self, guint *n_samples)
{
	*n_samples = self->samples->len;

	return (const float *)self->samples->data;
}

const graphene_point_t *glame_curve_get_points(GlameCurve *self,
					       guint *n_points)
{
	*n_points = self->points->len;

	return (const graphene_point_t *)self->points->data;
}
