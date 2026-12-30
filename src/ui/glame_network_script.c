/*
 * glame_network_script.c - Scheme procedures for the network editor
 *
 * Copyright (C) 2001, 2002, 2003 Johannes Hirche
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "glame_network_script.h"
#include "glame_network_view.h"
#include "glame_network_window.h"
#include "glscript.h"

static GlameNetworkView *get_view(void)
{
	GlameNetworkWindow *window = glame_network_window_active();

	return window ? glame_network_window_get_view(window) : NULL;
}

/* Returns a copy, or throws an error. Then nobody else has the network that a
 * window or the clipboard takes. */
static filter_t *scm2net_copy(SCM s_net, const char *caller)
{
	filter_t *net, *copy;

	SCM_ASSERT(filter_p(s_net), s_net, SCM_ARG1, caller);
	net = scm2filter(s_net);
	/* A network that never had a node does not have the type yet. */
	SCM_ASSERT(FILTER_IS_NETWORK(net) || !net->plugin, s_net, SCM_ARG1,
		   caller);
	if (!(copy = filter_creat(net))) {
		GLAME_THROW();
	}

	return copy;
}


/* Windows.
 */

static SCM gls_editfilter_new(SCM s_net)
{
	GApplication *app = g_application_get_default();
	GtkWindow *parent = app ? gtk_application_get_active_window(
		GTK_APPLICATION(app)) : NULL;
	filter_t *copy = scm2net_copy(s_net, "editfilter-new");

	if (!parent) {
		filter_delete(copy);
		return SCM_BOOL_F;
	}
	glame_network_window_edit(GTK_WIDGET(parent), copy, NULL, NULL);

	return SCM_UNSPECIFIED;
}

static SCM gls_editfilter_network(void)
{
	GlameNetworkWindow *window = glame_network_window_active();

	return window ? filter2scm(glame_network_window_get_net(window))
		: SCM_BOOL_F;
}


/* The view.
 */

static SCM gls_editfilter_redraw(void)
{
	GlameNetworkView *view = get_view();

	if (!view) {
		return SCM_BOOL_F;
	}
	glame_network_view_redraw(view);

	return SCM_UNSPECIFIED;
}

static double scm2factor(SCM s_factor, const char *caller)
{
	if (SCM_UNBNDP(s_factor)) {
		return 1.5;
	}
	SCM_ASSERT(scm_is_real(s_factor), s_factor, SCM_ARG1, caller);
	/* Also for NaN */
	if (!(scm_to_double(s_factor) > 0)) {
		scm_out_of_range(caller, s_factor);
	}

	return scm_to_double(s_factor);
}

static SCM zoom_by(double factor)
{
	GlameNetworkView *view = get_view();

	if (!view) {
		return SCM_BOOL_F;
	}
	glame_network_view_zoom_by(view, factor);

	return SCM_UNSPECIFIED;
}

static SCM gls_editfilter_zoom_in(SCM s_factor)
{
	return zoom_by(scm2factor(s_factor, "editfilter-zoom-in"));
}

static SCM gls_editfilter_zoom_out(SCM s_factor)
{
	return zoom_by(1 / scm2factor(s_factor, "editfilter-zoom-out"));
}

static SCM run_action(const char *name)
{
	GlameNetworkView *view = get_view();

	if (!view) {
		return SCM_BOOL_F;
	}
	gtk_widget_activate_action(GTK_WIDGET(view), name, NULL);

	return SCM_UNSPECIFIED;
}

static SCM gls_editfilter_view_all(void)
{
	return run_action("network.view-all");
}


/* The selection.
 */

static SCM gls_editfilter_get_selection(void)
{
	GlameNetworkWindow *window = glame_network_window_active();
	SCM s_nodes = SCM_EOL;
	filter_t *node;

	if (!window) {
		return SCM_BOOL_F;
	}
	filter_foreach_node(glame_network_window_get_net(window), node) {
		if (glame_network_view_selected(
			    glame_network_window_get_view(window), node)) {
			s_nodes = scm_cons(filter2scm(node), s_nodes);
		}
	}

	return s_nodes;
}

