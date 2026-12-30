/* Saves networks to files and loads them.
 *
 * usage: network-file -c SWAPFILE, see run-test.sh */

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "filter.h"
#include "glmid.h"
#include "glplugin.h"
#include "gpsm.h"
#include "network_utils.h"
#include "swapfile.h"

#define FRAMES 100

#define NETWORK \
	"(let ((net (filter-new)))" \
	"  (filter-add-node net (filter-new (plugin-get \"noise\")) \"noise\")" \
	"  %s" \
	"  (glame_plugin_define net \"%s\")" \
	"  %s)"

static const char *swapfile;

static void check(const char *name, int success)
{
	printf("%s %s.\n", name, success ? "passed" : "failed");
}

static void write_file(const char *text)
{
	FILE *f = fopen("network.scm", "w");

	fputs(text, f);
	fclose(f);
}

static filter_t *load(const char *text)
{
	write_file(text);

	return glame_load_instance("network.scm");
}

static filter_t *load_network(const char *before, const char *name,
			      const char *after)
{
	char text[1000];

	snprintf(text, sizeof(text), NETWORK, before, name, after);

	return load(text);
}

static int has_property(filter_t *filter, const char *key, const char *value)
{
	const char *property = filter_get_property(filter, key);

	return property && strcmp(property, value) == 0;
}

static double get_double(filter_paramdb_t *params, const char *label)
{
	return filterparam_val_double(filterparamdb_get_param(params, label));
}

/* See tests/data/README. */
static int is_archive_network(filter_t *net)
{
	static const struct {
		const char *name, *x, *y;
	} nodes[] = {
		{ "tone", "9.0", "34.0" },
		{ "noise", "24.0", "194.0" },
		{ "mix", "174.0", "119.0" },
		{ "inner", "324.0", "119.0" },
		{ "echo2", "474.0", "24.0" },
	};
	filter_t *node;
	filter_pipe_t *pipe;
	double gains = 0.0;
	int i, pipes = 0;

	if (!net || filter_nrnodes(net) != 5) {
		return 0;
	}
	for (i = 0; i < 5; i++) {
		if (!(node = filter_get_node(net, nodes[i].name))
		    || !has_property(node, "canvas_x", nodes[i].x)
		    || !has_property(node, "canvas_y", nodes[i].y)) {
			return 0;
		}
		glame_list_foreach(&node->connections, filter_pipe_t, list,
				   pipe) {
			pipes++;
		}
	}
	filterport_foreach_pipe(filterportdb_get_port(filter_portdb(
			filter_get_node(net, "mix")), PORTNAME_IN), pipe) {
		gains += get_double(filterpipe_destparamdb(pipe), "gain");
	}

	return pipes == 4 && gains == 0.25 + 0.125
		&& get_double(filter_paramdb(filter_get_node(net, "tone")),
			      "frequency") == 523.25
		&& get_double(filter_paramdb(filter_get_node(net, "inner")),
			      "gain") == -6.5
		&& get_double(filter_paramdb(filter_get_node(net, "echo2")),
			      "delay") == 125.0
		&& get_double(filter_paramdb(net), "pitch") == 523.25
		&& filterportdb_get_port(filter_portdb(net), "out");
}

/* Saves the network with a name and a category, and loads it again. */
static filter_t *reload(filter_t *net, const char *name, const char *category)
{
	filter_t *loaded;
	char *text;

	filter_set_property(net, NETWORK_NAME, name);
	filter_set_property(net, NETWORK_CATEGORY, category);
	text = glame_network_script(net);
	loaded = load(text);
	free(text);

	return loaded;
}

static int is_equal(filter_t *a, filter_t *b)
{
	char *text = filter_to_string(a);
	char *other = filter_to_string(b);
	int res = strcmp(text, other) == 0;

	free(text);
	free(other);

	return res;
}

static void connect_nodes(filter_t *from, filter_t *to)
{
	filterport_connect(filterportdb_get_port(filter_portdb(from),
						 PORTNAME_OUT),
			   filterportdb_get_port(filter_portdb(to),
						 PORTNAME_IN));
}

