/*
 * glame_network_dialogs.c - dialogs of the network editor
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <glib/gi18n.h>
#include "glame_forward.h"
#include "glame_network_dialogs.h"
#include "glame_network_node.h"
#include "glame_param.h"

/* From a dialog to a GPtrArray with its glame_forward_t. */
#define FORWARDS_KEY "glame-forwards"


/* What all dialogs share.
 */

static void add_forward(AdwDialog *dialog, glsig_emitter_t *emitter,
			long sigmask, glsig_callb_t *handler, void *data)
{
	GPtrArray *forwards = g_object_get_data(G_OBJECT(dialog),
						FORWARDS_KEY);

	if (!forwards) {
		forwards = g_ptr_array_new_with_free_func(
			(GDestroyNotify)glame_forward_free);
		g_object_set_data_full(G_OBJECT(dialog), FORWARDS_KEY,
				       forwards,
				       (GDestroyNotify)g_ptr_array_unref);
	}
	g_ptr_array_add(forwards, glame_forward_new(emitter, sigmask,
						    GLAME_FORWARD_1_ARG,
						    handler, data));
}

static void deleted_signal(glsig_handler_t *handler, long sig, va_list va)
{
	AdwDialog *dialog = glsig_handler_private(handler);

	g_object_set_data(G_OBJECT(dialog), FORWARDS_KEY, NULL);
	adw_dialog_force_close(dialog);
}

void glame_dialog_close_at(AdwDialog *dialog, glsig_emitter_t *emitter,
			   long deleted)
{
	add_forward(dialog, emitter, deleted, deleted_signal, dialog);
}

/* The page of a dialog that is not about one filter. */
#define EDITOR_PAGE "The Filternetwork Editor"

/* F1 opens the page of the manual. The window gets no keys meanwhile. */
static AdwDialog *new_dialog(const char *title, GtkWidget *content,
			     const char *page)
{
	GtkEventController *keys = gtk_shortcut_controller_new();
	AdwDialog *dialog = adw_dialog_new();
	GtkWidget *view = adw_toolbar_view_new();
	char *valid = g_utf8_make_valid(title, -1);

	adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(view),
				     adw_header_bar_new());
	adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(view), content);
	adw_dialog_set_child(dialog, view);
	adw_dialog_set_title(dialog, valid);
	adw_dialog_set_content_width(dialog, 480);
	g_free(valid);

	gtk_shortcut_controller_add_shortcut(
		GTK_SHORTCUT_CONTROLLER(keys),
		gtk_shortcut_new_with_arguments(
			gtk_keyval_trigger_new(GDK_KEY_F1, 0),
			gtk_named_action_new("help.open"), "s", page));
	gtk_widget_add_controller(GTK_WIDGET(dialog), keys);

	return dialog;
}

const char *glame_filter_help(filter_t *filter)
{
	const char *page = filter->plugin
		? plugin_query(filter->plugin, PLUGIN_GUI_HELP_PATH) : NULL;

	return page ? page : "Plugin Collection";
}

static void add_help_button(AdwDialog *dialog, const char *page)
{
	GtkWidget *bar = gtk_action_bar_new();
	GtkWidget *button = gtk_button_new_with_mnemonic(_("_Help"));

	gtk_actionable_set_action_name(GTK_ACTIONABLE(button), "help.open");
	gtk_actionable_set_action_target(GTK_ACTIONABLE(button), "s", page);
	gtk_action_bar_pack_end(GTK_ACTION_BAR(bar), button);
	adw_toolbar_view_add_bottom_bar(
		ADW_TOOLBAR_VIEW(adw_dialog_get_child(dialog)), bar);
}

void glame_show_error(GtkWidget *parent, const char *text)
{
	AdwDialog *dialog = adw_alert_dialog_new(NULL, text);

	adw_alert_dialog_add_response(ADW_ALERT_DIALOG(dialog), "close",
				      _("_Close"));
	adw_dialog_present(dialog, parent);
}


/* The parameters of filters and pipes.
 */

static gboolean has_param(filter_t *filter, filter_param_t *wanted)
{
	filter_param_t *param;

	filterparamdb_foreach_param(filter_paramdb(filter), param) {
		if (param == wanted) {
			return TRUE;
		}
	}

	return FALSE;
}

