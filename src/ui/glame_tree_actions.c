/*
 * glame_tree_actions.c - what the user can do with projects, groups and tracks
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <adwaita.h>
#include <glib/gi18n.h>
#include "clipboard.h"
#include "filter.h"
#include "glame_operation.h"
#include "glame_properties.h"
#include "glame_tree_actions.h"
#include "glame_wave_window.h"

typedef struct {
	GtkWidget *widget;
	GlameItem *item;
	GlameItem *target;
	GlameItem *source;
	const char *plugin;		/* the chosen operation */
} context_t;

typedef struct {
	const char *name;
	gboolean (*applies)(context_t *context);
	void (*run)(context_t *context);
	const char *type;		/* of the parameter, or NULL */
} operation_t;

#define CONTEXT_KEY "glame-context"


/* When an operation applies. The tree may have changed since the menu opened,
 * so an item may be gone or not in the tree.
 */

static gpsm_item_t *get_gpsm(GlameItem *item)
{
	gpsm_item_t *gpsm = item ? glame_item_get_gpsm(item) : NULL;

	return gpsm && gpsm_item_parent(gpsm) ? gpsm : NULL;
}

static gboolean is_open(context_t *context)
{
	return gpsm_root() != NULL;
}

static gboolean is_normal(context_t *context)
{
	gpsm_item_t *gpsm = get_gpsm(context->item);

	return gpsm && !gpsm_item_is_special(gpsm);
}

static gboolean is_in_tree(context_t *context)
{
	return get_gpsm(context->item) != NULL;
}

static gboolean has_audio(context_t *context)
{
	return is_in_tree(context)
		&& gpsm_item_hsize(get_gpsm(context->item)) > 0;
}

static gboolean is_track(context_t *context)
{
	gpsm_item_t *gpsm = get_gpsm(context->item);

	return gpsm && GPSM_ITEM_IS_SWFILE(gpsm);
}

static gboolean is_vbox(context_t *context)
{
	return gpsm_grp_is_vbox((gpsm_grp_t *)get_gpsm(context->item));
}

static gboolean is_vbox_with_clipboard(context_t *context)
{
	return is_vbox(context) && !clipboard_is_empty();
}

static gboolean has_items(context_t *context)
{
	gpsm_item_t *gpsm = get_gpsm(context->item);

	return gpsm && GPSM_ITEM_IS_GRP(gpsm) && gpsm_grp_nritems(gpsm) > 0;
}

static gboolean is_normal_with_items(context_t *context)
{
	return is_normal(context) && has_items(context);
}

/* A copy of a special group would have the same name. */
static gboolean has_source(context_t *context)
{
	gpsm_item_t *target = get_gpsm(context->target);
	gpsm_item_t *source = get_gpsm(context->source);

	return source && source != target && !gpsm_item_is_special(source)
		&& gpsm_grp_can_append((gpsm_grp_t *)target);
}

static gboolean has_deleted(context_t *context)
{
	return gpsm_find_special(GPSM_GRP_DELETED_LABEL) != NULL;
}

/* Deleting [deleted] empties it. */
static gboolean can_delete(context_t *context)
{
	gpsm_item_t *gpsm = get_gpsm(context->item);
	gpsm_item_t *deleted = (gpsm_item_t *)gpsm_find_special(
		GPSM_GRP_DELETED_LABEL);

	if (!gpsm || gpsm == deleted) {
		return gpsm != NULL;
	}
	while (gpsm && gpsm != deleted) {
		gpsm = (gpsm_item_t *)gpsm_item_parent(gpsm);
	}

	return !gpsm;
}


/* Dialogs.
 */

static void show_error(context_t *context, const char *heading,
		       const char *body)
{
	AdwDialog *dialog = adw_alert_dialog_new(heading, body);

	adw_alert_dialog_add_response(ADW_ALERT_DIALOG(dialog), "close",
				      _("_Close"));
	adw_dialog_present(dialog, context->widget);
}

/* Calls done with data when the user has answered, see is_confirmed(). */
static void ask(context_t *context, const char *heading, const char *body,
		const char *label, GAsyncReadyCallback done, gpointer data)
{
	AdwAlertDialog *dialog = ADW_ALERT_DIALOG(
		adw_alert_dialog_new(heading, body));

	adw_alert_dialog_add_responses(dialog, "cancel", _("_Cancel"),
				       "confirm", label, NULL);
	adw_alert_dialog_set_response_appearance(dialog, "confirm",
						 ADW_RESPONSE_DESTRUCTIVE);
	adw_alert_dialog_set_default_response(dialog, "cancel");
	adw_alert_dialog_set_close_response(dialog, "cancel");
	/* In a low window, libadwaita would focus "confirm" instead. */
	adw_dialog_set_focus(ADW_DIALOG(dialog),
			     adw_dialog_get_default_widget(ADW_DIALOG(dialog)));
	adw_alert_dialog_choose(dialog, context->widget, NULL, done, data);
}

