/*
 * glame_wave_view.c - the waveform of the tracks in a group
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <float.h>
#include <math.h>
#include <glib/gi18n.h>
#include "edit_net.h"
#include "glame_accel.h"
#include "glame_forward.h"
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

/* The user can grab an edge from this far away. In pixels. */
#define GRAB_DISTANCE 3

/* A key moves an edge this far. In pixels, but at least a sample. */
#define KEY_PIXELS 10

/* Dragging past the edge scrolls at this speed in pixels per second, and faster
 * for each pixel further out. */
#define SCROLL_SPEED 300
#define SCROLL_SPEED_UP 10

/* A part of the view that keeps its picture while another one is redrawn. */
typedef void draw_layer_t(GlameWaveView *view, GtkSnapshot *snapshot);

#define GLAME_TYPE_WAVE_LAYER (glame_wave_layer_get_type())
G_DECLARE_FINAL_TYPE(GlameWaveLayer, glame_wave_layer, GLAME, WAVE_LAYER,
		     GtkWidget)

struct _GlameWaveLayer {
	GtkWidget parent_instance;

	draw_layer_t *draw;
};

/* What the user can switch for each track. */
static const struct {
	const char *icon;
	const char *name;
	int flag;	/* a track_flags_t, or 0 for an active track */
} toggles[] = {
	{ "object-select-symbolic", N_("Active"), 0 },
	{ "media-record-symbolic", N_("Record"), TRACK_RECORD },
	{ "audio-volume-muted-symbolic", N_("Mute"), TRACK_MUTE },
	{ "audio-headphones-symbolic", N_("Solo"), TRACK_SOLO },
};

typedef struct {
	GlameWaveView *view;
	GlameItem *item;
	GlamePeaks *peaks;	/* NULL for a group */
	glame_forward_t *sample_signals;	/* NULL for a group */
	GtkWidget *header;
	GtkWidget *toggles[G_N_ELEMENTS(toggles)];

	/* The last picture: n buckets from number first on. */
	glame_peak_t *shown;
	gint64 first;
	int n;
	int bucket;		/* size in samples */
} track_t;

typedef enum {
	DRAG_NONE,
	DRAG_MARKER,
	DRAG_SELECTION
} drag_t;

/* What a key moves. */
typedef enum {
	KEY_MARKER,
	KEY_EDGE,
	KEY_ANCHOR
} key_target_t;

typedef enum {
	KEY_LEFT,
	KEY_RIGHT,
	KEY_START,
	KEY_END
} key_step_t;

struct _GlameWaveView {
	GtkWidget parent_instance;

	GListModel *items;
	GPtrArray *tracks;	/* of track_t, one for each item */

	/* The children. The layers are above each other. */
	GtkWidget *wave;	/* and the ruler. Gets the mouse. */
	GtkWidget *selection_layer;
	GtkWidget *marker_layer;
	GtkWidget *headers;	/* of the tracks, left of the waves */
	GtkWidget *times;
	GtkWidget *marker_label;
	GtkWidget *selection_label;

	/* By GtkOrientation. */
	GtkAdjustment *adjustments[2];
	GtkScrollablePolicy policies[2];
	double zoom;		/* in samples per pixel */
	gboolean fit;		/* show the whole length */

	/* The selection is between these two, in any order. The user moves the
	 * edge. */
	gint64 anchor, edge;
	gint64 marker;

	/* An edit changes several tracks alike, but the positions must move only
	 * once. So each stays with the audio of one track. */
	track_t *selection_track, *marker_track, *drag_track;

