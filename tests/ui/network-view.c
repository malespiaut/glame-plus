/* The network view shows a network and follows its changes. */

#include "glame_network_node.h"
#include "glame_network_pipe.h"
#include "glame_network_view.h"
#include "glconfig.h"
#include "glscript.h"
#include "ui_test.h"

#define WIDTH 500
#define HEIGHT 400

/* Replaced functions
 */

static GdkModifierType modifiers;

GdkModifierType __wrap_gtk_event_controller_get_current_event_state(
	GtkEventController *controller)
{
	return modifiers;
}

static GdkScrollUnit unit = GDK_SCROLL_UNIT_WHEEL;

GdkScrollUnit __wrap_gtk_event_controller_scroll_get_unit(
	GtkEventControllerScroll *controller)
{
	return unit;
}


typedef struct {
	filter_t *net;
	SCM handle;		/* Scheme deletes the network without it. */
	GtkWidget *view;
	GtkWidget *window;
} fixture_t;

/* Evaluates a procedure that gets the network. */
static SCM eval(fixture_t *fixture, const char *procedure)
{
	SCM result = scm_call_1(scm_c_eval_string(procedure), fixture->handle);

	/* Fail now, not at random, if nothing protects the network. */
	scm_gc();

	return result;
}

static void delete_network(fixture_t *fixture)
{
	filter_delete(fixture->net);
	scm_gc_unprotect_object(fixture->handle);
}

static gboolean is_mapped(gpointer widget)
{
	return gtk_widget_get_mapped(widget);
}

/* Shows what a Scheme procedure adds to a new network. */
static void show(fixture_t *fixture, GtkWindow *parent, const char *procedure)
{
	GtkWidget *scrolled = gtk_scrolled_window_new();

	fixture->net = filter_creat(NULL);
	fixture->handle = scm_gc_protect_object(filter2scm(fixture->net));
	eval(fixture, procedure);
	fixture->view = glame_network_view_new(fixture->net);
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scrolled),
				      fixture->view);

	fixture->window = gtk_window_new();
	gtk_window_set_transient_for(GTK_WINDOW(fixture->window), parent);
	gtk_window_set_default_size(GTK_WINDOW(fixture->window),
				    WIDTH, HEIGHT);
	gtk_window_set_child(GTK_WINDOW(fixture->window), scrolled);
	gtk_window_present(GTK_WINDOW(fixture->window));
	ui_wait_until(is_mapped, fixture->view);
	ui_save_png(GTK_WINDOW(fixture->window), "network.png");
}

static void finish(fixture_t *fixture)
{
	gtk_window_destroy(GTK_WINDOW(fixture->window));
	delete_network(fixture);
}

/* Waits until the view is laid out again. */
static void redraw(fixture_t *fixture)
{
	ui_save_png(GTK_WINDOW(fixture->window), "network.png");
}

static int count_children(GtkWidget *widget)
{
	GtkWidget *child = gtk_widget_get_first_child(widget);
	int n = 0;

	for (; child; child = gtk_widget_get_next_sibling(child)) {
		n++;
	}

	return n;
}

/* The others are nodes. */
static int count_pipes(fixture_t *fixture)
{
	GtkWidget *child = gtk_widget_get_first_child(fixture->view);
	int n = 0;

	for (; child; child = gtk_widget_get_next_sibling(child)) {
		n += GLAME_IS_NETWORK_PIPE(child);
	}

	return n;
}

static int count_nodes(fixture_t *fixture)
{
	return count_children(fixture->view) - count_pipes(fixture);
}

static GtkWidget *find_node(fixture_t *fixture, const char *name)
{
	filter_t *filter = filter_get_node(fixture->net, name);
	GtkWidget *node = gtk_widget_get_first_child(fixture->view);

	g_assert_nonnull(filter);
	while (node && (!GLAME_IS_NETWORK_NODE(node)
			|| glame_network_node_get_filter(
				GLAME_NETWORK_NODE(node)) != filter)) {
		node = gtk_widget_get_next_sibling(node);
	}

	return node;
}

static GtkWidget *get_part(GtkWidget *node, const char *part)
{
	return GTK_WIDGET(gtk_widget_get_template_child(node,
		GLAME_TYPE_NETWORK_NODE, part));
}

static GtkWidget *find_port(GtkWidget *node, const char *side,
			    const char *tooltip)
{
	GtkWidget *port = gtk_widget_get_first_child(get_part(node, side));

	while (port && g_strcmp0(gtk_widget_get_tooltip_text(port), tooltip)) {
		port = gtk_widget_get_next_sibling(port);
	}

	return port;
}

/* The position of the node in the view, not in the network. */
static graphene_rect_t get_area(fixture_t *fixture, GtkWidget *node)
{
	graphene_rect_t area;

	g_assert_true(gtk_widget_compute_bounds(node, fixture->view, &area));

	return area;
}

static GtkAdjustment *get_adjustment(fixture_t *fixture,
				     GtkOrientation orientation)
{
	GtkScrollable *view = GTK_SCROLLABLE(fixture->view);

	return orientation == GTK_ORIENTATION_HORIZONTAL
		? gtk_scrollable_get_hadjustment(view)
		: gtk_scrollable_get_vadjustment(view);
}

static GtkEventController *find_controller(GtkWidget *widget, GType type)
{
	GListModel *list = gtk_widget_observe_controllers(widget);
	GtkEventController *found = NULL;
	guint i;

	for (i = 0; i < g_list_model_get_n_items(list); i++) {
		GtkEventController *controller = g_list_model_get_item(list, i);

		if (G_TYPE_CHECK_INSTANCE_TYPE(controller, type)) {
			found = controller;
		}
		g_object_unref(controller);
	}
	g_object_unref(list);
	g_assert_nonnull(found);

	return found;
}

static void begin_drag(fixture_t *fixture, GtkWidget *widget)
{
	graphene_rect_t area = get_area(fixture, widget);
	graphene_point_t center;

	graphene_rect_get_center(&area, &center);
	g_signal_emit_by_name(find_controller(fixture->view,
					      GTK_TYPE_GESTURE_DRAG),
			      "drag-begin", (double)center.x,
			      (double)center.y);
}

static void drag_to(fixture_t *fixture, double x, double y)
{
	g_signal_emit_by_name(find_controller(fixture->view,
					      GTK_TYPE_GESTURE_DRAG),
			      "drag-update", x, y);
}

static void expect_position(fixture_t *fixture, const char *name,
			    const char *x, const char *y)
{
	filter_t *filter = filter_get_node(fixture->net, name);

	g_assert_cmpstr(filter_get_property(filter, "canvas_x"), ==, x);
	g_assert_cmpstr(filter_get_property(filter, "canvas_y"), ==, y);
}


/* Two nodes that are far from the origin. */
#define TWO_NODES \
	"(lambda (net)" \
	"  (define (add plugin name x y)" \
	"    (let ((node (filter-add-node net" \
	"                  (filter-new (plugin-get plugin)) name)))" \
	"      (set-property! node \"canvas_x\" x)" \
	"      (set-property! node \"canvas_y\" y)" \
	"      node))" \
	"  (add \"extend\" \"left\" \"-265.000000\" \"5.000000\")" \
	"  (add \"mix\" \"right\" \"-96.5\" \"118.0\"))"

#define FIND_NODE \
	"(define (find-node net name)" \
	"  (or-map (lambda (node)" \
	"            (and (string=? (filter-name node) name) node))" \
	"          (filter-nodes net)))"

static void test_load(GtkWindow *window)
{
	fixture_t fixture;
	GtkWidget *left, *right;
	graphene_rect_t left_area, right_area;

	show(&fixture, window, TWO_NODES);
	ui_save_png(GTK_WINDOW(fixture.window), "network-load.png");
	g_assert_cmpint(count_nodes(&fixture), ==, 2);

	left = find_node(&fixture, "left");
	right = find_node(&fixture, "right");
	g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(get_part(left, "name"))),
			==, "left");
	g_assert_cmpint(count_children(get_part(left, "inputs")), ==, 1);
	g_assert_cmpint(count_children(get_part(left, "outputs")), ==, 1);
	g_assert_true(gtk_widget_get_focusable(left));

	/* All of it is visible, although positions are negative. */
	left_area = get_area(&fixture, left);
	right_area = get_area(&fixture, right);
	g_assert_cmpfloat(left_area.origin.x, >=, 0);
	g_assert_cmpfloat(right_area.origin.x + right_area.size.width, <=,
			  WIDTH);
	g_assert_cmpfloat_with_epsilon(
		right_area.origin.x - left_area.origin.x, 168.5, 1);
	g_assert_cmpfloat_with_epsilon(
		right_area.origin.y - left_area.origin.y, 113, 1);

	/* Only looking at it changes nothing. */
	expect_position(&fixture, "left", "-265.000000", "5.000000");
	finish(&fixture);
}

/* A network that is saved in a script, with ports of its own. */
static void test_plugin(GtkWindow *window)
{
	fixture_t fixture;
	GtkWidget *extend, *one2n, *port;

	show(&fixture, window,
	     "(lambda (net)"
	     "  (let ((echo (filter-add-node net"
	     "          (filter-new (plugin-get \"echo2\")) \"echo\")))"
	     "    (filter-expand echo)"
	     "    (filter-delete echo)))");
	ui_save_png(GTK_WINDOW(fixture.window), "network-echo2.png");
	g_assert_cmpint(count_nodes(&fixture), ==, 5);

	extend = find_node(&fixture, "extend");
	port = gtk_widget_get_first_child(get_part(extend, "inputs"));
	g_assert_false(gtk_widget_has_css_class(port, "external"));

	eval(&fixture,
	     "(lambda (net)" FIND_NODE
	     "  (filternetwork_add_input net (find-node net \"extend\")"
	     "                           \"in\" \"in\" \"echo source\"))");
	port = gtk_widget_get_first_child(get_part(extend, "inputs"));
	g_assert_true(gtk_widget_has_css_class(port, "external"));
	one2n = find_node(&fixture, "one2n");
	port = gtk_widget_get_first_child(get_part(one2n, "inputs"));
	g_assert_false(gtk_widget_has_css_class(port, "external"));
	ui_save_png(GTK_WINDOW(fixture.window), "network-external.png");

	filterportdb_delete_port(filter_portdb(fixture.net), "in");
	port = gtk_widget_get_first_child(get_part(extend, "inputs"));
	g_assert_false(gtk_widget_has_css_class(port, "external"));
	finish(&fixture);
}

