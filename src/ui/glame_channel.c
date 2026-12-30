/*
 * glame_channel.c - the controls of the mixer for one track
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <math.h>
#include <glib/gi18n.h>
#include "filter.h"
#include "glame_channel.h"

typedef enum {
	LEVEL,
	POSITION,
	LOW_GAIN,		/* the equalizer, from here on */
	LOW_FREQ,
	MID_GAIN,
	MID_FREQ,
	HIGH_GAIN,
	HIGH_FREQ,
	NR_VALUES
} value_t;

typedef enum {
	UNIT_DB,
	UNIT_HZ,
	UNIT_ANGLE
} unit_t;

static const struct {
	const char *title;
	double lower, upper, start, step, page;
	unit_t unit;
} values[NR_VALUES] = {
	{ N_("Level"), -80, 20, 0, 1, 4, UNIT_DB },
	{ N_("Stereo Position"), -G_PI, G_PI, 0, G_PI / 8, G_PI / 2,
	  UNIT_ANGLE },
	{ N_("Low Gain"), -20, 20, 0, 1, 4, UNIT_DB },
	{ N_("Low Frequency"), 50, 500, 100, 10, 50, UNIT_HZ },
	{ N_("Middle Gain"), -20, 20, 0, 1, 4, UNIT_DB },
	{ N_("Middle Frequency"), 400, 4000, 1000, 50, 250, UNIT_HZ },
	{ N_("High Gain"), -20, 20, 0, 1, 4, UNIT_DB },
	{ N_("High Frequency"), 4000, 15000, 8000, 100, 1000, UNIT_HZ }
};

struct _GlameChannel {
	AdwPreferencesGroup parent_instance;

	GtkAdjustment *values[NR_VALUES];
	double start[NR_VALUES];
	GtkToggleButton *solo;
	GtkToggleButton *mute;
};

G_DEFINE_FINAL_TYPE(GlameChannel, glame_channel, ADW_TYPE_PREFERENCES_GROUP)

static guint changed_signal;

static void changed(GlameChannel *self)
{
	g_signal_emit(self, changed_signal, 0);
}


/* Sliders.
 */

static char *format_db(GtkScale *scale, double value, gpointer data)
{
	return g_strdup_printf(_("%.0f dB"), value);
}

static char *format_hz(GtkScale *scale, double value, gpointer data)
{
	return g_strdup_printf(_("%.0f Hz"), value);
}

static void set_unit(GtkScale *scale, unit_t unit)
{
	if (unit == UNIT_ANGLE) {
		gtk_scale_add_mark(scale, FILTER_PIPEPOS_LEFT, GTK_POS_BOTTOM,
				   _("Left"));
		gtk_scale_add_mark(scale, FILTER_PIPEPOS_CENTRE,
				   GTK_POS_BOTTOM, _("Center"));
		gtk_scale_add_mark(scale, FILTER_PIPEPOS_RIGHT,
				   GTK_POS_BOTTOM, _("Right"));
		return;
	}
	gtk_scale_set_digits(scale, 0);
	gtk_scale_set_draw_value(scale, TRUE);
	gtk_scale_set_value_pos(scale, GTK_POS_LEFT);
	gtk_scale_set_format_value_func(scale, unit == UNIT_DB
					? format_db : format_hz, NULL, NULL);
}

static GtkWidget *new_row(GlameChannel *self, value_t nr)
{
	GtkWidget *row = adw_action_row_new();
	GtkWidget *scale = gtk_scale_new(GTK_ORIENTATION_HORIZONTAL,
					 self->values[nr]);

	adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row),
				      _(values[nr].title));
	gtk_scale_set_has_origin(GTK_SCALE(scale), FALSE);
	gtk_widget_set_size_request(scale, 260, -1);
	gtk_widget_set_valign(scale, GTK_ALIGN_CENTER);
	gtk_accessible_update_property(GTK_ACCESSIBLE(scale),
				       GTK_ACCESSIBLE_PROPERTY_LABEL,
				       _(values[nr].title), -1);
	set_unit(GTK_SCALE(scale), values[nr].unit);
	adw_action_row_add_suffix(ADW_ACTION_ROW(row), scale);

	return row;
}

