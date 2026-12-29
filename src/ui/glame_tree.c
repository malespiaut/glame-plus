/*
 * glame_tree.c - the projects, groups and tracks of the main window
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <glib/gi18n.h>
#include "glame_tree.h"

struct _GlameTree {
	AdwBin parent_instance;

	GtkColumnView *view;
	GtkColumnViewColumn *name_column;
	GtkSingleSelection *selection;
	GtkSortListModel *rows;
};

G_DEFINE_FINAL_TYPE(GlameTree, glame_tree, ADW_TYPE_BIN)


/* What the cells and headers show.
 */

static gboolean is_special_group(GtkTreeListRow *row)
{
	GlameItem *item;
	gpsm_item_t *gpsm;
	gboolean special;

	if (gtk_tree_list_row_get_depth(row) > 0) {
		return FALSE;
	}
	item = gtk_tree_list_row_get_item(row);
	gpsm = glame_item_get_gpsm(item);
	special = gpsm && GPSM_ITEM_IS_GRP(gpsm)
		&& gpsm_is_special_label(gpsm_item_label(gpsm));
	g_object_unref(item);

	return special;
}

/* The special groups, with all that is in them, come after the projects. */
static gboolean in_special_group(GtkTreeListRow *row)
{
	GtkTreeListRow *parent = gtk_tree_list_row_get_parent(row);
	gboolean special;

	if (!parent) {
		return is_special_group(row);
	}
	special = in_special_group(parent);
	g_object_unref(parent);

	return special;
}

static char *section_title(GtkListHeader *header, GtkTreeListRow *row)
{
	if (!row) {
		return NULL;
	}

	return g_strdup(in_special_group(row) ? _("Special Groups")
			: _("Projects"));
}

static char *page_name(GlameTree *self, guint n_rows)
{
	return g_strdup(n_rows ? "tree" : "empty");
}

static char *count_text(GtkListItem *cell, long count)
{
	return g_strdup_printf("%li", count);
}

static char *duration_text(GtkListItem *cell, double seconds)
{
	return seconds < 0.0 ? g_strdup("–")
		: g_strdup_printf(_("%.1f s"), seconds);
}

static char *samplerate_text(GtkListItem *cell, int samplerate)
{
	return samplerate < 0 ? g_strdup("–")
		: g_strdup_printf(_("%i Hz"), samplerate);
}


/* Renaming in place. A name cell is a stack of a label and a text field.
 */

static void set_name(GtkTreeExpander *expander, const char *text)
{
	GlameItem *item = gtk_tree_expander_get_item(expander);
	gpsm_item_t *gpsm = item ? glame_item_get_gpsm(item) : NULL;
	char *name = g_strstrip(g_strdup(text));

	if (gpsm && strcmp(text, gpsm_item_label(gpsm)) != 0) {
		if (*name && !gpsm_is_special_label(name)) {
			gpsm_item_set_label(gpsm, name);
		} else {
			gtk_widget_error_bell(GTK_WIDGET(expander));
		}
	}
	g_free(name);
	g_clear_object(&item);
}

/* Shows the label again. Returns FALSE if it was already there: hiding the
 * text field takes its focus, which ends the renaming once more. */
static gboolean hide_text(GtkWidget *text)
{
	GtkStack *stack = GTK_STACK(gtk_widget_get_parent(text));
	GtkWidget *expander = gtk_widget_get_parent(GTK_WIDGET(stack));
	gboolean had_focus = gtk_widget_is_focus(text);

	if (gtk_stack_get_visible_child(stack) != text) {
		return FALSE;
	}
	gtk_stack_set_visible_child_name(stack, "label");
	if (had_focus) {
		gtk_widget_grab_focus(expander);
	}

	return TRUE;
}

static void accept_name(GtkWidget *text)
{
	GtkWidget *expander = gtk_widget_get_ancestor(text,
						      GTK_TYPE_TREE_EXPANDER);

	if (hide_text(text)) {
		set_name(GTK_TREE_EXPANDER(expander),
			 gtk_editable_get_text(GTK_EDITABLE(text)));
	}
}

static void text_left(GtkEventController *controller)
{
	accept_name(gtk_event_controller_get_widget(controller));
}

static gboolean text_key_pressed(GtkEventController *controller, guint key)
{
	return key == GDK_KEY_Escape
		&& hide_text(gtk_event_controller_get_widget(controller));
}