static void test_add_and_delete(GtkWindow *window)
{
	fixture_t fixture;
	graphene_rect_t area;

	show(&fixture, window, "(lambda (net) #t)");
	g_assert_null(gtk_widget_get_first_child(fixture.view));

	eval(&fixture, TWO_NODES);
	redraw(&fixture);
	g_assert_cmpint(count_nodes(&fixture), ==, 2);
	/* The newest one is on top. */
	g_assert_true(gtk_widget_get_last_child(fixture.view)
		      == find_node(&fixture, "right"));

	eval(&fixture,
	     "(lambda (net)" FIND_NODE
	     "  (filter-delete (find-node net \"left\")))");
	g_assert_cmpint(count_nodes(&fixture), ==, 1);
	g_assert_nonnull(find_node(&fixture, "right"));

	eval(&fixture,
	     "(lambda (net)" FIND_NODE
	     "  (set-property! (find-node net \"right\")"
	     "                 \"canvas_x\" \"-120\"))");
	area = get_area(&fixture, find_node(&fixture, "right"));
	redraw(&fixture);
	g_assert_cmpfloat_with_epsilon(
		area.origin.x
		- get_area(&fixture, find_node(&fixture, "right")).origin.x,
		23.5, 1);

	/* It stays alive, but not in the network. */
	eval(&fixture,
	     "(lambda (net)" FIND_NODE
	     "  (filter-remove (find-node net \"right\")))");
	g_assert_null(gtk_widget_get_first_child(fixture.view));
	redraw(&fixture);
	finish(&fixture);
}

static gpointer change_and_remove(gpointer filter)
{
	glsig_emit(filter_emitter((filter_t *)filter), GLSIG_FILTER_CHANGED,
		   filter);
	filter_remove(filter);

	return NULL;
}

/* The view hears of both when the node has no network anymore. */
static void test_remove_in_thread(GtkWindow *window)
{
	fixture_t fixture;
	filter_t *filter;

	show(&fixture, window, TWO_NODES);
	filter = filter_get_node(fixture.net, "left");
	g_thread_join(g_thread_new("remove", change_and_remove, filter));
	redraw(&fixture);
	g_assert_cmpint(count_children(fixture.view), ==, 1);

	filter_delete(filter);
	finish(&fixture);
}

static void test_ports(GtkWindow *window)
{
	fixture_t fixture;
	GtkWidget *node;
	filter_port_t *port;

	show(&fixture, window, TWO_NODES);
	node = find_node(&fixture, "right");

	port = filterportdb_add_port(
		filter_portdb(filter_get_node(fixture.net, "right")), "new",
		FILTER_PORTTYPE_ANY, FILTER_PORTFLAG_OUTPUT,
		FILTERPORT_DESCRIPTION, "a port", FILTERPORT_END);
	g_assert_nonnull(find_port(node, "outputs", "new: a port"));
	g_assert_null(find_port(node, "inputs", "new: a port"));
	redraw(&fixture);

	scm_call_3(scm_c_eval_string("set-property!"), port2scm(port),
		   scm_from_utf8_string(FILTERPORT_DESCRIPTION),
		   scm_from_utf8_string("changed"));
	g_assert_nonnull(find_port(node, "outputs", "new: changed"));

	/* LADSPA plugins can use any encoding. */
	filterport_set_property(port, FILTERPORT_DESCRIPTION, "caf\xe9");
	glame_network_node_sync(GLAME_NETWORK_NODE(node));
	g_assert_nonnull(find_port(node, "outputs", "new: caf\uFFFD"));

	filterport_delete(port);
	g_assert_cmpint(count_children(get_part(node, "outputs")), ==, 1);
	finish(&fixture);
}

static void test_move(GtkWindow *window)
{
	fixture_t fixture;
	GtkWidget *left;
	graphene_rect_t before, after;
	GtkAdjustment *adjustment;
	SCM position;
	char *text;

	show(&fixture, window, TWO_NODES);
	left = find_node(&fixture, "left");
	before = get_area(&fixture, left);

	begin_drag(&fixture, get_part(left, "icon"));
	g_assert_true(gtk_widget_get_last_child(fixture.view) == left);
	g_assert_true(gtk_window_get_focus(GTK_WINDOW(fixture.window))
		      == left);
	expect_position(&fixture, "left", "-265.000000", "5.000000");
	drag_to(&fixture, 10, 10);
	expect_position(&fixture, "left", "-255.0", "15.0");
	drag_to(&fixture, 0, 0);
	expect_position(&fixture, "left", "-265.0", "5.0");
	drag_to(&fixture, 30.5, -40);
	expect_position(&fixture, "left", "-234.5", "-35.0");
	expect_position(&fixture, "right", "-96.5", "118.0");
	redraw(&fixture);
	after = get_area(&fixture, left);
	g_assert_cmpfloat_with_epsilon(after.origin.x - before.origin.x,
				       30.5, 1);
	g_assert_cmpfloat_with_epsilon(after.origin.y - before.origin.y,
				       -40, 1);

	position = eval(&fixture,
			"(lambda (net)" FIND_NODE
			"  (get-property (find-node net \"left\")"
			"                \"canvas_x\"))");
	text = scm_to_utf8_string(position);
	g_assert_cmpstr(text, ==, "-234.5");
	free(text);

	/* Out of the window: nothing else moves, but one can scroll there. */
	before = get_area(&fixture, find_node(&fixture, "right"));
	begin_drag(&fixture, get_part(left, "name"));
	drag_to(&fixture, -600, 0);
	redraw(&fixture);
	after = get_area(&fixture, find_node(&fixture, "right"));
	g_assert_true(graphene_rect_equal(&before, &after));
	adjustment = get_adjustment(&fixture, GTK_ORIENTATION_HORIZONTAL);
	g_assert_cmpfloat(gtk_adjustment_get_lower(adjustment), <=, -834.5);
	gtk_adjustment_set_value(adjustment, -850);
	redraw(&fixture);
	g_assert_cmpfloat_with_epsilon(get_area(&fixture, left).origin.x,
				       15.5, 1);
	finish(&fixture);
}

static void test_no_move(GtkWindow *window)
{
	fixture_t fixture;
	GtkWidget *left;

	show(&fixture, window, TWO_NODES);
	left = find_node(&fixture, "left");

	/* Neither a click nor a port moves the node, nor does free space. */
	begin_drag(&fixture, get_part(left, "icon"));
	drag_to(&fixture, 0, 0);
	drag_to(&fixture, 1, 1);
	begin_drag(&fixture, gtk_widget_get_first_child(
			   get_part(left, "inputs")));
	drag_to(&fixture, 50, 50);
	begin_drag(&fixture, fixture.view);
	drag_to(&fixture, 50, 50);
	expect_position(&fixture, "left", "-265.000000", "5.000000");
	finish(&fixture);
}

static void test_focus_scrolls(GtkWindow *window)
{
	fixture_t fixture;
	GtkWidget *left;
	graphene_rect_t area;

	show(&fixture, window, TWO_NODES);
	left = find_node(&fixture, "left");
	filter_set_property(filter_get_node(fixture.net, "left"),
			    "canvas_x", "5000");
	gtk_widget_queue_allocate(fixture.view);
	redraw(&fixture);
	g_assert_cmpfloat(get_area(&fixture, left).origin.x, >, WIDTH);

	gtk_widget_grab_focus(find_node(&fixture, "right"));
	gtk_widget_child_focus(fixture.window, GTK_DIR_TAB_BACKWARD);
	/* The ports of a node follow it. */
	g_assert_true(gtk_window_get_focus(GTK_WINDOW(fixture.window))
		      == gtk_widget_get_first_child(
			      get_part(left, "outputs")));
	redraw(&fixture);
	area = get_area(&fixture, left);
	g_assert_cmpfloat(area.origin.x + area.size.width, <=, WIDTH);
	finish(&fixture);
}

static gboolean has_values(gpointer node)
{
	return gtk_widget_get_visible(get_part(node, "popover"));
}

static void test_values(GtkWindow *window)
{
	fixture_t fixture;
	GtkWidget *node;
	GtkEventController *motion;
	gint64 start;

	show(&fixture, window, TWO_NODES);
	node = find_node(&fixture, "left");
	motion = find_controller(get_part(node, "icon"),
				 GTK_TYPE_EVENT_CONTROLLER_MOTION);
	glame_config_set_long("edit_filter/popupTimeout", 300);

	start = g_get_monotonic_time();
	g_signal_emit_by_name(motion, "enter", 1.0, 1.0);
	g_assert_false(has_values(node));
	ui_wait_until(has_values, node);
	g_assert_cmpint(g_get_monotonic_time() - start, >=, 290 * 1000);
	g_assert_nonnull(strstr(gtk_label_get_text(
		GTK_LABEL(get_part(node, "values"))), "\ntime: "));

	g_signal_emit_by_name(motion, "leave");
	g_assert_false(has_values(node));

	/* The network may go away before or while the values show. */
	g_signal_emit_by_name(motion, "enter", 1.0, 1.0);
	filter_delete(filter_get_node(fixture.net, "left"));
	node = find_node(&fixture, "right");
	motion = find_controller(get_part(node, "icon"),
				 GTK_TYPE_EVENT_CONTROLLER_MOTION);
	g_signal_emit_by_name(motion, "enter", 1.0, 1.0);
	ui_wait_until(has_values, node);
	finish(&fixture);
}

/* The surface is 1 pixel wide until the X server gives it its size. */
static gboolean has_size(gpointer surface)
{
	return gdk_surface_get_width(surface) > 1;
}

/* GTK draws the values in a surface that is larger than what the user sees. It
 * must not cover the node, where it can take the pointer. */
static void expect_apart(fixture_t *fixture, GtkWidget *node,
			 GdkGravity gravity)
{
	GtkNative *native = GTK_NATIVE(get_part(node, "popover"));
	GtkEventController *motion = find_controller(
		get_part(node, "icon"), GTK_TYPE_EVENT_CONTROLLER_MOTION);
	graphene_rect_t area, values;
	GdkSurface *surface;
	double x, y;

	g_signal_emit_by_name(motion, "enter", 1.0, 1.0);
	ui_wait_until(has_values, node);
	surface = gtk_native_get_surface(native);
	ui_wait_until(has_size, surface);
	g_assert_cmpint(gdk_popup_get_rect_anchor(GDK_POPUP(surface)), ==,
			gravity);

	g_assert_true(gtk_widget_compute_bounds(node, fixture->window, &area));
	gtk_native_get_surface_transform(GTK_NATIVE(fixture->window), &x, &y);
	graphene_rect_offset(&area, x, y);
	values = GRAPHENE_RECT_INIT(
		gdk_popup_get_position_x(GDK_POPUP(surface)),
		gdk_popup_get_position_y(GDK_POPUP(surface)),
		gdk_surface_get_width(surface),
		gdk_surface_get_height(surface));
	g_assert_false(graphene_rect_intersection(&area, &values, NULL));
	g_signal_emit_by_name(motion, "leave");
}

static void test_values_apart(GtkWindow *window)
{
	fixture_t fixture;
	GtkWidget *node;

	show(&fixture, window, TWO_NODES);
	node = find_node(&fixture, "left");
	expect_apart(&fixture, node, GDK_GRAVITY_SOUTH);

	/* Above the node, if the screen ends below it. */
	gtk_window_set_default_size(GTK_WINDOW(fixture.window), WIDTH, 1000);
	filter_set_property(filter_get_node(fixture.net, "right"), "canvas_y",
			    "850");
	redraw(&fixture);
	expect_apart(&fixture, find_node(&fixture, "right"),
		     GDK_GRAVITY_NORTH);
	finish(&fixture);
}

