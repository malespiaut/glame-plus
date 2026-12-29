/*
 * glame_tree.c - the projects, groups and tracks of the main window
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <glib/gi18n.h>
#include "glame_operation.h"
#include "glame_tree.h"
#include "glame_tree_actions.h"
#include "glame_wave_window.h"

struct _GlameTree {
	AdwBin parent_instance;

	GtkColumnView *view;
	GtkColumnViewColumn *name_column;
	GtkSingleSelection *selection;
	GtkSortListModel *rows;

	gpsm_grp_t *root;
	GlameItem *cut;		/* or NULL */
	GlameItem *dragged;	/* or NULL */
	GtkWidget *drop_row;	/* weak, shows where a drop would go */

	GMenu *item_menu;
	GMenu *operation_menu;
	GlameItem *focused;		/* also while the focus is elsewhere */
	GtkWidget *popup;		/* the last context menu, or NULL */
	GActionGroup *popup_actions;
};

G_DEFINE_FINAL_TYPE(GlameTree, glame_tree, ADW_TYPE_BIN)


/* What the cells and headers show.
 */

/* The engine finds these by name, also in a project. */
static gboolean is_special(gpsm_item_t *gpsm)
{
	return GPSM_ITEM_IS_GRP(gpsm)
		&& gpsm_is_special_label(gpsm_item_label(gpsm));
}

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
	special = gpsm && is_special(gpsm);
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

	if (item && glame_item_get_gpsm(item)
	    && !glame_item_set_label(item, text)) {
		gtk_widget_error_bell(GTK_WIDGET(expander));
	}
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

GlameItem *glame_tree_get_focused(GlameTree *self)
{
	return self->focused ? g_object_ref(self->focused) : NULL;
}

GMenuModel *glame_tree_get_item_menu(GlameTree *self)
{
	return G_MENU_MODEL(self->item_menu);
}


/* Moving items, by drag and drop or by cut and paste.
 */

typedef struct {
	gpsm_grp_t *group;
	gpsm_item_t *before;	/* NULL for the end of the group */
} target_t;

static gpsm_item_t *get_gpsm(GtkTreeListRow *row)
{
	GlameItem *item = gtk_tree_list_row_get_item(row);
	gpsm_item_t *gpsm = glame_item_get_gpsm(item);

	g_object_unref(item);

	return gpsm;
}

/* Returns FALSE if there is no such place. */
static gboolean get_target(GtkTreeListRow *row, glame_place_t place,
			   target_t *target)
{
	gpsm_item_t *gpsm = get_gpsm(row);

	if (!gpsm) {
		return FALSE;
	}
	if (place == GLAME_PLACE_INTO) {
		target->group = (gpsm_grp_t *)gpsm;
		target->before = NULL;
		return GPSM_ITEM_IS_GRP(gpsm);
	}

	target->group = gpsm_item_parent(gpsm);
	target->before = place == GLAME_PLACE_BEFORE ? gpsm
		: gpsm_grp_next(target->group, gpsm);

	/* The special groups are always last, whatever their real place is. */
	return !is_special_group(row);
}

/* The special groups stay behind the projects. */
static void get_end_of_projects(GlameTree *self, target_t *target)
{
	gpsm_item_t *item;

	target->group = self->root;
	target->before = gpsm_grp_first(self->root);
	gpsm_grp_foreach_item(self->root, item) {
		if (!is_special(item)) {
			target->before = gpsm_grp_next(self->root, item);
		}
	}
}

static gboolean can_move(GlameItem *item, const target_t *target)
{
	gpsm_item_t *gpsm = glame_item_get_gpsm(item);

	if (!gpsm || is_special(gpsm)) {
		return FALSE;
	}
	/* It is already there. */
	if (gpsm == target->before
	    || (gpsm_item_parent(gpsm) == target->group
		&& gpsm_grp_next(target->group, gpsm) == target->before)) {
		return FALSE;
	}

	return gpsm_can_insert_before(target->group, gpsm, target->before);
}

/* Selects the item, unless it is in a collapsed group. */
static void select_item(GlameTree *self, GlameItem *item)
{
	GListModel *rows = G_LIST_MODEL(self->selection);
	guint i, n_rows = g_list_model_get_n_items(rows);

	for (i = 0; i < n_rows; i++) {
		GtkTreeListRow *row = g_list_model_get_item(rows, i);
		gboolean found = get_gpsm(row) == glame_item_get_gpsm(item);

		g_object_unref(row);
		if (found) {
			gtk_column_view_scroll_to(self->view, i,
				self->name_column,
				GTK_LIST_SCROLL_FOCUS | GTK_LIST_SCROLL_SELECT,
				NULL);
			break;
		}
	}
	gtk_widget_grab_focus(GTK_WIDGET(self->view));
}

