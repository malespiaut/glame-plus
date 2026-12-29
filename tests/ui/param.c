/* The rows for filter parameters show and change the parameter. */

#include <math.h>
#include "glame_curve.h"
#include "glame_knob.h"
#include "glame_param.h"
#include "glplugin.h"
#include "glscript.h"
#include "ui_test.h"

/* What the set method of all parameters here returns. */
static int set_result;

static int set_param(filter_param_t *param, const void *value)
{
	return set_result;
}

/* A window with the panel of a new filter. */
typedef struct {
	GtkWindow *window;
	GtkWidget *page;
	GtkWidget *panel;
	filter_t *filter;
} fixture_t;

static void init_fixture(fixture_t *fixture)
{
	set_result = 0;
	fixture->filter = filter_creat(NULL);
	fixture->page = adw_preferences_page_new();
	fixture->panel = NULL;
	fixture->window = GTK_WINDOW(adw_window_new());
	gtk_window_set_default_size(fixture->window, 640, 700);
	adw_window_set_content(ADW_WINDOW(fixture->window), fixture->page);
}

static void show_panel(fixture_t *fixture)
{
	fixture->panel = glame_param_panel_new(
		filter_paramdb(fixture->filter));
	adw_preferences_page_add(ADW_PREFERENCES_PAGE(fixture->page),
				 ADW_PREFERENCES_GROUP(fixture->panel));
	gtk_window_present(fixture->window);
}

static void free_fixture(fixture_t *fixture)
{
	gtk_window_destroy(fixture->window);
	filter_delete(fixture->filter);
}

static filter_param_t *add_number(fixture_t *fixture, const char *label,
				  int type, double value, const char *widget)
{
	filter_paramdb_t *db = filter_paramdb(fixture->filter);
	filter_param_t *param;

	if (type <= FILTER_PARAMTYPE_LONG_M) {
		param = filterparamdb_add_param_long(db, label, type, value,
						     FILTERPARAM_END);
	} else {
		param = filterparamdb_add_param_double(db, label, type, value,
						       FILTERPARAM_END);
	}
	if (widget) {
		filterparam_set_property(param, FILTERPARAM_WIDGET, widget);
	}
	param->set = set_param;

	return param;
}

static filter_param_t *add_string(fixture_t *fixture, const char *label,
				  int type, const char *value)
{
	filter_param_t *param = filterparamdb_add_param_string(
		filter_paramdb(fixture->filter), label, type, value,
		FILTERPARAM_END);

	param->set = set_param;

	return param;
}

static filter_param_t *add_curve(fixture_t *fixture)
{
	void *null = NULL;
	filter_param_t *param = filterparamdb_add_param(
		filter_paramdb(fixture->filter), "wave", FILTER_PARAMTYPE_SBUF,
		&null, FILTERPARAM_END);

	param->set = set_param;

	return param;
}

/* Returns the first widget of this type, or NULL. */
static GtkWidget *find(GtkWidget *widget, GType type)
{
	GtkWidget *child, *found;

	if (G_TYPE_CHECK_INSTANCE_TYPE(widget, type)) {
		return widget;
	}
	for (child = gtk_widget_get_first_child(widget); child;
	     child = gtk_widget_get_next_sibling(child)) {
		found = find(child, type);
		if (found) {
			return found;
		}
	}

	return NULL;
}

static GtkWidget *find_row(GtkWidget *panel, const char *title)
{
	GtkWidget *row = find(panel, ADW_TYPE_PREFERENCES_ROW);

	while (!g_str_equal(adw_preferences_row_get_title(
				    ADW_PREFERENCES_ROW(row)), title)) {
		row = gtk_widget_get_next_sibling(row);
	}

	return row;
}

static int count_rows(GtkWidget *panel)
{
	GtkWidget *row = find(panel, ADW_TYPE_PREFERENCES_ROW);
	int n = 0;

	for (; row; row = gtk_widget_get_next_sibling(row)) {
		n++;
	}

	return n;
}

static void run_scheme(const char *code)
{
	g_assert_true(scm_is_true(glame_gh_safe_eval_str(code)));
}


/* Each kind: set by the widget, set by the engine, refused.
 */