static void test_immutable(GtkWindow *window)
{
	fixture_t fixture;
	GtkWidget *node;

	show(&fixture, window, TWO_NODES);
	node = find_node(&fixture, "left");
	g_assert_false(gtk_widget_get_visible(get_part(node, "lock")));
	eval(&fixture,
	     "(lambda (net)" FIND_NODE
	     "  (set-property! (find-node net \"left\")"
	     "                 \"immutable\" \"1\"))");
	g_assert_true(gtk_widget_get_visible(get_part(node, "lock")));
	ui_save_png(GTK_WINDOW(fixture.window), "network-immutable.png");

	/* As before, only its parameters are locked. */
	begin_drag(&fixture, get_part(node, "icon"));
	drag_to(&fixture, 20, 20);
	expect_position(&fixture, "left", "-245.0", "25.0");
	finish(&fixture);
}

static void test_delete_network(GtkWindow *window)
{
	fixture_t fixture;
	GtkWidget *node;

	show(&fixture, window, TWO_NODES);
	node = find_node(&fixture, "left");
	eval(&fixture,
	     "(lambda (net)" FIND_NODE
	     "  (filter-connect (find-node net \"left\") \"out\""
	     "                  (find-node net \"right\") \"in\"))");

	/* While a node is dragged. */
	begin_drag(&fixture, get_part(node, "icon"));
	delete_network(&fixture);
	g_assert_null(gtk_widget_get_first_child(fixture.view));
	drag_to(&fixture, 50, 50);
	redraw(&fixture);

	gtk_window_destroy(GTK_WINDOW(fixture.window));
}

/* Two sources above each other, and two nodes that take their data. */
#define FOUR_NODES \
	"(lambda (net)" \
	"  (define (add plugin name x y)" \
	"    (let ((node (filter-add-node net" \
	"                  (filter-new (plugin-get plugin)) name)))" \
	"      (set-property! node \"canvas_x\" x)" \
	"      (set-property! node \"canvas_y\" y)" \
	"      node))" \
	"  (add \"sine\" \"top\" \"0\" \"0\")" \
	"  (add \"sine\" \"bottom\" \"0\" \"200\")" \
	"  (add \"mix\" \"mix\" \"300\" \"0\")" \
	"  (add \"extend\" \"extend\" \"300\" \"200\"))"

/* Calls a procedure with pairs of nodes that it connects. */
#define CONNECT(...) \
	"(lambda (net)" FIND_NODE \
	"  (define (connect source dest)" \
	"    (filter-connect (find-node net source) \"out\"" \
	"                    (find-node net dest) \"in\"))" \
	__VA_ARGS__ ")"

static GtkWidget *get_port(fixture_t *fixture, const char *name,
			   const char *side)
{
	return gtk_widget_get_first_child(
		get_part(find_node(fixture, name), side));
}

static graphene_point_t get_center(fixture_t *fixture, GtkWidget *widget)
{
	graphene_rect_t area = get_area(fixture, widget);
	graphene_point_t center;

	graphene_rect_get_center(&area, &center);

	return center;
}

/* Pulls a pipe out of source to the middle of target, without a drop. */
static graphene_point_t pull_pipe(fixture_t *fixture, GtkWidget *source,
				  GtkWidget *target)
{
	graphene_point_t start = get_center(fixture, source);
	graphene_point_t end = get_center(fixture, target);

	begin_drag(fixture, source);
	drag_to(fixture, end.x - start.x, end.y - start.y);

	return GRAPHENE_POINT_INIT(end.x - start.x, end.y - start.y);
}

static void drag_pipe(fixture_t *fixture, GtkWidget *source, GtkWidget *target)
{
	graphene_point_t offset = pull_pipe(fixture, source, target);

	g_signal_emit_by_name(find_controller(fixture->view,
					      GTK_TYPE_GESTURE_DRAG),
			      "drag-end", (double)offset.x, (double)offset.y);
}

static gboolean is_accepting(GtkWidget *port)
{
	return gtk_widget_has_css_class(port, "accepting");
}

/* The message or the values that a node shows, or NULL. */
static const char *get_shown_text(GtkWidget *node)
{
	if (!gtk_widget_get_visible(get_part(node, "popover"))) {
		return NULL;
	}

	return gtk_label_get_text(GTK_LABEL(get_part(node, "values")));
}

static int count_connections(fixture_t *fixture, const char *source,
			     const char *dest)
{
	filter_t *node = filter_get_node(fixture->net, source);
	filter_pipe_t *pipe;
	int n = 0;

	glame_list_foreach(&node->connections, filter_pipe_t, list, pipe) {
		n += filterport_filter(filterpipe_connection_dest(pipe))
			== filter_get_node(fixture->net, dest);
	}

	return n;
}

static void test_connect(GtkWindow *window)
{
	fixture_t fixture;
	GtkWidget *top, *bottom, *mix;

	show(&fixture, window, FOUR_NODES);
	top = get_port(&fixture, "top", "outputs");
	bottom = get_port(&fixture, "bottom", "outputs");
	mix = get_port(&fixture, "mix", "inputs");

	pull_pipe(&fixture, top, mix);
	g_assert_true(is_accepting(mix));
	g_assert_true(is_accepting(get_port(&fixture, "extend", "inputs")));
	g_assert_false(is_accepting(bottom));
	g_assert_false(is_accepting(get_port(&fixture, "mix", "outputs")));
	g_assert_null(get_shown_text(find_node(&fixture, "mix")));
	ui_save_png(GTK_WINDOW(fixture.window), "network-pull.png");

	drag_pipe(&fixture, top, mix);
	g_assert_cmpint(count_connections(&fixture, "top", "mix"), ==, 1);
	g_assert_cmpint(count_pipes(&fixture), ==, 1);
	g_assert_false(is_accepting(mix));

	/* From the input to the output. */
	drag_pipe(&fixture, mix, bottom);
	g_assert_cmpint(count_connections(&fixture, "bottom", "mix"), ==, 1);
	g_assert_cmpint(count_pipes(&fixture), ==, 2);

	/* The ports are still the same ones. */
	g_assert_true(top == get_port(&fixture, "top", "outputs"));
	drag_pipe(&fixture, get_port(&fixture, "mix", "outputs"),
		  get_port(&fixture, "extend", "inputs"));
	g_assert_cmpint(count_pipes(&fixture), ==, 3);
	ui_save_png(GTK_WINDOW(fixture.window), "network-pipes.png");

	/* Pipes from elsewhere are shown from the start. */
	gtk_scrolled_window_set_child(
		GTK_SCROLLED_WINDOW(gtk_window_get_child(
			GTK_WINDOW(fixture.window))),
		fixture.view = glame_network_view_new(fixture.net));
	redraw(&fixture);
	g_assert_cmpint(count_pipes(&fixture), ==, 3);
	finish(&fixture);
}

static void test_refused(GtkWindow *window)
{
	fixture_t fixture;
	GtkWidget *top, *extend, *node;
	const char *used = "The input is already connected";

	show(&fixture, window, FOUR_NODES);
	eval(&fixture, CONNECT("(connect \"bottom\" \"extend\")"));
	redraw(&fixture);
	top = get_port(&fixture, "top", "outputs");
	extend = get_port(&fixture, "extend", "inputs");
	node = find_node(&fixture, "extend");

	/* The reason shows before and after the drop. */
	pull_pipe(&fixture, top, extend);
	g_assert_false(is_accepting(extend));
	g_assert_cmpstr(get_shown_text(node), ==, used);
	drag_to(&fixture, 0, 100);
	g_assert_null(get_shown_text(node));
	drag_pipe(&fixture, top, extend);
	g_assert_cmpstr(get_shown_text(node), ==, used);
	g_assert_cmpint(count_connections(&fixture, "top", "extend"), ==, 0);
	g_assert_cmpint(count_pipes(&fixture), ==, 1);

	drag_pipe(&fixture, top, get_port(&fixture, "bottom", "outputs"));
	g_assert_cmpstr(get_shown_text(find_node(&fixture, "bottom")), ==,
			"A pipe goes from an output to an input");

	/* Neither the source itself nor another place says anything. */
	drag_pipe(&fixture, top, top);
	g_assert_null(get_shown_text(find_node(&fixture, "top")));
	drag_pipe(&fixture, top, fixture.view);
	g_assert_cmpint(count_pipes(&fixture), ==, 1);
	expect_position(&fixture, "top", "0", "0");
	finish(&fixture);
}

static GtkWidget *get_focus(fixture_t *fixture)
{
	return gtk_window_get_focus(GTK_WINDOW(fixture->window));
}

static GtkWidget *get_popover(gpointer pipe)
{
	return gtk_widget_get_first_child(pipe);
}

static gboolean has_text(gpointer pipe)
{
	return gtk_widget_get_visible(get_popover(pipe));
}

static gboolean has_no_text(gpointer pipe)
{
	return !has_text(pipe);
}

static void test_delete_pipe(GtkWindow *window)
{
	fixture_t fixture;
	GtkWidget *pipe;
	filter_t *top;

	show(&fixture, window, FOUR_NODES);
	eval(&fixture, CONNECT("(connect \"top\" \"mix\")"
			       "(connect \"bottom\" \"mix\")"));
	redraw(&fixture);
	pipe = gtk_widget_pick(
		fixture.view,
		get_center(&fixture, get_part(find_node(&fixture, "top"),
					      "outputs")).x + 20,
		get_center(&fixture, get_port(&fixture, "top", "outputs")).y,
		GTK_PICK_DEFAULT);
	g_assert_true(GLAME_IS_NETWORK_PIPE(pipe));

	/* A click selects it. */
	g_signal_emit_by_name(
		find_controller(fixture.view, GTK_TYPE_GESTURE_DRAG),
		"drag-begin",
		(double)get_center(&fixture, get_part(
			find_node(&fixture, "top"), "outputs")).x + 20,
		(double)get_center(&fixture, get_port(&fixture, "top",
						      "outputs")).y);
	g_assert_true(get_focus(&fixture) == pipe);
	ui_save_png(GTK_WINDOW(fixture.window), "network-selected.png");

	/* Not while the network runs. */
	top = filter_get_node(fixture.net, "top");
	top->state = STATE_LAUNCHED;
	gtk_widget_activate_action(fixture.view, "network.delete", NULL);
	g_assert_cmpint(count_pipes(&fixture), ==, 2);
	g_assert_true(get_focus(&fixture) == pipe);
	top->state = STATE_UNDEFINED;

	/* The reason goes away without the pointer. */
	g_assert_true(has_text(pipe));
	ui_wait_until(has_no_text, pipe);

	gtk_widget_activate_action(fixture.view, "network.delete", NULL);
	g_assert_cmpint(count_connections(&fixture, "top", "mix"), ==, 0);
	g_assert_cmpint(count_connections(&fixture, "bottom", "mix"), ==, 1);
	g_assert_cmpint(count_pipes(&fixture), ==, 1);
	g_assert_true(get_focus(&fixture)
		      == get_port(&fixture, "top", "outputs"));

	/* Only pipes, not what has the focus now. */
	gtk_widget_activate_action(fixture.view, "network.delete", NULL);
	g_assert_cmpint(count_nodes(&fixture), ==, 4);
	g_assert_cmpint(count_pipes(&fixture), ==, 1);
	finish(&fixture);
}