static gboolean move_item(GlameTree *self, GlameItem *item,
			  const target_t *target)
{
	if (!can_move(item, target)
	    || gpsm_insert_before(target->group, glame_item_get_gpsm(item),
				  target->before) == -1) {
		return FALSE;
	}
	select_item(self, item);

	return TRUE;
}

void glame_tree_cut(GlameTree *self)
{
	GtkTreeListRow *row = gtk_single_selection_get_selected_item(
		self->selection);

	if (!row || is_special_group(row)) {
		gtk_widget_error_bell(GTK_WIDGET(self));
		return;
	}
	g_clear_object(&self->cut);
	self->cut = gtk_tree_list_row_get_item(row);
}

void glame_tree_paste(GlameTree *self, glame_place_t place)
{
	GtkTreeListRow *row = gtk_single_selection_get_selected_item(
		self->selection);
	target_t target;

	if (row && place == GLAME_PLACE_INTO
	    && !gtk_tree_list_row_is_expandable(row)) {
		place = GLAME_PLACE_AFTER;
	}
	if (!row || !self->cut || !get_target(row, place, &target)
	    || !move_item(self, self->cut, &target)) {
		gtk_widget_error_bell(GTK_WIDGET(self));
		return;
	}
	g_clear_object(&self->cut);
}

/* Returns the widget of a row or header, the list if there is none, or NULL
 * outside of the list. */
static GtkWidget *pick_row(GlameTree *self, double x, double y)
{
	GtkWidget *widget = gtk_widget_pick(GTK_WIDGET(self->view), x, y,
					    GTK_PICK_DEFAULT);
	GtkWidget *row = widget;

	while (widget && !GTK_IS_LIST_BASE(widget)) {
		row = widget;
		widget = gtk_widget_get_parent(widget);
	}

	return widget ? row : NULL;
}

/* The user can move the name column, so look in all cells. Returns NULL for a
 * header or the list itself. */
static GtkTreeListRow *find_list_row(GtkWidget *widget)
{
	GtkTreeListRow *row = NULL;
	GtkWidget *child;

	if (GTK_IS_LIST_BASE(widget)) {
		return NULL;
	}
	if (GTK_IS_TREE_EXPANDER(widget)) {
		return gtk_tree_expander_get_list_row(
			GTK_TREE_EXPANDER(widget));
	}
	for (child = gtk_widget_get_first_child(widget); child && !row;
	     child = gtk_widget_get_next_sibling(child)) {
		row = find_list_row(child);
	}

	return row;
}

static glame_place_t place_in_row(GlameTree *self, GtkWidget *widget,
				  GtkTreeListRow *row, double x, double y)
{
	double height = gtk_widget_get_height(widget);
	/* A group takes items in its middle. */
	double border = gtk_tree_list_row_is_expandable(row) ? height / 4.0
		: height / 2.0;
	graphene_point_t point;

	if (is_special_group(row)
	    || !gtk_widget_compute_point(GTK_WIDGET(self->view), widget,
					 &GRAPHENE_POINT_INIT(x, y), &point)) {
		return GLAME_PLACE_INTO;
	}
	if (point.y < border) {
		return GLAME_PLACE_BEFORE;
	}

	return point.y < height - border ? GLAME_PLACE_INTO
		: GLAME_PLACE_AFTER;
}

/* Finds the place at a point of the view. Returns the widget that shows it, or
 * NULL if there is none. */
static GtkWidget *find_target(GlameTree *self, double x, double y,
			      target_t *target, glame_place_t *place)
{
	GtkWidget *widget = pick_row(self, x, y);
	GtkTreeListRow *row, *child;
	gboolean found;

	if (!widget) {
		return NULL;
	}
	/* Below the last row. */
	if (GTK_IS_LIST_BASE(widget)) {
		get_end_of_projects(self, target);
		*place = GLAME_PLACE_INTO;
		return widget;
	}
	if (!(row = find_list_row(widget))) {
		return NULL;
	}

	*place = place_in_row(self, widget, row, x, y);
	/* What follows an expanded group is its first child. */
	if (*place == GLAME_PLACE_AFTER
	    && (child = gtk_tree_list_row_get_child_row(row, 0))) {
		found = get_target(child, GLAME_PLACE_BEFORE, target);
		g_object_unref(child);
	} else {
		found = get_target(row, *place, target);
	}

	return found ? widget : NULL;
}

