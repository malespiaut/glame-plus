/*
 * filter-changed.c
 *
 * Tests that a network signals every change of what a view of it shows.
 *
 * usage: filter-changed, see run-test.sh
 */

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <stdio.h>
#include <stdlib.h>
#include <libguile.h>
#include "filter.h"
#include "glmid.h"
#include "glscript.h"

/* Number of nodes when the last signal came, or -1 without a signal. */
typedef struct {
	filter_t *filter;
	int nr_nodes;
} watch_t;

static void changed_cb(glsig_handler_t *h, long sig, va_list va)
{
	watch_t *watch = glsig_handler_private(h);
	filter_t *filter;

	GLSIGH_GETARGS1(va, filter);
	if (filter == watch->filter) {
		watch->nr_nodes = filter_nrnodes(filter);
	}
}

static void watch_filter(watch_t *watch, filter_t *filter)
{
	watch->filter = filter;
	watch->nr_nodes = -1;
	glsig_dont_copy_handler(glsig_add_handler(filter_emitter(filter),
						  GLSIG_FILTER_CHANGED,
						  changed_cb, watch));
}

/* Expects a signal, sent when the filter had this many nodes. */
static void check(const char *name, watch_t *watch, int nr_nodes)
{
	printf("%s %s.\n", name,
	       watch->nr_nodes == nr_nodes ? "passed" : "failed");
	watch->nr_nodes = -1;
}

/* A handle of the node asks its context if the node still runs. */
static void test_context(void)
{
	filter_t *net = filter_creat(NULL);
	filter_t *source = filter_instantiate(plugin_get("sine"));
	filter_t *dest = filter_instantiate(plugin_get("null"));
	filter_launchcontext_t *context;

	filter_add_node(net, source, "source");
	filter_add_node(net, dest, "dest");
	filterport_connect(filterportdb_get_port(filter_portdb(source), "out"),
			   filterportdb_get_port(filter_portdb(dest), "in"));
	context = filter_launch(net, 1024);
	filter_start(context);
	filter_terminate(context);
	filter_launchcontext_unref(&context);

	filter_remove(source);
	printf("Forget the last run %s.\n",
	       source->launch_context ? "failed" : "passed");
	filter_delete(source);
	filter_delete(net);
}

static void run_tests(void)
{
	filter_t *net = filter_creat(NULL);
	/* Scheme deletes the network along with its last handle. */
	SCM handle = scm_gc_protect_object(filter2scm(net));
	filter_t *nodes[] = { filter_creat(NULL), NULL };
	filter_t *sub, *source;
	filter_port_t *port, *external;
	filter_pipe_t *pipe;
	watch_t net_watch, sub_watch;
	SCM set_property = scm_c_eval_string("set-property!");
	SCM label = scm_from_utf8_string("label");

	watch_filter(&net_watch, net);

	filter_add_node(net, nodes[0], "node");
	check("Add a node", &net_watch, 1);

	port = filterportdb_add_port(filter_portdb(nodes[0]), "in",
				     FILTER_PORTTYPE_ANY,
				     FILTER_PORTFLAG_INPUT, FILTERPORT_END);
	external = filterportdb_add_port(filter_portdb(net), "external",
					 FILTER_PORTTYPE_ANY,
					 FILTER_PORTFLAG_INPUT,
					 FILTERPORT_END);
	net_watch.nr_nodes = -1;
	filterport_redirect(external, port);
	check("Redirect a port", &net_watch, 1);

	scm_call_3(set_property, handle, label, label);
	check("Set a property of a filter", &net_watch, 1);
	scm_call_3(set_property, port2scm(external), label, label);
	check("Set a property of a port", &net_watch, 1);
	filterport_delete(external);
	/* Crash here, not at random, if nothing protects the network. */
	scm_gc();

	source = filter_instantiate(plugin_get("sine"));
	filter_add_node(net, source, "other");
	net_watch.nr_nodes = -1;
	pipe = filterport_connect(filterportdb_get_port(filter_portdb(source),
							"out"), port);
	check("Connect two nodes", &net_watch, 2);
	filterpipe_delete(pipe);
	check("Delete a pipe", &net_watch, 2);

	pipe = filterport_connect(filterportdb_get_port(filter_portdb(source),
							"out"), port);
	sub = filter_collapse("sub", nodes);
	check("Collapse a node", &net_watch, 2);
	filterpipe_delete(pipe);
	check("Delete a pipe to a node of a node", &net_watch, 2);

	watch_filter(&sub_watch, sub);
	filter_expand(sub);
	check("Expand a network", &net_watch, 3);
	check("Empty a network", &sub_watch, 0);

	filter_remove(nodes[0]);
	check("Remove a node", &net_watch, 2);
	filter_delete(source);
	check("Delete a node without pipes", &net_watch, 1);

	test_context();

	exit(0);
}

int main(int argc, char **argv)
{
	glame_init(run_tests, 0, NULL);

	return 1;
}
