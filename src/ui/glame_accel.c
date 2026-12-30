/*
 * glame_accel.c - keyboard shortcuts that run Scheme code
 *
 * Copyright (C) 2001, 2002 Richard Guenther
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <glib/gi18n.h>
#include <glib/gstdio.h>
#include <libxml/parser.h>
#include <libxml/tree.h>
#include "glame_accel.h"
#include "glame_accel_dialog.h"
#include "glame_console.h"
#include "glame_network_file.h"

#define DEFAULTS "/io/github/malespiaut/Glame/default-accels"
/* What a file says instead of removing a default shortcut. The original GLAME
 * runs this, which does nothing. */
#define NO_CODE "#f"
#define ACCEL_KEY "glame-accel"
#define SCOPE_KEY "glame-accel-scope"
/* The modifiers that a shortcut can tell apart */
#define MODIFIERS (GLAME_ACCEL_MASK | GDK_SUPER_MASK)
/* The files number the modifiers as X11 does. Only Super differs in GDK. */
#define FILE_SUPER (1 << 6)

static const char *const scope_names[] = {
	[GLAME_ACCEL_PROJECT] = "swapfile",
	[GLAME_ACCEL_WAVE] = "waveview",
	[GLAME_ACCEL_NETWORK] = "filteredit"
};

static GListStore *lists[GLAME_ACCEL_N_SCOPES];

/* What a widget does with a key. */
typedef struct {
	glame_accel_scope_t scope;
	glame_accel_t accel;
	const char *action;		/* or NULL */
	const char *target;		/* of the action, or NULL */
} binding_t;

/* What the default shortcut of a key does without Scheme. The user may move
 * that code to another key. */
static const binding_t standard[] = {
#define KEY(scope, key, state, action) \
	{ GLAME_ACCEL_ ## scope, { GDK_KEY_ ## key, state, GLAME_ACCEL_MASK }, \
	  action }
	KEY(PROJECT, question, GDK_CONTROL_MASK, "win.shortcuts"),
	KEY(PROJECT, w, 0, "tree.edit"),
	KEY(WAVE, question, GDK_CONTROL_MASK, "win.shortcuts"),
	KEY(WAVE, x, GDK_CONTROL_MASK, "wave.cut"),
	KEY(WAVE, c, GDK_CONTROL_MASK, "wave.copy"),
	KEY(WAVE, v, GDK_CONTROL_MASK, "wave.paste"),
	KEY(WAVE, k, GDK_CONTROL_MASK, "wave.delete"),
	KEY(WAVE, z, GDK_CONTROL_MASK, "wave.undo"),
	KEY(WAVE, r, GDK_CONTROL_MASK, "wave.redo"),
	KEY(WAVE, s, GDK_CONTROL_MASK, "wave.export-selection"),
	KEY(WAVE, Page_Up, 0, "wave.zoom-out"),
	KEY(WAVE, Page_Down, 0, "wave.zoom-in"),
	KEY(WAVE, space, 0, "wave.play-marker"),
	KEY(WAVE, space, GDK_CONTROL_MASK, "wave.play-selection"),
	KEY(WAVE, r, 0, "wave.record-marker"),
	KEY(NETWORK, question, GDK_CONTROL_MASK, "win.shortcuts"),
	KEY(NETWORK, Delete, 0, "network.delete"),
	KEY(NETWORK, g, 0, "network.group"),
	KEY(NETWORK, u, 0, "network.ungroup"),
	KEY(NETWORK, c, 0, "network.collapse"),
	KEY(NETWORK, e, 0, "network.expand")
#undef KEY
};

/* The Scheme code of these. */
static char *default_codes[G_N_ELEMENTS(standard)];


/* Shortcuts.
 */

glame_accel_t *glame_accel_copy(const glame_accel_t *accel)
{
	glame_accel_t *copy = g_memdup2(accel, sizeof(*accel));

	copy->desc = g_strdup(accel->desc);
	copy->code = g_strdup(accel->code);

	return copy;
}

void glame_accel_free(glame_accel_t *accel)
{
	g_free(accel->desc);
	g_free(accel->code);
	g_free(accel);
}

/* Whether a symbol needs Shift depends on the keyboard. If it does, GTK does not
 * look at Shift, see gdk_key_event_matches(). Letters, the space bar and the
 * keypad are different. */
