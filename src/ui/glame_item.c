/*
 * glame_item.c - groups and tracks for GTK list widgets
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "glame_forward.h"
#include "glame_item.h"

struct _GlameItem {
	GObject parent_instance;

	gpsm_item_t *gpsm;		/* NULL once destroyed */
	glame_forward_t *item_signals;
	glame_forward_t *group_signals;	/* NULL for tracks */
	GListStore *children;		/* weak, the list references us */
};

enum {
	PROP_0,
	PROP_LABEL,
	PROP_SIZE,
	PROP_TRACKS,
	PROP_DURATION,
	PROP_SAMPLERATE,
	PROP_POSITION,
	PROP_GONE,
	N_PROPS
};

static GParamSpec *props[N_PROPS];

/* The GlameItem of each gpsm item that has one, without a reference. */
static GHashTable *items;

G_DEFINE_FINAL_TYPE(GlameItem, glame_item, G_TYPE_OBJECT)


/* The engine does not say which value changed. */
static void notify_values(GlameItem *self)
{
	int i;

	g_object_freeze_notify(G_OBJECT(self));
	for (i = PROP_LABEL; i < PROP_GONE; i++) {
		g_object_notify_by_pspec(G_OBJECT(self), props[i]);
	}
	g_object_thaw_notify(G_OBJECT(self));
}

/* Forgets the gpsm item, which is about to be destroyed or not needed. */
static void detach(GlameItem *self)
{
	g_clear_pointer(&self->item_signals, glame_forward_free);
	g_clear_pointer(&self->group_signals, glame_forward_free);
	self->gpsm = NULL;
}

static void handle_item(glsig_handler_t *handler, long sig, va_list va)
{
	/* Our users may drop their references meanwhile. */
	GlameItem *self = g_object_ref(glsig_handler_private(handler));
	gpsm_item_t *gpsm;

	GLSIGH_GETARGS1(va, gpsm);
	if (sig == GPSM_SIG_ITEM_DESTROY) {
		detach(self);
		g_object_notify_by_pspec(G_OBJECT(self), props[PROP_GONE]);
	}
	notify_values(self);
	/* Until here, glame_item_get() must return us. A new object would never
	 * hear that the item is destroyed. */
	if (sig == GPSM_SIG_ITEM_DESTROY) {
		g_hash_table_remove(items, gpsm);
	}
	g_object_unref(self);
}

static guint index_in_group(gpsm_grp_t *group, gpsm_item_t *child)
{
	gpsm_item_t *item;
	guint index = 0;

	gpsm_grp_foreach_item(group, item) {
		if (item == child) {
			break;
		}
		index++;
	}

	return index;
}

/* A new item is already in the group, a removed one is still there. */
static void handle_group(glsig_handler_t *handler, long sig, va_list va)
{
	GlameItem *self = glsig_handler_private(handler);
	GListStore *children = self->children;
	GlameItem *child;
	gpsm_grp_t *group;
	gpsm_item_t *gpsm;
	gboolean listed;
	guint index;

	if (!children) {
		return;
	}

	GLSIGH_GETARGS2(va, group, gpsm);
	g_object_ref(children);
	child = glame_item_get(gpsm);
	listed = g_list_store_find(children, child, &index);
	if (sig == GPSM_SIG_GRP_REMOVEITEM && listed) {
		g_list_store_remove(children, index);
	}
	/* A list made while the item was being added has it already. */
	if (sig == GPSM_SIG_GRP_NEWITEM && !listed) {
		g_list_store_insert(children, index_in_group(group, gpsm),
				    child);
	}
	g_object_unref(child);
	g_object_unref(children);
}

static int get_samplerate(gpsm_item_t *gpsm)
{
	if (!gpsm) {
		return -1;
	}
	if (GPSM_ITEM_IS_GRP(gpsm)) {
		return gpsm_group_common_samplerate((gpsm_grp_t *)gpsm);
	}

	return gpsm_swfile_samplerate(gpsm);
}

static double get_duration(gpsm_item_t *gpsm)
{
	int samplerate = get_samplerate(gpsm);

	if (samplerate <= 0) {
		return -1.0;
	}

	return (double)gpsm_item_hsize(gpsm) / samplerate;
}

static double get_position(gpsm_item_t *gpsm)
{
	if (!gpsm || !GPSM_ITEM_IS_SWFILE(gpsm)) {
		return 0.0;
	}

	return gpsm_swfile_position(gpsm);
}

static void get_property(GObject *object, guint id, GValue *value,
			 GParamSpec *pspec)
{
	gpsm_item_t *gpsm = GLAME_ITEM(object)->gpsm;

	switch (id) {
	case PROP_LABEL:
		g_value_set_string(value, gpsm ? gpsm_item_label(gpsm) : "");
		break;
	case PROP_SIZE:
		g_value_set_long(value, gpsm ? gpsm_item_hsize(gpsm) : 0);
		break;
	case PROP_TRACKS:
		g_value_set_long(value, gpsm ? gpsm_item_vsize(gpsm) : 0);
		break;
	case PROP_DURATION:
		g_value_set_double(value, get_duration(gpsm));
		break;
	case PROP_SAMPLERATE:
		g_value_set_int(value, get_samplerate(gpsm));
		break;
	case PROP_POSITION:
		g_value_set_double(value, get_position(gpsm));
		break;
	case PROP_GONE:
		g_value_set_boolean(value, !gpsm);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID(object, id, pspec);
	}
}