/* As for the user, nothing happens while a dialog is open. */
static SCM edit_selection(const char *action)
{
	GlameNetworkWindow *window = glame_network_window_active();

	if (window && adw_application_window_get_visible_dialog(
		    ADW_APPLICATION_WINDOW(window))) {
		return SCM_UNSPECIFIED;
	}

	return run_action(action);
}

/* The pipe with the focus, or else the selection */
static SCM gls_editfilter_delete_focus(void)
{
	return edit_selection("network.delete");
}

static SCM gls_editfilter_copy(void)
{
	return edit_selection("network.copy");
}

static SCM gls_editfilter_paste(void)
{
	return edit_selection("network.paste");
}

static SCM gls_editfilter_delete(void)
{
	return edit_selection("network.delete-selection");
}

static SCM gls_editfilter_group(void)
{
	return edit_selection("network.group");
}

static SCM gls_editfilter_ungroup(void)
{
	return edit_selection("network.ungroup");
}

static SCM gls_editfilter_collapse(void)
{
	return edit_selection("network.collapse");
}

static SCM gls_editfilter_expand(void)
{
	return edit_selection("network.expand");
}


/* The clipboard.
 */

/* Returns a copy, which the garbage collector can delete. */
static SCM gls_editfilter_clipboard(void)
{
	if (!glame_network_window_active()) {
		return SCM_BOOL_F;
	}
	if (!glame_network_get_clipboard()) {
		GLAME_THROW();
	}

	return filter2scm(filter_creat(glame_network_get_clipboard()));
}

static SCM gls_editfilter_set_clipboard(SCM s_net)
{
	filter_t *copy = scm2net_copy(s_net, "editfilter-set-clipboard!");

	if (!glame_network_window_active()) {
		filter_delete(copy);
		return SCM_BOOL_F;
	}
	glame_network_set_clipboard(copy);

	return SCM_UNSPECIFIED;
}


void glame_network_script_init(void)
{
	scm_c_define_gsubr("editfilter-new", 1, 0, 0, gls_editfilter_new);
	scm_c_define_gsubr("editfilter-network", 0, 0, 0,
			   gls_editfilter_network);
	scm_c_define_gsubr("editfilter-redraw", 0, 0, 0, gls_editfilter_redraw);
	scm_c_define_gsubr("editfilter-view-all", 0, 0, 0,
			   gls_editfilter_view_all);
	scm_c_define_gsubr("editfilter-zoom-in", 0, 1, 0,
			   gls_editfilter_zoom_in);
	scm_c_define_gsubr("editfilter-zoom-out", 0, 1, 0,
			   gls_editfilter_zoom_out);
	scm_c_define_gsubr("editfilter-get-selection", 0, 0, 0,
			   gls_editfilter_get_selection);
	scm_c_define_gsubr("editfilter-delete-selection", 0, 0, 0,
			   gls_editfilter_delete);
	scm_c_define_gsubr("editfilter-delete-focused", 0, 0, 0,
			   gls_editfilter_delete_focus);
	scm_c_define_gsubr("editfilter-copy-selection", 0, 0, 0,
			   gls_editfilter_copy);
	scm_c_define_gsubr("editfilter-paste", 0, 0, 0, gls_editfilter_paste);
	scm_c_define_gsubr("editfilter-group-selection", 0, 0, 0,
			   gls_editfilter_group);
	scm_c_define_gsubr("editfilter-ungroup-selection", 0, 0, 0,
			   gls_editfilter_ungroup);
	scm_c_define_gsubr("editfilter-collapse-selection", 0, 0, 0,
			   gls_editfilter_collapse);
	scm_c_define_gsubr("editfilter-expand-selected", 0, 0, 0,
			   gls_editfilter_expand);
	scm_c_define_gsubr("editfilter-clipboard", 0, 0, 0,
			   gls_editfilter_clipboard);
	scm_c_define_gsubr("editfilter-set-clipboard!", 1, 0, 0,
			   gls_editfilter_set_clipboard);
}