static gboolean is_symbol(guint key)
{
	if (key >= GDK_KEY_dead_grave
	    && key <= GDK_KEY_dead_longsolidusoverlay) {
		return TRUE;
	}

	return g_unichar_isgraph(gdk_keyval_to_unicode(key))
		&& gdk_keyval_to_lower(key) == gdk_keyval_to_upper(key)
		&& (key < GDK_KEY_KP_Space || key > GDK_KEY_KP_Equal);
}

/* Returns the modifiers that count for GTK. */
static guint get_mask(const glame_accel_t *accel)
{
	return is_symbol(accel->key) ? accel->mask & ~GDK_SHIFT_MASK
		: accel->mask;
}

/* Returns the key that a GtkKeyvalTrigger waits for. */
static guint get_key(const glame_accel_t *accel)
{
	return accel->key == GDK_KEY_ISO_Left_Tab ? GDK_KEY_Tab
		: gdk_keyval_to_lower(accel->key);
}

gboolean glame_accel_overlap(const glame_accel_t *a, const glame_accel_t *b)
{
	return get_key(a) == get_key(b)
		&& ((a->state ^ b->state) & get_mask(a) & get_mask(b)) == 0;
}

const char *glame_accel_scope_name(glame_accel_scope_t scope)
{
	return scope_names[scope];
}

GListModel *glame_accel_get_list(glame_accel_scope_t scope)
{
	return G_LIST_MODEL(lists[scope]);
}

const glame_accel_t *glame_accel_get(GtkShortcut *shortcut)
{
	return g_object_get_data(G_OBJECT(shortcut), ACCEL_KEY);
}

/* A text field, a menu or the values of a node need the keys themselves. The
 * space bar clicks a button. */
static gboolean uses_keys(GtkWidget *focus, GtkRoot *window,
			  const glame_accel_t *accel)
{
	return (GTK_IS_BUTTON(focus) && accel->key == GDK_KEY_space
		&& accel->state == 0)
		|| GTK_IS_TEXT(focus) || GTK_IS_TEXT_VIEW(focus)
		|| gtk_widget_get_native(focus) != GTK_NATIVE(window);
}

static gboolean run_shortcut(GtkWidget *widget, GVariant *args, gpointer data)
{
	const glame_accel_t *accel = data;
	GtkRoot *window = gtk_widget_get_root(widget);
	GtkWidget *focus = gtk_root_get_focus(window);

	if (focus && uses_keys(focus, window, accel)) {
		return GDK_EVENT_PROPAGATE;
	}
	/* The code may close the window. */
	g_object_ref(widget);
	/* The console shows the error. */
	if (!glame_console_run(accel->code)) {
		gdk_display_beep(gdk_display_get_default());
	}
	/* It may also delete what has the focus. Then no key would work. GTK
	 * notices that only when it draws the next frame. */
	window = gtk_widget_get_root(widget);
	focus = window ? gtk_root_get_focus(window) : NULL;
	if (window && (!focus || !gtk_widget_get_root(focus))) {
		gtk_widget_grab_focus(widget);
	}
	g_object_unref(widget);

	return GDK_EVENT_STOP;
}

/* One trigger for each combination of the modifiers that do not count. */
static GtkShortcutTrigger *new_trigger(const glame_accel_t *accel)
{
	const guint ignored = MODIFIERS & ~get_mask(accel);
	const guint state = accel->state & ~ignored;
	GtkShortcutTrigger *trigger = gtk_keyval_trigger_new(accel->key, state);
	guint more;

	for (more = ignored; more; more = (more - 1) & ignored) {
		trigger = gtk_alternative_trigger_new(trigger,
			gtk_keyval_trigger_new(accel->key, state | more));
	}

	return trigger;
}

/* Takes the accel. */
static GtkShortcut *new_shortcut(glame_accel_t *accel)
{
	GtkShortcut *shortcut = gtk_shortcut_new(new_trigger(accel),
		gtk_callback_action_new(run_shortcut, accel, NULL));

	g_object_set_data_full(G_OBJECT(shortcut), ACCEL_KEY, accel,
			       (GDestroyNotify)glame_accel_free);

	return shortcut;
}


/* The file format.
 */

static gboolean is_element(const xmlNode *node, const char *name)
{
	return node->type == XML_ELEMENT_NODE
		&& xmlStrEqual(node->name, BAD_CAST name);
}

