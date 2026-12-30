/*
 * glame_param.c - rows that show and change filter parameters
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <float.h>
#include <limits.h>
#include <math.h>
#include <glib/gi18n.h>
#include <libguile.h>
#include "glame_curve.h"
#include "glame_entry_error.h"
#include "glame_forward.h"
#include "glame_knob.h"
#include "glame_param.h"

/* The control points of a curve. Saved networks contain these properties. */
#define CURVE_COUNT "curve-control-points"
#define CURVE_POINTS "curve-control-points-data"

/* Saved networks also have six decimals. A spin row has at most 20. */
#define MIN_DECIMALS 6
#define MAX_DECIMALS 20

typedef enum {
	KIND_NONE,
	KIND_SLIDER,
	KIND_KNOB,
	KIND_NUMBER,
	KIND_CHOICE,
	KIND_CURVE,
	KIND_FILE,
	KIND_TEXT
} kind_t;

typedef struct {
	double lower;
	double upper;
	double step;
	double page;
} range_t;

/* Belongs to its row. */
typedef struct {
	filter_param_t *param;		/* NULL once it is deleted */
	glame_forward_t *forward;
	kind_t kind;
	GtkWidget *row;

	GtkAdjustment *adjustment;	/* of a slider, knob or number */
	range_t range;
	int decimals;			/* that the texts can have */
	GtkWidget *value;		/* the text next to a slider */
	guint n_choices;
	GlameCurve *curve;
	GtkLabel *error;		/* in a row for text */

	gboolean updating;		/* the row, not the parameter */
} param_row_t;


/* What the parameter says about itself.
 */

static kind_t number_kind(filter_param_t *param)
{
	const char *hint = filterparam_get_property(param, FILTERPARAM_WIDGET);
	int type = filterparam_type(param);

	if (g_strcmp0(hint, "choice") == 0
	    && filterparam_get_property(param, FILTERPARAM_CHOICES)) {
		return KIND_CHOICE;
	}
	if (g_strcmp0(hint, "knob") == 0) {
		return KIND_KNOB;
	}
	if (g_strcmp0(hint, "slider") == 0
	    || type == FILTER_PARAMTYPE_POSITION
	    || type == FILTER_PARAMTYPE_SAMPLE) {
		return KIND_SLIDER;
	}

	return KIND_NUMBER;
}

static kind_t param_kind(filter_param_t *param)
{
	const char *hint = filterparam_get_property(param, FILTERPARAM_WIDGET);
	int type = filterparam_type(param);

	if (filterparam_get_property(param, FILTERPARAM_HIDDEN)
	    || type == FILTER_PARAMTYPE_POS) {
		return KIND_NONE;
	}
	if (FILTER_PARAM_IS_LONG(param) || FILTER_PARAM_IS_DOUBLE(param)) {
		return number_kind(param);
	}
	if (type == FILTER_PARAMTYPE_FILENAME
	    || (FILTER_PARAM_IS_STRING(param)
		&& g_strcmp0(hint, "file") == 0)) {
		return KIND_FILE;
	}
	if (FILTER_PARAM_IS_STRING(param)) {
		return KIND_TEXT;
	}

	return type == FILTER_PARAMTYPE_SBUF ? KIND_CURVE : KIND_NONE;
}

static range_t default_range(filter_param_t *param)
{
	if (FILTER_PARAM_IS_LONG(param)) {
		return (range_t){ -INT_MAX, INT_MAX, 1.0, 10.0 };
	}
	switch (filterparam_type(param)) {
	case FILTER_PARAMTYPE_TIME_MS:
		return (range_t){ 0.0, FLT_MAX, 1.0, 10.0 };
	case FILTER_PARAMTYPE_TIME_S:
		return (range_t){ 0.0, FLT_MAX, 0.1, 1.0 };
	case FILTER_PARAMTYPE_POSITION:
		return (range_t){ -G_PI, G_PI, G_PI / 16, G_PI / 4 };
	case FILTER_PARAMTYPE_SAMPLE:
		return (range_t){ -1.0, 1.0, 0.001, 0.05 };
	default:
		return (range_t){ -FLT_MAX, FLT_MAX, 0.1, 10.0 };
	}
}