/* A click must not take away what it hits, a long pipe or half a node. */
static void test_click_stays(GtkWindow *window)
{
	fixture_t fixture;
	GtkAdjustment *adjustment;
	GtkWidget *pipe, *port;
	double y;

	show(&fixture, window, FOUR_NODES);
	filter_set_property(filter_get_node(fixture.net, "mix"), "canvas_x",
			    "1500");
	eval(&fixture, CONNECT("(connect \"top\" \"mix\")"));
	redraw(&fixture);
	adjustment = get_adjustment(&fixture, GTK_ORIENTATION_HORIZONTAL);
	gtk_adjustment_set_value(adjustment, 600);
	redraw(&fixture);

	/* The ports have the same height, so the pipe is straight. */
	pipe = gtk_widget_get_first_child(fixture.view);
	y = get_center(&fixture, pipe).y;
	g_assert_true(gtk_widget_pick(fixture.view, 250, y, GTK_PICK_DEFAULT)
		      == pipe);
	g_signal_emit_by_name(find_controller(fixture.view,
					      GTK_TYPE_GESTURE_DRAG),
			      "drag-begin", 250.0, y);
	g_assert_true(get_focus(&fixture) == pipe);
	g_assert_cmpfloat(gtk_adjustment_get_value(adjustment), ==, 600);

	/* Only the output of the node is visible. */
	port = get_port(&fixture, "top", "outputs");
	gtk_adjustment_set_value(adjustment, 600
				 + get_area(&fixture, port).origin.x - 5);
	redraw(&fixture);
	y = gtk_adjustment_get_value(adjustment);
	begin_drag(&fixture, port);
	g_assert_true(get_focus(&fixture) == port);
	g_assert_cmpfloat(gtk_adjustment_get_value(adjustment), ==, y);

	/* The keyboard still scrolls to the pipe. */
	gtk_adjustment_set_value(adjustment, 600);
	redraw(&fixture);
	gtk_widget_grab_focus(pipe);
	g_assert_cmpfloat(gtk_adjustment_get_value(adjustment), <, 200);
	finish(&fixture);
}

static void test_scheme_pipes(GtkWindow *window)
{
	fixture_t fixture;

	show(&fixture, window, FOUR_NODES);
	eval(&fixture, CONNECT("(connect \"top\" \"mix\")"
			       "(connect \"top\" \"extend\")"
			       "(connect \"bottom\" \"mix\")"));
	redraw(&fixture);
	g_assert_cmpint(count_pipes(&fixture), ==, 3);

	/* The pipes to a network end at nodes inside of it. */
	eval(&fixture, CONNECT(
		"(filter-collapse \"sub\" (list (find-node net \"mix\")))"));
	redraw(&fixture);
	g_assert_cmpint(count_pipes(&fixture), ==, 3);
	g_assert_cmpint(count_nodes(&fixture), ==, 4);
	g_assert_true(gtk_widget_get_child_visible(
			      gtk_widget_get_first_child(fixture.view)));
	eval(&fixture, CONNECT(
		"(define port (car (filter-ports (find-node net \"top\"))))"
		"(for-each pipe-delete (port-pipes port))"));
	g_assert_cmpint(count_pipes(&fixture), ==, 1);
	eval(&fixture, CONNECT("(filter-expand (find-node net \"sub\"))"));
	redraw(&fixture);
	g_assert_cmpint(count_pipes(&fixture), ==, 1);

	/* A node takes its pipes along. */
	eval(&fixture, CONNECT("(connect \"top\" \"mix\")"));
	g_assert_cmpint(count_pipes(&fixture), ==, 2);
	eval(&fixture, CONNECT("(filter-delete (find-node net \"mix\"))"));
	g_assert_cmpint(count_pipes(&fixture), ==, 0);
	redraw(&fixture);
	finish(&fixture);
}

/* The pipes of a collapsed node are at the ports inside of it. */
static void test_remove_collapsed(GtkWindow *window)
{
	const char *collapse[] = {
		CONNECT("(filter-collapse \"sub\""
			"  (list (find-node net \"mix\")))"),
		CONNECT("(filter-collapse \"sub\" (list"
			"  (filter-collapse \"inner\""
			"    (list (find-node net \"mix\")))))") };
	fixture_t fixture;
	SCM sub;
	size_t i;

	for (i = 0; i < G_N_ELEMENTS(collapse); i++) {
		show(&fixture, window, FOUR_NODES);
		eval(&fixture, CONNECT("(connect \"top\" \"mix\")"
				       "(connect \"bottom\" \"mix\")"
				       "(connect \"mix\" \"extend\")"));
		sub = scm_gc_protect_object(eval(&fixture, collapse[i]));
		redraw(&fixture);
		g_assert_cmpint(count_pipes(&fixture), ==, 3);

		eval(&fixture, CONNECT(
			"(filter-remove (find-node net \"sub\"))"));
		redraw(&fixture);
		g_assert_cmpint(count_nodes(&fixture), ==, 3);
		g_assert_cmpint(count_pipes(&fixture), ==, 0);

		scm_call_1(scm_c_eval_string("filter-delete"), sub);
		scm_gc_unprotect_object(sub);
		redraw(&fixture);
		finish(&fixture);
	}
}

/* Returns the source of the pipe at this place in the view, or NULL. */
static const char *pick_source(fixture_t *fixture, double x, double y)
{
	GtkWidget *widget = gtk_widget_pick(fixture->view, x, y,
					    GTK_PICK_DEFAULT);

	if (!widget || !GLAME_IS_NETWORK_PIPE(widget)) {
		return NULL;
	}

	return filter_name(filterport_filter(filterpipe_connection_source(
		glame_network_pipe_get_pipe(GLAME_NETWORK_PIPE(widget)))));
}

static void test_crossing(GtkWindow *window)
{
	fixture_t fixture;
	graphene_rect_t from, to;
	double left, right, center, middle, quarter;
	int i;

	show(&fixture, window, FOUR_NODES);
	/* In both orders, because the later pipe is on top. */
	for (i = 0; i < 2; i++) {
		eval(&fixture, i == 0
		     ? CONNECT("(connect \"top\" \"extend\")"
			       "(connect \"bottom\" \"mix\")")
		     : CONNECT("(connect \"bottom\" \"mix\")"
			       "(connect \"top\" \"extend\")"));
		redraw(&fixture);
		ui_save_png(GTK_WINDOW(fixture.window),
			    "network-crossing.png");

		from = get_area(&fixture, get_port(&fixture, "top",
						   "outputs"));
		to = get_area(&fixture, get_port(&fixture, "extend",
						 "inputs"));
		left = from.origin.x + from.size.width;
		right = to.origin.x;
		center = (left + right) / 2;
		middle = (from.origin.y + to.origin.y + from.size.height) / 2;

		/* At the ends. */
		quarter = from.origin.y + from.size.height / 2;
		g_assert_cmpstr(pick_source(&fixture, left + 5, quarter),
				==, "top");
		g_assert_cmpstr(pick_source(&fixture, right - 5, quarter),
				==, "bottom");

		/* The curves go through their middle, and are steep there.
		 * Close to it, both are near enough, but one is nearer. */
		g_assert_nonnull(pick_source(&fixture, center, middle));
		g_assert_cmpstr(pick_source(&fixture, center + 3, middle + 4),
				==, "top");
		g_assert_cmpstr(pick_source(&fixture, center - 3, middle - 4),
				==, "top");
		g_assert_cmpstr(pick_source(&fixture, center + 3, middle - 4),
				==, "bottom");
		g_assert_cmpstr(pick_source(&fixture, center - 3, middle + 4),
				==, "bottom");

		/* Between the curves there is nothing. */
		g_assert_null(pick_source(&fixture, center, quarter));
		g_assert_null(pick_source(&fixture, center + 40, middle));

		eval(&fixture, CONNECT(
			"(for-each"
			" (lambda (name)"
			"   (for-each pipe-delete"
			"             (port-pipes (car (filter-ports"
			"                               (find-node net name))))))"
			" '(\"top\" \"bottom\"))"));
		g_assert_cmpint(count_pipes(&fixture), ==, 0);
	}
	finish(&fixture);
}

/* Two pipes between the same ports must not hide each other. */
static void test_double_pipe(GtkWindow *window)
{
	fixture_t fixture;
	GtkWidget *first, *second;
	graphene_rect_t area;

	show(&fixture, window, FOUR_NODES);
	eval(&fixture, CONNECT("(connect \"top\" \"mix\")"
			       "(connect \"top\" \"mix\")"));
	redraw(&fixture);
	area = get_area(&fixture, get_port(&fixture, "top", "outputs"));
	first = gtk_widget_pick(fixture.view,
				area.origin.x + area.size.width + 5,
				area.origin.y + area.size.height / 3,
				GTK_PICK_DEFAULT);
	second = gtk_widget_pick(fixture.view,
				 area.origin.x + area.size.width + 5,
				 area.origin.y + area.size.height * 2 / 3,
				 GTK_PICK_DEFAULT);
	g_assert_true(GLAME_IS_NETWORK_PIPE(first));
	g_assert_true(GLAME_IS_NETWORK_PIPE(second));
	g_assert_true(first != second);
	finish(&fixture);
}

static void test_pipe_params(GtkWindow *window)
{
	fixture_t fixture;
	GtkWidget *pipe;
	GtkEventController *motion;
	const char *text;

	show(&fixture, window, FOUR_NODES);
	eval(&fixture, CONNECT("(connect \"top\" \"mix\")"));
	redraw(&fixture);
	pipe = gtk_widget_get_first_child(fixture.view);
	motion = find_controller(pipe, GTK_TYPE_EVENT_CONTROLLER_MOTION);
	glame_config_set_long("edit_filter/popupTimeout", 100);

	g_signal_emit_by_name(motion, "enter", 10.0, 10.0);
	g_assert_false(has_text(pipe));
	ui_wait_until(has_text, pipe);
	text = gtk_label_get_text(GTK_LABEL(gtk_popover_get_child(
		GTK_POPOVER(get_popover(pipe)))));
	g_test_message("%s", text);
	g_assert_true(g_str_has_prefix(text, "Pipe from top out to mix in\n"
				       "Samplerate: 44100\n"
				       "Position: 0.00\n"
				       "Dest params:\n"));
	g_signal_emit_by_name(motion, "leave");
	g_assert_false(has_text(pipe));

	/* The pipe may go away before or while they show. */
	g_signal_emit_by_name(motion, "enter", 10.0, 10.0);
	ui_wait_until(has_text, pipe);
	eval(&fixture, CONNECT("(filter-delete (find-node net \"top\"))"
			       "(connect \"bottom\" \"mix\")"));
	redraw(&fixture);
	pipe = gtk_widget_get_first_child(fixture.view);
	g_signal_emit_by_name(find_controller(
				      pipe, GTK_TYPE_EVENT_CONTROLLER_MOTION),
			      "enter", 10.0, 10.0);
	finish(&fixture);
}