static void test_slider(GtkWindow *window)
{
	fixture_t fixture;
	filter_param_t *param;
	GtkRange *range;

	init_fixture(&fixture);
	param = add_number(&fixture, "slider", FILTER_PARAMTYPE_DOUBLE, 2.0,
			   "slider");
	filterparam_set_range(param, -10.0, 10.0, 0.5, 2.0);
	show_panel(&fixture);
	range = GTK_RANGE(find(fixture.panel, GTK_TYPE_SCALE));
	g_assert_cmpfloat(gtk_range_get_value(range), ==, 2.0);

	/* Values between two steps are valid. */
	gtk_range_set_value(range, 3.21);
	g_assert_cmpfloat(filterparam_val_double(param), ==, 3.21);
	g_assert_true(ui_has_label(fixture.panel, "3.21"));

	filterparam_set_double(param, -4.5);
	g_assert_cmpfloat(gtk_range_get_value(range), ==, -4.5);
	g_assert_true(ui_has_label(fixture.panel, "-4.5"));

	set_result = -1;
	gtk_range_set_value(range, 7.0);
	g_assert_cmpfloat(filterparam_val_double(param), ==, -4.5);
	g_assert_cmpfloat(gtk_range_get_value(range), ==, -4.5);

	free_fixture(&fixture);
}

static void test_knob(GtkWindow *window)
{
	fixture_t fixture;
	filter_param_t *param;
	GtkWidget *knob;

	init_fixture(&fixture);
	param = add_number(&fixture, "knob", FILTER_PARAMTYPE_LONG, 5, "knob");
	filterparam_set_range(param, 0.0, 20.0, 1.0, 4.0);
	show_panel(&fixture);
	knob = find(fixture.panel, GLAME_TYPE_KNOB);
	g_assert_true(gtk_widget_get_focusable(knob));

	ui_press_key(knob, GDK_KEY_Up, 0);
	g_assert_cmpint(filterparam_val_long(param), ==, 6);
	ui_press_key(knob, GDK_KEY_Page_Up, 0);
	g_assert_cmpint(filterparam_val_long(param), ==, 10);
	ui_press_key(knob, GDK_KEY_End, 0);
	g_assert_cmpint(filterparam_val_long(param), ==, 20);
	ui_press_key(knob, GDK_KEY_Right, 0);
	g_assert_cmpint(filterparam_val_long(param), ==, 20);
	ui_press_key(knob, GDK_KEY_Page_Down, 0);
	g_assert_cmpint(filterparam_val_long(param), ==, 16);
	ui_press_key(knob, GDK_KEY_Home, 0);
	g_assert_cmpint(filterparam_val_long(param), ==, 0);

	/* The knob starts from what the engine has set. */
	filterparam_set_long(param, 12);
	ui_press_key(knob, GDK_KEY_Down, 0);
	g_assert_cmpint(filterparam_val_long(param), ==, 11);

	set_result = -1;
	ui_press_key(knob, GDK_KEY_Down, 0);
	ui_press_key(knob, GDK_KEY_Down, 0);
	g_assert_cmpint(filterparam_val_long(param), ==, 11);
	set_result = 0;
	ui_press_key(knob, GDK_KEY_Down, 0);
	g_assert_cmpint(filterparam_val_long(param), ==, 10);

	free_fixture(&fixture);
}

static void test_number(GtkWindow *window)
{
	fixture_t fixture;
	filter_param_t *integer, *real;
	GtkWidget *rows[2];

	init_fixture(&fixture);
	integer = add_number(&fixture, "integer", FILTER_PARAMTYPE_LONG, 5,
			     NULL);
	real = add_number(&fixture, "real", FILTER_PARAMTYPE_DOUBLE, 0.25,
			  NULL);
	show_panel(&fixture);
	rows[0] = find_row(fixture.panel, "integer");
	rows[1] = find_row(fixture.panel, "real");
	g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(rows[0])), ==, "5");
	g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(rows[1])), ==,
			"0.25");

	gtk_editable_set_text(GTK_EDITABLE(rows[0]), "-42");
	adw_spin_row_update(ADW_SPIN_ROW(rows[0]));
	g_assert_cmpint(filterparam_val_long(integer), ==, -42);
	gtk_editable_set_text(GTK_EDITABLE(rows[1]), "0.0005");
	adw_spin_row_update(ADW_SPIN_ROW(rows[1]));
	g_assert_cmpfloat(filterparam_val_double(real), ==, 0.0005);

	filterparam_set_long(integer, 7);
	g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(rows[0])), ==, "7");

	set_result = -1;
	gtk_editable_set_text(GTK_EDITABLE(rows[0]), "8");
	adw_spin_row_update(ADW_SPIN_ROW(rows[0]));
	g_assert_cmpint(filterparam_val_long(integer), ==, 7);
	g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(rows[0])), ==, "7");

	/* Leaving the field does not round the value to what it shows. */
	set_result = 0;
	filterparam_set_double(real, 0.123456789);
	adw_spin_row_update(ADW_SPIN_ROW(rows[1]));
	g_assert_cmpfloat(filterparam_val_double(real), ==, 0.123456789);

	free_fixture(&fixture);
}