/* The first filter sends this, also for the parameters of its pipes. */
static void linked_signal(glsig_handler_t *handler, long sig, va_list va)
{
	GPtrArray *filters = glsig_handler_private(handler);
	filter_param_t *param;
	guint i;

	GLSIGH_GETARGS1(va, param);
	if (!has_param(g_ptr_array_index(filters, 0), param)) {
		return;
	}
	for (i = 1; i < filters->len; i++) {
		filter_paramdb_t *db = filter_paramdb(
			(filter_t *)g_ptr_array_index(filters, i));
		filter_param_t *dest = filterparamdb_get_param(
			db, filterparam_label(param));

		/* The nodes of a network plugin can differ. */
		if (dest && filterparam_type(dest) == filterparam_type(param)) {
			glame_param_copy(dest, param);
		}
	}
}

static gboolean have_same_type(GPtrArray *filters)
{
	plugin_t *plugin = ((filter_t *)g_ptr_array_index(filters, 0))->plugin;
	guint i;

	for (i = 0; i < filters->len; i++) {
		filter_t *filter = g_ptr_array_index(filters, i);

		/* Networks without a plugin have nothing in common. */
		if (!plugin || filter->plugin != plugin) {
			return FALSE;
		}
	}

	return TRUE;
}

/* The group reads its title and its description as markup. */
static void set_heading(GtkWidget *group, const char *title,
			const char *description)
{
	char *valid = g_utf8_make_valid(title ? title : "", -1);
	char *markup = g_markup_escape_text(valid, -1);

	adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group), markup);
	g_free(markup);
	g_free(valid);

	valid = g_utf8_make_valid(description ? description : "", -1);
	markup = g_markup_escape_text(valid, -1);
	adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(group),
					      markup);
	g_free(markup);
	g_free(valid);
}

static void add_group(GtkWidget *page, GtkWidget *group)
{
	adw_preferences_page_add(ADW_PREFERENCES_PAGE(page),
				 ADW_PREFERENCES_GROUP(group));
}

void glame_show_node_params(GtkWidget *parent, GPtrArray *filters)
{
	filter_t *first = g_ptr_array_index(filters, 0);
	const gboolean is_linked = filters->len > 1 && have_same_type(filters);
	const gboolean has_page = filters->len == 1 || is_linked;
	const char *help = has_page ? glame_filter_help(first) : EDITOR_PAGE;
	GtkWidget *page = adw_preferences_page_new();
	AdwDialog *dialog;
	char *title;
	guint i;

	title = filters->len == 1 ? g_strdup(filter_name(first))
		: g_strdup_printf(ngettext("%u Node", "%u Nodes",
					   filters->len), filters->len);
	dialog = new_dialog(title, page, help);
	g_free(title);
	if (has_page) {
		add_help_button(dialog, help);
	}

	for (i = 0; i < filters->len; i++) {
		filter_t *filter = g_ptr_array_index(filters, i);
		GtkWidget *panel;

		glame_dialog_close_at(dialog, filter_emitter(filter),
				      GLSIG_FILTER_DELETED);
		if ((is_linked && i > 0)
		    || !glame_param_has_rows(filter_paramdb(filter))) {
			continue;
		}
		panel = glame_param_panel_new(filter_paramdb(filter));
		if (is_linked) {
			set_heading(panel, plugin_name(filter->plugin),
				    _("A change applies to all of these "
				      "nodes."));
		} else if (filters->len > 1) {
			set_heading(panel, filter_name(filter), NULL);
		}
		add_group(page, panel);
	}
	if (is_linked) {
		GPtrArray *linked = g_ptr_array_copy(filters, NULL, NULL);

		g_object_set_data_full(G_OBJECT(dialog), "linked", linked,
				       (GDestroyNotify)g_ptr_array_unref);
		add_forward(dialog, filter_emitter(first), GLSIG_PARAM_CHANGED,
			    linked_signal, linked);
	}
	adw_dialog_present(dialog, parent);
}

