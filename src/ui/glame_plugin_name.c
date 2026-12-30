/*
 * glame_plugin_name.c - the dialog for the name and the category of a plugin
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <string.h>
#include <glib/gi18n.h>
#include "glame_help.h"
#include "glame_plugin_name.h"
#include "glmid.h"

/* In bytes. The engine cuts off the rest. */
#define MAX_NAME 31

struct _GlamePluginName {
	AdwDialog parent_instance;

	GtkEditable *name;
	GtkEditable *category;
	GtkLabel *error;
	GtkButton *apply;
};

G_DEFINE_FINAL_TYPE(GlamePluginName, glame_plugin_name, ADW_TYPE_DIALOG)

static guint applied_signal;

static void set_error(GlamePluginName *self, const char *text)
{
	gtk_label_set_text(self->error, text ? text : "");
	gtk_widget_set_visible(GTK_WIDGET(self->error), text != NULL);
	if (text) {
		gtk_widget_add_css_class(GTK_WIDGET(self->name), "error");
	} else {
		gtk_widget_remove_css_class(GTK_WIDGET(self->name), "error");
	}
	gtk_accessible_update_state(GTK_ACCESSIBLE(self->name),
				    GTK_ACCESSIBLE_STATE_INVALID, text
				    ? GTK_ACCESSIBLE_INVALID_TRUE
				    : GTK_ACCESSIBLE_INVALID_FALSE, -1);
}

void glame_plugin_name_show_error(GlamePluginName *self, const char *text)
{
	set_error(self, text);
	gtk_widget_set_sensitive(GTK_WIDGET(self->apply), FALSE);
	gtk_widget_grab_focus(GTK_WIDGET(self->name));
}

static void name_changed(GlamePluginName *self)
{
	const char *name = glame_plugin_name_get_name(self);
	gboolean is_long = strlen(name) > MAX_NAME;

	gtk_widget_set_sensitive(GTK_WIDGET(self->apply), *name && !is_long);
	set_error(self, is_long ? _("This name is too long.") : NULL);
}

static void apply_clicked(GlamePluginName *self)
{
	g_signal_emit(self, applied_signal, 0);
}

const char *glame_plugin_name_get_name(GlamePluginName *self)
{
	return gtk_editable_get_text(self->name);
}

const char *glame_plugin_name_category(GlamePluginName *self)
{
	return gtk_editable_get_text(self->category);
}

static void glame_plugin_name_class_init(GlamePluginNameClass *class)
{
	GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(class);

	applied_signal = g_signal_new("applied", GLAME_TYPE_PLUGIN_NAME,
				      G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
				      G_TYPE_NONE, 0);

	gtk_widget_class_set_template_from_resource(widget_class,
		"/io/github/malespiaut/Glame/glame_plugin_name.ui");
	gtk_widget_class_bind_template_child(widget_class, GlamePluginName,
					     name);
	gtk_widget_class_bind_template_child(widget_class, GlamePluginName,
					     category);
	gtk_widget_class_bind_template_child(widget_class, GlamePluginName,
					     error);
	gtk_widget_class_bind_template_child(widget_class, GlamePluginName,
					     apply);
	gtk_widget_class_bind_template_callback(widget_class, name_changed);
	gtk_widget_class_bind_template_callback(widget_class, apply_clicked);
	gtk_widget_class_bind_template_callback(widget_class,
						adw_dialog_close);
	glame_help_bind(widget_class, "The Filternetwork Editor");
}

static void glame_plugin_name_init(GlamePluginName *self)
{
	gtk_widget_init_template(GTK_WIDGET(self));
}

static void set_text(GtkEditable *entry, const char *text)
{
	char *valid = g_utf8_make_valid(text, -1);

	gtk_editable_set_text(entry, valid);
	g_free(valid);
}

GlamePluginName *glame_plugin_name_new(const char *title, const char *apply,
				       filter_t *net)
{
	GlamePluginName *self = g_object_new(GLAME_TYPE_PLUGIN_NAME,
					     "title", title, NULL);
	const char *name = filter_get_property(net, NETWORK_NAME);
	const char *category = filter_get_property(net, NETWORK_CATEGORY);

	if (!name) {
		name = filter_name(net);
	}
	gtk_button_set_label(self->apply, apply);
	set_text(self->name, name ? name : _("unnamed"));
	set_text(self->category, category ? category : _("Custom"));

	return self;
}
