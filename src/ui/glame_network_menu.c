/*
 * glame_network_menu.c - the context menus of a GlameNetworkView
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <glib/gi18n.h>
#include "glame_network_menu.h"
#include "glame_network_node.h"
#include "glame_param.h"

/* Takes the section. */
static void add_section(GMenu *menu, GMenu *section)
{
	g_menu_append_section(menu, NULL, G_MENU_MODEL(section));
	g_object_unref(section);
}

GMenuModel *glame_canvas_menu_new(void)
{
	GMenu *menu = g_menu_new();
	GMenu *section = g_menu_new();

	g_menu_append(section, _("_Add Node…"), "network.add");
	g_menu_append(section, _("_Paste"), "network.paste");
	add_section(menu, section);

	section = g_menu_new();
	g_menu_append(section, _("_Network Properties"),
		      "network.network-properties");
	add_section(menu, section);

	return G_MENU_MODEL(menu);
}

GMenuModel *glame_node_menu_new(filter_t *filter, int n_selected)
{
	const gboolean has_params = glame_param_has_rows(
		filter_paramdb(filter));
	GMenu *menu = g_menu_new();
	GMenu *section = g_menu_new();

	/* The rest of the selection can have some that may be changed. */
	if (n_selected > 1
	    || (has_params && !glame_network_is_immutable(filter))) {
		g_menu_append(section, _("_Properties"), "network.properties");
	}
	if (has_params) {
		g_menu_append(section, _("_Redirect Parameter…"),
			      "network.redirect");
	}
	add_section(menu, section);

	section = g_menu_new();
	g_menu_append(section, _("Cop_y"), "network.copy");
	g_menu_append(section, _("_Delete"), "network.delete");
	add_section(menu, section);

	section = g_menu_new();
	if (n_selected > 1) {
		g_menu_append(section, _("_Group"), "network.group");
		g_menu_append(section, _("_Ungroup"), "network.ungroup");
		g_menu_append(section, _("_Collapse"), "network.collapse");
	} else if (FILTER_IS_NETWORK(filter)) {
		g_menu_append(section, _("_Expand"), "network.expand");
	}
	if (FILTER_IS_NETWORK(filter)) {
		g_menu_append(section, _("_Open Down"), "network.open");
	}
	add_section(menu, section);

	section = g_menu_new();
	g_menu_append(section, _("_About Node"), "network.about");
	g_menu_append(section, _("_Help"), "network.help");
	add_section(menu, section);

	return G_MENU_MODEL(menu);
}

GMenuModel *glame_port_menu_new(void)
{
	GMenu *menu = g_menu_new();

	g_menu_append(menu, _("_Redirect Port…"), "network.redirect");

	return G_MENU_MODEL(menu);
}

GMenuModel *glame_pipe_menu_new(filter_pipe_t *pipe)
{
	GMenu *menu = g_menu_new();
	GMenu *section = g_menu_new();

	if (glame_param_has_rows(filterpipe_sourceparamdb(pipe))) {
		g_menu_append(section, _("_Source Properties"),
			      "network.source-properties");
	}
	if (glame_param_has_rows(filterpipe_destparamdb(pipe))) {
		g_menu_append(section, _("D_estination Properties"),
			      "network.dest-properties");
	}
	add_section(menu, section);

	section = g_menu_new();
	g_menu_append(section, _("_Delete"), "network.delete");
	add_section(menu, section);

	return G_MENU_MODEL(menu);
}