static void test_keyboard(GtkWindow *window)
{
	fixture_t fixture;
	GtkWidget *top, *mix, *extend;

	show(&fixture, window, FOUR_NODES);
	eval(&fixture, CONNECT("(connect \"bottom\" \"extend\")"));
	top = get_port(&fixture, "top", "outputs");
	mix = get_port(&fixture, "mix", "inputs");
	extend = get_port(&fixture, "extend", "inputs");

	gtk_widget_grab_focus(find_node(&fixture, "top"));
	gtk_widget_child_focus(fixture.window, GTK_DIR_TAB_FORWARD);
	g_assert_true(get_focus(&fixture) == top);
	gtk_widget_activate_action(fixture.view, "network.connect", NULL);
	g_assert_true(gtk_widget_has_css_class(top, "source"));
	g_assert_true(is_accepting(mix));

	/* A refusal leaves the choice to the user. */
	gtk_widget_grab_focus(extend);
	gtk_widget_activate_action(fixture.view, "network.connect", NULL);
	g_assert_cmpstr(get_shown_text(find_node(&fixture, "extend")), ==,
			"The input is already connected");
	g_assert_true(is_accepting(mix));

	gtk_widget_grab_focus(mix);
	gtk_widget_activate_action(fixture.view, "network.connect", NULL);
	g_assert_cmpint(count_connections(&fixture, "top", "mix"), ==, 1);
	g_assert_true(get_focus(&fixture) == mix);
	g_assert_false(is_accepting(mix));
	g_assert_false(gtk_widget_has_css_class(top, "source"));

	/* The source again gives up. */
	gtk_widget_grab_focus(top);
	gtk_widget_activate_action(fixture.view, "network.connect", NULL);
	g_assert_true(is_accepting(mix));
	gtk_widget_activate_action(fixture.view, "network.connect", NULL);
	g_assert_false(is_accepting(mix));

	/* The source may go away, with its node or alone. */
	gtk_widget_activate_action(fixture.view, "network.connect", NULL);
	g_assert_true(is_accepting(mix));
	eval(&fixture, CONNECT("(filter-delete (find-node net \"top\"))"));
	g_assert_false(is_accepting(mix));
	filterportdb_add_port(
		filter_portdb(filter_get_node(fixture.net, "extend")), "new",
		FILTER_PORTTYPE_ANY, FILTER_PORTFLAG_OUTPUT, FILTERPORT_END);
	gtk_widget_grab_focus(find_port(find_node(&fixture, "extend"),
					"outputs", "new"));
	gtk_widget_activate_action(fixture.view, "network.connect", NULL);
	g_assert_true(is_accepting(mix));
	eval(&fixture, CONNECT(
		"(for-each (lambda (port)"
		"            (if (string=? (port-label port) \"new\")"
		"                (port-delete port)))"
		"          (filter-ports (find-node net \"extend\")))"));
	g_assert_false(is_accepting(mix));

	gtk_widget_grab_focus(mix);
	gtk_widget_activate_action(fixture.view, "network.connect", NULL);
	g_assert_true(gtk_widget_has_css_class(mix, "source"));
	g_assert_cmpint(count_pipes(&fixture), ==, 1);
	finish(&fixture);
}

/* Its node has no pipes, whose end would update the view too. */
static void test_delete_source(GtkWindow *window)
{
	fixture_t fixture;
	GtkWidget *mix, *extend;

	show(&fixture, window, FOUR_NODES);
	mix = get_port(&fixture, "mix", "inputs");
	extend = get_port(&fixture, "extend", "inputs");

	gtk_widget_grab_focus(get_port(&fixture, "top", "outputs"));
	gtk_widget_activate_action(fixture.view, "network.connect", NULL);
	g_assert_true(is_accepting(mix));
	g_assert_true(is_accepting(extend));

	eval(&fixture, CONNECT("(filter-delete (find-node net \"top\"))"));
	ui_save_png(GTK_WINDOW(fixture.window), "network-no-source.png");
	g_assert_false(is_accepting(mix));
	g_assert_false(is_accepting(extend));
	finish(&fixture);
}

/* While the user pulls a pipe out of a port. */
static void test_delete_pulled(GtkWindow *window)
{
	fixture_t fixture;

	show(&fixture, window, FOUR_NODES);
	eval(&fixture, CONNECT("(connect \"bottom\" \"mix\")"));
	redraw(&fixture);
	pull_pipe(&fixture, get_port(&fixture, "top", "outputs"),
		  get_port(&fixture, "mix", "inputs"));
	eval(&fixture, CONNECT("(filter-delete (find-node net \"mix\"))"));
	drag_to(&fixture, 100, 0);
	redraw(&fixture);
	eval(&fixture, CONNECT("(filter-delete (find-node net \"top\"))"));
	drag_to(&fixture, 50, 0);
	redraw(&fixture);

	pull_pipe(&fixture, get_port(&fixture, "bottom", "outputs"),
		  get_port(&fixture, "extend", "inputs"));
	delete_network(&fixture);
	g_assert_null(gtk_widget_get_first_child(fixture.view));
	drag_to(&fixture, 50, 0);
	redraw(&fixture);
	g_signal_emit_by_name(find_controller(fixture.view,
					      GTK_TYPE_GESTURE_DRAG),
			      "drag-end", 50.0, 0.0);
	gtk_window_destroy(GTK_WINDOW(fixture.window));
}

/* The network does not belong to the view. */
static void test_delete_view(GtkWindow *window)
{
	fixture_t fixture;

	show(&fixture, window, TWO_NODES);
	g_object_add_weak_pointer(G_OBJECT(fixture.view),
				  (gpointer *)&fixture.view);
	gtk_window_destroy(GTK_WINDOW(fixture.window));
	g_assert_null(fixture.view);

	eval(&fixture, TWO_NODES);
	g_assert_cmpint(filter_nrnodes(fixture.net), ==, 4);
	delete_network(&fixture);
}

/* The selection.
 */

/* Drags from a point in the view. */
static void drag(fixture_t *fixture, double x, double y, double dx, double dy)
{
	GtkEventController *gesture = find_controller(fixture->view,
						      GTK_TYPE_GESTURE_DRAG);

	g_signal_emit_by_name(gesture, "drag-begin", x, y);
	if (dx != 0 || dy != 0) {
		drag_to(fixture, dx, dy);
	}
	g_signal_emit_by_name(gesture, "drag-end", dx, dy);
}

static void click(fixture_t *fixture, const char *name)
{
	graphene_point_t center = get_center(
		fixture, get_part(find_node(fixture, name), "icon"));

	drag(fixture, center.x, center.y, 0, 0);
}

static void click_with(fixture_t *fixture, const char *name,
		       GdkModifierType state)
{
	modifiers = state;
	click(fixture, name);
	modifiers = 0;
}

static void act(fixture_t *fixture, const char *action)
{
	g_assert_true(gtk_widget_activate_action(fixture->view, action, NULL));
}

static int compare_names(gconstpointer a, gconstpointer b)
{
	return g_strcmp0(*(char *const *)a, *(char *const *)b);
}

/* Frees the names, and returns them sorted, each behind a space. */
static char *join(GPtrArray *names)
{
	GString *text = g_string_new(NULL);
	guint i;

	g_ptr_array_sort(names, compare_names);
	for (i = 0; i < names->len; i++) {
		g_string_append_printf(text, " %s",
				       (char *)g_ptr_array_index(names, i));
	}
	g_ptr_array_unref(names);

	return g_string_free(text, FALSE);
}

static void expect_selected(fixture_t *fixture, const char *expected)
{
	GPtrArray *names = g_ptr_array_new_with_free_func(g_free);
	GtkWidget *child = gtk_widget_get_first_child(fixture->view);
	char *text;

	for (; child; child = gtk_widget_get_next_sibling(child)) {
		if (GLAME_IS_NETWORK_NODE(child)
		    && (gtk_widget_get_state_flags(child)
			& GTK_STATE_FLAG_SELECTED)) {
			g_ptr_array_add(names, g_strdup(filter_name(
				glame_network_node_get_filter(
					GLAME_NETWORK_NODE(child)))));
		}
	}
	text = join(names);
	g_assert_cmpstr(text, ==, expected);
	g_free(text);
}

/* Returns " source:port>dest:port" for each pipe between nodes of the network.
 */
static char *get_connections(filter_t *net)
{
	GPtrArray *names = g_ptr_array_new_with_free_func(g_free);
	filter_t *node;
	filter_pipe_t *pipe;

	filter_foreach_node(net, node) {
		glame_list_foreach(&node->connections, filter_pipe_t, list,
				   pipe) {
			filter_port_t *source
				= filterpipe_connection_source(pipe);
			filter_port_t *dest = filterpipe_connection_dest(pipe);

			g_ptr_array_add(names, g_strdup_printf(
				"%s:%s>%s:%s",
				filter_name(filterport_filter(source)),
				filterport_label(source),
				filter_name(filterport_filter(dest)),
				filterport_label(dest)));
		}
	}

	return join(names);
}

static void expect_connections(filter_t *net, const char *expected)
{
	char *text = get_connections(net);

	g_assert_cmpstr(text, ==, expected);
	g_free(text);
}

