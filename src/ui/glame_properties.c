/*
 * glame_properties.c - the dialog for the properties of a group or track
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <string.h>
#include <glib/gi18n.h>
#include "filter.h"
#include "glame_entry_error.h"
#include "glame_help.h"
#include "glame_properties.h"

#define MAX_SAMPLERATE 768000

struct _GlameProperties {
	AdwDialog parent_instance;

	AdwEntryRow *name;
	AdwSpinRow *samplerate;
	GtkWidget *position_row;
	GtkScale *position;
	GtkLabel *error;
	GtkWidget *apply;

	GlameItem *item;
	double old_samplerate;		/* as the widgets show them */
	double old_position;
};

G_DEFINE_FINAL_TYPE(GlameProperties, glame_properties, ADW_TYPE_DIALOG)

/* Returns why the item cannot have this name, or NULL if it can. */
static const char *refusal(GlameItem *item, const char *name)
{
	if (glame_item_accepts_label(item, name)) {
		return NULL;
	}
	if (!glame_item_get_gpsm(item)) {
		return _("This item no longer exists.");
	}
	if (!name[strspn(name, " \t\n\v\f\r")]) {
		return _("The name cannot be empty.");
	}

	return _("GLAME uses this name itself.");
}

static void name_changed(GlameProperties *self)
{
	const char *text;

	/* While the template is built, there is no item. */
	if (!self->item) {
		return;
	}
	text = refusal(self->item,
		       gtk_editable_get_text(GTK_EDITABLE(self->name)));
	gtk_widget_set_sensitive(self->apply, !text);
	glame_entry_set_error(GTK_WIDGET(self->name), self->error, text);
}

/* Writes only what the user changed: the widgets round the values. */
static void apply_to_track(GlameProperties *self, gpsm_swfile_t *track)
{
	double samplerate, position;

	adw_spin_row_update(self->samplerate);
	samplerate = adw_spin_row_get_value(self->samplerate);
	position = gtk_range_get_value(GTK_RANGE(self->position));
	if (samplerate == self->old_samplerate
	    && position == self->old_position) {
		return;
	}
	gpsm_swfile_set(track,
			samplerate == self->old_samplerate
			? gpsm_swfile_samplerate(track) : samplerate,
			position == self->old_position
			? gpsm_swfile_position(track) : position);
}

static void apply_clicked(GlameProperties *self)
{
	gpsm_item_t *gpsm = glame_item_get_gpsm(self->item);

	/* Not if a script destroyed the item meanwhile. */
	if (gpsm) {
		glame_item_set_label(self->item,
			gtk_editable_get_text(GTK_EDITABLE(self->name)));
		if (GPSM_ITEM_IS_SWFILE(gpsm)) {
			apply_to_track(self, (gpsm_swfile_t *)gpsm);
		}
	}
	adw_dialog_close(ADW_DIALOG(self));
}

static void cancel_clicked(GlameProperties *self)
{
	adw_dialog_close(ADW_DIALOG(self));
}

static void show_track(GlameProperties *self, gpsm_swfile_t *track)
{
	GtkAdjustment *adjustment = adw_spin_row_get_adjustment(
		self->samplerate);
	int samplerate = gpsm_swfile_samplerate(track);

	gtk_adjustment_configure(adjustment, samplerate, MIN(samplerate, 1),
				 MAX(samplerate, MAX_SAMPLERATE), 100, 1000, 0);
	gtk_range_set_value(GTK_RANGE(self->position),
			    gpsm_swfile_position(track));
	self->old_samplerate = adw_spin_row_get_value(self->samplerate);
	self->old_position = gtk_range_get_value(GTK_RANGE(self->position));
}

static void glame_properties_dispose(GObject *object)
{
	g_clear_object(&GLAME_PROPERTIES(object)->item);

	G_OBJECT_CLASS(glame_properties_parent_class)->dispose(object);
}

static void glame_properties_class_init(GlamePropertiesClass *class)
{
	GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(class);

	G_OBJECT_CLASS(class)->dispose = glame_properties_dispose;

	gtk_widget_class_set_template_from_resource(widget_class,
		"/io/github/malespiaut/Glame/glame_properties.ui");
	gtk_widget_class_bind_template_child(widget_class, GlameProperties,
					     name);
	gtk_widget_class_bind_template_child(widget_class, GlameProperties,
					     samplerate);
	gtk_widget_class_bind_template_child(widget_class, GlameProperties,
					     position_row);
	gtk_widget_class_bind_template_child(widget_class, GlameProperties,
					     position);
	gtk_widget_class_bind_template_child(widget_class, GlameProperties,
					     error);
	gtk_widget_class_bind_template_child(widget_class, GlameProperties,
					     apply);
	gtk_widget_class_bind_template_callback(widget_class, name_changed);
	gtk_widget_class_bind_template_callback(widget_class, apply_clicked);
	gtk_widget_class_bind_template_callback(widget_class, cancel_clicked);
	glame_help_bind(widget_class, "The Main Window");
}

static void glame_properties_init(GlameProperties *self)
{
	gtk_widget_init_template(GTK_WIDGET(self));

	gtk_range_set_range(GTK_RANGE(self->position), -G_PI, G_PI);
	gtk_range_set_increments(GTK_RANGE(self->position), G_PI / 16,
				 G_PI / 4);
	gtk_scale_add_mark(self->position, FILTER_PIPEPOS_LEFT, GTK_POS_BOTTOM,
			   _("Left"));
	gtk_scale_add_mark(self->position, FILTER_PIPEPOS_CENTRE,
			   GTK_POS_BOTTOM, _("Center"));
	gtk_scale_add_mark(self->position, FILTER_PIPEPOS_RIGHT,
			   GTK_POS_BOTTOM, _("Right"));
}

GlameProperties *glame_properties_new(GlameItem *item)
{
	GlameProperties *self = g_object_new(GLAME_TYPE_PROPERTIES, NULL);
	gpsm_item_t *gpsm = glame_item_get_gpsm(item);

	self->item = g_object_ref(item);
	gtk_editable_set_text(GTK_EDITABLE(self->name), gpsm_item_label(gpsm));
	if (GPSM_ITEM_IS_SWFILE(gpsm)) {
		show_track(self, (gpsm_swfile_t *)gpsm);
		adw_dialog_set_title(ADW_DIALOG(self), _("Track Properties"));
	} else {
		gtk_widget_set_visible(GTK_WIDGET(self->samplerate), FALSE);
		gtk_widget_set_visible(self->position_row, FALSE);
		adw_dialog_set_title(ADW_DIALOG(self), _("Group Properties"));
	}

	return self;
}
