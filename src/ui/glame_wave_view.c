/*
 * glame_wave_view.c - the waveform of the tracks in a group
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <float.h>
#include <math.h>
#include "glame_item.h"
#include "glame_peaks.h"
#include "glame_ruler.h"
#include "glame_wave_view.h"

#define MIN_TRACK_HEIGHT 48
#define TRACK_GAP 3
#define TICK_HEIGHT 6

/* So many buckets on each side are known before they become visible. */
#define MARGIN 256

/* A line has parts of this length, because drawing a long one is slow. */
#define LINE_SAMPLES 16

/* For half of the zoom. */
#define WHEEL_CLICKS 2.0
#define TOUCHPAD_PIXELS 200.0

typedef struct {
	GlameWaveView *view;
	GlameItem *item;
	GlamePeaks *peaks;	/* NULL for a group */

	/* The last picture: n buckets from number first on. */
	glame_peak_t *shown;
	gint64 first;
	int n;
	int bucket;		/* size in samples */
} track_t;

struct _GlameWaveView {
	GtkWidget parent_instance;

	GListModel *items;
	GPtrArray *tracks;	/* of track_t, one for each item */

	/* By GtkOrientation. */
	GtkAdjustment *adjustments[2];
	GtkScrollablePolicy policies[2];
	double zoom;		/* in samples per pixel */
	gboolean fit;		/* show the whole length */

	double pointer_x;
	double pinch_zoom;	/* when the pinch began */
	double pinch_sample;	/* that stays between the fingers */
};

/* In the order of GtkOrientation. */
enum {
	PROP_HADJUSTMENT = 1,
	PROP_VADJUSTMENT,
	PROP_HSCROLL_POLICY,
	PROP_VSCROLL_POLICY
};

G_DEFINE_FINAL_TYPE_WITH_CODE(GlameWaveView, glame_wave_view, GTK_TYPE_WIDGET,
			      G_IMPLEMENT_INTERFACE(GTK_TYPE_SCROLLABLE, NULL))


/* Positions.
 */

double glame_wave_view_to_sample(GlameWaveView *self, double x)
{
	return (gtk_adjustment_get_value(
			self->adjustments[GTK_ORIENTATION_HORIZONTAL]) + x)
		* self->zoom;
}

double glame_wave_view_to_x(GlameWaveView *self, double sample)
{
	return sample / self->zoom - gtk_adjustment_get_value(
		self->adjustments[GTK_ORIENTATION_HORIZONTAL]);
}

static gint64 track_start(track_t *track)
{
	gpsm_item_t *gpsm = glame_item_get_gpsm(track->item);

	return gpsm ? gpsm_item_hposition(gpsm) : 0;
}

static gint64 get_length(GlameWaveView *self)
{
	gint64 length = 0;
	guint i;

	for (i = 0; i < self->tracks->len; i++) {
		track_t *track = g_ptr_array_index(self->tracks, i);
		gpsm_item_t *gpsm = glame_item_get_gpsm(track->item);

		if (gpsm) {
			length = MAX(length, track_start(track)
				     + gpsm_item_hsize(gpsm));
		}
	}

	return length;
}

/* Zooms and scrolls so that the sample is at x, as far as possible. */
static void show_sample(GlameWaveView *self, int width, double zoom,
			double sample, double x)
{
	const double length = get_length(self);
	const double max_zoom = MAX(length / MAX(width, 1),
				    GLAME_WAVE_VIEW_MIN_ZOOM);

	self->zoom = CLAMP(zoom, GLAME_WAVE_VIEW_MIN_ZOOM, max_zoom);
	self->fit = self->zoom == max_zoom;
	/* A rounding error must not make a scrollbar appear. */
	gtk_adjustment_configure(self->adjustments[GTK_ORIENTATION_HORIZONTAL],
				 sample / self->zoom - x, 0,
				 self->fit ? width : length / self->zoom,
				 width * 0.1, width * 0.9, width);
	gtk_widget_queue_draw(GTK_WIDGET(self));
}

/* Keeps what is at x in its place. */
static void zoom_at(GlameWaveView *self, double zoom, double x)
{
	show_sample(self, gtk_widget_get_width(GTK_WIDGET(self)), zoom,
		    glame_wave_view_to_sample(self, x), x);
}