static void finalize(GObject *object)
{
	GlameItem *self = GLAME_ITEM(object);

	if (self->gpsm) {
		g_hash_table_remove(items, self->gpsm);
		detach(self);
	}
	G_OBJECT_CLASS(glame_item_parent_class)->finalize(object);
}

static void glame_item_class_init(GlameItemClass *class)
{
	const GParamFlags flags = G_PARAM_READABLE | G_PARAM_STATIC_STRINGS;
	GObjectClass *object_class = G_OBJECT_CLASS(class);

	object_class->get_property = get_property;
	object_class->finalize = finalize;

	props[PROP_LABEL] = g_param_spec_string("label", NULL, NULL, "", flags);
	props[PROP_SIZE] = g_param_spec_long("size", NULL, NULL,
					     0, G_MAXLONG, 0, flags);
	props[PROP_TRACKS] = g_param_spec_long("tracks", NULL, NULL,
					       0, G_MAXLONG, 0, flags);
	props[PROP_DURATION] = g_param_spec_double("duration", NULL, NULL,
						   -1.0, G_MAXDOUBLE, -1.0,
						   flags);
	props[PROP_SAMPLERATE] = g_param_spec_int("samplerate", NULL, NULL,
						  -1, G_MAXINT, -1, flags);
	props[PROP_POSITION] = g_param_spec_double("position", NULL, NULL,
						   -G_MAXDOUBLE, G_MAXDOUBLE,
						   0.0, flags);
	props[PROP_GONE] = g_param_spec_boolean("gone", NULL, NULL,
						FALSE, flags);
	g_object_class_install_properties(object_class, N_PROPS, props);
}

static void glame_item_init(GlameItem *self)
{
}

GlameItem *glame_item_get(gpsm_item_t *gpsm)
{
	GlameItem *self;

	if (!items) {
		items = g_hash_table_new(NULL, NULL);
	}
	if ((self = g_hash_table_lookup(items, gpsm))) {
		return g_object_ref(self);
	}

	self = g_object_new(GLAME_TYPE_ITEM, NULL);
	self->gpsm = gpsm;
	self->item_signals = glame_forward_new(gpsm_item_emitter(gpsm),
		GPSM_SIG_ITEM_CHANGED | GPSM_SIG_ITEM_DESTROY,
		GLAME_FORWARD_1_ARG, handle_item, self);
	if (GPSM_ITEM_IS_GRP(gpsm)) {
		self->group_signals = glame_forward_new(gpsm_item_emitter(gpsm),
			GPSM_SIG_GRP_NEWITEM | GPSM_SIG_GRP_REMOVEITEM,
			GLAME_FORWARD_2_ARGS, handle_group, self);
	}
	g_hash_table_insert(items, gpsm, self);

	return self;
}

gpsm_item_t *glame_item_get_gpsm(GlameItem *self)
{
	return self->gpsm;
}

gboolean glame_item_accepts_label(GlameItem *self, const char *label)
{
	char *stripped;
	gboolean accepted;

	if (!self->gpsm) {
		return FALSE;
	}
	if (strcmp(label, gpsm_item_label(self->gpsm)) == 0) {
		return TRUE;
	}
	stripped = g_strstrip(g_strdup(label));
	accepted = *stripped && !gpsm_is_special_label(stripped);
	g_free(stripped);

	return accepted;
}

gboolean glame_item_set_label(GlameItem *self, const char *label)
{
	char *stripped;

	if (!glame_item_accepts_label(self, label)) {
		return FALSE;
	}
	if (strcmp(label, gpsm_item_label(self->gpsm)) != 0) {
		stripped = g_strstrip(g_strdup(label));
		gpsm_item_set_label(self->gpsm, stripped);
		g_free(stripped);
	}

	return TRUE;
}

GListModel *glame_item_get_children(GlameItem *self)
{
	GlameItem *child;
	gpsm_item_t *gpsm;

	if (!self->gpsm || !GPSM_ITEM_IS_GRP(self->gpsm)) {
		return NULL;
	}
	if (self->children) {
		return G_LIST_MODEL(g_object_ref(self->children));
	}

	/* The list keeps us alive, because we update it. */
	g_set_weak_pointer(&self->children, g_list_store_new(GLAME_TYPE_ITEM));
	g_object_set_data_full(G_OBJECT(self->children), "glame-item",
			       g_object_ref(self), g_object_unref);
	gpsm_grp_foreach_item(self->gpsm, gpsm) {
		child = glame_item_get(gpsm);
		g_list_store_append(self->children, child);
		g_object_unref(child);
	}

	return G_LIST_MODEL(self->children);
}
