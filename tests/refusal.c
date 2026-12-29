/*
 * refusal.c
 *
 * Tests why ports refuse a connection, and that asking changes nothing.
 *
 * usage: refusal, see run-test.sh
 */

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <stdio.h>
#include <stdlib.h>
#include "filter.h"
#include "glmid.h"
#include "audio_io.h"

static filter_t *net;

static void check(const char *name, int success)
{
	printf("%s %s.\n", name, success ? "passed" : "failed");
}

static filter_port_t *get_port(filter_t *node, const char *label)
{
	return filterportdb_get_port(filter_portdb(node), label);
}

static filter_t *add_node(const char *plugin)
{
	filter_t *node = filter_instantiate(plugin_get(plugin));

	filter_add_node(net, node, plugin);

	return node;
}

/* Connecting must fail exactly if the reason says so. */
static void expect(const char *name, filter_port_t *source,
		   filter_port_t *dest, filter_refusal_t refusal)
{
	int agrees = filterport_refusal(source, dest) == refusal;
	filter_pipe_t *pipe = filterport_connect(source, dest);

	check(name, agrees && !pipe == (refusal != FILTER_REFUSAL_NONE));
}

static void test_ports(void)
{
	filter_t *sine = add_node("sine");
	filter_t *other = add_node("sine");
	filter_t *extend = add_node("extend");
	filter_t *ssp = add_node("ssp_streamer");
	filter_t *outside = filter_instantiate(plugin_get("extend"));
	filter_port_t *out = get_port(sine, "out");
	filter_port_t *in = get_port(extend, "in");
	filter_t *nodes[] = { NULL, NULL };
	filter_t *sub;

	expect("No port", out, NULL, FILTER_REFUSAL_FILTER);
	expect("Two outputs", out, get_port(other, "out"),
	       FILTER_REFUSAL_DIRECTION);
	expect("Wrong direction", in, out, FILTER_REFUSAL_DIRECTION);
	expect("Same node", get_port(extend, "out"), in,
	       FILTER_REFUSAL_SAME_NODE);
	expect("Another network", out, get_port(outside, "in"),
	       FILTER_REFUSAL_NETWORK);
	expect("Another type", get_port(ssp, "out"),
	       get_port(add_node("mix"), "in"), FILTER_REFUSAL_TYPE);

	extend->state = STATE_LAUNCHED;
	expect("Running", out, in, FILTER_REFUSAL_RUNNING);
	extend->state = STATE_UNDEFINED;

	expect("Accepted", out, in, FILTER_REFUSAL_NONE);
	expect("Input in use", get_port(other, "out"), in,
	       FILTER_REFUSAL_INPUT_IN_USE);

	/* The port of the network passes the question on. */
	nodes[0] = extend;
	sub = filter_collapse("sub", nodes);
	expect("Input of a network in use", get_port(other, "out"),
	       get_port(sub, "extend::in"), FILTER_REFUSAL_INPUT_IN_USE);
	filter_delete(extend);
	expect("Port that leads nowhere", get_port(other, "out"),
	       get_port(sub, "extend::in"), FILTER_REFUSAL_FILTER);

	filter_delete(outside);
}

static void test_rate(void)
{
	filter_t *sine = add_node("sine");
	filter_t *slow = add_node("sine");
	const char *names[] = { "audio_out", "pipe_out", "render" };
	long rate = 8000;
	int i, res = 1;

	filterparam_set(filterparamdb_get_param(filter_paramdb(slow), "rate"),
			&rate);
	for (i = 0; i < 3; i++) {
		filter_t *node = add_node(names[i]);
		filter_port_t *in = get_port(node, "in");
		filter_port_t *out = get_port(slow, "out");

		res = res && filterport_connect(get_port(sine, "out"), in)
			&& filterport_refusal(out, in) == FILTER_REFUSAL_RATE
			&& !filterport_connect(out, in);
		filter_delete(node);
	}
	check("Another sample rate", res);
}

/* A second pipe moves the first one to the left, but a question does not. */
static void test_no_change(const char *name, const char *plugin)
{
	filter_port_t *out = get_port(add_node(plugin), "out");
	filter_port_t *in = get_port(add_node("mix"), "in");
	filter_pipe_t *pipe = filterport_connect(out, in);
	int res;

	res = pipe && filterport_refusal(out, in) == FILTER_REFUSAL_NONE
		&& FILTER_SAMPLEPIPE_IS_CENTRE(pipe)
		&& filterport_nrpipes(out) == 1
		&& filterport_nrpipes(in) == 1
		&& filterport_connect(out, in)
		&& FILTER_SAMPLEPIPE_IS_LEFT(pipe);
	check(name, res);
}

static int no_f(filter_t *n)
{
	return 0;
}

static void run_tests(void)
{
	/* Replace the audio plugins, or add them if there are none. */
	aio_generic_register_output(plugin_get("audio_out"), "audio_out",
				    no_f, "");
	aio_generic_register_input(plugin_get("audio_in"), "audio_in",
				   no_f, "");
	net = filter_creat(NULL);

	test_ports();
	test_rate();
	test_no_change("Ask an audio input", "audio_in");
	test_no_change("Ask a pipe input", "pipe_in");

	filter_delete(net);
	exit(0);
}

int main(int argc, char **argv)
{
	glame_init(run_tests, 0, NULL);

	return 1;
}
