/*
 * glame_redirect.c - the dialog that adds a port or a parameter to a network
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <glib/gi18n.h>
#include "glame_help.h"
#include "glame_network_dialogs.h"
#include "glame_network_node.h"
#include "glame_param.h"
#include "glame_redirect.h"

struct _GlameRedirect {
	AdwDialog parent_instance;

	AdwComboRow *params;
	GtkEditable *name;
	GtkLabel *error;
	GtkWidget *apply;
	GtkWidget *all;

	filter_t *filter;	/* NULL once closed */
	char *port;		/* the label, or NULL for a parameter */
	GPtrArray *labels;	/* of the parameters, in any encoding */
};

G_DEFINE_FINAL_TYPE(GlameRedirect, glame_redirect, ADW_TYPE_DIALOG)

static void show_error(GlameRedirect *self, const char *text)
{
	gtk_label_set_text(self->error, text ? text : "");
	gtk_widget_set_visible(GTK_WIDGET(self->error), text != NULL);
}

/* The network can lose the node, but keep it alive. */
static gboolean is_in_network(GlameRedirect *self)
{
	return self->filter && FILTER_IS_PART_OF_NETWORK(self->filter);
}

static gboolean is_in_use(GlameRedirect *self, const char *name)
{
	filter_t *net = self->filter->net;

	return self->port
		? filterportdb_get_port(filter_portdb(net), name) != NULL
		: filterparamdb_get_param(filter_paramdb(net), name) != NULL;
}

static void name_changed(GlameRedirect *self)
{
	const char *name = gtk_editable_get_text(self->name);
	gboolean in_use;

	if (!is_in_network(self)) {
		return;
	}
	in_use = is_in_use(self, name);
	gtk_widget_set_sensitive(self->apply, *name && !in_use);
	show_error(self, in_use ? _("The network already has this name.")
		   : NULL);
	if (in_use) {
		gtk_widget_add_css_class(GTK_WIDGET(self->name), "error");
	} else {
		gtk_widget_remove_css_class(GTK_WIDGET(self->name), "error");
	}
	gtk_accessible_update_state(GTK_ACCESSIBLE(self->name),
				    GTK_ACCESSIBLE_STATE_INVALID, in_use
				    ? GTK_ACCESSIBLE_INVALID_TRUE
				    : GTK_ACCESSIBLE_INVALID_FALSE, -1);
}

static void set_name(GlameRedirect *self, const char *name)
{
	char *valid = g_utf8_make_valid(name, -1);

	gtk_editable_set_text(self->name, valid);
	g_free(valid);
	name_changed(self);
}

static void param_selected(GlameRedirect *self)
{
	guint i = adw_combo_row_get_selected(self->params);

	/* None, while the list is built. */
	if (self->labels && i < self->labels->len) {
		set_name(self, g_ptr_array_index(self->labels, i));
	}
}

static gboolean redirect_port(GlameRedirect *self, const char *name)
{
	filter_port_t *port = filterportdb_get_port(
		filter_portdb(self->filter), self->port);
	filter_portdb_t *ports = filter_portdb(self->filter->net);
	const char *description;
	filter_port_t *external;

	if (!port) {
		return FALSE;
	}
	description = filterport_get_property(port, FILTERPORT_DESCRIPTION);
	external = filterportdb_add_port(ports, name, filterport_type(port),
					 port->flags, FILTERPORT_DESCRIPTION,
					 description ? description : name,
					 FILTERPORT_END);
	if (external && filterport_redirect(external, port) == -1) {
		filterport_delete(external);
		return FALSE;
	}

	return external != NULL;
}

static gboolean redirect_param(GlameRedirect *self, const char *label,
			       const char *name)
{
	filter_param_t *param = filterparamdb_get_param(
		filter_paramdb(self->filter), label);
	const char *description = param
		? filterparam_get_property(param, FILTERPARAM_DESCRIPTION)
		: NULL;

	return filterparam_export(param, self->filter->net, name,
				  description ? description : name) != NULL;
}

static void apply_clicked(GlameRedirect *self)
{
	const char *name = gtk_editable_get_text(self->name);
	gboolean done;

	if (!is_in_network(self)) {
		adw_dialog_close(ADW_DIALOG(self));
		return;
	}
	if (self->port) {
		done = redirect_port(self, name);
	} else {
		done = redirect_param(self, g_ptr_array_index(
			self->labels,
			adw_combo_row_get_selected(self->params)), name);
	}
	if (!done) {
		show_error(self, _("The network cannot be changed."));
		return;
	}
	adw_dialog_close(ADW_DIALOG(self));
}