double glame_wave_view_get_zoom(GlameWaveView *self)
{
	return self->zoom;
}

void glame_wave_view_set_zoom(GlameWaveView *self, double zoom)
{
	zoom_at(self, zoom, gtk_widget_get_width(GTK_WIDGET(self)) / 2.0);
}


/* The mouse and the touchpad.
 */

static void pointer_moved(GlameWaveView *self, double x, double y)
{
	self->pointer_x = x;
}

static gboolean scroll(GtkEventControllerScroll *controller, double dx,
		       double dy, GlameWaveView *self)
{
	GdkModifierType state = gtk_event_controller_get_current_event_state(
		GTK_EVENT_CONTROLLER(controller));
	double half;

	if (!(state & GDK_CONTROL_MASK)) {
		return GDK_EVENT_PROPAGATE;
	}
	half = gtk_event_controller_scroll_get_unit(controller)
		== GDK_SCROLL_UNIT_WHEEL ? WHEEL_CLICKS : TOUCHPAD_PIXELS;
	zoom_at(self, self->zoom * exp2(dy / half), self->pointer_x);

	return GDK_EVENT_STOP;
}

/* Between the fingers */
static double get_pinch_x(GtkGesture *gesture)
{
	double x = 0, y;

	gtk_gesture_get_bounding_box_center(gesture, &x, &y);

	return x;
}

static void pinch_begin(GtkGesture *gesture, GdkEventSequence *sequence,
			GlameWaveView *self)
{
	gtk_gesture_set_state(gesture, GTK_EVENT_SEQUENCE_CLAIMED);
	self->pinch_zoom = self->zoom;
	self->pinch_sample = glame_wave_view_to_sample(
		self, get_pinch_x(gesture));
}

static void pinch(GtkGesture *gesture, double scale, GlameWaveView *self)
{
	show_sample(self, gtk_widget_get_width(GTK_WIDGET(self)),
		    self->pinch_zoom / scale, self->pinch_sample,
		    get_pinch_x(gesture));
}


/* Layout.
 */

static int get_ruler_height(GlameWaveView *self)
{
	PangoLayout *layout = gtk_widget_create_pango_layout(GTK_WIDGET(self),
							     "0");
	int height;

	pango_layout_get_pixel_size(layout, NULL, &height);
	g_object_unref(layout);

	return height + TICK_HEIGHT;
}

static void measure(GtkWidget *widget, GtkOrientation orientation, int for_size,
		    int *minimum, int *natural, int *minimum_baseline,
		    int *natural_baseline)
{
	GlameWaveView *self = GLAME_WAVE_VIEW(widget);

	*minimum = *natural = 0;
	if (orientation == GTK_ORIENTATION_VERTICAL) {
		*minimum = get_ruler_height(self) + MIN_TRACK_HEIGHT;
		*natural = get_ruler_height(self)
			+ MAX(self->tracks->len, 1) * MIN_TRACK_HEIGHT;
	}
}

static void size_allocate(GtkWidget *widget, int width, int height,
			  int baseline)
{
	GlameWaveView *self = GLAME_WAVE_VIEW(widget);
	GtkAdjustment *vertical = self->adjustments[GTK_ORIENTATION_VERTICAL];
	int needed = get_ruler_height(self)
		+ self->tracks->len * MIN_TRACK_HEIGHT;

	show_sample(self, width, self->fit ? G_MAXDOUBLE : self->zoom,
		    glame_wave_view_to_sample(self, 0), 0);
	gtk_adjustment_configure(vertical, gtk_adjustment_get_value(vertical),
				 0, MAX(needed, height), height * 0.1,
				 height * 0.9, height);
}


/* Drawing.
 */

static void draw_rect(GtkSnapshot *snapshot, const GdkRGBA *color,
		      double x, double y, double width, double height)
{
	gtk_snapshot_append_color(snapshot, color,
		&GRAPHENE_RECT_INIT(x, y, width, height));
}

static int get_samplerate(GlameWaveView *self)
{
	guint i;

	for (i = 0; i < self->tracks->len; i++) {
		track_t *track = g_ptr_array_index(self->tracks, i);
		gpsm_item_t *gpsm = glame_item_get_gpsm(track->item);

		if (gpsm && GPSM_ITEM_IS_SWFILE(gpsm)) {
			return gpsm_swfile_samplerate(gpsm);
		}
	}

	return 0;
}