/* The cell gets another item, or none. */
static void row_changed(GtkTreeExpander *expander)
{
	GtkWidget *stack = gtk_tree_expander_get_child(expander);

	if (stack) {
		gtk_stack_set_visible_child_name(GTK_STACK(stack), "label");
	}
}

void glame_tree_rename(GlameTree *self)
{
	GtkTreeListRow *row = gtk_single_selection_get_selected_item(
		self->selection);
	GtkWidget *expander, *text;
	GtkStack *stack;
	GlameItem *item;

	if (!row || is_special_group(row)) {
		gtk_widget_error_bell(GTK_WIDGET(self));
		return;
	}

	/* This also creates the cell, if it was not visible. */
	gtk_column_view_scroll_to(self->view,
		gtk_single_selection_get_selected(self->selection),
		self->name_column, GTK_LIST_SCROLL_FOCUS, NULL);
	/* So far only the list knows, if the focus was elsewhere. */
	gtk_widget_grab_focus(GTK_WIDGET(self->view));
	expander = gtk_root_get_focus(gtk_widget_get_root(GTK_WIDGET(self)));
	/* Not if the user already edits it. */
	if (!GTK_IS_TREE_EXPANDER(expander)) {
		return;
	}

	stack = GTK_STACK(gtk_tree_expander_get_child(
		GTK_TREE_EXPANDER(expander)));
	text = gtk_stack_get_child_by_name(stack, "text");
	item = gtk_tree_list_row_get_item(row);
	gtk_editable_set_text(GTK_EDITABLE(text),
			      gpsm_item_label(glame_item_get_gpsm(item)));
	g_object_unref(item);
	gtk_accessible_update_property(GTK_ACCESSIBLE(text),
				       GTK_ACCESSIBLE_PROPERTY_LABEL,
				       _("Name"), -1);
	gtk_stack_set_visible_child(stack, text);
	gtk_widget_grab_focus(text);
}


GlameItem *glame_tree_get_selected(GlameTree *self)
{
	GtkTreeListRow *row = gtk_single_selection_get_selected_item(
		self->selection);

	return row ? gtk_tree_list_row_get_item(row) : NULL;
}

GlameItem *glame_tree_get_group(GlameTree *self)
{
	GtkTreeListRow *row = gtk_single_selection_get_selected_item(
		self->selection);
	GlameItem *item;

	if (!row || is_special_group(row)) {
		return NULL;
	}
	item = gtk_tree_list_row_get_item(row);
	if (!GPSM_ITEM_IS_GRP(glame_item_get_gpsm(item))) {
		g_clear_object(&item);
	}

	return item;
}

static GListModel *get_children(gpointer item, gpointer data)
{
	return glame_item_get_children(item);
}

void glame_tree_set_root(GlameTree *self, gpsm_grp_t *root)
{
	GlameItem *item = glame_item_get((gpsm_item_t *)root);
	GtkTreeListModel *tree;

	tree = gtk_tree_list_model_new(glame_item_get_children(item),
				       FALSE, FALSE, get_children, NULL, NULL);
	gtk_sort_list_model_set_model(self->rows, G_LIST_MODEL(tree));
	g_object_unref(tree);
	g_object_unref(item);
}

static void glame_tree_class_init(GlameTreeClass *class)
{
	GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(class);

	gtk_widget_class_set_template_from_resource(widget_class,
		"/io/github/malespiaut/Glame/glame_tree.ui");
	gtk_widget_class_bind_template_child(widget_class, GlameTree, view);
	gtk_widget_class_bind_template_child(widget_class, GlameTree,
					     name_column);
	gtk_widget_class_bind_template_child(widget_class, GlameTree,
					     selection);
	gtk_widget_class_bind_template_child(widget_class, GlameTree, rows);
	gtk_widget_class_bind_template_callback(widget_class,
						in_special_group);
	gtk_widget_class_bind_template_callback(widget_class, section_title);
	gtk_widget_class_bind_template_callback(widget_class, page_name);
	gtk_widget_class_bind_template_callback(widget_class, count_text);
	gtk_widget_class_bind_template_callback(widget_class, duration_text);
	gtk_widget_class_bind_template_callback(widget_class, samplerate_text);
	gtk_widget_class_bind_template_callback(widget_class, accept_name);
	gtk_widget_class_bind_template_callback(widget_class, text_left);
	gtk_widget_class_bind_template_callback(widget_class,
						text_key_pressed);
	gtk_widget_class_bind_template_callback(widget_class, row_changed);
}

static void glame_tree_init(GlameTree *self)
{
	gtk_widget_init_template(GTK_WIDGET(self));
}