static void read_hint(filter_param_t *param, const char *key, double *number)
{
	const char *hint = filterparam_get_property(param, key);
	char *end;
	double value;

	if (!hint) {
		return;
	}
	value = g_ascii_strtod(hint, &end);
	if (end != hint) {
		*number = value;
	}
}

static range_t param_range(filter_param_t *param)
{
	range_t range = default_range(param);

	read_hint(param, FILTERPARAM_MIN, &range.lower);
	read_hint(param, FILTERPARAM_MAX, &range.upper);
	read_hint(param, FILTERPARAM_STEP, &range.step);
	read_hint(param, FILTERPARAM_PAGE, &range.page);

	return range;
}

static char *param_title(filter_param_t *param)
{
	const char *title = filterparam_get_property(param, FILTERPARAM_LABEL);

	if (title) {
		return g_strdup(title);
	}
	title = filterparam_label(param);
	switch (filterparam_type(param)) {
	case FILTER_PARAMTYPE_TIME_MS:
		return g_strdup_printf("%s [ms]", title);
	case FILTER_PARAMTYPE_TIME_S:
		return g_strdup_printf("%s [s]", title);
	default:
		return g_strdup(title);
	}
}


/* Texts for numbers.
 */

/* Returns one decimal more than the step has, so that each step changes the
 * text of any value. */
static int count_decimals(double step)
{
	if (!(step > 0.0)) {
		return MIN_DECIMALS;
	}

	return CLAMP(ceil(1.0 - log10(step)), MIN_DECIMALS, MAX_DECIMALS);
}

static char *number_text(param_row_t *self, double value)
{
	char *text = g_strdup_printf("%.*f", self->decimals, value);
	char *end = text + strlen(text) - 1;

	while (*end == '0') {
		*end-- = '\0';
	}
	if (*end == '.') {
		*end = '\0';
	}
	if (g_str_equal(text, "-0")) {
		memmove(text, "0", 2);
	}

	return text;
}

typedef struct {
	const char *code;
	double value;
} format_call_t;

static SCM call_format(void *data)
{
	format_call_t *call = data;

	return scm_call_1(scm_c_eval_string(call->code),
			  scm_from_double(call->value));
}

/* Returns the text for a value, from the Scheme procedure of the parameter if
 * it has one. */
static char *format_value(double value, gpointer data)
{
	param_row_t *self = data;
	format_call_t call = { NULL, value };
	char *result, *text;
	size_t length;
	SCM string;

	if (self->param) {
		call.code = filterparam_get_property(self->param,
						     FILTERPARAM_FORMAT);
	}
	if (!call.code) {
		return number_text(self, value);
	}

	/* An error must not unwind through GTK. */
	string = scm_internal_catch(SCM_BOOL_T, call_format, &call,
				    scm_handle_by_message_noexit, NULL);
	if (!scm_is_string(string)) {
		return number_text(self, value);
	}
	result = scm_to_utf8_stringn(string, &length);
	text = g_strndup(result, length);
	free(result);

	return text;
}


/* Curves.
 */

static void show_curve(param_row_t *self)
{
	filter_buffer_t *buffer = self->param->u.buf;
	const char *text = filterparam_get_property(self->param, CURVE_POINTS);
	GArray *points = g_array_new(FALSE, FALSE, sizeof(graphene_point_t));
	guint n_samples = 0;
	char *end;

	while (text) {
		graphene_point_t point;

		point.x = g_ascii_strtod(text, &end);
		if (end == text) {
			break;
		}
		point.y = g_ascii_strtod(end, &end);
		g_array_append_val(points, point);
		text = end;
	}
	/* Scheme can set a buffer of any size. */
	if (buffer && fbuf_size(buffer) > (int)sizeof(sbuf_header_t)) {
		n_samples = sbuf_size(buffer);
	}
	glame_curve_set(self->curve, n_samples ? sbuf_buf(buffer) : NULL,
			n_samples, (graphene_point_t *)points->data,
			points->len);
	g_array_unref(points);
}