/* A LADSPA control with a range below 0.0001 has such a step. */
static void test_small_step(GtkWindow *window)
{
	/* The value is between two texts with as many decimals as the step. */
	const double start = 0.00000125, step = 0.0000001;
	const GType types[] = { GTK_TYPE_SCALE, GLAME_TYPE_KNOB,
				GTK_TYPE_SPIN_BUTTON };
	const char *widgets[] = { "slider", "knob", NULL };
	guint i;

	for (i = 0; i < G_N_ELEMENTS(types); i++) {
		fixture_t fixture;
		filter_param_t *param;
		GtkWidget *control;

		init_fixture(&fixture);
		param = add_number(&fixture, "small", FILTER_PARAMTYPE_DOUBLE,
				   start, widgets[i]);
		filterparam_set_range(param, 0.0, 0.00001, step, 0.000001);
		show_panel(&fixture);
		control = find(fixture.panel, types[i]);
		ui_press_key(control, GDK_KEY_Up, 0);
		g_assert_cmpfloat_with_epsilon(filterparam_val_double(param),
					       start + step, 1e-12);
		ui_press_key(control, GDK_KEY_Down, 0);
		ui_press_key(control, GDK_KEY_Down, 0);
		g_assert_cmpfloat_with_epsilon(filterparam_val_double(param),
					       start - step, 1e-12);
		if (types[i] == GTK_TYPE_SCALE) {
			g_assert_true(ui_has_label(fixture.panel,
						   "0.00000115"));
			ui_save_png(fixture.window, "param-small-step.png");
		}
		if (types[i] == GTK_TYPE_SPIN_BUTTON) {
			GtkWidget *row = find(fixture.panel,
					      ADW_TYPE_SPIN_ROW);

			g_assert_cmpstr(gtk_editable_get_text(
					GTK_EDITABLE(row)), ==, "0.00000115");
			filterparam_set_double(param, 0.00000123456789);
			adw_spin_row_update(ADW_SPIN_ROW(row));
			g_assert_cmpfloat(filterparam_val_double(param), ==,
					  0.00000123456789);
		}
		free_fixture(&fixture);
	}
}

static void test_choice(GtkWindow *window)
{
	fixture_t fixture;
	filter_param_t *param;
	AdwComboRow *row;

	init_fixture(&fixture);
	param = add_number(&fixture, "choice", FILTER_PARAMTYPE_LONG, 1,
			   "choice");
	filterparam_set_property(param, FILTERPARAM_CHOICES, "a\nb\n\nd");
	show_panel(&fixture);
	row = ADW_COMBO_ROW(find(fixture.panel, ADW_TYPE_COMBO_ROW));
	g_assert_cmpint(g_list_model_get_n_items(adw_combo_row_get_model(row)),
			==, 4);
	g_assert_cmpint(adw_combo_row_get_selected(row), ==, 1);

	adw_combo_row_set_selected(row, 3);
	g_assert_cmpint(filterparam_val_long(param), ==, 3);

	filterparam_set_long(param, 0);
	g_assert_cmpint(adw_combo_row_get_selected(row), ==, 0);

	set_result = -1;
	adw_combo_row_set_selected(row, 2);
	g_assert_cmpint(filterparam_val_long(param), ==, 0);
	g_assert_cmpint(adw_combo_row_get_selected(row), ==, 0);

	/* The list shows values without a text while the parameter has them. */
	set_result = 0;
	filterparam_set_long(param, 99);
	filterparam_set_long(param, -7);
	g_assert_cmpint(filterparam_val_long(param), ==, -7);
	g_assert_cmpint(adw_combo_row_get_selected(row), ==, 4);
	g_assert_cmpstr(gtk_string_object_get_string(
			adw_combo_row_get_selected_item(row)), ==, "-7");
	adw_combo_row_set_selected(row, 1);
	g_assert_cmpint(filterparam_val_long(param), ==, 1);
	g_assert_cmpint(g_list_model_get_n_items(adw_combo_row_get_model(row)),
			==, 4);

	free_fixture(&fixture);
}