static void show_drop(GlameTree *self, GtkWidget *widget, glame_place_t place)
{
	static const char *classes[] = {
		[GLAME_PLACE_BEFORE] = "drop-before",
		[GLAME_PLACE_INTO] = "drop-into",
		[GLAME_PLACE_AFTER] = "drop-after"
	};
	guint i;

	for (i = 0; self->drop_row && i < G_N_ELEMENTS(classes); i++) {
		gtk_widget_remove_css_class(self->drop_row, classes[i]);
	}
	g_set_weak_pointer(&self->drop_row, widget);
	if (widget) {
		gtk_widget_add_css_class(widget, classes[place]);
	}
}

static GdkContentProvider *drag_prepare(GtkDragSource *source,
					double x, double y, GlameTree *self)
{
	GtkWidget *widget = pick_row(self, x, y);
	GtkTreeListRow *row = widget ? find_list_row(widget) : NULL;

	if (!row || is_special_group(row)) {
		return NULL;
	}

	/* The drop target gets the item only at the end. */
	g_clear_object(&self->dragged);
	self->dragged = gtk_tree_list_row_get_item(row);

	return gdk_content_provider_new_typed(GLAME_TYPE_ITEM, self->dragged);
}

static void drag_begin(GtkDragSource *source, GdkDrag *drag, GlameTree *self)
{
	gpsm_item_t *gpsm = glame_item_get_gpsm(self->dragged);
	GtkWidget *label = gtk_label_new(gpsm ? gpsm_item_label(gpsm) : "");

	gtk_widget_add_css_class(label, "background");
	gtk_drag_icon_set_child(
		GTK_DRAG_ICON(gtk_drag_icon_get_for_drag(drag)), label);
	/* Beside the pointer, to keep the place for the item visible. */
	gdk_drag_set_hotspot(drag, -16, -16);
}

static void drag_end(GtkDragSource *source, GdkDrag *drag,
		     gboolean delete_data, GlameTree *self)
{
	g_clear_object(&self->dragged);
}

static GdkDragAction drop_motion(GtkDropTarget *drop, double x, double y,
				 GlameTree *self)
{
	glame_place_t place;
	target_t target;
	GtkWidget *widget = find_target(self, x, y, &target, &place);

	if (!self->dragged || !widget || !can_move(self->dragged, &target)) {
		show_drop(self, NULL, GLAME_PLACE_INTO);
		return 0;
	}
	show_drop(self, widget, place);

	return GDK_ACTION_MOVE;
}

static void drop_leave(GtkDropTarget *drop, GlameTree *self)
{
	show_drop(self, NULL, GLAME_PLACE_INTO);
}

static gboolean drop_item(GtkDropTarget *drop, const GValue *value,
			  double x, double y, GlameTree *self)
{
	glame_place_t place;
	target_t target;

	show_drop(self, NULL, GLAME_PLACE_INTO);

	return find_target(self, x, y, &target, &place)
		&& move_item(self, g_value_get_object(value), &target);
}

static void add_drag_and_drop(GlameTree *self)
{
	GtkDragSource *source = gtk_drag_source_new();
	GtkDropTarget *drop = gtk_drop_target_new(GLAME_TYPE_ITEM,
						  GDK_ACTION_MOVE);

	gtk_drag_source_set_actions(source, GDK_ACTION_MOVE);
	g_signal_connect(source, "prepare", G_CALLBACK(drag_prepare), self);
	g_signal_connect(source, "drag-begin", G_CALLBACK(drag_begin), self);
	g_signal_connect(source, "drag-end", G_CALLBACK(drag_end), self);
	gtk_widget_add_controller(GTK_WIDGET(self->view),
				  GTK_EVENT_CONTROLLER(source));

	g_signal_connect(drop, "enter", G_CALLBACK(drop_motion), self);
	g_signal_connect(drop, "motion", G_CALLBACK(drop_motion), self);
	g_signal_connect(drop, "leave", G_CALLBACK(drop_leave), self);
	g_signal_connect(drop, "drop", G_CALLBACK(drop_item), self);
	gtk_widget_add_controller(GTK_WIDGET(self->view),
				  GTK_EVENT_CONTROLLER(drop));
}