static void set_property(filter_param_t *param, const char *key,
			 const char *value)
{
	if (value) {
		filterparam_set_property(param, key, value);
	} else {
		glsdb_remove(filterparam_propertydb(param), key);
	}
}

/* Sets the samples together with the points that they come from. */
static int set_curve(filter_param_t *param, const char *count,
		     const char *points, filter_buffer_t *buffer)
{
	char *old_count = g_strdup(filterparam_get_property(param,
							    CURVE_COUNT));
	char *old_points = g_strdup(filterparam_get_property(param,
							     CURVE_POINTS));
	int result;

	/* Other rows read the points when the value changes. */
	set_property(param, CURVE_COUNT, count);
	set_property(param, CURVE_POINTS, points);
	result = filterparam_set(param, &buffer);
	if (result == -1) {
		set_property(param, CURVE_COUNT, old_count);
		set_property(param, CURVE_POINTS, old_points);
	}
	g_free(old_points);
	g_free(old_count);

	return result;
}

static int save_curve(filter_param_t *param, GlameCurve *curve)
{
	GString *text = g_string_new(NULL);
	const graphene_point_t *points;
	const float *samples;
	guint n_points, n_samples, i;
	filter_buffer_t *buffer;
	char *count;
	int result;

	points = glame_curve_get_points(curve, &n_points);
	for (i = 0; i < n_points; i++) {
		g_string_append_printf(text, "%13.8f %13.8f ",
				       points[i].x, points[i].y);
	}
	count = g_strdup_printf("%u", n_points);
	samples = glame_curve_get_samples(curve, &n_samples);
	buffer = sbuf_alloc(n_samples, NULL);
	memcpy(sbuf_buf(buffer), samples, n_samples * sizeof(float));

	result = set_curve(param, count, text->str, buffer);

	sbuf_unref(buffer);
	g_free(count);
	g_string_free(text, TRUE);

	return result;
}

int glame_param_copy(filter_param_t *dest, filter_param_t *source)
{
	if (param_kind(source) != KIND_CURVE) {
		return filterparam_set(dest, filterparam_val(source));
	}

	return set_curve(dest, filterparam_get_property(source, CURVE_COUNT),
			 filterparam_get_property(source, CURVE_POINTS),
			 source->u.buf);
}


/* From the parameter to the row.
 */

static double get_number(filter_param_t *param)
{
	return FILTER_PARAM_IS_LONG(param) ? filterparam_val_long(param)
		: filterparam_val_double(param);
}

/* The hints do not limit the parameter, so show a value outside the range as
 * it is. */
static void show_number(param_row_t *self)
{
	double value = get_number(self->param);
	char *text;

	gtk_adjustment_configure(self->adjustment, value,
				 MIN(self->range.lower, value),
				 MAX(self->range.upper, value),
				 self->range.step, self->range.page, 0.0);
	if (self->value) {
		text = format_value(value, self);
		gtk_label_set_text(GTK_LABEL(self->value), text);
		g_free(text);
	}
}

/* One item must be selected. So a value without a text gets an item of its own,
 * as long as the parameter has it. */
static void show_choice(param_row_t *self)
{
	AdwComboRow *row = ADW_COMBO_ROW(self->row);
	GtkStringList *list = GTK_STRING_LIST(adw_combo_row_get_model(row));
	double value = get_number(self->param);
	guint n = g_list_model_get_n_items(G_LIST_MODEL(list));
	guint selected = value >= 0 && value < self->n_choices
		? (guint)value : self->n_choices;

	if (selected == self->n_choices) {
		gtk_string_list_take(list, number_text(self, value));
	}
	adw_combo_row_set_selected(row, selected == self->n_choices
				   ? n : selected);
	gtk_string_list_splice(list, self->n_choices, n - self->n_choices,
			       NULL);
}