static void test_select(GtkWindow *window)
{
	fixture_t fixture;
	GtkWidget *pipe;
	graphene_point_t center;

	show(&fixture, window, FOUR_NODES);
	eval(&fixture, CONNECT("(connect \"top\" \"mix\")"));
	redraw(&fixture);

	click(&fixture, "top");
	expect_selected(&fixture, " top");
	click(&fixture, "mix");
	expect_selected(&fixture, " mix");
	click_with(&fixture, "top", GDK_SHIFT_MASK);
	click_with(&fixture, "extend", GDK_CONTROL_MASK);
	expect_selected(&fixture, " extend mix top");
	ui_save_png(GTK_WINDOW(fixture.window), "network-selection.png");
	click_with(&fixture, "extend", GDK_CONTROL_MASK);
	click_with(&fixture, "mix", GDK_SHIFT_MASK);
	expect_selected(&fixture, " top");

	/* A click on one of several selected nodes selects only that one. */
	click_with(&fixture, "mix", GDK_SHIFT_MASK);
	click(&fixture, "mix");
	expect_selected(&fixture, " mix");

	/* A click on free space, with a modifier key and without. */
	center = get_center(&fixture, fixture.view);
	modifiers = GDK_CONTROL_MASK;
	drag(&fixture, center.x, 390, 0, 0);
	modifiers = 0;
	expect_selected(&fixture, " mix");
	drag(&fixture, center.x, 390, 0, 0);
	expect_selected(&fixture, "");
	g_assert_true(get_focus(&fixture) == fixture.view);

	/* Delete then means the pipe. */
	click(&fixture, "top");
	pipe = gtk_widget_get_first_child(fixture.view);
	center = get_center(&fixture, pipe);
	drag(&fixture, center.x, center.y, 0, 0);
	g_assert_true(get_focus(&fixture) == pipe);
	expect_selected(&fixture, "");

	/* By keyboard. */
	gtk_widget_grab_focus(find_node(&fixture, "top"));
	ui_press_key(fixture.view, GDK_KEY_space, 0);
	expect_selected(&fixture, " top");
	gtk_widget_grab_focus(find_node(&fixture, "mix"));
	ui_press_key(fixture.view, GDK_KEY_space, GDK_CONTROL_MASK);
	expect_selected(&fixture, " mix top");
	ui_press_key(fixture.view, GDK_KEY_space, GDK_CONTROL_MASK);
	expect_selected(&fixture, " top");
	finish(&fixture);
}

static void test_select_box(GtkWindow *window)
{
	fixture_t fixture;
	GtkEventController *gesture;
	graphene_rect_t top, extend;

	show(&fixture, window, FOUR_NODES);
	gesture = find_controller(fixture.view, GTK_TYPE_GESTURE_DRAG);
	top = get_area(&fixture, find_node(&fixture, "top"));
	extend = get_area(&fixture, find_node(&fixture, "extend"));

	/* From below the left nodes up, without all of the upper one. */
	g_signal_emit_by_name(gesture, "drag-begin", 5.0, 395.0);
	drag_to(&fixture, top.origin.x + 10, top.origin.y + 20 - 395);
	ui_save_png(GTK_WINDOW(fixture.window), "network-box.png");
	expect_selected(&fixture, "");
	g_signal_emit_by_name(gesture, "drag-end", top.origin.x + 10.0,
			      top.origin.y + 20 - 395.0);
	expect_selected(&fixture, " bottom top");

	drag(&fixture, extend.origin.x - 20, extend.origin.y - 20, 40, 40);
	expect_selected(&fixture, " extend");
	modifiers = GDK_SHIFT_MASK;
	drag(&fixture, 5, 5, top.origin.x, top.origin.y);
	modifiers = 0;
	expect_selected(&fixture, " extend top");
	drag(&fixture, 5, 395, 10, -1);
	expect_selected(&fixture, "");

	/* Something else takes the pointer. */
	g_signal_emit_by_name(gesture, "drag-begin", 5.0, 5.0);
	drag_to(&fixture, 300, 300);
	g_signal_emit_by_name(gesture, "cancel", NULL);
	g_signal_emit_by_name(gesture, "drag-end", 300.0, 300.0);
	expect_selected(&fixture, "");
	finish(&fixture);
}

static void test_move_keys(GtkWindow *window)
{
	fixture_t fixture;
	GtkWidget *left, *right;
	graphene_rect_t area;
	int i;

	show(&fixture, window, TWO_NODES);
	left = find_node(&fixture, "left");
	right = find_node(&fixture, "right");
	gtk_widget_grab_focus(left);
	ui_type_key(GTK_WINDOW(fixture.window), GDK_KEY_Right, GDK_ALT_MASK);
	ui_type_key(GTK_WINDOW(fixture.window), GDK_KEY_Right, GDK_ALT_MASK);
	ui_type_key(GTK_WINDOW(fixture.window), GDK_KEY_Left, GDK_ALT_MASK);
	ui_type_key(GTK_WINDOW(fixture.window), GDK_KEY_Down, GDK_ALT_MASK);
	expect_position(&fixture, "left", "-255.0", "15.0");
	expect_position(&fixture, "right", "-96.5", "118.0");
	g_assert_true(gtk_widget_get_state_flags(left)
		      & GTK_STATE_FLAG_SELECTED);

	/* Every selected node moves, and one can still see it. */
	gtk_widget_grab_focus(right);
	gtk_widget_activate_action(fixture.view, "network.toggle", NULL);
	for (i = 0; i < 100; i++) {
		ui_type_key(GTK_WINDOW(fixture.window), GDK_KEY_KP_Up,
			    GDK_ALT_MASK);
	}
	expect_position(&fixture, "left", "-255.0", "-985.0");
	expect_position(&fixture, "right", "-96.5", "-882.0");
	redraw(&fixture);
	area = get_area(&fixture, right);
	g_assert_cmpfloat(area.origin.y, >=, 0);
	g_assert_cmpfloat(area.origin.y + area.size.height, <=, HEIGHT);
	finish(&fixture);
}

static void test_move_selection(GtkWindow *window)
{
	fixture_t fixture;
	int i;

	show(&fixture, window, FOUR_NODES);
	click(&fixture, "top");
	click_with(&fixture, "mix", GDK_SHIFT_MASK);
	begin_drag(&fixture, get_part(find_node(&fixture, "top"), "icon"));
	/* Steps that do not fit the stored positions. */
	for (i = 1; i <= 100; i++) {
		drag_to(&fixture, 10 + i * 0.33, i * 0.17);
	}
	expect_position(&fixture, "top", "43.0", "17.0");
	expect_position(&fixture, "mix", "343.0", "17.0");
	expect_position(&fixture, "extend", "300", "200");
	g_signal_emit_by_name(find_controller(fixture.view,
					      GTK_TYPE_GESTURE_DRAG),
			      "drag-end", 43.0, 17.0);
	expect_selected(&fixture, " mix top");
	finish(&fixture);
}

static void test_group(GtkWindow *window)
{
	fixture_t fixture;

	show(&fixture, window, FOUR_NODES);
	click(&fixture, "top");
	act(&fixture, "network.group");
	click_with(&fixture, "mix", GDK_SHIFT_MASK);
	act(&fixture, "network.group");
	/* This is one already. */
	act(&fixture, "network.group");
	click(&fixture, "bottom");
	expect_selected(&fixture, " bottom");
	click(&fixture, "mix");
	expect_selected(&fixture, " mix top");

	begin_drag(&fixture, get_part(find_node(&fixture, "top"), "icon"));
	drag_to(&fixture, 20, 10);
	expect_position(&fixture, "top", "20.0", "10.0");
	expect_position(&fixture, "mix", "320.0", "10.0");
	redraw(&fixture);

	/* A group in a group. */
	click_with(&fixture, "extend", GDK_CONTROL_MASK);
	act(&fixture, "network.group");
	click_with(&fixture, "mix", GDK_CONTROL_MASK);
	expect_selected(&fixture, "");
	click(&fixture, "extend");
	expect_selected(&fixture, " extend mix top");
	act(&fixture, "network.ungroup");
	expect_selected(&fixture, " extend mix top");
	click(&fixture, "extend");
	expect_selected(&fixture, " extend");
	click(&fixture, "top");
	expect_selected(&fixture, " mix top");
	act(&fixture, "network.ungroup");
	click(&fixture, "top");
	expect_selected(&fixture, " top");
	finish(&fixture);
}

/* From left to right, with two nodes in the middle. */
#define CHAIN \
	"(let ((after (filter-add-node net" \
	"               (filter-new (plugin-get \"volume-adjust\")) \"after\")))" \
	"  (set-property! after \"canvas_x\" \"150\")" \
	"  (set-property! after \"canvas_y\" \"100\")" \
	"  (connect \"top\" \"mix\")" \
	"  (connect \"bottom\" \"mix\")" \
	"  (connect \"mix\" \"extend\")" \
	"  (connect \"extend\" \"after\"))"
#define CHAIN_PIPES \
	" bottom:out>mix:in extend:out>after:in mix:out>extend:in" \
	" top:out>mix:in"

static void test_collapse(GtkWindow *window)
{
	fixture_t fixture;
	filter_t *net;

	show(&fixture, window, FOUR_NODES);
	eval(&fixture, CONNECT(CHAIN));
	redraw(&fixture);
	expect_connections(fixture.net, CHAIN_PIPES);

	/* Not a single one, as in the old editor. */
	click(&fixture, "mix");
	act(&fixture, "network.collapse");
	expect_connections(fixture.net, CHAIN_PIPES);

	click_with(&fixture, "extend", GDK_SHIFT_MASK);
	act(&fixture, "network.collapse");
	ui_save_png(GTK_WINDOW(fixture.window), "network-collapsed.png");
	expect_connections(fixture.net,
			   " Collapsed:extend::out>after:in"
			   " bottom:out>Collapsed:mix::in"
			   " top:out>Collapsed:mix::in");
	expect_selected(&fixture, " Collapsed");
	g_assert_cmpint(count_nodes(&fixture), ==, 4);
	g_assert_cmpint(count_pipes(&fixture), ==, 3);
	g_assert_true(get_focus(&fixture)
		      == find_node(&fixture, "Collapsed"));
	net = filter_get_node(fixture.net, "Collapsed");
	expect_connections(net, " mix:out>extend:in");
	g_assert_cmpint(filterportdb_nrports(filter_portdb(net)), ==, 2);
	/* In the middle of both. */
	expect_position(&fixture, "Collapsed", "300.0", "100.0");

	/* Its nodes come back around the place where it is now. */
	begin_drag(&fixture, get_part(find_node(&fixture, "Collapsed"),
				      "icon"));
	drag_to(&fixture, -20, 0);
	act(&fixture, "network.expand");
	redraw(&fixture);
	expect_connections(fixture.net, CHAIN_PIPES);
	expect_selected(&fixture, " extend mix");
	expect_position(&fixture, "mix", "280.0", "0.0");
	expect_position(&fixture, "extend", "280.0", "200.0");
	g_assert_cmpint(count_nodes(&fixture), ==, 5);
	g_assert_cmpint(count_pipes(&fixture), ==, 4);

	/* A node that is no network. */
	click(&fixture, "mix");
	act(&fixture, "network.expand");
	g_assert_cmpstr(get_shown_text(find_node(&fixture, "mix")), ==,
			"Only a network can be expanded");
	expect_connections(fixture.net, CHAIN_PIPES);
	finish(&fixture);
}