static gboolean is_scope(xmlNode *node, glame_accel_scope_t scope)
{
	xmlChar *name;
	gboolean equal;

	if (!is_element(node, "scope")) {
		return FALSE;
	}
	name = xmlGetProp(node, BAD_CAST "scope");
	equal = xmlStrEqual(name, BAD_CAST scope_names[scope]);
	xmlFree(name);

	return equal;
}

/* Returns FALSE if there is something else than a number. */
static gboolean read_number(xmlNode *node, const char *name, guint *number)
{
	xmlChar *text = xmlGetProp(node, BAD_CAST name);
	gboolean valid = !text || sscanf((char *)text, "%i",
					 (int *)number) == 1;

	xmlFree(text);

	return valid;
}

static guint modifiers_from_file(guint number)
{
	return number & FILE_SUPER ? (number & ~FILE_SUPER) | GDK_SUPER_MASK
		: number & ~GDK_SUPER_MASK;
}

static guint modifiers_to_file(guint modifiers)
{
	return modifiers & GDK_SUPER_MASK
		? (modifiers & ~GDK_SUPER_MASK) | FILE_SUPER : modifiers;
}

/* gdk_keyval_name() returns a number for a key without a name, but
 * gdk_keyval_from_name() does not know these. */
static guint read_key(const char *name)
{
	guint64 number;

	if (g_str_has_prefix(name, "U+")
	    && g_ascii_string_to_unsigned(name + 2, 16, 1, 0x10ffff, &number,
					  NULL)) {
		return number | 0x01000000;
	}
	if (g_str_has_prefix(name, "0x")
	    && g_ascii_string_to_unsigned(name + 2, 16, 1, G_MAXUINT, &number,
					  NULL)) {
		return number;
	}

	return gdk_keyval_from_name(name);
}

/* Returns NULL if GLAME does not know what this is. Appends the reason to
 * problems, which can be NULL. */
static glame_accel_t *read_accel(xmlNode *node, GString *problems)
{
	glame_accel_t accel = { .mask = GLAME_ACCEL_MASK };
	glame_accel_t *copy = NULL;
	xmlChar *key, *desc, *code;

	if (!is_element(node, "accel")) {
		return NULL;
	}
	key = xmlGetProp(node, BAD_CAST "spec");
	desc = xmlGetProp(node, BAD_CAST "desc");
	code = xmlNodeGetContent(node);
	accel.key = key ? read_key((char *)key) : GDK_KEY_VoidSymbol;
	accel.desc = (char *)desc;
	accel.code = g_strstrip((char *)code);
	if (accel.key != GDK_KEY_VoidSymbol && *accel.code
	    && read_number(node, "state", &accel.state)
	    && read_number(node, "mask", &accel.mask)
	    /* Otherwise, no key press fits. */
	    && (accel.state & ~accel.mask) == 0
	    /* GTK cannot wait for Num Lock, for example. */
	    && (accel.state & ~(GLAME_ACCEL_MASK | FILE_SUPER)) == 0) {
		accel.state = modifiers_from_file(accel.state);
		accel.mask = modifiers_from_file(accel.mask);
		copy = glame_accel_copy(&accel);
	} else if (problems) {
		g_string_append_printf(problems,
			_("Line %li: the shortcut “%s” is not valid.\n"),
			xmlGetLineNo(node), key ? (char *)key : "");
	}
	xmlFree(key);
	xmlFree(desc);
	xmlFree(code);

	return copy;
}

/* Replaces the shortcuts with the same key. Takes the accel. */
static void put_accel(GPtrArray *accels, glame_accel_t *accel)
{
	guint place = accels->len;
	guint i = 0;

	while (i < accels->len) {
		if (glame_accel_overlap(g_ptr_array_index(accels, i), accel)) {
			g_ptr_array_remove_index(accels, i);
			place = MIN(place, i);
		} else {
			i++;
		}
	}
	g_ptr_array_insert(accels, MIN(place, accels->len), accel);
}

static void read_accels(xmlDoc *doc, glame_accel_scope_t scope,
			GPtrArray *accels, GString *problems)
{
	xmlNode *root = xmlDocGetRootElement(doc);
	xmlNode *group, *node;

	for (group = root ? root->children : NULL; group;
	     group = group->next) {
		if (!is_scope(group, scope)) {
			continue;
		}
		for (node = group->children; node; node = node->next) {
			glame_accel_t *accel = read_accel(node, problems);

			if (accel) {
				put_accel(accels, accel);
			}
		}
	}
}


