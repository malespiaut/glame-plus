/* The network view shows a network and follows its changes. */

#include "glame_network_node.h"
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

static GtkWidget *find_node(fixture_t *fixture, const char *name)
{
	filter_t *filter = filter_get_node(fixture->net, name);
	GtkWidget *node = gtk_widget_get_first_child(fixture->view);

	g_assert_nonnull(filter);
	while (node && glame_network_node_get_filter(GLAME_NETWORK_NODE(node))
	       != filter) {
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
	g_assert_cmpint(count_children(fixture.view), ==, 2);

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
	g_assert_cmpint(count_children(fixture.view), ==, 5);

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
	g_assert_cmpint(count_children(fixture.view), ==, 2);
	/* The newest one is on top. */
	g_assert_true(gtk_widget_get_last_child(fixture.view)
		      == find_node(&fixture, "right"));

	eval(&fixture,
	     "(lambda (net)" FIND_NODE
	     "  (filter-delete (find-node net \"left\")))");
	g_assert_cmpint(count_children(fixture.view), ==, 1);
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
	g_assert_true(gtk_window_get_focus(GTK_WINDOW(fixture.window))
		      == left);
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
	ui_add_test("/network-view/immutable", test_immutable);
	ui_add_test("/network-view/delete-network", test_delete_network);
	ui_add_test("/network-view/delete-view", test_delete_view);
}