/* The context menu.
 */

#define MAX_HEADING 32

static void row_focused(GtkEventController *controller)
{
	GtkWidget *expander = gtk_event_controller_get_widget(controller);
	GlameTree *self = GLAME_TREE(gtk_widget_get_ancestor(expander,
							     GLAME_TYPE_TREE));

	g_clear_object(&self->focused);
	self->focused = gtk_tree_expander_get_item(
		GTK_TREE_EXPANDER(expander));
}

/* The item menu, with the name of the item as its title. */
static GMenuModel *new_popup_menu(GlameTree *self, GlameItem *item)
{
	GMenuModel *sections = G_MENU_MODEL(self->item_menu);
	GMenu *menu = g_menu_new();
	char *label, *start;
	int i;

	g_object_get(item, "label", &label, NULL);
	if (g_utf8_strlen(label, -1) > MAX_HEADING) {
		start = g_utf8_substring(label, 0, MAX_HEADING - 1);
		g_free(label);
		label = g_strconcat(start, "…", NULL);
		g_free(start);
	}
	for (i = 0; i < g_menu_model_get_n_items(sections); i++) {
		GMenuItem *section = g_menu_item_new_from_model(sections, i);

		if (i == 0) {
			g_menu_item_set_label(section, label);
		}
		g_menu_append_item(menu, section);
		g_object_unref(section);
	}
	g_free(label);

	return G_MENU_MODEL(menu);
}

/* Shows the menu of the item in a row. */
static void show_popup(GlameTree *self, GtkTreeListRow *row,
		       const GdkRectangle *place)
{
	GlameItem *item = gtk_tree_list_row_get_item(row);
	GlameItem *selected = glame_tree_get_selected(self);
	GMenuModel *menu;

	glame_tree_actions_update(self->popup_actions, item, item, selected);
	/* GTK 4.24 shows a popover too small if it gets another menu. */
	g_clear_pointer(&self->popup, gtk_widget_unparent);
	menu = new_popup_menu(self, item);
	self->popup = gtk_popover_menu_new_from_model(menu);
	g_object_unref(menu);
	gtk_widget_set_parent(self->popup, GTK_WIDGET(self));
	gtk_widget_set_halign(self->popup, GTK_ALIGN_START);
	gtk_popover_set_has_arrow(GTK_POPOVER(self->popup), FALSE);
	gtk_popover_set_pointing_to(GTK_POPOVER(self->popup), place);
	/* The keyboard goes on from the same row. */
	g_signal_connect_swapped(self->popup, "closed",
				 G_CALLBACK(gtk_widget_grab_focus),
				 self->view);
	gtk_popover_popup(GTK_POPOVER(self->popup));
	g_object_unref(item);
	g_clear_object(&selected);
}

static void right_pressed(GtkGestureClick *gesture, int n_press,
			  double x, double y, GlameTree *self)
{
	GtkWidget *widget = pick_row(self, x, y);
	GtkTreeListRow *row = widget ? find_list_row(widget) : NULL;
	graphene_point_t point;

	if (!row || !gtk_widget_compute_point(GTK_WIDGET(self->view),
					      GTK_WIDGET(self),
					      &GRAPHENE_POINT_INIT(x, y),
					      &point)) {
		return;
	}
	gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
	show_popup(self, row, &(GdkRectangle){ point.x, point.y, 1, 1 });
}

/* The menu key belongs to the row with the focus, which may be another one than
 * the selected row. */
static void popup_action(GtkWidget *widget, const char *name,
			 GVariant *parameter)
{
	GtkWidget *focus = gtk_root_get_focus(gtk_widget_get_root(widget));
	GtkTreeListRow *row = GTK_IS_TREE_EXPANDER(focus)
		? gtk_tree_expander_get_list_row(GTK_TREE_EXPANDER(focus))
		: NULL;
	graphene_rect_t bounds;

	if (!row || !gtk_widget_compute_bounds(focus, widget, &bounds)) {
		return;
	}
	show_popup(GLAME_TREE(widget), row,
		   &(GdkRectangle){ bounds.origin.x, bounds.origin.y,
				    bounds.size.width, bounds.size.height });
}