/* Files.
 */

/* Returns NULL and a message if this is not XML. */
static xmlDoc *parse(const char *text, gsize size, char **problem)
{
	xmlParserCtxt *context = xmlNewParserCtxt();
	xmlDoc *doc = xmlCtxtReadMemory(context, text, size, NULL, NULL,
					XML_PARSE_NONET | XML_PARSE_NOERROR
					| XML_PARSE_NOWARNING);
	const xmlError *error = xmlCtxtGetLastError(context);

	if (!doc) {
		*problem = g_strdup_printf(_("Line %i: %s"),
					   error ? error->line : 0,
					   error && error->message
					   ? error->message : "");
	}
	xmlFreeParserCtxt(context);

	return doc;
}

static xmlDoc *new_doc(void)
{
	xmlDoc *doc = xmlNewDoc(BAD_CAST "1.0");

	xmlDocSetRootElement(doc, xmlNewNode(NULL, BAD_CAST "glame-accels"));

	return doc;
}

static xmlDoc *read_defaults(void)
{
	GBytes *bytes = g_resources_lookup_data(DEFAULTS, 0, NULL);
	char *problem = NULL;
	xmlDoc *doc = parse(g_bytes_get_data(bytes, NULL),
			    g_bytes_get_size(bytes), &problem);

	g_assert(doc);
	g_bytes_unref(bytes);

	return doc;
}

static char *get_filename(void)
{
	return g_build_filename(g_get_home_dir(), ".glame-accels", NULL);
}

/* Without a file, this is empty. Returns NULL and a message if the file cannot
 * be used. */
static xmlDoc *read_user_file(char **problem)
{
	char *filename = get_filename();
	GError *error = NULL;
	xmlDoc *doc = NULL;
	char *text;
	gsize size;

	if (g_file_get_contents(filename, &text, &size, &error)) {
		doc = parse(text, size, problem);
		g_free(text);
	} else if (g_error_matches(error, G_FILE_ERROR, G_FILE_ERROR_NOENT)) {
		doc = new_doc();
	} else {
		*problem = g_strdup(error->message);
	}
	g_clear_error(&error);
	g_free(filename);

	return doc;
}

static void remember_codes(glame_accel_scope_t scope, GPtrArray *accels)
{
	guint i, j;

	for (i = 0; i < G_N_ELEMENTS(standard); i++) {
		for (j = 0; j < accels->len && standard[i].scope == scope;
		     j++) {
			glame_accel_t *accel = g_ptr_array_index(accels, j);

			if (glame_accel_overlap(accel, &standard[i].accel)) {
				g_free(default_codes[i]);
				default_codes[i] = g_strdup(accel->code);
			}
		}
	}
}

static void fill_list(glame_accel_scope_t scope, GPtrArray *accels)
{
	GPtrArray *shortcuts = g_ptr_array_new_with_free_func(g_object_unref);
	guint i;

	for (i = 0; i < accels->len; i++) {
		glame_accel_t *accel = g_ptr_array_index(accels, i);

		/* The key does again what it does in GTK. */
		if (!g_str_equal(accel->code, NO_CODE)) {
			g_ptr_array_add(shortcuts,
					new_shortcut(glame_accel_copy(accel)));
		}
	}
	g_list_store_splice(lists[scope], 0,
			    g_list_model_get_n_items(
				    G_LIST_MODEL(lists[scope])),
			    shortcuts->pdata, shortcuts->len);
	g_ptr_array_unref(shortcuts);
}

/* The user's file can be NULL. */
static void use_files(xmlDoc *user, GString *problems)
{
	xmlDoc *defaults = read_defaults();
	guint i;

	for (i = 0; i < GLAME_ACCEL_N_SCOPES; i++) {
		GPtrArray *accels = g_ptr_array_new_with_free_func(
			(GDestroyNotify)glame_accel_free);

		read_accels(defaults, i, accels, NULL);
		remember_codes(i, accels);
		if (user) {
			read_accels(user, i, accels, problems);
		}
		fill_list(i, accels);
		g_ptr_array_unref(accels);
	}
	xmlFreeDoc(defaults);
}