static void test_strings(int type)
{
	fixture_t fixture;
	filter_param_t *param;
	GtkWidget *row, *other;

	init_fixture(&fixture);
	param = add_string(&fixture, "string", type, NULL);
	show_panel(&fixture);
	row = find(fixture.panel, ADW_TYPE_ENTRY_ROW);
	g_assert_cmpint(ui_has_label(row, "Choose File"), ==,
			type == FILTER_PARAMTYPE_FILENAME);
	g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(row)), ==, "");

	gtk_editable_set_text(GTK_EDITABLE(row), "say \"\xc3\xa9\"");
	g_assert_cmpstr(filterparam_val_string(param), ==, "say \"\xc3\xa9\"");
	gtk_editable_set_text(GTK_EDITABLE(row), "");
	g_assert_cmpstr(filterparam_val_string(param), ==, "");

	filterparam_set_string(param, "engine");
	g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(row)), ==,
			"engine");

	/* The user sees what is wrong until the focus leaves the row. */
	other = adw_entry_row_new();
	adw_preferences_group_add(ADW_PREFERENCES_GROUP(fixture.panel), other);
	gtk_widget_grab_focus(row);
	set_result = -1;
	gtk_editable_set_text(GTK_EDITABLE(row), "refused");
	g_assert_cmpstr(filterparam_val_string(param), ==, "engine");
	g_assert_true(gtk_widget_has_css_class(row, "error"));
	gtk_widget_grab_focus(other);
	g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(row)), ==,
			"engine");
	g_assert_false(gtk_widget_has_css_class(row, "error"));

	/* File names can have any bytes. Showing them changes nothing. */
	set_result = 0;
	filterparam_set_string(param, "\xff.wav");
	g_assert_cmpstr(filterparam_val_string(param), ==, "\xff.wav");
	g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(row)), ==,
			"\xef\xbf\xbd.wav");

	free_fixture(&fixture);
}

static void test_text(GtkWindow *window)
{
	test_strings(FILTER_PARAMTYPE_STRING);
}

static void test_file(GtkWindow *window)
{
	test_strings(FILTER_PARAMTYPE_FILENAME);
}

static void expect_points(GtkWidget *curve, guint expected)
{
	guint n;

	glame_curve_get_points(GLAME_CURVE(curve), &n);
	g_assert_cmpint(n, ==, expected);
}

static void test_curve(GtkWindow *window)
{
	fixture_t fixture;
	filter_param_t *param;
	filter_buffer_t *buffer;
	GtkWidget *curve, *other;
	const graphene_point_t *points;
	const float *samples;
	char *text;
	guint n;

	init_fixture(&fixture);
	param = add_curve(&fixture);
	show_panel(&fixture);
	curve = find(fixture.panel, GLAME_TYPE_CURVE);
	other = find(glame_param_new(param), GLAME_TYPE_CURVE);
	g_assert_true(gtk_widget_get_focusable(curve));
	expect_points(curve, 0);
	ui_press_key(curve, GDK_KEY_Delete, 0);
	g_assert_null(param->u.buf);

	/* A point at the start, one in the middle, one between them. */
	ui_press_key(curve, GDK_KEY_Insert, 0);
	ui_press_key(curve, GDK_KEY_Up, 0);
	ui_press_key(curve, GDK_KEY_Return, 0);
	ui_press_key(curve, GDK_KEY_Page_Up, 0);
	ui_press_key(curve, GDK_KEY_Insert, 0);
	ui_press_key(curve, GDK_KEY_Down, 0);
	points = glame_curve_get_points(GLAME_CURVE(curve), &n);
	g_assert_cmpint(n, ==, 3);
	g_assert_cmpfloat(points[0].x, ==, 0.0f);
	g_assert_cmpfloat_with_epsilon(points[0].y, 0.02, 1e-6);
	g_assert_cmpfloat_with_epsilon(points[1].x, 0.25, 1e-6);
	g_assert_cmpfloat_with_epsilon(points[1].y, 0.0, 1e-6);
	g_assert_cmpfloat_with_epsilon(points[2].x, 0.5, 1e-6);
	g_assert_cmpint(sbuf_size(param->u.buf), ==, 1000);
	g_assert_cmpfloat_with_epsilon(sbuf_buf(param->u.buf)[0], 0.02, 1e-6);
	g_assert_cmpstr(filterparam_get_property(param,
						 "curve-control-points"),
			==, "3");
	/* A second row shows the same. */
	expect_points(other, 3);

	/* A point does not pass its neighbour. */
	for (n = 0; n < 40; n++) {
		ui_press_key(curve, GDK_KEY_Right, 0);
	}
	points = glame_curve_get_points(GLAME_CURVE(curve), &n);
	g_assert_cmpfloat(points[1].x, <, points[2].x);
	ui_press_key(curve, GDK_KEY_Delete, 0);
	expect_points(curve, 2);

	/* A refused edit changes neither the value nor the points. */
	set_result = -1;
	buffer = param->u.buf;
	text = g_strdup(filterparam_get_property(param,
						 "curve-control-points-data"));
	ui_press_key(curve, GDK_KEY_Up, 0);
	ui_press_key(curve, GDK_KEY_Insert, 0);
	expect_points(curve, 2);
	g_assert_true(param->u.buf == buffer);
	g_assert_cmpstr(filterparam_get_property(param,
						 "curve-control-points-data"),
			==, text);
	g_free(text);

	/* The points do not belong to samples from somewhere else. */
	set_result = 0;
	buffer = sbuf_alloc(2, NULL);
	sbuf_buf(buffer)[0] = -1.0f;
	sbuf_buf(buffer)[1] = 1.0f;
	filterparam_set(param, &buffer);
	sbuf_unref(buffer);
	expect_points(curve, 0);
	samples = glame_curve_get_samples(GLAME_CURVE(curve), &n);
	g_assert_cmpint(n, ==, 2);
	g_assert_cmpfloat(samples[1], ==, 1.0f);

	g_object_unref(g_object_ref_sink(gtk_widget_get_ancestor(
		other, ADW_TYPE_PREFERENCES_ROW)));
	free_fixture(&fixture);
}