/* In networks in networks, and with a plugin that is a network. */
static void test_collapse_twice(GtkWindow *window)
{
	fixture_t fixture;
	int i;

	show(&fixture, window, FOUR_NODES);
	eval(&fixture, CONNECT(CHAIN));
	click(&fixture, "mix");
	click_with(&fixture, "extend", GDK_SHIFT_MASK);
	act(&fixture, "network.collapse");
	click_with(&fixture, "top", GDK_SHIFT_MASK);
	act(&fixture, "network.collapse");
	click_with(&fixture, "bottom", GDK_SHIFT_MASK);
	act(&fixture, "network.collapse");
	redraw(&fixture);
	g_assert_cmpint(filter_nrnodes(fixture.net), ==, 2);
	g_assert_cmpint(count_pipes(&fixture), ==, 1);

	for (i = 0; i < 3; i++) {
		filter_t *node;

		filter_foreach_node(fixture.net, node) {
			if (FILTER_IS_NETWORK(node)) {
				click(&fixture, filter_name(node));
				break;
			}
		}
		act(&fixture, "network.expand");
		redraw(&fixture);
	}
	expect_connections(fixture.net, CHAIN_PIPES);

	eval(&fixture, "(lambda (net) (filter-add-node net"
	     "  (filter-new (plugin-get \"echo2\")) \"echo\"))");
	redraw(&fixture);
	click(&fixture, "echo");
	act(&fixture, "network.expand");
	/* The network has a "mix" and an "extend" already. */
	expect_selected(&fixture, " delay extend-1 mix-1 one2n volume-adjust");

	/* A script has emptied it. */
	act(&fixture, "network.collapse");
	eval(&fixture, "(lambda (net)" FIND_NODE
	     "  (for-each filter-delete"
	     "            (filter-nodes (find-node net \"Collapsed\"))))");
	act(&fixture, "network.expand");
	g_assert_cmpint(filter_nrnodes(fixture.net), ==, 5);
	expect_selected(&fixture, "");
	finish(&fixture);
}

static double get_frequency(filter_t *net, const char *name)
{
	return filterparam_val_double(filterparamdb_get_param(
		filter_paramdb(filter_get_node(net, name)), "frequency"));
}

/* The gain of the only pipe out of a node. */
static filter_param_t *get_gain(filter_t *net, const char *source)
{
	filter_pipe_t *pipe = filterport_get_pipe(filterportdb_get_port(
		filter_portdb(filter_get_node(net, source)), "out"));

	return filterparamdb_get_param(filterpipe_destparamdb(pipe), "gain");
}

static void test_clipboard(GtkWindow *window)
{
	fixture_t from, to;
	double frequency = 123.5, gain = 0.25;
	graphene_rect_t top, mix, extent;
	char *before, *after;

	show(&from, window, FOUR_NODES);
	eval(&from, CONNECT(CHAIN));
	redraw(&from);
	filterparam_set(filterparamdb_get_param(
				filter_paramdb(filter_get_node(from.net,
							       "top")),
				"frequency"), &frequency);
	filterparam_set(get_gain(from.net, "top"), &gain);
	click(&from, "top");
	click_with(&from, "mix", GDK_CONTROL_MASK);
	before = filter_to_string(from.net);
	act(&from, "network.copy");
	after = filter_to_string(from.net);
	g_assert_cmpstr(before, ==, after);
	free(before);
	free(after);
	/* The copy is what was there then. */
	finish(&from);

	show(&to, window, "(lambda (net) #t)");
	g_signal_emit_by_name(find_controller(
				      to.view,
				      GTK_TYPE_EVENT_CONTROLLER_MOTION),
			      "motion", 260.0, 90.0);
	act(&to, "network.paste");
	ui_save_png(GTK_WINDOW(to.window), "network-pasted.png");
	g_assert_cmpint(filter_nrnodes(to.net), ==, 2);
	expect_connections(to.net, " top:out>mix:in");
	expect_selected(&to, " mix top");
	g_assert_cmpfloat(get_frequency(to.net, "top"), ==, frequency);
	g_assert_cmpfloat(filterparam_val_double(get_gain(to.net, "top")), ==,
			  gain);
	g_assert_cmpint(count_pipes(&to), ==, 1);

	finish(&to);

	/* Around the pointer, and once more into the same network. */
	show(&to, window, FOUR_NODES);
	g_signal_emit_by_name(find_controller(
				      to.view,
				      GTK_TYPE_EVENT_CONTROLLER_MOTION),
			      "motion", 260.0, 90.0);
	act(&to, "network.paste");
	redraw(&to);
	top = get_area(&to, find_node(&to, "top-1"));
	mix = get_area(&to, find_node(&to, "mix-1"));
	graphene_rect_union(&top, &mix, &extent);
	g_assert_cmpfloat_with_epsilon(
		extent.origin.x + extent.size.width / 2, 260, 2);
	g_assert_cmpfloat_with_epsilon(
		extent.origin.y + extent.size.height / 2, 90, 2);
	act(&to, "network.paste");
	expect_connections(to.net, " top-1:out>mix-1:in top-2:out>mix-2:in");
	finish(&to);
}

/* A pipe into a collapsed node keeps its gain. */
static void test_copy_collapsed(GtkWindow *window)
{
	fixture_t from, to;
	double gain = 0.25;

	show(&from, window, FOUR_NODES);
	eval(&from, CONNECT(CHAIN));
	redraw(&from);
	filterparam_set(get_gain(from.net, "top"), &gain);
	click(&from, "mix");
	click_with(&from, "extend", GDK_SHIFT_MASK);
	act(&from, "network.collapse");
	click_with(&from, "top", GDK_SHIFT_MASK);
	act(&from, "network.copy");
	finish(&from);

	show(&to, window, "(lambda (net) #t)");
	act(&to, "network.paste");
	expect_connections(to.net, " top:out>Collapsed:mix::in");
	g_assert_cmpfloat(filterparam_val_double(get_gain(to.net, "top")), ==,
			  gain);
	finish(&to);
}

static int refuse_pipe(filter_port_t *port, filter_pipe_t *pipe)
{
	return -1;
}

/* A node next to the selection whose pipe cannot be made again, like the
 * second one of a mono file. */
static void test_copy_next_to(GtkWindow *window)
{
	fixture_t fixture;

	show(&fixture, window, FOUR_NODES);
	eval(&fixture, CONNECT(CHAIN));
	redraw(&fixture);
	filterportdb_get_port(filter_portdb(filter_get_node(fixture.net,
							    "top")),
			      "out")->connect = refuse_pipe;
	g_assert_null(filter_creat(fixture.net));

	click(&fixture, "mix");
	click_with(&fixture, "extend", GDK_SHIFT_MASK);
	act(&fixture, "network.copy");
	g_assert_null(get_shown_text(find_node(&fixture, "extend")));
	g_assert_null(get_shown_text(find_node(&fixture, "mix")));

	/* With that pipe it is refused, and the clipboard stays. */
	click(&fixture, "top");
	click_with(&fixture, "mix", GDK_SHIFT_MASK);
	act(&fixture, "network.copy");
	g_assert_true(g_strcmp0(get_shown_text(find_node(&fixture, "top")),
				"The nodes cannot be copied") == 0
		      || g_strcmp0(get_shown_text(find_node(&fixture, "mix")),
				   "The nodes cannot be copied") == 0);
	act(&fixture, "network.paste");
	expect_selected(&fixture, " extend-1 mix-1");
	g_assert_cmpint(count_connections(&fixture, "mix-1", "extend-1"), ==,
			1);
	g_assert_cmpint(count_pipes(&fixture), ==, 5);
	finish(&fixture);
}

static void test_delete_selection(GtkWindow *window)
{
	fixture_t fixture;

	show(&fixture, window, FOUR_NODES);
	eval(&fixture, CONNECT(CHAIN));
	redraw(&fixture);
	click(&fixture, "mix");
	click_with(&fixture, "top", GDK_SHIFT_MASK);
	ui_press_key(fixture.view, GDK_KEY_Delete, 0);
	expect_connections(fixture.net, " extend:out>after:in");
	g_assert_cmpint(count_nodes(&fixture), ==, 3);
	expect_selected(&fixture, "");
	/* The keys go on to work. */
	g_assert_true(get_focus(&fixture) == fixture.view);
	finish(&fixture);
}

static const char *const editing[] = {
	"network.copy", "network.delete", "network.group", "network.ungroup",
	"network.collapse", "network.expand", "network.toggle",
	"network.connect"
};
static const char *const others[] = {
	"network.zoom-in", "network.zoom-out", "network.view-all"
};

static void expect_no_change(fixture_t *fixture)
{
	char *before = filter_to_string(fixture->net);
	char *after;
	guint i;

	for (i = 0; i < G_N_ELEMENTS(editing); i++) {
		act(fixture, editing[i]);
	}
	for (i = 0; i < G_N_ELEMENTS(others); i++) {
		act(fixture, others[i]);
		redraw(fixture);
	}
	after = filter_to_string(fixture->net);
	g_assert_cmpstr(before, ==, after);
	free(before);
	free(after);
	expect_selected(fixture, "");
}

static void test_no_selection(GtkWindow *window)
{
	fixture_t fixture;

	/* Nothing was ever copied. */
	show(&fixture, window, FOUR_NODES);
	eval(&fixture, CONNECT(CHAIN));
	gtk_widget_grab_focus(fixture.view);
	expect_no_change(&fixture);
	act(&fixture, "network.paste");
	g_assert_cmpint(filter_nrnodes(fixture.net), ==, 5);

	/* Copying nothing keeps what was copied. */
	click(&fixture, "after");
	act(&fixture, "network.copy");
	drag(&fixture, 5, 5, 0, 0);
	expect_no_change(&fixture);
	act(&fixture, "network.paste");
	expect_selected(&fixture, " after-1");
	finish(&fixture);

	/* Without nodes, and without a network. */
	show(&fixture, window, "(lambda (net) #t)");
	expect_no_change(&fixture);
	delete_network(&fixture);
	act(&fixture, "network.paste");
	g_assert_null(gtk_widget_get_first_child(fixture.view));
	gtk_window_destroy(GTK_WINDOW(fixture.window));
}

/* As if the network was running. */
static void test_in_use(GtkWindow *window)
{
	static const char *const actions[] = {
		"network.delete", "network.collapse", "network.paste"
	};
	fixture_t fixture;
	filter_t *node;
	guint i;

	show(&fixture, window, FOUR_NODES);
	eval(&fixture, CONNECT(CHAIN));
	redraw(&fixture);
	click(&fixture, "mix");
	click_with(&fixture, "extend", GDK_SHIFT_MASK);
	act(&fixture, "network.copy");
	fixture.net->state = STATE_LAUNCHED;
	filter_foreach_node(fixture.net, node) {
		node->state = STATE_LAUNCHED;
	}
	for (i = 0; i < G_N_ELEMENTS(actions); i++) {
		act(&fixture, actions[i]);
		expect_connections(fixture.net, CHAIN_PIPES);
		expect_selected(&fixture, " extend mix");
	}
	fixture.net->state = STATE_UNDEFINED;
	filter_foreach_node(fixture.net, node) {
		node->state = STATE_UNDEFINED;
	}

	act(&fixture, "network.collapse");
	node = filter_get_node(fixture.net, "Collapsed");
	node->state = STATE_LAUNCHED;
	act(&fixture, "network.expand");
	g_assert_cmpstr(get_shown_text(find_node(&fixture, "Collapsed")), ==,
			"The network is in use and cannot be changed");
	node->state = STATE_UNDEFINED;
	finish(&fixture);
}