static void show_string(param_row_t *self, const char *string)
{
	GtkEditable *entry = GTK_EDITABLE(self->row);
	char *text = g_utf8_make_valid(string ? string : "", -1);

	/* Setting the same text would move the cursor. */
	if (!g_str_equal(text, gtk_editable_get_text(entry))) {
		gtk_editable_set_text(entry, text);
	}
	g_free(text);
}

static void mark_text(param_row_t *self, GtkAccessibleInvalidState state)
{
	glame_entry_set_error(self->row, self->error,
			      state == GTK_ACCESSIBLE_INVALID_TRUE
			      ? _("Not accepted") : NULL);
}

static void show_value(param_row_t *self)
{
	if (!self->param) {
		return;
	}
	/* Scheme code that formats a number can delete the row. */
	g_object_ref(self->row);
	self->updating = TRUE;
	switch (self->kind) {
	case KIND_SLIDER:
	case KIND_KNOB:
	case KIND_NUMBER:
		show_number(self);
		break;
	case KIND_CHOICE:
		show_choice(self);
		break;
	case KIND_CURVE:
		show_curve(self);
		break;
	case KIND_FILE:
	case KIND_TEXT:
		show_string(self, filterparam_val_string(self->param));
		mark_text(self, GTK_ACCESSIBLE_INVALID_FALSE);
		break;
	case KIND_NONE:
		break;
	}
	self->updating = FALSE;
	g_object_unref(self->row);
}

static void drop_param(param_row_t *self)
{
	if (self->param) {
		glame_forward_free(self->forward);
		self->param = NULL;
	}
}

/* Removes the row from a group, but not from another container in the group. A
 * group does not tell which rows it holds, so see where it puts a new one. */
static void leave_group(GtkWidget *row)
{
	GtkWidget *group = gtk_widget_get_ancestor(row,
						   ADW_TYPE_PREFERENCES_GROUP);
	GtkWidget *probe, *list;

	if (!group) {
		return;
	}
	probe = adw_preferences_row_new();
	adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), probe);
	list = gtk_widget_get_parent(probe);
	adw_preferences_group_remove(ADW_PREFERENCES_GROUP(group), probe);
	if (gtk_widget_get_parent(row) == list) {
		adw_preferences_group_remove(ADW_PREFERENCES_GROUP(group), row);
	}
}

static void param_signal(glsig_handler_t *handler, long sig, va_list va)
{
	param_row_t *self = glsig_handler_private(handler);

	if (sig == GLSIG_PARAM_CHANGED) {
		show_value(self);
		return;
	}

	drop_param(self);
	gtk_widget_set_sensitive(self->row, FALSE);
	leave_group(self->row);
}


/* From the row to the parameter. If it accepts the value, param_signal() has
 * already shown it.
 */

static void set_number(param_row_t *self, double value)
{
	long integer = lround(value);

	/* The set method can delete the filter. */
	g_object_ref(self->row);
	if (filterparam_set(self->param, FILTER_PARAM_IS_LONG(self->param)
			    ? (void *)&integer : (void *)&value) == -1) {
		show_value(self);
	}
	g_object_unref(self->row);
}

static void adjustment_changed(param_row_t *self)
{
	double value = gtk_adjustment_get_value(self->adjustment);
	char *old_text, *text;

	if (self->updating || !self->param) {
		return;
	}
	/* A number field that loses the focus rounds its value to what it
	 * shows. That is no change by the user. */
	old_text = number_text(self, get_number(self->param));
	text = number_text(self, value);
	if (g_str_equal(text, old_text)) {
		show_value(self);
	} else {
		set_number(self, value);
	}
	g_free(text);
	g_free(old_text);
}