/* A curve without samples has no points, whatever the properties say. */
static void test_cleared_curve(GtkWindow *window)
{
	fixture_t fixture;
	filter_param_t *param;
	filter_buffer_t *buffers[] = { sbuf_alloc(0, NULL), NULL };
	GtkWidget *curve;
	guint i;

	init_fixture(&fixture);
	param = add_curve(&fixture);
	show_panel(&fixture);
	curve = find(fixture.panel, GLAME_TYPE_CURVE);
	ui_press_key(curve, GDK_KEY_Insert, 0);
	for (i = 0; i < G_N_ELEMENTS(buffers); i++) {
		ui_press_key(curve, GDK_KEY_Insert, 0);
		expect_points(curve, 2);

		g_assert_cmpint(filterparam_set(param, &buffers[i]), ==, 0);
		expect_points(curve, 0);
		ui_press_key(curve, GDK_KEY_Page_Up, 0);
		ui_press_key(curve, GDK_KEY_Insert, 0);
		expect_points(curve, 1);
		g_assert_cmpint(sbuf_size(param->u.buf), ==, 1000);
	}
	sbuf_unref(buffers[0]);
	free_fixture(&fixture);
}

/* A damaged network can have any control points. With samples of 0.0 they all
 * match, but those out of the graph must not be used. */
static void test_bad_points(GtkWindow *window)
{
	static const struct {
		const char *text;
		guint n_points;
	} cases[] = {
		{ "-3 0", 0 },
		{ "1000000 0", 0 },
		{ "nan 0", 0 },
		{ "0 nan", 0 },
		{ "0 0 nan 0", 0 },
		{ "0 0 nan 0 1 0", 0 },
		{ "-0.1 0 0.5 0", 0 },
		{ "0 0 5 0", 0 },
		{ "0 0 1 0", 2 },
		/* Too near to each other to move. */
		{ "0.5 0 0.5005 0 0.501 0", 3 },
		{ "0.999 0 0.9995 0 1 0", 3 }
	};
	fixture_t fixture;
	filter_param_t *param;
	filter_buffer_t *buffer;
	GtkWidget *curve;
	const graphene_point_t *points;
	const float *samples;
	guint i, j, n;

	for (i = 0; i < G_N_ELEMENTS(cases); i++) {
		init_fixture(&fixture);
		param = add_curve(&fixture);
		filterparam_set_property(param, "curve-control-points-data",
					 cases[i].text);
		buffer = sbuf_alloc(1000, NULL);
		memset(sbuf_buf(buffer), 0, 1000 * sizeof(SAMPLE));
		filterparam_set(param, &buffer);
		sbuf_unref(buffer);
		show_panel(&fixture);
		curve = find(fixture.panel, GLAME_TYPE_CURVE);
		expect_points(curve, cases[i].n_points);

		ui_press_key(curve, GDK_KEY_Insert, 0);
		ui_press_key(curve, GDK_KEY_Page_Down, 0);
		ui_press_key(curve, GDK_KEY_Insert, 0);
		ui_press_key(curve, GDK_KEY_Right, 0);
		points = glame_curve_get_points(GLAME_CURVE(curve), &n);
		g_assert_cmpint(n, >=, MAX(cases[i].n_points, 1));
		for (j = 0; j < n; j++) {
			g_assert_cmpfloat(points[j].x, >=, 0.0f);
			g_assert_cmpfloat(points[j].x, <=, 1.0f);
			g_assert_true(j == 0 || points[j].x > points[j - 1].x);
		}
		samples = glame_curve_get_samples(GLAME_CURVE(curve), &n);
		for (j = 0; j < n; j++) {
			g_assert_true(isfinite(samples[j]));
		}
		free_fixture(&fixture);
	}
}

/* Networks saved by the old GUI have control points. The samples here are from
 * its widget, gtk_curve_get_vector() of GTK 2.24, at every 111th position. */