char *glame_accel_load(void)
{
	GString *problems = g_string_new(NULL);
	char *problem = NULL;
	xmlDoc *user;
	guint i;

	for (i = 0; i < GLAME_ACCEL_N_SCOPES; i++) {
		if (!lists[i]) {
			lists[i] = g_list_store_new(GTK_TYPE_SHORTCUT);
		}
	}
	user = read_user_file(&problem);
	use_files(user, problems);
	if (user) {
		xmlFreeDoc(user);
	} else {
		g_string_append(problems, problem);
		g_free(problem);
	}

	return g_string_free(problems, problems->len == 0);
}


/* Changes.
 */

/* Without accel, removes all shortcuts of the scope. Leaves what GLAME does not
 * know. */
static void remove_nodes(xmlDoc *doc, glame_accel_scope_t scope,
			 const glame_accel_t *accel)
{
	xmlNode *root = xmlDocGetRootElement(doc);
	xmlNode *group, *node, *next;

	for (group = root->children; group; group = group->next) {
		if (!is_scope(group, scope)) {
			continue;
		}
		for (node = group->children; node; node = next) {
			glame_accel_t *found = read_accel(node, NULL);

			next = node->next;
			if (found && (!accel
				      || glame_accel_overlap(found, accel))) {
				xmlUnlinkNode(node);
				xmlFreeNode(node);
			}
			g_clear_pointer(&found, glame_accel_free);
		}
	}
}

static void set_number(xmlNode *node, const char *name, guint number)
{
	char text[16];

	g_snprintf(text, sizeof(text), "%u", number);
	xmlSetProp(node, BAD_CAST name, BAD_CAST text);
}

static void add_node(xmlDoc *doc, glame_accel_scope_t scope,
		     const glame_accel_t *accel, const char *code)
{
	xmlNode *root = xmlDocGetRootElement(doc);
	xmlNode *group = root->children;
	xmlNode *node;

	while (group && !is_scope(group, scope)) {
		group = group->next;
	}
	if (!group) {
		xmlNodeAddContent(root, BAD_CAST "\n");
		group = xmlNewChild(root, NULL, BAD_CAST "scope",
				    BAD_CAST "\n");
		xmlSetProp(group, BAD_CAST "scope",
			   BAD_CAST scope_names[scope]);
		xmlNodeAddContent(root, BAD_CAST "\n");
	}
	xmlNodeAddContent(group, BAD_CAST "  ");
	node = xmlNewTextChild(group, NULL, BAD_CAST "accel", BAD_CAST code);
	xmlNodeAddContent(group, BAD_CAST "\n");
	set_number(node, "state", modifiers_to_file(accel->state));
	if (accel->mask != GLAME_ACCEL_MASK) {
		set_number(node, "mask", modifiers_to_file(accel->mask));
	}
	xmlSetProp(node, BAD_CAST "spec",
		   BAD_CAST gdk_keyval_name(accel->key));
	if (accel->desc) {
		xmlSetProp(node, BAD_CAST "desc", BAD_CAST accel->desc);
	}
}

static gboolean is_default(glame_accel_scope_t scope,
			   const glame_accel_t *accel)
{
	GPtrArray *accels = g_ptr_array_new_with_free_func(
		(GDestroyNotify)glame_accel_free);
	xmlDoc *defaults = read_defaults();
	gboolean found = FALSE;
	guint i;

	read_accels(defaults, scope, accels, NULL);
	for (i = 0; i < accels->len; i++) {
		found |= glame_accel_overlap(g_ptr_array_index(accels, i),
					     accel);
	}
	xmlFreeDoc(defaults);
	g_ptr_array_unref(accels);

	return found;
}

/* The user may still want to repair the file. */
static gboolean keep_broken_file(const char *filename, GError **error)
{
	char *backup = g_strconcat(filename, ".broken", NULL);
	int result = g_rename(filename, backup);

	if (result == -1) {
		g_set_error_literal(error, G_FILE_ERROR,
				    g_file_error_from_errno(errno),
				    g_strerror(errno));
	}
	g_free(backup);

	return result == 0;
}

/* Somebody may have changed the file since it was loaded, so each change starts
 * with reading it. */