static gboolean is_confirmed(GObject *dialog, GAsyncResult *result)
{
	return g_str_equal(adw_alert_dialog_choose_finish(
		ADW_ALERT_DIALOG(dialog), result), "confirm");
}


/* The operations.
 */

static void new_project(context_t *context)
{
	if (!gpsm_add_project(_("New project"))) {
		show_error(context, _("Cannot Add the Project"), NULL);
	}
}

/* Puts a new item, or NULL, into a group. */
static void add_item(context_t *context, GlameItem *group, gpointer item)
{
	if (!item || gpsm_grp_append((gpsm_grp_t *)get_gpsm(group), item)
	    == -1) {
		gpsm_item_destroy(item);
		show_error(context, _("Cannot Add to the Group"), NULL);
	}
}

static void add_group(context_t *context)
{
	add_item(context, context->item, gpsm_newgrp(_("Unnamed group")));
}

static void add_mono(context_t *context)
{
	add_item(context, context->item, gpsm_newswfile(_("Unnamed track")));
}

gpsm_grp_t *glame_new_stereo_group(const char *label)
{
	gpsm_grp_t *group = gpsm_newgrp(label);
	gpsm_swfile_t *left = gpsm_newswfile(_("left"));
	gpsm_swfile_t *right = gpsm_newswfile(_("right"));

	gpsm_swfile_set_position(left, FILTER_PIPEPOS_LEFT);
	gpsm_swfile_set_position(right, FILTER_PIPEPOS_RIGHT);
	gpsm_grp_append(group, (gpsm_item_t *)left);
	gpsm_grp_append(group, (gpsm_item_t *)right);

	return group;
}

static void add_stereo(context_t *context)
{
	add_item(context, context->item,
		 glame_new_stereo_group(_("Unnamed stereo track")));
}

static void add_clipboard(context_t *context)
{
	add_item(context, context->item, clipboard_get());
}

static void link_selected(context_t *context)
{
	gpsm_item_t *source = get_gpsm(context->source);

	if (GPSM_ITEM_IS_GRP(source)) {
		add_item(context, context->target,
			 gpsm_grp_link((gpsm_grp_t *)source));
	} else {
		add_item(context, context->target,
			 gpsm_swfile_link((gpsm_swfile_t *)source));
	}
}

static void copy_selected(context_t *context)
{
	gpsm_item_t *source = get_gpsm(context->source);

	if (GPSM_ITEM_IS_GRP(source)) {
		add_item(context, context->target,
			 gpsm_grp_cow((gpsm_grp_t *)source));
	} else {
		add_item(context, context->target,
			 gpsm_swfile_cow((gpsm_swfile_t *)source));
	}
}

static void edit(context_t *context)
{
	glame_wave_window_open(context->widget, get_gpsm(context->item));
}

static void apply_operation(context_t *context)
{
	glame_operation_start(context->widget, context->plugin,
			      get_gpsm(context->item), 0, GLAME_WHOLE_ITEM);
}

static void group(context_t *context)
{
	gpsm_item_group(get_gpsm(context->item));
}

static void merge(context_t *context)
{
	gpsm_grp_merge((gpsm_grp_t *)get_gpsm(context->item));
}

static void flatten(context_t *context)
{
	if (gpsm_grp_flatten((gpsm_grp_t *)get_gpsm(context->item)) == -1) {
		show_error(context, _("Cannot Flatten the Group"),
			   _("Two tracks in the same row overlap, or there is "
			     "no space left. The group was not changed."));
	}
}

static void empty_confirmed(GObject *dialog, GAsyncResult *result,
			    gpointer data)
{
	gpsm_grp_t *deleted;

	if (is_confirmed(dialog, result)
	    && (deleted = gpsm_find_special(GPSM_GRP_DELETED_LABEL))) {
		gpsm_item_destroy((gpsm_item_t *)deleted);
		/* Or a crash would bring back a tree without its audio. */
		gpsm_sync();
	}
}

static void empty_deleted(context_t *context)
{
	ask(context, _("Empty [deleted]?"),
	    _("GLAME deletes the audio of everything in this group. You cannot "
	      "undo this."),
	    _("_Empty"), empty_confirmed, NULL);
}