static void draw_label(GtkSnapshot *snapshot, PangoLayout *layout,
		       const GdkRGBA *color, double x)
{
	gtk_snapshot_save(snapshot);
	gtk_snapshot_translate(snapshot, &GRAPHENE_POINT_INIT(x, 0));
	gtk_snapshot_append_layout(snapshot, layout, color);
	gtk_snapshot_restore(snapshot);
}

/* Each label has a line through all tracks. */
static void draw_ruler(GlameWaveView *self, GtkSnapshot *snapshot, int bottom,
		       const GdkRGBA *color, const GdkRGBA *faint)
{
	const int width = gtk_widget_get_width(GTK_WIDGET(self));
	const int height = gtk_widget_get_height(GTK_WIDGET(self));
	const double rate = get_samplerate(self);
	const double start = glame_wave_view_to_sample(self, 0) / rate;
	const double end = glame_wave_view_to_sample(self, width) / rate;
	PangoLayout *layout;
	PangoRectangle digit;
	glame_ruler_step_t step;
	char *label;
	double x;
	gint64 i;

	if (rate <= 0) {
		return;
	}
	layout = gtk_widget_create_pango_layout(GTK_WIDGET(self), "0");
	pango_layout_get_extents(layout, NULL, &digit);
	step = glame_ruler_fit(rate / self->zoom, end,
			       (double)digit.width / PANGO_SCALE);

	/* From the label left of the view on, which can reach into it. */
	i = (gint64)floor(start / step.seconds) * step.parts;
	for (; i * step.seconds / step.parts <= end; i++) {
		x = round(glame_wave_view_to_x(
			self, i * step.seconds / step.parts * rate));
		if (i % step.parts != 0) {
			draw_rect(snapshot, color, x, bottom - TICK_HEIGHT / 2,
				  1, TICK_HEIGHT / 2);
			continue;
		}
		draw_rect(snapshot, color, x, bottom - TICK_HEIGHT, 1,
			  TICK_HEIGHT);
		draw_rect(snapshot, faint, x, bottom, 1, height - bottom);
		label = glame_ruler_label(&step, i / step.parts);
		pango_layout_set_text(layout, label, -1);
		draw_label(snapshot, layout, color, x + 3);
		g_free(label);
	}
	g_object_unref(layout);
}

/* The buckets are powers of two, so most steps of a zoom need no new ones. They
 * are not wider than a pixel, or have one sample. */
static int get_bucket_size(double zoom)
{
	return 1 << CLAMP(ilogb(zoom), 0, 30);
}

static const glame_peak_t no_samples = { FLT_MAX, -FLT_MAX };

static gboolean is_known(const glame_peak_t *peak)
{
	return peak->min <= peak->max;
}

/* Fills the gaps in n peaks from number first on with the last picture. */
static void fill_gaps(track_t *track, glame_peak_t *peaks, gint64 first, int n)
{
	const gint64 length = gpsm_item_hsize(glame_item_get_gpsm(track->item));
	/* The track may have become shorter. */
	const gint64 end = MIN((length + track->bucket - 1) / track->bucket,
			       MIN(first + n, track->first + track->n));
	gint64 i;

	for (i = MAX(first, track->first); i < end; i++) {
		if (!is_known(&peaks[i - first])) {
			peaks[i - first] = track->shown[i - track->first];
		}
	}
}

/* Asks for what is visible. A new bucket size or an edit takes a moment: until
 * then, the last picture is better than an empty track. */
static void update_shown(track_t *track)
{
	GlameWaveView *self = track->view;
	const int bucket = get_bucket_size(self->zoom);
	const int width = gtk_widget_get_width(GTK_WIDGET(self));
	const double left = glame_wave_view_to_sample(self, 0)
		- track_start(track);
	const gint64 start = floor(left / bucket) - MARGIN;
	const gint64 end = ceil((left + width * self->zoom) / bucket) + MARGIN;
	const gint64 first = MAX(start, 0);
	const int n = CLAMP(end - first, 0, GLAME_PEAKS_MAX_BUCKETS);
	glame_peak_t *peaks;

	if (n == 0) {
		track->n = 0;
		return;
	}
	peaks = g_new(glame_peak_t, n);
	if (!glame_peaks_get(track->peaks, first, n, bucket, peaks)
	    && track->n > 0) {
		if (track->bucket != bucket) {
			g_free(peaks);
			return;
		}
		fill_gaps(track, peaks, first, n);
	}
	g_free(track->shown);
	track->shown = peaks;
	track->first = first;
	track->n = n;
	track->bucket = bucket;
}