/* Each parameter keeps its name. Stays open if one cannot. */
static void all_clicked(GlameRedirect *self)
{
	GString *failed = g_string_new(NULL);
	guint i;

	for (i = 0; is_in_network(self) && i < self->labels->len; i++) {
		const char *label = g_ptr_array_index(self->labels, i);

		if (!redirect_param(self, label, label)) {
			g_string_append(failed, failed->len ? ", " : "");
			glame_network_append_text(failed, label);
		}
	}
	if (failed->len > 0) {
		char *text = g_strdup_printf(
			_("The network already has these names: %s"),
			failed->str);

		name_changed(self);
		show_error(self, text);
		g_free(text);
	} else {
		adw_dialog_close(ADW_DIALOG(self));
	}
	g_string_free(failed, TRUE);
}


/* Life cycle.
 */

static void glame_redirect_closed(AdwDialog *dialog)
{
	GLAME_REDIRECT(dialog)->filter = NULL;
}

static void glame_redirect_finalize(GObject *object)
{
	GlameRedirect *self = GLAME_REDIRECT(object);

	g_free(self->port);
	g_clear_pointer(&self->labels, g_ptr_array_unref);

	G_OBJECT_CLASS(glame_redirect_parent_class)->finalize(object);
}

static void glame_redirect_class_init(GlameRedirectClass *class)
{
	GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(class);

	G_OBJECT_CLASS(class)->finalize = glame_redirect_finalize;
	ADW_DIALOG_CLASS(class)->closed = glame_redirect_closed;

	gtk_widget_class_set_template_from_resource(widget_class,
		"/io/github/malespiaut/Glame/glame_redirect.ui");
	gtk_widget_class_bind_template_child(widget_class, GlameRedirect,
					     params);
	gtk_widget_class_bind_template_child(widget_class, GlameRedirect,
					     name);
	gtk_widget_class_bind_template_child(widget_class, GlameRedirect,
					     error);
	gtk_widget_class_bind_template_child(widget_class, GlameRedirect,
					     apply);
	gtk_widget_class_bind_template_child(widget_class, GlameRedirect, all);
	gtk_widget_class_bind_template_callback(widget_class, param_selected);
	gtk_widget_class_bind_template_callback(widget_class, name_changed);
	gtk_widget_class_bind_template_callback(widget_class, apply_clicked);
	gtk_widget_class_bind_template_callback(widget_class, all_clicked);
	gtk_widget_class_bind_template_callback(widget_class,
						adw_dialog_close);
	glame_help_bind(widget_class, "The Filternetwork Editor");
}

static void glame_redirect_init(GlameRedirect *self)
{
	gtk_widget_init_template(GTK_WIDGET(self));
}

static GlameRedirect *new_dialog(filter_t *filter, const char *title)
{
	GlameRedirect *self = g_object_new(GLAME_TYPE_REDIRECT,
					   "title", title, NULL);

	self->filter = filter;
	glame_dialog_close_at(ADW_DIALOG(self), filter_emitter(filter),
			      GLSIG_FILTER_DELETED);

	return self;
}

GlameRedirect *glame_redirect_new_port(filter_port_t *port)
{
	filter_t *filter = filterport_filter(port);
	GlameRedirect *self = new_dialog(filter, _("Redirect Port"));
	char *name = g_strdup_printf("%s_%s", filter_name(filter),
				     filterport_label(port));

	gtk_widget_set_visible(GTK_WIDGET(self->params), FALSE);
	gtk_widget_set_visible(self->all, FALSE);
	self->port = g_strdup(filterport_label(port));
	set_name(self, name);
	g_free(name);

	return self;
}

GlameRedirect *glame_redirect_new_param(filter_t *filter)
{
	GlameRedirect *self = new_dialog(filter, _("Redirect Parameter"));
	GtkStringList *list = gtk_string_list_new(NULL);
	filter_param_t *param;

	self->labels = g_ptr_array_new_with_free_func(g_free);
	filterparamdb_foreach_param(filter_paramdb(filter), param) {
		const char *label = filterparam_label(param);

		if (glame_param_is_editable(param)) {
			g_ptr_array_add(self->labels, g_strdup(label));
			gtk_string_list_take(list,
					     g_utf8_make_valid(label, -1));
		}
	}
	gtk_widget_set_visible(self->all, self->labels->len > 1);
	adw_combo_row_set_model(self->params, G_LIST_MODEL(list));
	g_object_unref(list);
	param_selected(self);

	return self;
}