/* What a filter writes into its parameters is not a part of the network. */
static int keeps_text(void)
{
	gpsm_swfile_t *track = gpsm_newswfile("track");
	filter_t *net = filter_creat(NULL);
	filter_t *in, *out;
	filter_t *streamer, *maxrms, *null;
	filter_launchcontext_t *context;
	float samples[FRAMES];
	swfd_t fd = sw_open(gpsm_swfile_filename(track), O_RDWR);
	char *before, *after;
	int i, res;

	for (i = 0; i < FRAMES; i++) {
		samples[i] = 0.5;
	}
	sw_write(fd, samples, sizeof(samples));
	sw_close(fd);
	gpsm_invalidate_swapfile(gpsm_swfile_filename(track));
	in = net_add_gpsm_input(net, track, 0, -1, 0);
	out = net_add_gpsm_output(net, track, FRAMES, -1, 0);
	connect_nodes(in, out);
	streamer = net_add_plugin_by_name(net, "ssp_streamer");
	maxrms = net_add_plugin_by_name(net, "maxrms");
	connect_nodes(net_add_gpsm_input(net, track, 0, FRAMES, 0), streamer);
	connect_nodes(streamer, maxrms);
	null = net_add_plugin_by_name(net, "null");
	connect_nodes(net_add_gpsm_input(net, track, 0, FRAMES, 0), null);
	connect_nodes(null, net_add_plugin_by_name(net, "drop"));

	before = filter_to_string(net);
	context = filter_launch(net, 64);
	filter_start(context);
	filter_wait(context);
	filter_launchcontext_unref(&context);
	after = filter_to_string(net);
	res = strcmp(before, after) == 0;
	check("Measure the volume",
	      get_double(filter_paramdb(maxrms), "maxrms") > 0.0
	      && get_double(filter_paramdb(null), "level") > 0.0);

	check("Report the changes of a run", net_notify_changes(net)
	      && gpsm_item_hsize(track) == 2 * FRAMES);
	check("Report them once", !net_notify_changes(net));
	free(before);
	free(after);
	filter_delete(net);
	gpsm_item_destroy((gpsm_item_t *)track);

	return res;
}

static void run_tests(void)
{
	filter_t *net, *copy;
	plugin_t *plugin;

	swapfile_creat(swapfile, 0);
	gpsm_init(swapfile, 5);

	glame_load_plugin(TEST_DATA "/archive-network.scm");
	plugin = plugin_get("tone-and-noise");
	check("Load a plugin of the old version", plugin
	      && strcmp(plugin_query(plugin, PLUGIN_CATEGORY),
			"Synthesis") == 0);

	net = glame_load_instance(TEST_DATA "/archive-network.scm");
	check("Load a network of the old version", is_archive_network(net));
	check("Find the name", has_property(net, NETWORK_NAME,
					    "tone-and-noise"));

	copy = reload(net, "my \"net\"", "C:\\Custom");
	check("Load a saved network", copy && is_equal(net, copy)
	      && is_archive_network(copy));
	filter_delete(copy);
	filter_delete(net);

	glame_load_plugin("network.scm");
	plugin = plugin_get("my \"net\"");
	check("Load a saved network as a plugin", plugin
	      && strcmp(plugin_query(plugin, PLUGIN_CATEGORY),
			"C:\\Custom") == 0);

	check("Refuse a syntax error", !load("(let ((net (filter-new))"));
	check("Refuse an error before the definition",
	      !load_network("(car '())", "x", ""));
	check("Refuse an error after the definition",
	      !load_network("", "x", "(car '())"));
	check("Refuse a file without a network", !load("(+ 1 2)"));
	check("Refuse a file that quits", !load("(quit)"));
	check("Refuse a network that exits", !load_network("", "x", "(exit 3)"));
	check("Refuse a plugin that quits",
	      glame_load_plugin("network.scm") == -1);
	check("Refuse a missing file", !glame_load_instance("missing.scm"));
	net = load_network("", "first",
			   "(glame_plugin_define net \"second\")");
	check("Load the last of two networks", net
	      && has_property(net, NETWORK_NAME, "second"));
	filter_delete(net);

	check("Keep the text of a network that runs", keeps_text());

	gpsm_close();
	exit(0);
}

int main(int argc, char **argv)
{
	if (argc != 3) {
		return 1;
	}
	swapfile = argv[2];
	glame_init(run_tests, 0, NULL);

	return 1;
}
