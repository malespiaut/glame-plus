/*
 * glame_add_node.c - the dialog that chooses a filter for a network
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "glame_add_node.h"
#include "glame_help.h"
#include "glame_plugin_list.h"

struct _GlameAddNode {
	AdwDialog parent_instance;

	GtkEditable *search;
	GtkListBox *list;
};

G_DEFINE_FINAL_TYPE(GlameAddNode, glame_add_node, ADW_TYPE_DIALOG)

static guint chosen_signal;

/* Closing gives the focus back, so do that before the new node gets it. */
static void choose(GlameAddNode *self, plugin_t *plugin)
{
	g_object_ref(self);
	adw_dialog_close(ADW_DIALOG(self));
	g_signal_emit(self, chosen_signal, 0, plugin);
	g_object_unref(self);
}

static void row_activated(GlameAddNode *self, GtkListBoxRow *row)
{
	choose(self, glame_plugin_list_get(row));
}

/* Enter takes the first filter that was found. */
static void search_activated(GlameAddNode *self)
{
	plugin_t *plugin = glame_plugin_list_first(self->list);

	if (plugin) {
		choose(self, plugin);
	}
}

static void glame_add_node_class_init(GlameAddNodeClass *class)
{
	GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(class);

	chosen_signal = g_signal_new("chosen", GLAME_TYPE_ADD_NODE,
				     G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
				     G_TYPE_NONE, 1, G_TYPE_POINTER);

	gtk_widget_class_set_template_from_resource(widget_class,
		"/io/github/malespiaut/Glame/glame_add_node.ui");
	gtk_widget_class_bind_template_child(widget_class, GlameAddNode,
					     search);
	gtk_widget_class_bind_template_child(widget_class, GlameAddNode, list);
	gtk_widget_class_bind_template_callback(widget_class, row_activated);
	gtk_widget_class_bind_template_callback(widget_class,
						search_activated);
	gtk_widget_class_bind_template_callback(widget_class,
						adw_dialog_close);
	glame_help_bind(widget_class, "The Filternetwork Editor");
}

static void glame_add_node_init(GlameAddNode *self)
{
	plugin_t *plugin = NULL;

	gtk_widget_init_template(GTK_WIDGET(self));
	gtk_search_entry_set_key_capture_widget(GTK_SEARCH_ENTRY(self->search),
						GTK_WIDGET(self));
	glame_plugin_list_init(self->list, self->search);
	while ((plugin = plugin_next(plugin))) {
		if (plugin_query(plugin, PLUGIN_FILTER)) {
			glame_plugin_list_add(self->list, plugin);
		}
	}
}

GlameAddNode *glame_add_node_new(void)
{
	return g_object_new(GLAME_TYPE_ADD_NODE, NULL);
}