	drag_t drag;
	gboolean dragged;	/* until then, it may be a click */
	double drag_x;		/* where it began */
	gint64 drag_anchor;	/* for the selection, once it is dragged */
	guint scroll_tick;	/* only while dragged */
	gint64 scroll_time;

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

static guint changed_signal;

G_DEFINE_FINAL_TYPE_WITH_CODE(GlameWaveView, glame_wave_view, GTK_TYPE_WIDGET,
			      G_IMPLEMENT_INTERFACE(GTK_TYPE_SCROLLABLE, NULL))
G_DEFINE_FINAL_TYPE(GlameWaveLayer, glame_wave_layer, GTK_TYPE_WIDGET)


/* The layers.
 */

static void draw_layer(GtkWidget *widget, GtkSnapshot *snapshot)
{
	GLAME_WAVE_LAYER(widget)->draw(
		GLAME_WAVE_VIEW(gtk_widget_get_parent(widget)), snapshot);
}

static void glame_wave_layer_class_init(GlameWaveLayerClass *class)
{
	GTK_WIDGET_CLASS(class)->snapshot = draw_layer;
}

static void glame_wave_layer_init(GlameWaveLayer *self)
{
}

static GtkWidget *add_layer(GlameWaveView *self, const char *css_name,
			    draw_layer_t *draw)
{
	GlameWaveLayer *layer = g_object_new(GLAME_TYPE_WAVE_LAYER, "css-name",
					     css_name, NULL);

	layer->draw = draw;
	gtk_widget_set_parent(GTK_WIDGET(layer), GTK_WIDGET(self));

	return GTK_WIDGET(layer);
}

static void draw_all(GlameWaveView *self)
{
	gtk_widget_queue_draw(self->wave);
	gtk_widget_queue_draw(self->selection_layer);
	gtk_widget_queue_draw(self->marker_layer);
}

/* Without what is beside the waves. */
static int get_width(GlameWaveView *self)
{
	return gtk_widget_get_width(self->wave);
}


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

/* Zooms and scrolls so that the sample is at x, as far as possible. Draws only
 * if something moves. */
static void show_sample(GlameWaveView *self, int width, double zoom,
			double sample, double x)
{
	const double length = get_length(self);
	const double max_zoom = MAX(length / MAX(width, 1),
				    GLAME_WAVE_VIEW_MIN_ZOOM);
	const double old_zoom = self->zoom;

	self->zoom = CLAMP(zoom, GLAME_WAVE_VIEW_MIN_ZOOM, max_zoom);
	self->fit = self->zoom == max_zoom;
	/* A rounding error must not make a scrollbar appear. */
	gtk_adjustment_configure(self->adjustments[GTK_ORIENTATION_HORIZONTAL],
				 sample / self->zoom - x, 0,
				 self->fit ? width : length / self->zoom,
				 width * 0.1, width * 0.9, width);
	if (self->zoom != old_zoom) {
		draw_all(self);
	}
}

/* Keeps what is at x in its place. */
static void zoom_at(GlameWaveView *self, double zoom, double x)
{
	show_sample(self, get_width(self), zoom,
		    glame_wave_view_to_sample(self, x), x);
}

double glame_wave_view_get_zoom(GlameWaveView *self)
{
	return self->zoom;
}

void glame_wave_view_set_zoom(GlameWaveView *self, double zoom)
{
	zoom_at(self, zoom, get_width(self) / 2.0);
}

void glame_wave_view_zoom_to(GlameWaveView *self, gint64 start, gint64 length)
{
	const int width = get_width(self);

	show_sample(self, width, (double)length / MAX(width, 1), start, 0);
}


/* The selection and the marker.
 */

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

static char *format_time(GlameWaveView *self, gint64 sample)
{
	const glame_ruler_step_t millisecond = { 0.001, 3, 1 };
	const int rate = get_samplerate(self);

	if (rate <= 0) {
		return g_strdup("–");
	}

	return glame_ruler_label(&millisecond,
				 llround((double)sample * 1000 / rate));
}

/* For screen readers. They read each change aloud. */
static void describe(GlameWaveView *self)
{
	char *text = g_strdup_printf("%s\n%s",
		gtk_label_get_text(GTK_LABEL(self->marker_label)),
		gtk_label_get_text(GTK_LABEL(self->selection_label)));

	gtk_accessible_update_property(GTK_ACCESSIBLE(self),
				       GTK_ACCESSIBLE_PROPERTY_DESCRIPTION,
				       text, -1);
	g_free(text);
}

/* Shows the times, and tells everybody else about the change. The marker moves
 * all the time during playback, so this does not describe its place. */
static void positions_changed(GlameWaveView *self)
{
	char *marker = format_time(self, self->marker);
	char *start = format_time(self, MIN(self->anchor, self->edge));
	char *end = format_time(self, MAX(self->anchor, self->edge));
	char *text = g_strdup_printf(_("Marker: %s"), marker);

	gtk_label_set_text(GTK_LABEL(self->marker_label), text);
	g_free(text);
	text = self->anchor == self->edge ? g_strdup(_("Selection: none"))
		: g_strdup_printf(_("Selection: %s – %s"), start, end);
	if (!g_str_equal(text, gtk_label_get_text(
				 GTK_LABEL(self->selection_label)))) {
		gtk_label_set_text(GTK_LABEL(self->selection_label), text);
		describe(self);
	}
	g_free(text);
	g_free(marker);
	g_free(start);
	g_free(end);
	g_signal_emit(self, changed_signal, 0);
}

static gint64 limit(GlameWaveView *self, gint64 sample)
{
	return CLAMP(sample, 0, get_length(self));
}

static gboolean is_active(track_t *track)
{
	return gtk_toggle_button_get_active(
		GTK_TOGGLE_BUTTON(track->toggles[0]));
}

/* Returns the track that has most of the audio between two positions, or around
 * them if they are the same. Edits are for active tracks, so these come first. */
static track_t *find_track(GlameWaveView *self, gint64 a, gint64 b)
{
	const gint64 start = MIN(a, b) - (a == b);
	const gint64 end = MAX(a, b) + (a == b);
	track_t *best = NULL;
	gint64 most = -1;
	guint i;

	for (i = 0; i < self->tracks->len; i++) {
		track_t *track = g_ptr_array_index(self->tracks, i);
		gpsm_item_t *gpsm = glame_item_get_gpsm(track->item);
		gint64 first, length;

		if (!gpsm || !track->peaks) {
			continue;
		}
		first = track_start(track);
		length = MIN(end, first + gpsm_item_hsize(gpsm))
			- MAX(start, first);
		length = MAX(length, 0);
		if (length > 0 && is_active(track)) {
			length += end - start;
		}
		if (length > most) {
			most = length;
			best = track;
		}
	}

	return best;
}

/* Not while an edit goes from track to track: those that it has reached look
 * different from the others, and a position could move twice or never. */
static void choose_tracks(GlameWaveView *self)
{
	self->selection_track = find_track(self, self->anchor, self->edge);
	self->marker_track = find_track(self, self->marker, self->marker);
	self->drag_track = find_track(self, self->drag_anchor,
				      self->drag_anchor);
}

static void set_selection(GlameWaveView *self, gint64 anchor, gint64 edge)
{
	self->anchor = limit(self, anchor);
	self->edge = limit(self, edge);
	choose_tracks(self);
	gtk_widget_queue_draw(self->selection_layer);
	positions_changed(self);
}

void glame_wave_view_play_marker(GlameWaveView *self, gint64 marker)
{
	self->marker = limit(self, marker);
	choose_tracks(self);
	gtk_widget_queue_draw(self->marker_layer);
	positions_changed(self);
}

void glame_wave_view_set_marker(GlameWaveView *self, gint64 marker)
{
	glame_wave_view_play_marker(self, marker);
	describe(self);
}

/* The tracks may have become shorter. During an edit this is too early, as they
 * can grow again. */
static void limit_positions(GlameWaveView *self)
{
	const gint64 length = get_length(self);

	if (self->marker > length) {
		glame_wave_view_set_marker(self, length);
	}
	if (MAX(self->anchor, self->edge) > length) {
		set_selection(self, self->anchor, self->edge);
	}
}

gint64 glame_wave_view_get_marker(GlameWaveView *self)
{
	limit_positions(self);

	return self->marker;
}

void glame_wave_view_set_selection(GlameWaveView *self, gint64 start,
				   gint64 length)
{
	set_selection(self, start, start + length);
}

gint64 glame_wave_view_get_selection(GlameWaveView *self, gint64 *start)
{
	limit_positions(self);
	*start = MIN(self->anchor, self->edge);

	return ABS(self->edge - self->anchor);
}

static void scroll_by(GlameWaveView *self, double pixels)
{
	GtkAdjustment *adjustment
		= self->adjustments[GTK_ORIENTATION_HORIZONTAL];

	gtk_adjustment_set_value(adjustment, gtk_adjustment_get_value(adjustment)
				 + pixels);
}

void glame_wave_view_follow_marker(GlameWaveView *self, gint64 marker)
{
	const gint64 old = self->marker;
	const int width = get_width(self);
	double x;

	glame_wave_view_play_marker(self, marker);
	x = glame_wave_view_to_x(self, self->marker);
	if (x < 0 || x >= width || (self->marker > old && x > width / 2.0)) {
		scroll_by(self, x - width / 2.0);
	}
}

static gint64 after_insert(gint64 sample, gint64 pos, gint64 n)
{
	return sample >= pos ? sample + n : sample;
}

static gint64 after_cut(gint64 sample, gint64 pos, gint64 n)
{
	return sample > pos ? MAX(sample - n, pos) : sample;
}

/* What is inserted at the end of the selection does not belong to it. */
static void insert_samples(GlameWaveView *self, track_t *track, gint64 pos,
			   gint64 n)
{
	gint64 *end = self->edge > self->anchor ? &self->edge : &self->anchor;
	const gboolean behind = self->anchor != self->edge && *end == pos;

	if (track == self->marker_track) {
		self->marker = after_insert(self->marker, pos, n);
	}
	if (track == self->drag_track) {
		self->drag_anchor = after_insert(self->drag_anchor, pos, n);
	}
	if (track != self->selection_track) {
		return;
	}
	self->anchor = after_insert(self->anchor, pos, n);
	self->edge = after_insert(self->edge, pos, n);
	if (behind) {
		*end = pos;
	}
}

static void cut_samples(GlameWaveView *self, track_t *track, gint64 pos,
			gint64 n)
{
	if (track == self->marker_track) {
		self->marker = after_cut(self->marker, pos, n);
	}
	if (track == self->drag_track) {
		self->drag_anchor = after_cut(self->drag_anchor, pos, n);
	}
	if (track == self->selection_track) {
		self->anchor = after_cut(self->anchor, pos, n);
		self->edge = after_cut(self->edge, pos, n);
	}
}

gboolean glame_wave_view_is_active(GlameWaveView *self, guint i)
{
	g_return_val_if_fail(i < self->tracks->len, FALSE);

	return is_active(g_ptr_array_index(self->tracks, i));
}

int glame_wave_view_get_flags(GlameWaveView *self, guint i)
{
	track_t *track;
	guint j;
	int flags = 0;

	g_return_val_if_fail(i < self->tracks->len, 0);

	track = g_ptr_array_index(self->tracks, i);
	for (j = 0; j < G_N_ELEMENTS(toggles); j++) {
		if (gtk_toggle_button_get_active(
			    GTK_TOGGLE_BUTTON(track->toggles[j]))) {
			flags |= toggles[j].flag;
		}
	}

	return flags;
}

/* Comes before gpsm changes the size of the track. */
static void handle_samples(glsig_handler_t *handler, long sig, va_list va)
{
	track_t *track = glsig_handler_private(handler);
	GlameWaveView *self = track->view;
	const gint64 marker = self->marker;
	gpsm_swfile_t *swfile;
	long pos, n;

	GLSIGH_GETARGS3(va, swfile, pos, n);
	if (sig == GPSM_SIG_SWFILE_CUT) {
		cut_samples(self, track, track_start(track) + pos, n);
	} else if (pos < gpsm_item_hsize(swfile)) {
		/* At the end, it would move no audio. */
		insert_samples(self, track, track_start(track) + pos, n);
	}
	draw_all(self);
	positions_changed(self);
	if (self->marker != marker) {
		describe(self);
	}
}


/* The keyboard.
 */

static gboolean press_key(GtkWidget *widget, GVariant *args, gpointer data)
{
	GlameWaveView *self = GLAME_WAVE_VIEW(widget);
	const gint64 step = MAX(llround(KEY_PIXELS * self->zoom), 1);
	gint64 *sample;
	int target, key;
	double x;

	if (self->drag != DRAG_NONE) {
		return GDK_EVENT_STOP;
	}
	limit_positions(self);
	g_variant_get(args, "(ii)", &target, &key);
	if (target != KEY_MARKER && self->anchor == self->edge) {
		self->anchor = self->edge = self->marker;
	}
	sample = target == KEY_MARKER ? &self->marker
		: target == KEY_EDGE ? &self->edge : &self->anchor;
	switch (key) {
	case KEY_LEFT:
		*sample -= step;
		break;
	case KEY_RIGHT:
		*sample += step;
		break;
	case KEY_START:
		*sample = 0;
		break;
	case KEY_END:
		*sample = get_length(self);
		break;
	}
	*sample = limit(self, *sample);
	choose_tracks(self);
	gtk_widget_queue_draw(self->marker_layer);
	gtk_widget_queue_draw(self->selection_layer);
	positions_changed(self);
	describe(self);

	x = glame_wave_view_to_x(self, *sample);
	if (x < 0 || x >= get_width(self)) {
		scroll_by(self, x - get_width(self) / 2.0);
	}

	return GDK_EVENT_STOP;
}


/* The mouse and the touchpad.
 */

static gboolean is_near(GlameWaveView *self, gint64 sample, double x)
{
	return fabs(glame_wave_view_to_x(self, sample) - x) <= GRAB_DISTANCE;
}

static void update_cursor(GlameWaveView *self)
{
	gboolean near = is_near(self, self->marker, self->pointer_x);

	if (self->anchor != self->edge) {
		near = near || is_near(self, self->anchor, self->pointer_x)
			|| is_near(self, self->edge, self->pointer_x);
	}
	if (self->drag != DRAG_NONE) {
		near = near || self->dragged;
	}
	gtk_widget_set_cursor_from_name(self->wave, near ? "ew-resize" : NULL);
}

static void pointer_moved(GlameWaveView *self, double x, double y)
{
	self->pointer_x = x;
	update_cursor(self);
}

/* Outside, this is what the user sees at the edge. */
static gint64 get_sample_at(GlameWaveView *self, double x)
{
	x = CLAMP(x, 0, get_width(self));

	return limit(self, llround(glame_wave_view_to_sample(self, x)));
}

static void move_drag(GlameWaveView *self)
{
	const gint64 sample = get_sample_at(self, self->pointer_x);

	if (self->drag == DRAG_MARKER) {
		glame_wave_view_set_marker(self, sample);
	} else {
		set_selection(self, self->drag_anchor, sample);
	}
}

/* The edge pixels count as outside, because a window may end at the edge of the
 * screen. */
static gboolean scroll_drag(GtkWidget *widget, GdkFrameClock *clock,
			    gpointer data)
{
	GlameWaveView *self = GLAME_WAVE_VIEW(widget);
	const gint64 time = gdk_frame_clock_get_frame_time(clock);
	const double seconds = (double)(time - self->scroll_time)
		/ G_USEC_PER_SEC;
	const int last = get_width(self) - 1;
	double speed = 0;

	self->scroll_time = time;
	if (self->pointer_x <= 0) {
		speed = self->pointer_x * SCROLL_SPEED_UP - SCROLL_SPEED;
	} else if (self->pointer_x >= last) {
		speed = (self->pointer_x - last) * SCROLL_SPEED_UP
			+ SCROLL_SPEED;
	}
	if (speed != 0) {
		scroll_by(self, speed * seconds);
		move_drag(self);
	}

	return G_SOURCE_CONTINUE;
}

/* Now it is no click any more. Before, a second finger can still begin to
 * pinch, or one finger to scroll. */
static void start_drag(GlameWaveView *self, GtkGesture *gesture)
{
	GtkWidget *widget = GTK_WIDGET(self);

	self->dragged = TRUE;
	self->scroll_time = gdk_frame_clock_get_frame_time(
		gtk_widget_get_frame_clock(widget));
	self->scroll_tick = gtk_widget_add_tick_callback(widget, scroll_drag,
							 NULL, NULL);
	gtk_gesture_set_state(gesture, GTK_EVENT_SEQUENCE_CLAIMED);
}

static void stop_drag(GlameWaveView *self)
{
	if (self->scroll_tick) {
		gtk_widget_remove_tick_callback(GTK_WIDGET(self),
						self->scroll_tick);
		self->scroll_tick = 0;
	}
	self->drag = DRAG_NONE;
	update_cursor(self);
}

static void drag_begin(GlameWaveView *self, double x, double y,
		       GtkGesture *gesture)
{
	const GdkModifierType state
		= gtk_event_controller_get_current_event_state(
			GTK_EVENT_CONTROLLER(gesture));
	const gint64 sample = get_sample_at(self, x);
	const gint64 start = MIN(self->anchor, self->edge);
	const gint64 end = MAX(self->anchor, self->edge);

	gtk_widget_grab_focus(GTK_WIDGET(self));
	self->drag = DRAG_SELECTION;
	self->dragged = FALSE;
	self->drag_x = self->pointer_x = x;
	self->drag_anchor = sample;
	if (state & GDK_SHIFT_MASK) {
		self->drag_anchor = self->marker;
		start_drag(self, gesture);
		move_drag(self);
	} else if (is_near(self, self->marker, x)
		   && !(state & GDK_CONTROL_MASK)) {
		self->drag = DRAG_MARKER;
	} else if (start == end) {
		/* There is no edge to grab. */
	} else if (is_near(self, end, x)) {
		self->drag_anchor = start;
	} else if (is_near(self, start, x)) {
		self->drag_anchor = end;
	} else if (state & GDK_CONTROL_MASK) {
		/* Moves the edge that is nearer. */
		self->drag_anchor = sample - start < end - sample ? end : start;
		start_drag(self, gesture);
		move_drag(self);
	}
	choose_tracks(self);
}

static void drag_update(GlameWaveView *self, double offset_x, double offset_y,
			GtkGesture *gesture)
{
	if (self->drag == DRAG_NONE) {
		return;
	}
	self->pointer_x = self->drag_x + offset_x;
	if (!self->dragged) {
		if (!gtk_drag_check_threshold(GTK_WIDGET(self), 0, 0, offset_x,
					      0)) {
			return;
		}
		start_drag(self, gesture);
	}
	move_drag(self);
	update_cursor(self);
}

static void drag_end(GlameWaveView *self)
{
	if (self->drag == DRAG_NONE) {
		return;
	}
	if (!self->dragged) {
		glame_wave_view_set_marker(self,
					   get_sample_at(self, self->drag_x));
	}
	stop_drag(self);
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
	/* Before the drag ends, which would count as a click. */
	stop_drag(self);
	gtk_gesture_set_state(gesture, GTK_EVENT_SEQUENCE_CLAIMED);
	self->pinch_zoom = self->zoom;
	self->pinch_sample = glame_wave_view_to_sample(
		self, get_pinch_x(gesture));
}

static void pinch(GtkGesture *gesture, double scale, GlameWaveView *self)
{
	show_sample(self, get_width(self),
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

static double get_track_height(GlameWaveView *self)
{
	return MAX((gtk_widget_get_height(self->wave) - get_ruler_height(self))
		   / MAX(self->tracks->len, 1), MIN_TRACK_HEIGHT);
}

/* From the top of the view. */
static double get_track_top(GlameWaveView *self, guint i)
{
	return get_ruler_height(self) + i * get_track_height(self)
		- gtk_adjustment_get_value(
			self->adjustments[GTK_ORIENTATION_VERTICAL]);
}

static void measure_headers(GtkWidget *headers, GtkOrientation orientation,
			    int for_size, int *minimum, int *natural,
			    int *minimum_baseline, int *natural_baseline)
{
	GtkWidget *child = gtk_widget_get_first_child(headers);

	/* They are all alike. The tracks decide about the height. */
	*minimum = *natural = 0;
	if (child && orientation == GTK_ORIENTATION_HORIZONTAL) {
		gtk_widget_measure(child, orientation, -1, minimum, natural,
				   NULL, NULL);
	}
}

static void allocate_headers(GtkWidget *headers, int width, int height,
			     int baseline)
{
	GlameWaveView *self = GLAME_WAVE_VIEW(gtk_widget_get_parent(headers));
	guint i;

	for (i = 0; i < self->tracks->len; i++) {
		track_t *track = g_ptr_array_index(self->tracks, i);

		gtk_widget_size_allocate(track->header, &(GtkAllocation) {
			0, get_track_top(self, i) - get_ruler_height(self),
			width, get_track_height(self) - TRACK_GAP }, -1);
	}
}

static void measure(GtkWidget *widget, GtkOrientation orientation, int for_size,
		    int *minimum, int *natural, int *minimum_baseline,
		    int *natural_baseline)
{
	GlameWaveView *self = GLAME_WAVE_VIEW(widget);
	int headers;

	gtk_widget_measure(self->times, orientation, -1, minimum, natural, NULL,
			   NULL);
	gtk_widget_measure(self->headers, orientation, -1, &headers, NULL, NULL,
			   NULL);
	*minimum = MAX(*minimum, headers);
	*natural = MAX(*natural, headers);
	if (orientation == GTK_ORIENTATION_VERTICAL) {
		*minimum += get_ruler_height(self) + MIN_TRACK_HEIGHT;
		*natural += get_ruler_height(self)
			+ MAX(self->tracks->len, 1) * MIN_TRACK_HEIGHT;
	}
}

static void size_allocate(GtkWidget *widget, int width, int height,
			  int baseline)
{
	GlameWaveView *self = GLAME_WAVE_VIEW(widget);
	GtkAdjustment *vertical = self->adjustments[GTK_ORIENTATION_VERTICAL];
	GtkAllocation allocation;
	int needed = get_ruler_height(self)
		+ self->tracks->len * MIN_TRACK_HEIGHT;
	int top, left;

	limit_positions(self);
	gtk_widget_measure(self->times, GTK_ORIENTATION_VERTICAL, -1, &top,
			   NULL, NULL, NULL);
	gtk_widget_size_allocate(self->times, &(GtkAllocation) {
		0, 0, width, top }, -1);
	gtk_widget_measure(self->headers, GTK_ORIENTATION_HORIZONTAL, -1, &left,
			   NULL, NULL, NULL);
	height = MAX(height - top, 0);
	width = MAX(width - left, 0);
	allocation = (GtkAllocation) { left, top, width, height };
	gtk_widget_size_allocate(self->wave, &allocation, -1);
	gtk_widget_size_allocate(self->selection_layer, &allocation, -1);
	gtk_widget_size_allocate(self->marker_layer, &allocation, -1);

	show_sample(self, width, self->fit ? G_MAXDOUBLE : self->zoom,
		    glame_wave_view_to_sample(self, 0), 0);
	gtk_adjustment_configure(vertical, gtk_adjustment_get_value(vertical),
				 0, MAX(needed, height), height * 0.1,
				 height * 0.9, height);
	/* Last, because they scroll. */
	top += get_ruler_height(self);
	height = MAX(height - get_ruler_height(self), 0);
	gtk_widget_size_allocate(self->headers, &(GtkAllocation) {
		0, top, left, height }, -1);
}

static void scrolled(GlameWaveView *self)
{
	draw_all(self);
	gtk_widget_queue_allocate(self->headers);
}


/* Drawing.
 */

static void draw_rect(GtkSnapshot *snapshot, const GdkRGBA *color,
		      double x, double y, double width, double height)
{
	gtk_snapshot_append_color(snapshot, color,
		&GRAPHENE_RECT_INIT(x, y, width, height));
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
	const int width = get_width(self);
	const int height = gtk_widget_get_height(self->wave);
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
	const int width = get_width(self);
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
	const int width = get_width(self);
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
	const int width = get_width(self);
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
	const int width = get_width(track->view);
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

/* Leaves out the ruler. */
static void clip_tracks(GlameWaveView *self, GtkSnapshot *snapshot)
{
	const int ruler = get_ruler_height(self);

	gtk_snapshot_push_clip(snapshot, &GRAPHENE_RECT_INIT(
		0, ruler, get_width(self),
		MAX(gtk_widget_get_height(self->wave) - ruler, 0)));
}

static void draw_wave(GlameWaveView *self, GtkSnapshot *snapshot)
{
	const int height = gtk_widget_get_height(self->wave);
	const int ruler = get_ruler_height(self);
	const double track_height = get_track_height(self);
	double top;
	GdkRGBA color, faint;
	guint i;

	gtk_widget_get_color(self->wave, &color);
	faint = color;
	faint.alpha *= 0.15;

	draw_ruler(self, snapshot, ruler, &color, &faint);
	clip_tracks(self, snapshot);
	for (i = 0; i < self->tracks->len; i++) {
		top = get_track_top(self, i);
		if (top < height && top + track_height > ruler) {
			draw_track(g_ptr_array_index(self->tracks, i), snapshot,
				   top, track_height, &color, &faint);
		}
	}
	gtk_snapshot_pop(snapshot);
}

static void draw_selection(GlameWaveView *self, GtkSnapshot *snapshot)
{
	const double start = round(CLAMP(glame_wave_view_to_x(
		self, MIN(self->anchor, self->edge)), 0, get_width(self)));
	const double end = round(CLAMP(glame_wave_view_to_x(
		self, MAX(self->anchor, self->edge)), 0, get_width(self)));
	GdkRGBA color;
	guint i;

	if (start == end) {
		return;
	}
	gtk_widget_get_color(self->selection_layer, &color);
	clip_tracks(self, snapshot);
	for (i = 0; i < self->tracks->len; i++) {
		if (glame_wave_view_is_active(self, i)) {
			draw_rect(snapshot, &color, start,
				  get_track_top(self, i), end - start,
				  get_track_height(self) - TRACK_GAP + 1);
		}
	}
	gtk_snapshot_pop(snapshot);
}

static void draw_marker(GlameWaveView *self, GtkSnapshot *snapshot)
{
	const int width = get_width(self);
	const double x = round(glame_wave_view_to_x(self, self->marker));
	GdkRGBA color;

	if (x < 0 || x > width) {
		return;
	}
	gtk_widget_get_color(self->marker_layer, &color);
	/* At the end of the tracks, it would be just outside. */
	draw_rect(snapshot, &color, MIN(x, width - 1), 0, 1,
		  gtk_widget_get_height(self->marker_layer));
}


/* The tracks of the group.
 */

/* The keyboard can reach a track that is scrolled out of the view. */
static void header_focused(track_t *track)
{
	GlameWaveView *self = track->view;
	const double height = get_track_height(self);
	guint i;

	g_ptr_array_find(self->tracks, track, &i);
	gtk_adjustment_clamp_page(self->adjustments[GTK_ORIENTATION_VERTICAL],
				  i * height,
				  (i + 1) * height + get_ruler_height(self));
}

static void add_header(track_t *track)
{
	GtkEventController *focus = gtk_event_controller_focus_new();
	GtkWidget *toggle;
	guint i;

	track->header = g_object_new(GTK_TYPE_BOX, "accessible-role",
				     GTK_ACCESSIBLE_ROLE_GROUP, NULL);
	for (i = 0; i < G_N_ELEMENTS(toggles); i++) {
		toggle = gtk_toggle_button_new();
		gtk_button_set_icon_name(GTK_BUTTON(toggle), toggles[i].icon);
		gtk_widget_set_tooltip_text(toggle, _(toggles[i].name));
		gtk_accessible_update_property(GTK_ACCESSIBLE(toggle),
			GTK_ACCESSIBLE_PROPERTY_LABEL, _(toggles[i].name), -1);
		gtk_widget_set_valign(toggle, GTK_ALIGN_CENTER);
		gtk_widget_set_focus_on_click(toggle, FALSE);
		gtk_widget_add_css_class(toggle, "marked");
		gtk_box_append(GTK_BOX(track->header), toggle);
		track->toggles[i] = toggle;
	}
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(track->toggles[0]),
				     TRUE);
	/* The selection is only in active tracks. */
	g_signal_connect_swapped(track->toggles[0], "toggled",
				 G_CALLBACK(gtk_widget_queue_draw),
				 track->view->selection_layer);
	g_signal_connect_swapped(track->toggles[0], "toggled",
				 G_CALLBACK(choose_tracks), track->view);
	g_signal_connect_swapped(track->toggles[0], "toggled",
				 G_CALLBACK(positions_changed), track->view);
	g_signal_connect_swapped(focus, "enter", G_CALLBACK(header_focused),
				 track);
	gtk_widget_add_controller(track->header, focus);
	gtk_box_append(GTK_BOX(track->view->headers), track->header);
}

/* So that a screen reader tells which track the toggles are for. */
static void name_headers(GlameWaveView *self)
{
	guint i;

	for (i = 0; i < self->tracks->len; i++) {
		track_t *track = g_ptr_array_index(self->tracks, i);
		gpsm_item_t *gpsm = glame_item_get_gpsm(track->item);
		char *label = g_utf8_make_valid(
			gpsm ? gpsm_item_label(gpsm) : "", -1);
		char *name = g_strdup_printf(_("Track %u: %s"), i + 1, label);

		gtk_accessible_update_property(GTK_ACCESSIBLE(track->header),
			GTK_ACCESSIBLE_PROPERTY_LABEL, name, -1);
		g_free(name);
		g_free(label);
	}
}

/* Comes for every change of an item, also for a new place. */
static void item_changed(GlameWaveView *self)
{
	draw_all(self);
	positions_changed(self);
	gtk_widget_queue_allocate(GTK_WIDGET(self));
}

static track_t *new_track(GlameWaveView *self, GlameItem *item)
{
	gpsm_item_t *gpsm = glame_item_get_gpsm(item);
	track_t *track = g_new0(track_t, 1);

	track->view = self;
	track->item = item;
	add_header(track);
	g_signal_connect_swapped(item, "notify::size",
				 G_CALLBACK(item_changed), self);
	g_signal_connect_swapped(item, "notify::label",
				 G_CALLBACK(name_headers), self);
	if (gpsm && GPSM_ITEM_IS_SWFILE(gpsm)) {
		track->peaks = glame_peaks_new((gpsm_swfile_t *)gpsm);
		g_signal_connect_swapped(track->peaks, "changed",
					 G_CALLBACK(gtk_widget_queue_draw),
					 self->wave);
		track->sample_signals = glame_forward_new(
			gpsm_item_emitter(gpsm),
			GPSM_SIG_SWFILE_INSERT | GPSM_SIG_SWFILE_CUT,
			GLAME_FORWARD_3_ARGS, handle_samples, track);
	}

	return track;
}

static void free_track(gpointer data)
{
	track_t *track = data;

	g_signal_handlers_disconnect_by_data(track->item, track->view);
	g_object_unref(track->item);
	if (track->peaks) {
		g_signal_handlers_disconnect_by_data(track->peaks,
						     track->view->wave);
		g_object_unref(track->peaks);
		glame_forward_free(track->sample_signals);
	}
	gtk_box_remove(GTK_BOX(track->view->headers), track->header);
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
		track_t *track = new_track(self,
					   g_list_model_get_item(items, i));
		track_t *above = i > 0
			? g_ptr_array_index(self->tracks, i - 1) : NULL;

		g_ptr_array_insert(self->tracks, i, track);
		/* Its place decides which track the toggles are beside. */
		gtk_box_reorder_child_after(GTK_BOX(self->headers),
					    track->header,
					    above ? above->header : NULL);
	}
	name_headers(self);
	choose_tracks(self);
	draw_all(self);
	positions_changed(self);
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
				 G_CALLBACK(scrolled), self);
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
	g_clear_pointer(&self->wave, gtk_widget_unparent);
	g_clear_pointer(&self->selection_layer, gtk_widget_unparent);
	g_clear_pointer(&self->marker_layer, gtk_widget_unparent);
	g_clear_pointer(&self->headers, gtk_widget_unparent);
	g_clear_pointer(&self->times, gtk_widget_unparent);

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
	static const struct {
		guint key, keypad;
		key_step_t step;
	} keys[] = {
		{ GDK_KEY_Left, GDK_KEY_KP_Left, KEY_LEFT },
		{ GDK_KEY_Right, GDK_KEY_KP_Right, KEY_RIGHT },
		{ GDK_KEY_Home, GDK_KEY_KP_Home, KEY_START },
		{ GDK_KEY_End, GDK_KEY_KP_End, KEY_END },
	};
	/* The keys alone scroll, see default-accels. */
	static const GdkModifierType modifiers[] = {
		[KEY_MARKER] = GDK_CONTROL_MASK,
		[KEY_EDGE] = GDK_SHIFT_MASK,
		[KEY_ANCHOR] = GDK_CONTROL_MASK | GDK_SHIFT_MASK,
	};
	GObjectClass *object_class = G_OBJECT_CLASS(class);
	GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(class);
	guint i, j;

	object_class->set_property = set_property;
	object_class->get_property = get_property;
	object_class->dispose = glame_wave_view_dispose;
	object_class->finalize = glame_wave_view_finalize;
	widget_class->measure = measure;
	widget_class->size_allocate = size_allocate;

	g_object_class_override_property(object_class, PROP_HADJUSTMENT,
					 "hadjustment");
	g_object_class_override_property(object_class, PROP_VADJUSTMENT,
					 "vadjustment");
	g_object_class_override_property(object_class, PROP_HSCROLL_POLICY,
					 "hscroll-policy");
	g_object_class_override_property(object_class, PROP_VSCROLL_POLICY,
					 "vscroll-policy");

	changed_signal = g_signal_new("changed", GLAME_TYPE_WAVE_VIEW,
				      G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
				      G_TYPE_NONE, 0);

	gtk_widget_class_set_css_name(widget_class, "waveview");
	gtk_widget_class_set_accessible_role(widget_class,
					     GTK_ACCESSIBLE_ROLE_GROUP);
	for (i = 0; i < G_N_ELEMENTS(keys); i++) {
		for (j = 0; j < G_N_ELEMENTS(modifiers); j++) {
			gtk_widget_class_add_binding(widget_class, keys[i].key,
				modifiers[j], press_key, "(ii)", j,
				keys[i].step);
			gtk_widget_class_add_binding(widget_class,
				keys[i].keypad, modifiers[j], press_key,
				"(ii)", j, keys[i].step);
			glame_accel_bind(widget_class, GLAME_ACCEL_WAVE,
					 keys[i].key, modifiers[j], NULL);
		}
	}
}

static GtkWidget *add_time(GlameWaveView *self)
{
	GtkWidget *label = gtk_label_new(NULL);

	gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
	gtk_widget_add_css_class(label, "numeric");
	gtk_box_append(GTK_BOX(self->times), label);

	return label;
}

static void glame_wave_view_init(GlameWaveView *self)
{
	GtkWidget *widget = GTK_WIDGET(self);
	GtkEventController *motion = gtk_event_controller_motion_new();
	GtkEventController *wheel = gtk_event_controller_scroll_new(
		GTK_EVENT_CONTROLLER_SCROLL_VERTICAL);
	GtkGesture *zoom = gtk_gesture_zoom_new();
	GtkGesture *drag = gtk_gesture_drag_new();

	self->wave = add_layer(self, "wave", draw_wave);
	/* A label of the ruler can begin left of it. */
	gtk_widget_set_overflow(self->wave, GTK_OVERFLOW_HIDDEN);
	self->selection_layer = add_layer(self, "waveselection",
					  draw_selection);
	self->marker_layer = add_layer(self, "wavemarker", draw_marker);
	gtk_widget_set_can_target(self->selection_layer, FALSE);
	gtk_widget_set_can_target(self->marker_layer, FALSE);
	self->headers = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	gtk_widget_set_layout_manager(self->headers, gtk_custom_layout_new(
		NULL, measure_headers, allocate_headers));
	gtk_widget_set_overflow(self->headers, GTK_OVERFLOW_HIDDEN);
	gtk_widget_add_css_class(self->headers, "headers");
	gtk_widget_set_parent(self->headers, widget);
	self->times = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 24);
	gtk_widget_set_parent(self->times, widget);
	self->marker_label = add_time(self);
	self->selection_label = add_time(self);