static void choice_changed(param_row_t *self)
{
	guint selected = adw_combo_row_get_selected(ADW_COMBO_ROW(self->row));

	if (!self->updating && self->param && selected < self->n_choices) {
		set_number(self, selected);
	}
}

static void curve_changed(param_row_t *self)
{
	if (!self->param) {
		return;
	}
	g_object_ref(self->row);
	if (save_curve(self->param, self->curve) == -1) {
		show_value(self);
	}
	g_object_unref(self->row);
}

static void entry_changed(param_row_t *self)
{
	const char *text = gtk_editable_get_text(GTK_EDITABLE(self->row));

	if (!self->updating && self->param) {
		mark_text(self, filterparam_set_string(self->param, text) == -1
			  ? GTK_ACCESSIBLE_INVALID_TRUE
			  : GTK_ACCESSIBLE_INVALID_FALSE);
	}
}

/* Takes the file and the reference to the row. */
static void set_file(GtkWidget *row, GFile *file)
{
	param_row_t *self = g_object_get_data(G_OBJECT(row), "param");
	char *path = file ? g_file_get_path(file) : NULL;

	/* The name may not be UTF-8, so do not send it through the entry. */
	if (path && self->param
	    && filterparam_set_string(self->param, path) == -1) {
		self->updating = TRUE;
		show_string(self, path);
		self->updating = FALSE;
		mark_text(self, GTK_ACCESSIBLE_INVALID_TRUE);
	}
	g_free(path);
	g_clear_object(&file);
	g_object_unref(row);
}

static void open_file(GObject *dialog, GAsyncResult *result, gpointer row)
{
	set_file(row, gtk_file_dialog_open_finish(GTK_FILE_DIALOG(dialog),
						  result, NULL));
}

static void save_file(GObject *dialog, GAsyncResult *result, gpointer row)
{
	set_file(row, gtk_file_dialog_save_finish(GTK_FILE_DIALOG(dialog),
						  result, NULL));
}

static gboolean has_output(filter_t *filter)
{
	filter_port_t *port;

	filterportdb_foreach_port(filter_portdb(filter), port) {
		if (filterport_is_output(port)) {
			return TRUE;
		}
	}

	return FALSE;
}

static void choose_file(param_row_t *self)
{
	GtkWindow *window = GTK_WINDOW(gtk_widget_get_root(self->row));
	GtkFileDialog *dialog;
	const char *path;
	GFile *file;

	if (!self->param) {
		return;
	}
	dialog = gtk_file_dialog_new();
	path = filterparam_val_string(self->param);
	if (path && *path) {
		file = g_file_new_for_path(path);
		gtk_file_dialog_set_initial_file(dialog, file);
		g_object_unref(file);
	}
	/* A filter without an output writes the file. */
	if (has_output(filterparam_filter(self->param))) {
		gtk_file_dialog_open(dialog, window, NULL, open_file,
				     g_object_ref(self->row));
	} else {
		gtk_file_dialog_save(dialog, window, NULL, save_file,
				     g_object_ref(self->row));
	}
	g_object_unref(dialog);
}


/* The rows.
 */

/* Puts a control in a row. A screen reader needs the title at the control. */
static GtkWidget *control_row(GtkWidget *control, const char *title)
{
	GtkWidget *row = adw_action_row_new();

	gtk_widget_set_valign(control, GTK_ALIGN_CENTER);
	gtk_widget_set_margin_top(control, 6);
	gtk_widget_set_margin_bottom(control, 6);
	gtk_accessible_update_property(GTK_ACCESSIBLE(control),
				       GTK_ACCESSIBLE_PROPERTY_LABEL, title,
				       -1);
	adw_action_row_add_suffix(ADW_ACTION_ROW(row), control);

	return row;
}