/* Adds what is known of the buckets from first up to last to the peak. */
static void add_shown(track_t *track, gint64 first, gint64 last,
		      glame_peak_t *sum)
{
	gint64 i;

	first = MAX(first - track->first, 0);
	last = MIN(last - track->first, track->n - 1);
	for (i = first; i <= last; i++) {
		sum->min = MIN(sum->min, track->shown[i].min);
		sum->max = MAX(sum->max, track->shown[i].max);
	}
}

/* Draws a bar of whole pixels for each column. A column always has the same
 * samples, so the wave does not flicker while it scrolls. */
static void draw_bars(track_t *track, GtkSnapshot *snapshot, double middle,
		      double scale, const GdkRGBA *color)
{
	GlameWaveView *self = track->view;
	const int width = gtk_widget_get_width(GTK_WIDGET(self));
	const double left = round(gtk_adjustment_get_value(
		self->adjustments[GTK_ORIENTATION_HORIZONTAL]));
	const double start = track_start(track);
	glame_peak_t last = no_samples, peak;
	double top, bottom;
	int x;

	for (x = 0; x < width; x++) {
		peak = no_samples;
		add_shown(track,
			  floor(((left + x) * self->zoom - start)
				/ track->bucket),
			  ceil(((left + x + 1) * self->zoom - start)
			       / track->bucket) - 1, &peak);
		if (is_known(&peak)) {
			top = peak.max;
			bottom = peak.min;
			if (is_known(&last)) {
				/* Leave no gap between them. */
				top = MAX(top, last.min);
				bottom = MIN(bottom, last.max);
			}
			top = round(middle - CLAMP(top, -1, 1) * scale);
			bottom = round(middle - CLAMP(bottom, -1, 1) * scale);
			draw_rect(snapshot, color, x, top, 1,
				  bottom - top + 1);
		}
		last = peak;
	}
}

/* Draws a line from sample to sample. */
static void draw_line(track_t *track, GtkSnapshot *snapshot, double middle,
		      double scale, const GdkRGBA *color)
{
	GlameWaveView *self = track->view;
	const double left = glame_wave_view_to_x(self, track_start(track)
						 + (double)track->first);
	const int width = gtk_widget_get_width(GTK_WIDGET(self));
	/* The lines at the edges lead to samples outside. */
	const int first = MAX(floor(-left * self->zoom), 0);
	const int last = MIN(ceil((width - left) * self->zoom), track->n - 1);
	GskStroke *stroke = gsk_stroke_new(1);
	GskPathBuilder *builder;
	GskPath *path;
	int i, start;

	for (start = first; start < last; start += LINE_SAMPLES) {
		const int end = MIN(start + LINE_SAMPLES, last);
		gboolean drawing = FALSE;

		builder = gsk_path_builder_new();
		for (i = start; i <= end; i++) {
			const glame_peak_t *peak = &track->shown[i];
			const double x = left + i / self->zoom;
			const double y = middle + 0.5
				- CLAMP(peak->max, -1, 1) * scale;

			if (!is_known(peak)) {
				drawing = FALSE;
			} else if (drawing) {
				gsk_path_builder_line_to(builder, x, y);
			} else {
				gsk_path_builder_move_to(builder, x, y);
				drawing = TRUE;
			}
		}
		path = gsk_path_builder_free_to_path(builder);
		gtk_snapshot_append_stroke(snapshot, path, stroke, color);
		gsk_path_unref(path);
	}
	gsk_stroke_free(stroke);
}