void glame_show_pipe_params(GtkWidget *parent, filter_pipe_t *pipe,
			    filter_paramdb_t *params, const char *title)
{
	GtkWidget *page = adw_preferences_page_new();
	AdwDialog *dialog = new_dialog(title, page, EDITOR_PAGE);

	add_group(page, glame_param_panel_new(params));
	glame_dialog_close_at(dialog, filterpipe_emitter(pipe),
			      GLSIG_PIPE_DELETED);
	adw_dialog_present(dialog, parent);
}


/* Lists of ports and parameters.
 */

/* Appends text, if there is one, as a line of its own. */
static void append_line(GString *lines, const char *text)
{
	if (!text || !*text) {
		return;
	}
	if (lines->len > 0) {
		g_string_append_c(lines, '\n');
	}
	glame_network_append_text(lines, text);
}

/* Takes the lines. */
static GtkWidget *new_row(const char *label, GString *lines)
{
	GtkWidget *row = adw_action_row_new();
	char *title = g_utf8_make_valid(label, -1);

	adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row), FALSE);
	adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
	adw_action_row_set_subtitle(ADW_ACTION_ROW(row), lines->str);
	g_string_free(lines, TRUE);
	g_free(title);

	return row;
}

static GtkWidget *port_row(filter_port_t *port)
{
	const char *node = filterport_get_property(port, FILTERPORT_MAP_NODE);
	const char *label = filterport_get_property(port,
						    FILTERPORT_MAP_LABEL);
	GString *lines = g_string_new(filterport_is_input(port)
				      ? _("Input") : _("Output"));
	char *source;

	append_line(lines, filterport_get_property(port,
						   FILTERPORT_DESCRIPTION));
	if (node && label) {
		source = g_strdup_printf(_("Leads to the port %s of %s"),
					 label, node);
		append_line(lines, source);
		g_free(source);
	}

	return new_row(filterport_label(port), lines);
}

static GtkWidget *param_row(filter_param_t *param)
{
	const char *node = filterparam_get_property(param,
						    FILTERPARAM_MAP_NODE);
	const char *label = filterparam_get_property(param,
						     FILTERPARAM_MAP_LABEL);
	char *value = glame_network_value_text(param);
	GString *lines = g_string_new(value);
	char *source;

	g_free(value);
	append_line(lines, filterparam_get_property(param,
						    FILTERPARAM_DESCRIPTION));
	if (node && label) {
		source = g_strdup_printf(_("Sets the parameter %s of %s"),
					 label, node);
		append_line(lines, source);
		g_free(source);
	}

	return new_row(filterparam_label(param), lines);
}

static void add_row(GtkWidget *group, GtkWidget *row)
{
	adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), row);
}

void glame_show_node_about(GtkWidget *parent, filter_t *filter)
{
	const char *description = filter->plugin
		? plugin_query(filter->plugin, PLUGIN_DESCRIPTION) : NULL;
	GtkWidget *page = adw_preferences_page_new();
	GtkWidget *about = adw_preferences_group_new();
	GtkWidget *ports = adw_preferences_group_new();
	GtkWidget *params = adw_preferences_group_new();
	filter_port_t *port;
	filter_param_t *param;
	AdwDialog *dialog;

	set_heading(about, filter->plugin ? plugin_name(filter->plugin)
		    : filter_name(filter),
		    description ? description
		    : _("This item does not have a description"));
	set_heading(ports, _("Ports"), NULL);
	filterportdb_foreach_port(filter_portdb(filter), port) {
		add_row(ports, port_row(port));
	}
	set_heading(params, _("Parameters"), NULL);
	filterparamdb_foreach_param(filter_paramdb(filter), param) {
		if (!filterparam_get_property(param, FILTERPARAM_HIDDEN)) {
			add_row(params, param_row(param));
		}
	}
	add_group(page, about);
	add_group(page, ports);
	add_group(page, params);

	dialog = new_dialog(_("About Node"), page, glame_filter_help(filter));
	glame_dialog_close_at(dialog, filter_emitter(filter),
			      GLSIG_FILTER_DELETED);
	adw_dialog_present(dialog, parent);
}


/* The external interface of a network.
 */

/* Belongs to its dialog. */
typedef struct {
	filter_t *net;
	GtkWidget *page;
	GtkWidget *ports;
	GtkWidget *params;
} interface_t;