/* The equalizer cannot process high frequencies if the samplerate is low. */
static void add_value(GlameChannel *self, value_t nr, int rate, double start)
{
	double upper = values[nr].upper;
	double lower;

	if (values[nr].unit == UNIT_HZ) {
		upper = MIN(upper, floor(GPSMOP_MAX_BAND_FREQ * rate));
	}
	lower = MIN(values[nr].lower, upper);
	self->start[nr] = CLAMP(start, lower, upper);
	self->values[nr] = gtk_adjustment_new(self->start[nr], lower, upper,
					      values[nr].step, values[nr].page,
					      0.0);
	g_signal_connect_object(self->values[nr], "value-changed",
				G_CALLBACK(changed), self, G_CONNECT_SWAPPED);
}


/* The buttons in the header.
 */

static void reset_clicked(GlameChannel *self)
{
	int i;

	for (i = 0; i < NR_VALUES; i++) {
		gtk_adjustment_set_value(self->values[i], self->start[i]);
	}
	gtk_toggle_button_set_active(self->solo, FALSE);
	gtk_toggle_button_set_active(self->mute, FALSE);
}

static GtkToggleButton *add_toggle(GlameChannel *self, GtkBox *box,
				   const char *label)
{
	GtkWidget *button = gtk_toggle_button_new_with_label(label);

	g_signal_connect_object(button, "toggled", G_CALLBACK(changed), self,
				G_CONNECT_SWAPPED);
	gtk_widget_add_css_class(button, "marked");
	gtk_box_append(box, button);

	return GTK_TOGGLE_BUTTON(button);
}

static void glame_channel_class_init(GlameChannelClass *class)
{
	changed_signal = g_signal_new("changed", GLAME_TYPE_CHANNEL,
				      G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
				      G_TYPE_NONE, 0);
}

static void glame_channel_init(GlameChannel *self)
{
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	GtkWidget *reset = gtk_button_new_with_label(_("Reset"));

	self->solo = add_toggle(self, GTK_BOX(box), _("Solo"));
	self->mute = add_toggle(self, GTK_BOX(box), _("Mute"));
	g_signal_connect_object(reset, "clicked", G_CALLBACK(reset_clicked),
				self, G_CONNECT_SWAPPED);
	gtk_box_append(GTK_BOX(box), reset);
	gtk_widget_set_valign(box, GTK_ALIGN_CENTER);
	adw_preferences_group_set_header_suffix(ADW_PREFERENCES_GROUP(self),
						box);
}

GlameChannel *glame_channel_new(gpsm_swfile_t *track)
{
	GlameChannel *self = g_object_new(GLAME_TYPE_CHANNEL, NULL);
	AdwPreferencesGroup *group = ADW_PREFERENCES_GROUP(self);
	char *title = g_markup_escape_text(gpsm_item_label(track), -1);
	AdwExpanderRow *equalizer;
	int i;

	adw_preferences_group_set_title(group, title);
	g_free(title);
	for (i = 0; i < NR_VALUES; i++) {
		add_value(self, i, gpsm_swfile_samplerate(track),
			  i == POSITION ? gpsm_swfile_position(track)
					: values[i].start);
	}
	adw_preferences_group_add(group, new_row(self, LEVEL));
	adw_preferences_group_add(group, new_row(self, POSITION));
	if (!gpsmop_has_equalizer()) {
		return self;
	}
	equalizer = ADW_EXPANDER_ROW(adw_expander_row_new());
	adw_preferences_row_set_title(ADW_PREFERENCES_ROW(equalizer),
				      _("Equalizer"));
	for (i = LOW_GAIN; i < NR_VALUES; i++) {
		adw_expander_row_add_row(equalizer, new_row(self, i));
	}
	adw_preferences_group_add(group, GTK_WIDGET(equalizer));

	return self;
}

static double get_value(GlameChannel *self, value_t nr)
{
	return gtk_adjustment_get_value(self->values[nr]);
}

gpsmop_channel_t glame_channel_get(GlameChannel *self)
{
	return (gpsmop_channel_t){
		.gain = get_value(self, LEVEL),
		.position = get_value(self, POSITION),
		.low = { get_value(self, LOW_FREQ), get_value(self, LOW_GAIN) },
		.mid = { get_value(self, MID_FREQ), get_value(self, MID_GAIN) },
		.high = { get_value(self, HIGH_FREQ),
			  get_value(self, HIGH_GAIN) }
	};
}

gboolean glame_channel_is_solo(GlameChannel *self)
{
	return gtk_toggle_button_get_active(self->solo);
}

gboolean glame_channel_is_mute(GlameChannel *self)
{
	return gtk_toggle_button_get_active(self->mute);
}