	self->tracks = g_ptr_array_new_with_free_func(free_track);
	self->zoom = 1;
	self->fit = TRUE;

	g_signal_connect_swapped(motion, "enter", G_CALLBACK(pointer_moved),
				 self);
	g_signal_connect_swapped(motion, "motion", G_CALLBACK(pointer_moved),
				 self);
	gtk_widget_add_controller(self->wave, motion);
	g_signal_connect(wheel, "scroll", G_CALLBACK(scroll), self);
	gtk_widget_add_controller(self->wave, wheel);
	g_signal_connect(zoom, "begin", G_CALLBACK(pinch_begin), self);
	g_signal_connect(zoom, "scale-changed", G_CALLBACK(pinch), self);
	gtk_widget_add_controller(self->wave, GTK_EVENT_CONTROLLER(zoom));
	g_signal_connect_swapped(drag, "drag-begin", G_CALLBACK(drag_begin),
				 self);
	g_signal_connect_swapped(drag, "drag-update", G_CALLBACK(drag_update),
				 self);
	g_signal_connect_swapped(drag, "drag-end", G_CALLBACK(drag_end), self);
	/* Comes before "drag-end" if something else takes the pointer. */
	g_signal_connect_swapped(drag, "cancel", G_CALLBACK(stop_drag), self);
	gtk_widget_add_controller(self->wave, GTK_EVENT_CONTROLLER(drag));

	gtk_accessible_update_property(GTK_ACCESSIBLE(self),
				       GTK_ACCESSIBLE_PROPERTY_LABEL,
				       _("Waveform"), -1);
	gtk_widget_set_focusable(widget, TRUE);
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
