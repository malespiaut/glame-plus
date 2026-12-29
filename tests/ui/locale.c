/* Numbers in saved networks do not depend on the language.
 * meson.build runs this in French, which has a decimal comma. */

#include <locale.h>
#include <stdlib.h>
#include "glmid.h"
#include "ui_test.h"

static filter_param_t *node_value(filter_t *net)
{
	filter_t *node = filter_get_node(net, "node");

	g_assert_nonnull(node);

	return filterparamdb_get_param(filter_paramdb(node), "value");
}

static filter_t *new_network(void)
{
	filter_t *net = filter_creat(NULL);
	filter_t *node = filter_instantiate(plugin_get("const"));

	g_assert_nonnull(node);
	g_assert_cmpint(filter_add_node(net, node, "node"), ==, 0);
	g_assert_cmpint(filterparam_set_double(node_value(net), 0.5), ==, 0);

	return net;
}

static void test_network(GtkWindow *window)
{
	filter_t *net;
	char *network, *script, *filename;
	GError *error = NULL;

	/* The format of the network editor's Save. */
	net = new_network();
	network = filter_to_string(net);
	filter_delete(net);
	g_assert_nonnull(strstr(network, "0.5"));
	script = g_strdup_printf("(glame_plugin_define %s \"test\")", network);
	filename = g_build_filename(g_get_home_dir(), "network.scm", NULL);
	g_file_set_contents(filename, script, -1, &error);
	g_assert_no_error(error);

	net = glame_load_instance(filename);
	g_assert_nonnull(net);
	g_assert_cmpfloat(filterparam_val_double(node_value(net)), ==, 0.5);
	filter_delete(net);

	free(network);
	g_free(script);
	g_free(filename);
}

void add_tests(void)
{
	/* Without the French locale, the test would pass for no reason. */
	if (strcmp(setlocale(LC_MESSAGES, NULL), "fr_FR.UTF-8") != 0) {
		g_printerr("Skipped: the French locale is not installed\n");
		exit(77);
	}

	ui_add_test("/locale/network", test_network);
}