static void test_old_curve(GtkWindow *window)
{
	static const float expected[] = {
		0.0000f, 0.5697f, 0.8231f, 0.4986f, -0.1912f,
		-0.7892f, -0.8630f, -0.3735f, 0.4151f, 1.0000f
	};
	fixture_t fixture;
	filter_param_t *param;
	filter_buffer_t *buffer;
	GtkWidget *curve;
	guint i;

	init_fixture(&fixture);
	param = add_curve(&fixture);
	filterparam_set_property(param, "curve-control-points", "4");
	filterparam_set_property(param, "curve-control-points-data",
		"   0.00000000    0.00000000    0.25000000    0.80000001 "
		"   0.60000002   -0.89999998    0.89999998    0.50000000 ");
	buffer = sbuf_alloc(G_N_ELEMENTS(expected), NULL);
	memcpy(sbuf_buf(buffer), expected, sizeof(expected));
	filterparam_set(param, &buffer);
	sbuf_unref(buffer);
	show_panel(&fixture);
	curve = find(fixture.panel, GLAME_TYPE_CURVE);
	expect_points(curve, 4);

	/* Any edit makes new samples. The first point is selected. */
	ui_press_key(curve, GDK_KEY_Up, 0);
	ui_press_key(curve, GDK_KEY_Down, 0);
	g_assert_cmpint(sbuf_size(param->u.buf), ==, 1000);
	for (i = 0; i < G_N_ELEMENTS(expected); i++) {
		g_assert_cmpfloat_with_epsilon(sbuf_buf(param->u.buf)[i * 111],
					       expected[i], 0.0002);
	}
	ui_save_png(fixture.window, "param-curve.png");

	free_fixture(&fixture);
}


/* All kinds.
 */

static void test_hidden(GtkWindow *window)
{
	fixture_t fixture;
	filter_param_t *param;

	init_fixture(&fixture);
	param = add_number(&fixture, "hidden", FILTER_PARAMTYPE_LONG, 0, NULL);
	filterparam_set_property(param, FILTERPARAM_HIDDEN, "1");
	filterparamdb_add_param_pos(filter_paramdb(fixture.filter));
	show_panel(&fixture);
	g_assert_cmpint(count_rows(fixture.panel), ==, 0);
	free_fixture(&fixture);
}

static void test_help(GtkWindow *window)
{
	fixture_t fixture;
	filter_param_t *param;

	init_fixture(&fixture);
	/* Not markup. */
	param = add_number(&fixture, "time", FILTER_PARAMTYPE_TIME_MS, 0, NULL);
	filterparam_set_property(param, FILTERPARAM_DESCRIPTION, "a < b & c\n");
	param = add_string(&fixture, "text", FILTER_PARAMTYPE_STRING, "");
	filterparam_set_property(param, FILTERPARAM_DESCRIPTION, "some help");
	show_panel(&fixture);
	g_assert_true(ui_has_label(fixture.panel, "time [ms]"));
	g_assert_true(ui_has_label(fixture.panel, "a < b & c"));
	g_assert_true(ui_has_label(fixture.panel, "some help"));
	free_fixture(&fixture);
}

/* The engine does not enforce the range of the hints. */
static void test_outside_range(GtkWindow *window)
{
	fixture_t fixture;
	filter_param_t *param;
	GtkRange *range;

	init_fixture(&fixture);
	param = add_number(&fixture, "sample", FILTER_PARAMTYPE_SAMPLE, 0.0,
			   NULL);
	show_panel(&fixture);
	range = GTK_RANGE(find(fixture.panel, GTK_TYPE_SCALE));
	filterparam_set_double(param, 5.0);
	g_assert_cmpfloat(filterparam_val_double(param), ==, 5.0);
	g_assert_cmpfloat(gtk_range_get_value(range), ==, 5.0);
	gtk_range_set_value(range, 0.5);
	gtk_range_set_value(range, 5.0);
	g_assert_cmpfloat(filterparam_val_double(param), ==, 1.0);
	free_fixture(&fixture);
}

/* A knob shows the texts of the Scheme procedure, or numbers if that fails. */
static void test_format(GtkWindow *window)
{
	static const char *formats[] = {
		"(lambda (x) (string-append (number->string x) \" dB\"))",
		"(lambda (x) (error \"This error is part of the test\"))",
		"(lambda (x) x)",
		"nonsense",
	};
	static const char *expected[] = { "0.5 dB", "0.5", "0.5", "0.5" };
	fixture_t fixture;
	filter_param_t *param;
	guint i;

	init_fixture(&fixture);
	param = add_number(&fixture, "sample", FILTER_PARAMTYPE_SAMPLE, 0.0,
			   NULL);
	show_panel(&fixture);
	for (i = 0; i < G_N_ELEMENTS(formats); i++) {
		filterparam_set_property(param, FILTERPARAM_FORMAT,
					 formats[i]);
		filterparam_set_double(param, 0.5);
		g_assert_true(ui_has_label(fixture.panel, expected[i]));
	}
	free_fixture(&fixture);
}