static void draw_track(track_t *track, GtkSnapshot *snapshot, double top,
		       double height, const GdkRGBA *color,
		       const GdkRGBA *faint)
{
	const int width = gtk_widget_get_width(GTK_WIDGET(track->view));
	const double scale = (height - TRACK_GAP) / 2;
	const double middle = top + scale;
	int i;

	/* At -1.0, -0.5, 0.0, 0.5 and 1.0 */
	for (i = 0; i <= 4; i++) {
		draw_rect(snapshot, faint, 0, round(top + i * scale / 2),
			  width, 1);
	}
	if (!track->peaks) {
		return;
	}
	update_shown(track);
	if (track->n == 0) {
		return;
	}
	if (track->view->zoom < 1 && track->bucket == 1) {
		draw_line(track, snapshot, middle, scale, color);
	} else {
		draw_bars(track, snapshot, middle, scale, color);
	}
}

static void draw_view(GtkWidget *widget, GtkSnapshot *snapshot)
{
	GlameWaveView *self = GLAME_WAVE_VIEW(widget);
	const int width = gtk_widget_get_width(widget);
	const int height = gtk_widget_get_height(widget);
	const int ruler = get_ruler_height(self);
	const double scrolled = gtk_adjustment_get_value(
		self->adjustments[GTK_ORIENTATION_VERTICAL]);
	double track_height, top;
	GdkRGBA color, faint;
	guint i;

	gtk_widget_get_color(widget, &color);
	faint = color;
	faint.alpha *= 0.15;

	draw_ruler(self, snapshot, ruler, &color, &faint);
	gtk_snapshot_push_clip(snapshot, &GRAPHENE_RECT_INIT(
		0, ruler, width, MAX(height - ruler, 0)));
	track_height = MAX((height - ruler) / MAX(self->tracks->len, 1),
			   MIN_TRACK_HEIGHT);
	for (i = 0; i < self->tracks->len; i++) {
		top = ruler + i * track_height - scrolled;
		if (top < height && top + track_height > ruler) {
			draw_track(g_ptr_array_index(self->tracks, i), snapshot,
				   top, track_height, &color, &faint);
		}
	}
	gtk_snapshot_pop(snapshot);
}


/* The tracks of the group.
 */

static track_t *new_track(GlameWaveView *self, GlameItem *item)
{
	gpsm_item_t *gpsm = glame_item_get_gpsm(item);
	track_t *track = g_new0(track_t, 1);

	track->view = self;
	track->item = item;
	/* Comes for every change of the item, also for a new place. */
	g_signal_connect_swapped(item, "notify::size",
				 G_CALLBACK(gtk_widget_queue_allocate), self);
	if (gpsm && GPSM_ITEM_IS_SWFILE(gpsm)) {
		track->peaks = glame_peaks_new((gpsm_swfile_t *)gpsm);
		g_signal_connect_swapped(track->peaks, "changed",
					 G_CALLBACK(gtk_widget_queue_draw),
					 self);
	}

	return track;
}

static void free_track(gpointer data)
{
	track_t *track = data;

	g_signal_handlers_disconnect_by_data(track->item, track->view);
	g_object_unref(track->item);
	if (track->peaks) {
		g_signal_handlers_disconnect_by_data(track->peaks, track->view);
		g_object_unref(track->peaks);
	}
	g_free(track->shown);
	g_free(track);
}

static void items_changed(GListModel *items, guint position, guint removed,
			  guint added, GlameWaveView *self)
{
	guint i;

	if (removed > 0) {
		g_ptr_array_remove_range(self->tracks, position, removed);
	}
	for (i = position; i < position + added; i++) {
		g_ptr_array_insert(self->tracks, i, new_track(
			self, g_list_model_get_item(items, i)));
	}
	gtk_widget_queue_resize(GTK_WIDGET(self));
}


/* Life cycle.
 */

static void set_adjustment(GlameWaveView *self, GtkOrientation orientation,
			   GtkAdjustment *adjustment)
{
	GtkAdjustment **current = &self->adjustments[orientation];

	if (adjustment && adjustment == *current) {
		return;
	}
	if (*current) {
		g_signal_handlers_disconnect_by_data(*current, self);
		g_object_unref(*current);
	}
	if (!adjustment) {
		adjustment = gtk_adjustment_new(0, 0, 0, 0, 0, 0);
	}
	*current = g_object_ref_sink(adjustment);
	g_signal_connect_swapped(adjustment, "value-changed",
				 G_CALLBACK(gtk_widget_queue_draw), self);
	gtk_widget_queue_allocate(GTK_WIDGET(self));
}