static xmlDoc *open_user_file(GError **error)
{
	char *problem = NULL;
	xmlDoc *doc = read_user_file(&problem);
	char *filename;

	if (doc) {
		return doc;
	}
	g_free(problem);
	filename = get_filename();
	if (keep_broken_file(filename, error)) {
		doc = new_doc();
	}
	g_free(filename);

	return doc;
}

/* Frees the document. */
static gboolean save_user_file(xmlDoc *doc, GError **error)
{
	char *filename = get_filename();
	gboolean success;
	xmlChar *text;
	int size;

	/* Not in the encoding that it had: UTF-16 contains zeros. */
	xmlDocDumpMemoryEnc(doc, &text, &size, "UTF-8");
	success = glame_network_file_write(filename, (char *)text, error);
	if (success) {
		use_files(doc, NULL);
	}
	xmlFree(text);
	xmlFreeDoc(doc);
	g_free(filename);

	return success;
}

gboolean glame_accel_change(glame_accel_scope_t scope, const glame_accel_t *old,
			    const glame_accel_t *new, GError **error)
{
	xmlDoc *doc = open_user_file(error);

	if (!doc) {
		return FALSE;
	}
	if (old) {
		remove_nodes(doc, scope, old);
		if (is_default(scope, old)) {
			add_node(doc, scope, old, NO_CODE);
		}
	}
	if (new) {
		remove_nodes(doc, scope, new);
		add_node(doc, scope, new, new->code);
	}

	return save_user_file(doc, error);
}

gboolean glame_accel_reset(glame_accel_scope_t scope, GError **error)
{
	xmlDoc *doc = open_user_file(error);

	if (!doc) {
		return FALSE;
	}
	remove_nodes(doc, scope, NULL);

	return save_user_file(doc, error);
}


/* The keys of the widgets.
 */

static GArray *bindings;

void glame_accel_bind_to(GtkWidgetClass *widget_class,
			 glame_accel_scope_t scope, guint key,
			 GdkModifierType modifiers, const char *action,
			 const char *target)
{
	const binding_t binding = {
		.scope = scope,
		.accel = {
			.key = key,
			.state = modifiers,
			.mask = MODIFIERS
		},
		.action = action,
		.target = target
	};

	if (!bindings) {
		bindings = g_array_new(FALSE, FALSE, sizeof(binding_t));
	}
	g_array_append_val(bindings, binding);
	if (action) {
		gtk_widget_class_add_binding_action(widget_class, key,
						    modifiers, action,
						    target ? "s" : NULL,
						    target);
	}
}

void glame_accel_bind(GtkWidgetClass *widget_class, glame_accel_scope_t scope,
		      guint key, GdkModifierType modifiers, const char *action)
{
	glame_accel_bind_to(widget_class, scope, key, modifiers, action, NULL);
}

gboolean glame_accel_is_bound(glame_accel_scope_t scope,
			      const glame_accel_t *accel)
{
	guint i;

	for (i = 0; bindings && i < bindings->len; i++) {
		const binding_t *binding = &g_array_index(bindings, binding_t,
							  i);

		if (binding->scope == scope
		    && glame_accel_overlap(&binding->accel, accel)) {
			return TRUE;
		}
	}

	return FALSE;
}


/* The keys in the menus. GTK shows those of the shortcuts whose action has the
 * name of the menu item, so give it such shortcuts, which never run.
 */

static void add_hint(GtkShortcutController *hints, const glame_accel_t *accel,
		     const char *action, const char *target)
{
	GtkShortcut *hint = gtk_shortcut_new(
		gtk_keyval_trigger_new(accel->key,
				       accel->state & get_mask(accel)),
		gtk_named_action_new(action));

	if (target) {
		gtk_shortcut_set_arguments(hint, g_variant_new_string(target));
	}
	gtk_shortcut_controller_add_shortcut(hints, hint);
}

/* GTK forgets the key of an action only when its shortcut is removed. */
static void remove_hints(GtkShortcutController *hints)
{
	while (g_list_model_get_n_items(G_LIST_MODEL(hints))) {
		GtkShortcut *hint = g_list_model_get_item(G_LIST_MODEL(hints),
							  0);

		gtk_shortcut_controller_remove_shortcut(hints, hint);
		g_object_unref(hint);
	}
}