static void test_scheme(GtkWindow *window)
{
	GtkWidget *panel;
	filter_t *filter;

	run_scheme("(define test-net (net-new))"
		   "(define test-node (net-add-node test-net \"echo\"))"
		   "(define (test-param label params)"
		   "  (if (equal? (param-label (car params)) label)"
		   "      (car params)"
		   "      (test-param label (cdr params))))"
		   "(define test-time"
		   "  (test-param \"time\" (filter-params test-node)))"
		   "#t");
	filter = scm2filter(glame_gh_safe_eval_str("test-node"));
	panel = g_object_ref_sink(glame_param_panel_new(
		filter_paramdb(filter)));
	run_scheme("(begin (param-set! test-time 123.5) #t)");
	g_assert_cmpfloat(adw_spin_row_get_value(ADW_SPIN_ROW(
		find(panel, ADW_TYPE_SPIN_ROW))), ==, 123.5);
	adw_spin_row_set_value(ADW_SPIN_ROW(find(panel, ADW_TYPE_SPIN_ROW)),
			       10.0);
	run_scheme("(= 10 (param-value test-time))");
	g_object_unref(panel);
}

static void add_all_kinds(fixture_t *fixture)
{
	filter_param_t *param;

	add_curve(fixture);
	add_string(fixture, "file", FILTER_PARAMTYPE_FILENAME, "test.wav");
	add_string(fixture, "text", FILTER_PARAMTYPE_STRING, "some text");
	param = add_number(fixture, "choice", FILTER_PARAMTYPE_LONG, 1,
			   "choice");
	filterparam_set_property(param, FILTERPARAM_CHOICES, "Sine\nFractal");
	add_number(fixture, "number", FILTER_PARAMTYPE_RATE, 44100, NULL);
	add_number(fixture, "position", FILTER_PARAMTYPE_POSITION, 1.0, NULL);
	param = add_number(fixture, "gain", FILTER_PARAMTYPE_DOUBLE, 0.0,
			   "knob");
	filterparam_set_range(param, -80.0, 20.0, 1.0, 4.0);
	filterparam_set_property(param, FILTERPARAM_DESCRIPTION,
				 "volume of the track");
	filterparam_set_property(param, FILTERPARAM_FORMAT,
		"(lambda (x)"
		"  (string-append (number->string (inexact->exact (round x)))"
		"                 \" dB\"))");
}

static void test_delete_filter(GtkWindow *window)
{
	fixture_t fixture;
	GtkWidget *row;

	init_fixture(&fixture);
	add_all_kinds(&fixture);
	show_panel(&fixture);
	g_assert_cmpint(count_rows(fixture.panel), ==, 7);
	ui_save_png(fixture.window, "param-kinds.png");

	/* A row that is still in use, and one outside of a group. */
	row = g_object_ref(find(fixture.panel, ADW_TYPE_COMBO_ROW));
	filter_delete(fixture.filter);
	fixture.filter = NULL;
	g_assert_cmpint(count_rows(fixture.panel), ==, 0);
	adw_combo_row_set_selected(ADW_COMBO_ROW(row), 0);
	g_object_unref(row);
	ui_save_png(fixture.window, "param-deleted.png");

	free_fixture(&fixture);
}

/* A row in another container stays, also if that is in a group. */
static void test_delete_nested(GtkWindow *window)
{
	static const char *labels[] = { "in expander", "in list", "in group" };
	GtkWidget *list = gtk_list_box_new();
	GtkWidget *expander = adw_expander_row_new();
	GtkWidget *rows[3], *parents[3];
	AdwPreferencesGroup *group;
	fixture_t fixture;
	guint i;

	init_fixture(&fixture);
	show_panel(&fixture);
	group = ADW_PREFERENCES_GROUP(fixture.panel);
	for (i = 0; i < G_N_ELEMENTS(rows); i++) {
		rows[i] = g_object_ref_sink(glame_param_new(add_number(
			&fixture, labels[i],
			FILTER_PARAMTYPE_LONG, 5, NULL)));
	}
	adw_preferences_group_add(group, expander);
	adw_expander_row_add_row(ADW_EXPANDER_ROW(expander), rows[0]);
	adw_preferences_group_add(group, list);
	gtk_list_box_append(GTK_LIST_BOX(list), rows[1]);
	adw_preferences_group_add(group, rows[2]);
	for (i = 0; i < G_N_ELEMENTS(rows); i++) {
		parents[i] = gtk_widget_get_parent(rows[i]);
	}

	filter_delete(fixture.filter);
	fixture.filter = NULL;
	g_assert_true(gtk_widget_get_parent(rows[0]) == parents[0]);
	g_assert_true(gtk_widget_get_parent(rows[1]) == parents[1]);
	g_assert_null(gtk_widget_get_parent(rows[2]));
	g_assert_cmpint(count_rows(fixture.panel), ==, 1);
	for (i = 0; i < G_N_ELEMENTS(rows); i++) {
		g_assert_false(gtk_widget_get_sensitive(rows[i]));
		adw_spin_row_set_value(ADW_SPIN_ROW(rows[i]), 6.0);
		g_object_unref(rows[i]);
	}

	free_fixture(&fixture);
}