/* Takes the reference to item, which can be NULL. */
static void edit_item(GlameTree *self, GlameItem *item)
{
	gpsm_item_t *gpsm = item ? glame_item_get_gpsm(item) : NULL;

	if (gpsm) {
		glame_wave_window_open(GTK_WIDGET(self), gpsm);
	} else {
		gtk_widget_error_bell(GTK_WIDGET(self));
	}
	g_clear_object(&item);
}

/* From src/gui/default-accels. A text field uses the key itself. */
static gboolean edit_pressed(GtkWidget *widget, GVariant *args, gpointer data)
{
	edit_item(GLAME_TREE(widget),
		  glame_tree_get_selected(GLAME_TREE(widget)));

	return GDK_EVENT_STOP;
}

/* Double click or Enter */
static void row_activated(GlameTree *self, guint position)
{
	GtkTreeListRow *row = g_list_model_get_item(
		G_LIST_MODEL(self->selection), position);

	edit_item(self, gtk_tree_list_row_get_item(row));
	g_object_unref(row);
}

/* GTK keeps the focus in a removed row until it has drawn the next frame, and
 * crashes if the window becomes active before that. */
static void leave_removed_row(GlameTree *self)
{
	GtkRoot *root = gtk_widget_get_root(GTK_WIDGET(self));
	GtkWidget *focus = root ? gtk_root_get_focus(root) : NULL;

	if (focus && !gtk_widget_get_root(focus)) {
		/* The last row leaves nothing to focus. */
		gtk_root_set_focus(root, NULL);
		gtk_widget_grab_focus(GTK_WIDGET(self->view));
	}
}

static GListModel *get_children(gpointer item, gpointer data)
{
	return glame_item_get_children(item);
}

void glame_tree_set_root(GlameTree *self, gpsm_grp_t *root)
{
	GlameItem *item = glame_item_get((gpsm_item_t *)root);
	GtkTreeListModel *tree;

	self->root = root;
	glame_operation_fill_menu(self->operation_menu,
				  "tree.apply-operation");
	tree = gtk_tree_list_model_new(glame_item_get_children(item),
				       FALSE, FALSE, get_children, NULL, NULL);
	gtk_sort_list_model_set_model(self->rows, G_LIST_MODEL(tree));
	g_object_unref(tree);
	g_object_unref(item);
}

static void glame_tree_dispose(GObject *object)
{
	GlameTree *self = GLAME_TREE(object);

	g_clear_object(&self->cut);
	g_clear_object(&self->dragged);
	g_clear_weak_pointer(&self->drop_row);
	g_clear_object(&self->focused);
	g_clear_object(&self->popup_actions);
	g_clear_pointer(&self->popup, gtk_widget_unparent);

	G_OBJECT_CLASS(glame_tree_parent_class)->dispose(object);
}

static void glame_tree_class_init(GlameTreeClass *class)
{
	GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(class);

	G_OBJECT_CLASS(class)->dispose = glame_tree_dispose;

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
	gtk_widget_class_bind_template_child(widget_class, GlameTree,
					     item_menu);
	gtk_widget_class_bind_template_child(widget_class, GlameTree,
					     operation_menu);
	gtk_widget_class_bind_template_callback(widget_class, row_focused);
	gtk_widget_class_bind_template_callback(widget_class, right_pressed);
	gtk_widget_class_bind_template_callback(widget_class, row_activated);

	gtk_widget_class_install_action(widget_class, "menu.popup", NULL,
					popup_action);
	gtk_widget_class_add_binding_action(widget_class, GDK_KEY_F10,
					    GDK_SHIFT_MASK, "menu.popup", NULL);
	gtk_widget_class_add_binding_action(widget_class, GDK_KEY_Menu, 0,
					    "menu.popup", NULL);
	gtk_widget_class_add_binding(widget_class, GDK_KEY_w, 0, edit_pressed,
				     NULL);
}

static void glame_tree_init(GlameTree *self)
{
	gtk_widget_init_template(GTK_WIDGET(self));
	add_drag_and_drop(self);
	/* After the view has removed the rows. */
	g_signal_connect_object(self->selection, "items-changed",
				G_CALLBACK(leave_removed_row), self,
				G_CONNECT_AFTER | G_CONNECT_SWAPPED);

	self->popup_actions = glame_tree_actions_new(GTK_WIDGET(self));
	gtk_widget_insert_action_group(GTK_WIDGET(self), "tree",
				       self->popup_actions);
}