/* Zoom.
 */

static void point_to(fixture_t *fixture, double x, double y)
{
	g_signal_emit_by_name(find_controller(
				      fixture->view,
				      GTK_TYPE_EVENT_CONTROLLER_MOTION),
			      "motion", x, y);
}

static gboolean turn_wheel(fixture_t *fixture, double dy)
{
	gboolean handled;

	g_signal_emit_by_name(find_controller(
				      fixture->view,
				      GTK_TYPE_EVENT_CONTROLLER_SCROLL),
			      "scroll", 0.0, dy, &handled);

	return handled;
}

static void expect_center(fixture_t *fixture, GtkWidget *widget,
			  graphene_point_t expected)
{
	graphene_point_t center;

	redraw(fixture);
	center = get_center(fixture, widget);
	g_assert_cmpfloat_with_epsilon(center.x, expected.x, 1);
	g_assert_cmpfloat_with_epsilon(center.y, expected.y, 1);
}

static void check_zoom(GtkWindow *window, const char *y)
{
	fixture_t fixture;
	GtkWidget *extend, *top;
	graphene_point_t center, before;
	float width;
	int i;

	show(&fixture, window, FOUR_NODES);
	eval(&fixture, CONNECT(CHAIN));
	redraw(&fixture);
	extend = find_node(&fixture, "extend");
	filter_set_property(filter_get_node(fixture.net, "extend"),
			    "canvas_y", y);
	act(&fixture, "network.view-all");
	redraw(&fixture);
	top = find_node(&fixture, "top");
	width = get_area(&fixture, extend).size.width;

	/* Both the wheel and the actions, into ranges that were empty. */
	center = get_center(&fixture, extend);
	point_to(&fixture, center.x, center.y);
	act(&fixture, "network.zoom-in");
	expect_center(&fixture, extend, center);
	g_assert_cmpfloat_with_epsilon(get_area(&fixture, extend).size.width,
				       width * 1.5, 1);
	ui_save_png(GTK_WINDOW(fixture.window), "network-zoom-in.png");
	g_assert_false(turn_wheel(&fixture, -1));
	modifiers = GDK_CONTROL_MASK;
	g_assert_true(turn_wheel(&fixture, -1));
	modifiers = 0;
	expect_center(&fixture, extend, center);
	g_assert_cmpfloat_with_epsilon(get_area(&fixture, extend).size.width,
				       width * 2.25, 1);
	for (i = 0; i < 8; i++) {
		act(&fixture, "network.zoom-out");
		expect_center(&fixture, extend, center);
	}
	g_assert_cmpfloat_with_epsilon(get_area(&fixture, extend).size.width,
				       width * 0.1, 1);
	for (i = 0; i < 12; i++) {
		act(&fixture, "network.zoom-in");
		expect_center(&fixture, extend, center);
	}
	g_assert_cmpfloat_with_epsilon(get_area(&fixture, extend).size.width,
				       width * 5, 1);
	modifiers = GDK_CONTROL_MASK;
	unit = GDK_SCROLL_UNIT_SURFACE;
	turn_wheel(&fixture, 50);
	unit = GDK_SCROLL_UNIT_WHEEL;
	modifiers = 0;
	expect_center(&fixture, extend, center);
	g_assert_cmpfloat_with_epsilon(get_area(&fixture, extend).size.width,
				       width * 5 / 1.5, 1);

	/* Without the pointer, the middle stays. */
	act(&fixture, "network.view-all");
	redraw(&fixture);
	g_signal_emit_by_name(find_controller(
				      fixture.view,
				      GTK_TYPE_EVENT_CONTROLLER_MOTION),
			      "leave");
	before = get_center(&fixture, top);
	center = get_center(&fixture, fixture.view);
	act(&fixture, "network.zoom-in");
	expect_center(&fixture, top, GRAPHENE_POINT_INIT(
			      center.x + (before.x - center.x) * 1.5,
			      center.y + (before.y - center.y) * 1.5));
	finish(&fixture);
}

/* The view then begins at a whole pixel, or in the middle of one. */
static void test_zoom(GtkWindow *window)
{
	check_zoom(window, "200");
	check_zoom(window, "201");
}

/* What the pointer does fits the zoom. */
static void test_drag_zoomed(GtkWindow *window)
{
	fixture_t fixture;
	graphene_rect_t area;
	graphene_point_t center, moved;

	show(&fixture, window, FOUR_NODES);
	center = get_center(&fixture, find_node(&fixture, "top"));
	point_to(&fixture, center.x, center.y);
	act(&fixture, "network.zoom-out");
	act(&fixture, "network.zoom-out");
	redraw(&fixture);

	begin_drag(&fixture, get_part(find_node(&fixture, "top"), "icon"));
	drag_to(&fixture, 40, 20);
	expect_position(&fixture, "top", "90.0", "45.0");
	moved = GRAPHENE_POINT_INIT(center.x + 40, center.y + 20);
	expect_center(&fixture, find_node(&fixture, "top"), moved);

	area = get_area(&fixture, find_node(&fixture, "mix"));
	drag(&fixture, area.origin.x - 10, area.origin.y - 10, 15, 15);
	expect_selected(&fixture, " mix");
	drag_pipe(&fixture, get_port(&fixture, "top", "outputs"),
		  get_port(&fixture, "mix", "inputs"));
	expect_connections(fixture.net, " top:out>mix:in");
	ui_save_png(GTK_WINDOW(fixture.window), "network-zoom-out.png");
	finish(&fixture);
}

static void test_view_all(GtkWindow *window)
{
	static const char *const names[] = { "top", "far", "right" };
	fixture_t fixture;
	guint i;

	show(&fixture, window, TWO_NODES);
	eval(&fixture,
	     "(lambda (net)"
	     "  (define (add name x y)"
	     "    (let ((node (filter-add-node net"
	     "                  (filter-new (plugin-get \"null\")) name)))"
	     "      (set-property! node \"canvas_x\" x)"
	     "      (set-property! node \"canvas_y\" y)))"
	     "  (add \"top\" \"-900\" \"-700\")"
	     "  (add \"far\" \"1200\" \"600\"))");
	act(&fixture, "network.view-all");
	ui_save_png(GTK_WINDOW(fixture.window), "network-view-all.png");
	for (i = 0; i < G_N_ELEMENTS(names); i++) {
		graphene_rect_t area = get_area(
			&fixture, find_node(&fixture, names[i]));

		g_assert_cmpfloat(area.origin.x, >=, 0);
		g_assert_cmpfloat(area.origin.y, >=, 0);
		g_assert_cmpfloat(area.origin.x + area.size.width, <=, WIDTH);
		g_assert_cmpfloat(area.origin.y + area.size.height, <=,
				  HEIGHT);
	}

	/* Never larger than usual. */
	eval(&fixture, CONNECT("(filter-delete (find-node net \"top\"))"
			       "(filter-delete (find-node net \"far\"))"));
	act(&fixture, "network.view-all");
	redraw(&fixture);
	g_assert_cmpfloat_with_epsilon(
		get_area(&fixture, find_node(&fixture, "right")).origin.x
		- get_area(&fixture, find_node(&fixture, "left")).origin.x,
		168.5, 1);
	finish(&fixture);
}

/* The view gets the focus from a click, but Tab goes through its nodes. */
static void test_tab(GtkWindow *window)
{
	fixture_t fixture;

	show(&fixture, window, "(lambda (net) #t)");
	gtk_window_set_focus(GTK_WINDOW(fixture.window), NULL);
	gtk_widget_child_focus(fixture.window, GTK_DIR_TAB_FORWARD);
	g_assert_true(get_focus(&fixture) == fixture.view);
	g_assert_false(gtk_widget_child_focus(fixture.view,
					      GTK_DIR_TAB_FORWARD));

	eval(&fixture, TWO_NODES);
	redraw(&fixture);
	g_assert_true(gtk_widget_child_focus(fixture.view,
					     GTK_DIR_TAB_FORWARD));
	g_assert_true(get_focus(&fixture) == find_node(&fixture, "left"));
	g_assert_false(gtk_widget_child_focus(fixture.view,
					      GTK_DIR_TAB_BACKWARD));
	finish(&fixture);
}

void add_tests(void)
{
	/* First, because the clipboard has to be empty. */
	ui_add_test("/network-view/no-selection", test_no_selection);
	ui_add_test("/network-view/load", test_load);
	ui_add_test("/network-view/plugin", test_plugin);
	ui_add_test("/network-view/add-and-delete", test_add_and_delete);
	ui_add_test("/network-view/remove-in-thread", test_remove_in_thread);
	ui_add_test("/network-view/ports", test_ports);
	ui_add_test("/network-view/move", test_move);
	ui_add_test("/network-view/move-keys", test_move_keys);
	ui_add_test("/network-view/no-move", test_no_move);
	ui_add_test("/network-view/focus-scrolls", test_focus_scrolls);
	ui_add_test("/network-view/values", test_values);
	ui_add_test("/network-view/values-apart", test_values_apart);
	ui_add_test("/network-view/immutable", test_immutable);
	ui_add_test("/network-view/connect", test_connect);
	ui_add_test("/network-view/refused", test_refused);
	ui_add_test("/network-view/delete-pipe", test_delete_pipe);
	ui_add_test("/network-view/click-stays", test_click_stays);
	ui_add_test("/network-view/scheme-pipes", test_scheme_pipes);
	ui_add_test("/network-view/remove-collapsed", test_remove_collapsed);
	ui_add_test("/network-view/crossing", test_crossing);
	ui_add_test("/network-view/double-pipe", test_double_pipe);
	ui_add_test("/network-view/pipe-params", test_pipe_params);
	ui_add_test("/network-view/keyboard", test_keyboard);
	ui_add_test("/network-view/delete-source", test_delete_source);
	ui_add_test("/network-view/delete-pulled", test_delete_pulled);
	ui_add_test("/network-view/delete-network", test_delete_network);
	ui_add_test("/network-view/delete-view", test_delete_view);
	ui_add_test("/network-view/select", test_select);
	ui_add_test("/network-view/select-box", test_select_box);
	ui_add_test("/network-view/move-selection", test_move_selection);
	ui_add_test("/network-view/group", test_group);
	ui_add_test("/network-view/collapse", test_collapse);
	ui_add_test("/network-view/collapse-twice", test_collapse_twice);
	ui_add_test("/network-view/clipboard", test_clipboard);
	ui_add_test("/network-view/copy-collapsed", test_copy_collapsed);
	ui_add_test("/network-view/copy-next-to", test_copy_next_to);
	ui_add_test("/network-view/delete-selection", test_delete_selection);
	ui_add_test("/network-view/in-use", test_in_use);
	ui_add_test("/network-view/zoom", test_zoom);
	ui_add_test("/network-view/drag-zoomed", test_drag_zoomed);
	ui_add_test("/network-view/view-all", test_view_all);
	ui_add_test("/network-view/tab", test_tab);
}