static GtkWidget *slider_row(param_row_t *self, const char *title)
{
	GtkWidget *scale = gtk_scale_new(GTK_ORIENTATION_HORIZONTAL,
					 self->adjustment);
	GtkWidget *row = control_row(scale, title);

	gtk_widget_set_size_request(scale, 200, -1);
	self->value = gtk_label_new(NULL);
	/* The slider stays in place while the text changes. */
	gtk_label_set_width_chars(GTK_LABEL(self->value), self->decimals + 3);
	gtk_label_set_xalign(GTK_LABEL(self->value), 1.0);
	gtk_widget_add_css_class(self->value, "numeric");
	adw_action_row_add_suffix(ADW_ACTION_ROW(row), self->value);

	return row;
}

static gboolean number_output(AdwSpinRow *row, param_row_t *self)
{
	char *text = number_text(self, adw_spin_row_get_value(row));

	if (!g_str_equal(text, gtk_editable_get_text(GTK_EDITABLE(row)))) {
		gtk_editable_set_text(GTK_EDITABLE(row), text);
	}
	g_free(text);

	return TRUE;
}

static GtkWidget *number_row(param_row_t *self)
{
	/* The user can type as many decimals as number_text() shows. */
	GtkWidget *row = adw_spin_row_new(self->adjustment, 1.0,
		FILTER_PARAM_IS_LONG(self->param) ? 0 : self->decimals);

	/* Otherwise libadwaita 1.6 and later hide it from screen readers. */
	g_object_set(row, "accessible-role", GTK_ACCESSIBLE_ROLE_LIST_ITEM,
		     NULL);
	g_signal_connect(row, "output", G_CALLBACK(number_output), self);
	adw_spin_row_set_numeric(ADW_SPIN_ROW(row), TRUE);
	gtk_editable_set_width_chars(GTK_EDITABLE(row), 10);

	return row;
}

static GtkWidget *choice_row(param_row_t *self)
{
	GtkWidget *row = adw_combo_row_new();
	GtkStringList *list = gtk_string_list_new(NULL);
	char **lines = g_strsplit(filterparam_get_property(self->param,
							   FILTERPARAM_CHOICES),
				  "\n", -1);
	int i;

	for (i = 0; lines[i]; i++) {
		/* The translation of "" is the header of the catalogue. */
		gtk_string_list_append(list, *lines[i] ? _(lines[i]) : "");
	}
	self->n_choices = i;
	g_strfreev(lines);
	adw_combo_row_set_model(ADW_COMBO_ROW(row), G_LIST_MODEL(list));
	g_object_unref(list);
	g_signal_connect_swapped(row, "notify::selected",
				 G_CALLBACK(choice_changed), self);

	return row;
}

static GtkWidget *curve_row(param_row_t *self, const char *title)
{
	GtkWidget *curve = glame_curve_new();
	GtkWidget *row = control_row(curve, title);

	self->curve = GLAME_CURVE(curve);
	gtk_widget_set_tooltip_text(curve,
		_("Click to add a point, drag it out to remove it.\n"
		  "Arrow keys: move the selected point\n"
		  "Page Up, Page Down: select another point\n"
		  "Insert or Enter: add a point\n"
		  "Delete: remove the point"));
	g_signal_connect_swapped(curve, "changed", G_CALLBACK(curve_changed),
				 self);

	return row;
}

static GtkWidget *text_row(param_row_t *self)
{
	GtkWidget *row = adw_entry_row_new();
	GtkEventController *focus = gtk_event_controller_focus_new();
	GtkWidget *button;

	g_signal_connect_swapped(row, "changed", G_CALLBACK(entry_changed),
				 self);
	g_signal_connect_swapped(focus, "leave", G_CALLBACK(show_value), self);
	gtk_widget_add_controller(row, focus);

	self->error = GTK_LABEL(gtk_label_new(NULL));
	gtk_widget_add_css_class(GTK_WIDGET(self->error), "error");
	adw_entry_row_add_suffix(ADW_ENTRY_ROW(row), GTK_WIDGET(self->error));

	if (self->kind == KIND_FILE) {
		button = gtk_button_new_from_icon_name(
			"document-open-symbolic");
		gtk_widget_set_tooltip_text(button, _("Choose File"));
		gtk_widget_set_valign(button, GTK_ALIGN_CENTER);
		gtk_widget_add_css_class(button, "flat");
		g_signal_connect_swapped(button, "clicked",
					 G_CALLBACK(choose_file), self);
		adw_entry_row_add_suffix(ADW_ENTRY_ROW(row), button);
	}

	return row;
}

