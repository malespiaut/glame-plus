/* The network view shows a network and follows its changes. */

#include "glame_network_node.h"
#include "glame_network_pipe.h"
#include "glame_network_view.h"
#include "glconfig.h"
#include "glscript.h"
#include "ui_test.h"

#define WIDTH 500
#define HEIGHT 400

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

void add_tests(void)
{
	ui_add_test("/network-view/load", test_load);
	ui_add_test("/network-view/plugin", test_plugin);
	ui_add_test("/network-view/add-and-delete", test_add_and_delete);
	ui_add_test("/network-view/remove-in-thread", test_remove_in_thread);
	ui_add_test("/network-view/ports", test_ports);
	ui_add_test("/network-view/move", test_move);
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
}