static int delete_other(filter_param_t *param, const void *value)
{
	filterparamdb_delete_param(
		filter_paramdb(filterparam_filter(param)), "other");

	return 0;
}

/* Deleting a parameter from the handler of a change. */
static void test_delete_in_set(GtkWindow *window)
{
	fixture_t fixture;
	filter_param_t *param;

	init_fixture(&fixture);
	param = add_number(&fixture, "sample", FILTER_PARAMTYPE_SAMPLE, 0.0,
			   NULL);
	param->set = delete_other;
	add_number(&fixture, "other", FILTER_PARAMTYPE_LONG, 0, NULL);
	show_panel(&fixture);
	g_assert_cmpint(count_rows(fixture.panel), ==, 2);
	gtk_range_set_value(GTK_RANGE(find(fixture.panel, GTK_TYPE_SCALE)),
			    0.5);
	g_assert_cmpint(count_rows(fixture.panel), ==, 1);
	free_fixture(&fixture);
}

static int count_editable(filter_paramdb_t *db)
{
	filter_param_t *param;
	int n = 0;

	filterparamdb_foreach_param(db, param) {
		n += filterparam_type(param) != FILTER_PARAMTYPE_POS
			&& !filterparam_get_property(param,
						     FILTERPARAM_HIDDEN);
	}

	return n;
}

/* The panel shows each plugin, changes nothing, and survives the filter. */
static void test_plugins(GtkWindow *window)
{
	plugin_t *plugin = NULL;
	int n_plugins = 0;

	while ((plugin = plugin_next(plugin))) {
		fixture_t fixture;
		char *before, *after;

		if (!plugin_query(plugin, PLUGIN_FILTER)) {
			continue;
		}
		g_test_message("%s", plugin_name(plugin));
		init_fixture(&fixture);
		filter_delete(fixture.filter);
		fixture.filter = filter_instantiate(plugin);
		g_assert_nonnull(fixture.filter);
		before = filterparamdb_to_string(
			filter_paramdb(fixture.filter), 1);
		show_panel(&fixture);
		g_assert_cmpint(count_rows(fixture.panel), ==,
				count_editable(filter_paramdb(fixture.filter)));
		if (g_strcmp0(plugin_name(plugin), "flanger") == 0) {
			ui_save_png(fixture.window, "param-flanger.png");
		} else {
			ui_save_png(fixture.window, "param-plugin.png");
		}
		after = filterparamdb_to_string(
			filter_paramdb(fixture.filter), 1);
		g_assert_cmpstr(after, ==, before);
		free(after);
		free(before);

		filter_delete(fixture.filter);
		fixture.filter = NULL;
		g_assert_cmpint(count_rows(fixture.panel), ==, 0);
		free_fixture(&fixture);
		n_plugins++;
	}
	g_test_message("%i plugins", n_plugins);
	g_assert_cmpint(n_plugins, >, 40);
}

void add_tests(void)
{
	ui_add_test("/param/slider", test_slider);
	ui_add_test("/param/knob", test_knob);
	ui_add_test("/param/number", test_number);
	ui_add_test("/param/small-step", test_small_step);
	ui_add_test("/param/choice", test_choice);
	ui_add_test("/param/text", test_text);
	ui_add_test("/param/file", test_file);
	ui_add_test("/param/curve", test_curve);
	ui_add_test("/param/cleared-curve", test_cleared_curve);
	ui_add_test("/param/bad-points", test_bad_points);
	ui_add_test("/param/old-curve", test_old_curve);
	ui_add_test("/param/hidden", test_hidden);
	ui_add_test("/param/help", test_help);
	ui_add_test("/param/outside-range", test_outside_range);
	ui_add_test("/param/format", test_format);
	ui_add_test("/param/scheme", test_scheme);
	ui_add_test("/param/delete-filter", test_delete_filter);
	ui_add_test("/param/delete-nested", test_delete_nested);
	ui_add_test("/param/delete-in-set", test_delete_in_set);
	ui_add_test("/param/plugins", test_plugins);
}