/* Another thread can delete what a row shows before the row leaves, so the
 * button only knows the label. */
static void add_delete_button(GtkWidget *row, const char *label,
			      GCallback clicked, interface_t *self)
{
	GtkWidget *button = gtk_button_new_from_icon_name(
		"user-trash-symbolic");
	char *text = g_strdup_printf(_("Delete %s"),
		adw_preferences_row_get_title(ADW_PREFERENCES_ROW(row)));

	gtk_widget_set_tooltip_text(button, text);
	gtk_widget_set_valign(button, GTK_ALIGN_CENTER);
	gtk_widget_add_css_class(button, "flat");
	g_object_set_data_full(G_OBJECT(button), "label", g_strdup(label),
			       g_free);
	g_signal_connect(button, "clicked", clicked, self);
	adw_action_row_add_suffix(ADW_ACTION_ROW(row), button);
	g_free(text);
}

static void delete_port(GtkWidget *button, interface_t *self)
{
	const char *label = g_object_get_data(G_OBJECT(button), "label");
	filter_portdb_t *ports = filter_portdb(self->net);
	GtkWidget *page = self->page;

	if (filterportdb_get_port(ports, label)) {
		filterportdb_delete_port(ports, label);
	}
	if (filterportdb_get_port(ports, label)) {
		glame_show_error(page, _("The network is in use and cannot be "
					 "changed"));
		return;
	}
	/* The focus went with the row. */
	gtk_widget_child_focus(page, GTK_DIR_TAB_FORWARD);
}

static void delete_param(GtkWidget *button, interface_t *self)
{
	GtkWidget *page = self->page;

	filterparamdb_delete_param(filter_paramdb(self->net),
				   g_object_get_data(G_OBJECT(button),
						     "label"));
	gtk_widget_child_focus(page, GTK_DIR_TAB_FORWARD);
}

static void remove_group(GtkWidget *page, GtkWidget *group)
{
	if (group) {
		adw_preferences_page_remove(ADW_PREFERENCES_PAGE(page),
					    ADW_PREFERENCES_GROUP(group));
	}
}

static void show_interface(interface_t *self)
{
	filter_port_t *port;
	filter_param_t *param;

	remove_group(self->page, self->ports);
	remove_group(self->page, self->params);

	self->ports = adw_preferences_group_new();
	set_heading(self->ports, _("Ports"),
		    filterportdb_nrports(filter_portdb(self->net)) > 0 ? NULL
		    : _("None. The menu of a port adds it here with “Redirect "
			"Port”."));
	filterportdb_foreach_port(filter_portdb(self->net), port) {
		GtkWidget *row = port_row(port);

		add_delete_button(row, filterport_label(port),
				  G_CALLBACK(delete_port), self);
		add_row(self->ports, row);
	}

	self->params = adw_preferences_group_new();
	set_heading(self->params, _("Parameters"),
		    filterparamdb_nrparams(filter_paramdb(self->net)) > 0
		    ? NULL
		    : _("None. The menu of a node adds them here with "
			"“Redirect Parameter”."));
	filterparamdb_foreach_param(filter_paramdb(self->net), param) {
		GtkWidget *row = param_row(param);

		add_delete_button(row, filterparam_label(param),
				  G_CALLBACK(delete_param), self);
		add_row(self->params, row);
	}
	add_group(self->page, self->ports);
	add_group(self->page, self->params);
}

static void interface_signal(glsig_handler_t *handler, long sig, va_list va)
{
	show_interface(glsig_handler_private(handler));
}

void glame_show_network_params(GtkWidget *parent, filter_t *net)
{
	interface_t *self = g_new0(interface_t, 1);
	AdwDialog *dialog;

	self->net = net;
	self->page = adw_preferences_page_new();
	show_interface(self);

	dialog = new_dialog(_("Network Properties"), self->page, EDITOR_PAGE);
	g_object_set_data_full(G_OBJECT(dialog), "interface", self, g_free);
	glame_dialog_close_at(dialog, filter_emitter(net),
			      GLSIG_FILTER_DELETED);
	add_forward(dialog, filter_emitter(net), GLSIG_FILTER_CHANGED,
		    interface_signal, self);
	adw_dialog_present(dialog, parent);
}