static void set_property(GObject *object, guint id, const GValue *value,
			 GParamSpec *pspec)
{
	GlameWaveView *self = GLAME_WAVE_VIEW(object);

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
	GlameWaveView *self = GLAME_WAVE_VIEW(object);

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

static void glame_wave_view_dispose(GObject *object)
{
	GlameWaveView *self = GLAME_WAVE_VIEW(object);

	if (self->items) {
		g_signal_handlers_disconnect_by_data(self->items, self);
		g_clear_object(&self->items);
	}
	g_ptr_array_set_size(self->tracks, 0);

	G_OBJECT_CLASS(glame_wave_view_parent_class)->dispose(object);
}

static void glame_wave_view_finalize(GObject *object)
{
	GlameWaveView *self = GLAME_WAVE_VIEW(object);
	int i;

	for (i = 0; i < 2; i++) {
		g_signal_handlers_disconnect_by_data(self->adjustments[i],
						     self);
		g_object_unref(self->adjustments[i]);
	}
	g_ptr_array_unref(self->tracks);

	G_OBJECT_CLASS(glame_wave_view_parent_class)->finalize(object);
}

static void glame_wave_view_class_init(GlameWaveViewClass *class)
{
	GObjectClass *object_class = G_OBJECT_CLASS(class);
	GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(class);

	object_class->set_property = set_property;
	object_class->get_property = get_property;
	object_class->dispose = glame_wave_view_dispose;
	object_class->finalize = glame_wave_view_finalize;
	widget_class->measure = measure;
	widget_class->size_allocate = size_allocate;
	widget_class->snapshot = draw_view;

	g_object_class_override_property(object_class, PROP_HADJUSTMENT,
					 "hadjustment");
	g_object_class_override_property(object_class, PROP_VADJUSTMENT,
					 "vadjustment");
	g_object_class_override_property(object_class, PROP_HSCROLL_POLICY,
					 "hscroll-policy");
	g_object_class_override_property(object_class, PROP_VSCROLL_POLICY,
					 "vscroll-policy");

	gtk_widget_class_set_css_name(widget_class, "waveview");
	gtk_widget_class_set_accessible_role(widget_class,
					     GTK_ACCESSIBLE_ROLE_GROUP);
}

static void glame_wave_view_init(GlameWaveView *self)
{
	GtkWidget *widget = GTK_WIDGET(self);
	GtkEventController *motion = gtk_event_controller_motion_new();
	GtkEventController *wheel = gtk_event_controller_scroll_new(
		GTK_EVENT_CONTROLLER_SCROLL_VERTICAL);
	GtkGesture *zoom = gtk_gesture_zoom_new();

	self->tracks = g_ptr_array_new_with_free_func(free_track);
	self->zoom = 1;
	self->fit = TRUE;

	g_signal_connect_swapped(motion, "enter", G_CALLBACK(pointer_moved),
				 self);
	g_signal_connect_swapped(motion, "motion", G_CALLBACK(pointer_moved),
				 self);
	gtk_widget_add_controller(widget, motion);
	g_signal_connect(wheel, "scroll", G_CALLBACK(scroll), self);
	gtk_widget_add_controller(widget, wheel);
	g_signal_connect(zoom, "begin", G_CALLBACK(pinch_begin), self);
	g_signal_connect(zoom, "scale-changed", G_CALLBACK(pinch), self);
	gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(zoom));

	gtk_widget_set_overflow(widget, GTK_OVERFLOW_HIDDEN);
	gtk_widget_set_hexpand(widget, TRUE);
	gtk_widget_set_vexpand(widget, TRUE);
}

GtkWidget *glame_wave_view_new(gpsm_grp_t *group)
{
	GlameWaveView *self = g_object_new(GLAME_TYPE_WAVE_VIEW, NULL);
	GlameItem *item = glame_item_get((gpsm_item_t *)group);

	self->items = glame_item_get_children(item);
	g_object_unref(item);
	g_signal_connect(self->items, "items-changed",
			 G_CALLBACK(items_changed), self);
	items_changed(self->items, 0, 0,
		      g_list_model_get_n_items(self->items), self);

	return GTK_WIDGET(self);
}