static GtkWidget *new_row(param_row_t *self, const char *title)
{
	switch (self->kind) {
	case KIND_SLIDER:
		return slider_row(self, title);
	case KIND_KNOB:
		return control_row(glame_knob_new(self->adjustment,
						  format_value, self), title);
	case KIND_NUMBER:
		return number_row(self);
	case KIND_CHOICE:
		return choice_row(self);
	case KIND_CURVE:
		return curve_row(self, title);
	default:
		return text_row(self);
	}
}

static void free_self(gpointer data)
{
	param_row_t *self = data;

	g_signal_handlers_disconnect_by_data(self->adjustment, self);
	g_object_unref(self->adjustment);
	g_free(self);
}

/* An entry has no space for more text below its title. */
static void set_help(GtkWidget *row, const char *title, const char *help)
{
	char *text = g_strstrip(g_strdup(help ? help : ""));

	if (!*text || g_ascii_strcasecmp(text, title) == 0) {
		g_free(text);
		return;
	}
	if (ADW_IS_ACTION_ROW(row)) {
		adw_action_row_set_subtitle(ADW_ACTION_ROW(row), text);
	} else {
		gtk_widget_set_tooltip_text(row, text);
	}
	g_free(text);
}

GtkWidget *glame_param_new(filter_param_t *param)
{
	kind_t kind = param_kind(param);
	param_row_t *self;
	char *title;

	if (kind == KIND_NONE) {
		return NULL;
	}

	self = g_new0(param_row_t, 1);
	self->param = param;
	self->kind = kind;
	self->range = param_range(param);
	self->decimals = count_decimals(self->range.step);
	self->adjustment = g_object_ref_sink(gtk_adjustment_new(0, 0, 0,
								0, 0, 0));
	title = param_title(param);
	self->row = new_row(self, title);
	g_object_set_data_full(G_OBJECT(self->row), "param", self, free_self);
	adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(self->row),
					   FALSE);
	adw_preferences_row_set_title(ADW_PREFERENCES_ROW(self->row), title);
	set_help(self->row, title,
		 filterparam_get_property(param, FILTERPARAM_DESCRIPTION));
	g_free(title);

	/* After the handlers of the control, so that it shows a refused value
	 * before the old one. */
	g_signal_connect_swapped(self->adjustment, "value-changed",
				 G_CALLBACK(adjustment_changed), self);
	self->forward = glame_forward_new(filterparam_emitter(param),
					  GLSIG_PARAM_CHANGED
					  | GLSIG_PARAM_DELETED,
					  GLAME_FORWARD_1_ARG,
					  param_signal, self);
	g_signal_connect_swapped(self->row, "destroy", G_CALLBACK(drop_param),
				 self);
	show_value(self);

	return self->row;
}

gboolean glame_param_is_editable(filter_param_t *param)
{
	return param_kind(param) != KIND_NONE;
}

gboolean glame_param_has_rows(filter_paramdb_t *db)
{
	filter_param_t *param;

	filterparamdb_foreach_param(db, param) {
		if (glame_param_is_editable(param)) {
			return TRUE;
		}
	}

	return FALSE;
}

GtkWidget *glame_param_panel_new(filter_paramdb_t *db)
{
	GtkWidget *panel = adw_preferences_group_new();
	filter_param_t *param;
	GtkWidget *row;

	filterparamdb_foreach_param(db, param) {
		row = glame_param_new(param);
		if (row) {
			adw_preferences_group_add(ADW_PREFERENCES_GROUP(panel),
						  row);
		}
	}

	return panel;
}