/* Finds a shortcut with the key or, if that is NULL, with the code. */
static const glame_accel_t *find_accel(glame_accel_scope_t scope,
				       const glame_accel_t *key,
				       const char *code)
{
	GListModel *list = G_LIST_MODEL(lists[scope]);
	guint i;

	for (i = 0; i < g_list_model_get_n_items(list); i++) {
		GtkShortcut *shortcut = g_list_model_get_item(list, i);
		const glame_accel_t *accel = glame_accel_get(shortcut);

		/* The list keeps it. */
		g_object_unref(shortcut);
		if (key ? glame_accel_overlap(accel, key)
		    : g_str_equal(accel->code, code)) {
			return accel;
		}
	}

	return NULL;
}

/* If an action has several keys, the last hint wins. */
static void update_hints(GtkShortcutController *hints)
{
	const glame_accel_scope_t scope = GPOINTER_TO_INT(
		g_object_get_data(G_OBJECT(hints), SCOPE_KEY));
	const glame_accel_t *accel;
	guint i;

	remove_hints(hints);
	/* The widgets have already told GTK about these. */
	for (i = 0; bindings && i < bindings->len; i++) {
		const binding_t *binding = &g_array_index(bindings, binding_t,
							  i);

		if (binding->scope == scope && binding->action
		    && find_accel(scope, &binding->accel, NULL)) {
			add_hint(hints, &binding->accel, binding->action,
				 binding->target);
		}
	}
	remove_hints(hints);

	for (i = bindings ? bindings->len : 0; i-- > 0;) {
		const binding_t *binding = &g_array_index(bindings, binding_t,
							  i);

		if (binding->scope == scope && binding->action
		    && !find_accel(scope, &binding->accel, NULL)) {
			add_hint(hints, &binding->accel, binding->action,
				 binding->target);
		}
	}
	for (i = 0; i < G_N_ELEMENTS(standard); i++) {
		accel = standard[i].scope == scope && default_codes[i]
			? find_accel(scope, NULL, default_codes[i]) : NULL;
		if (accel) {
			add_hint(hints, accel, standard[i].action, NULL);
		}
	}
}

static void add_hints(GtkWidget *widget, glame_accel_scope_t scope)
{
	GtkEventController *hints = gtk_shortcut_controller_new();

	gtk_event_controller_set_propagation_phase(hints, GTK_PHASE_NONE);
	g_object_set_data(G_OBJECT(hints), SCOPE_KEY, GINT_TO_POINTER(scope));
	gtk_widget_add_controller(widget, hints);
	update_hints(GTK_SHORTCUT_CONTROLLER(hints));
	g_signal_connect_object(lists[scope], "items-changed",
				G_CALLBACK(update_hints), hints,
				G_CONNECT_SWAPPED);
}


/* Windows.
 */

static void shortcuts_action(GSimpleAction *action, GVariant *parameter,
			     gpointer window)
{
	const int scope = GPOINTER_TO_INT(g_object_get_data(window,
							    SCOPE_KEY));

	/* The project window shows those of all windows. */
	glame_accel_dialog_show(window, scope == GLAME_ACCEL_PROJECT ? ""
				: scope_names[scope], GLAME_ACCEL_EDIT);
}

static void add_controller(GtkWidget *widget, glame_accel_scope_t scope,
			   GtkPropagationPhase phase)
{
	GtkEventController *controller = gtk_shortcut_controller_new_for_model(
		G_LIST_MODEL(lists[scope]));

	gtk_event_controller_set_propagation_phase(controller, phase);
	gtk_widget_add_controller(widget, controller);
}

void glame_accel_install(AdwApplicationWindow *window, GtkWidget *view,
			 glame_accel_scope_t scope)
{
	static const GActionEntry actions[] = {
		{ "shortcuts", shortcuts_action }
	};

	g_object_set_data(G_OBJECT(window), SCOPE_KEY, GINT_TO_POINTER(scope));
	g_action_map_add_action_entries(G_ACTION_MAP(window), actions,
					G_N_ELEMENTS(actions), window);

	add_controller(view, scope, GTK_PHASE_CAPTURE);
	/* Elsewhere, a button with the focus uses the space bar first. Not on
	 * the window: GtkWindow also uses it, and dialogs are inside of it. */
	add_controller(adw_application_window_get_content(window), scope,
		       GTK_PHASE_BUBBLE);
	add_hints(GTK_WIDGET(window), scope);
	add_hints(view, scope);
}