static void delete_item(context_t *context)
{
	gpsm_item_t *gpsm = get_gpsm(context->item);

	if (gpsm == (gpsm_item_t *)gpsm_find_special(GPSM_GRP_DELETED_LABEL)) {
		empty_deleted(context);
	} else if (gpsm_item_delete(gpsm) == -1) {
		show_error(context, _("Cannot Move the Item to [deleted]"), NULL);
	}
}

static void reset_confirmed(GObject *dialog, GAsyncResult *result,
			    gpointer data)
{
	GlameItem *item = data;
	gpsm_item_t *gpsm = get_gpsm(item);

	if (is_confirmed(dialog, result) && gpsm) {
		gpsm_swfile_reset((gpsm_swfile_t *)gpsm);
	}
	g_object_unref(item);
}

static void reset(context_t *context)
{
	char *heading = g_strdup_printf(_("Reset “%s”?"),
		gpsm_item_label(get_gpsm(context->item)));

	ask(context, heading,
	    _("GLAME replaces the track with an empty one, and deletes its "
	      "audio. You cannot undo this."),
	    _("_Reset"), reset_confirmed, g_object_ref(context->item));
	g_free(heading);
}

static void properties(context_t *context)
{
	adw_dialog_present(ADW_DIALOG(glame_properties_new(context->item)),
			   context->widget);
}

static void sync_all(context_t *context)
{
	gpsm_sync();
}

static const operation_t operations[] = {
	{ "new-project", is_open, new_project },
	{ "edit", is_in_tree, edit },
	{ "apply-operation", has_audio, apply_operation, "s" },
	{ "add-group", is_vbox, add_group },
	{ "add-mono", is_vbox, add_mono },
	{ "add-stereo", is_vbox, add_stereo },
	{ "add-clipboard", is_vbox_with_clipboard, add_clipboard },
	{ "link-selected", has_source, link_selected },
	{ "copy-selected", has_source, copy_selected },
	{ "merge", has_items, merge },
	{ "flatten", is_normal_with_items, flatten },
	{ "group", is_track, group },
	{ "delete", can_delete, delete_item },
	{ "reset", is_track, reset },
	{ "properties", is_normal, properties },
	{ "empty-deleted", has_deleted, empty_deleted },
	{ "sync", is_open, sync_all },
};


/* The action group.
 */

static const operation_t *find_operation(const char *name)
{
	const operation_t *operation = operations;

	while (!g_str_equal(operation->name, name)) {
		operation++;
	}

	return operation;
}

static void activated(GSimpleAction *action, GVariant *parameter,
		      gpointer data)
{
	context_t *context = data;
	const operation_t *operation = find_operation(
		g_action_get_name(G_ACTION(action)));

	if (operation->applies(context)) {
		context->plugin = parameter
			? g_variant_get_string(parameter, NULL) : NULL;
		operation->run(context);
	}
}

static void free_context(gpointer data)
{
	context_t *context = data;

	g_clear_object(&context->item);
	g_clear_object(&context->target);
	g_clear_object(&context->source);
	g_free(context);
}

GActionGroup *glame_tree_actions_new(GtkWidget *widget)
{
	GSimpleActionGroup *actions = g_simple_action_group_new();
	context_t *context = g_new0(context_t, 1);
	guint i;

	context->widget = widget;
	g_object_set_data_full(G_OBJECT(actions), CONTEXT_KEY, context,
			       free_context);
	for (i = 0; i < G_N_ELEMENTS(operations); i++) {
		GSimpleAction *action = g_simple_action_new(operations[i].name,
			(const GVariantType *)operations[i].type);

		g_signal_connect(action, "activate", G_CALLBACK(activated),
				 context);
		g_action_map_add_action(G_ACTION_MAP(actions),
					G_ACTION(action));
		g_object_unref(action);
	}

	return G_ACTION_GROUP(actions);
}

void glame_tree_actions_update(GActionGroup *actions, GlameItem *item,
			       GlameItem *target, GlameItem *source)
{
	context_t *context = g_object_get_data(G_OBJECT(actions), CONTEXT_KEY);
	guint i;

	g_set_object(&context->item, item);
	g_set_object(&context->target, target);
	g_set_object(&context->source, source);
	for (i = 0; i < G_N_ELEMENTS(operations); i++) {
		GAction *action = g_action_map_lookup_action(
			G_ACTION_MAP(actions), operations[i].name);

		g_simple_action_set_enabled(G_SIMPLE_ACTION(action),
					    operations[i].applies(context));
	}
}
