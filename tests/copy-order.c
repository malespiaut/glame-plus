/* Copies a filter, and checks the order of its ports and parameters. */

#include <assert.h>
#include <string.h>
#include "filter.h"

static const char *ports[] = { "left", "right", "out left", "out right" };
static const char *params[] = { "gain", "delay", "mix" };

static void add_params(filter_paramdb_t *db)
{
	int i;

	for (i = 0; i < 3; i++) {
		assert(filterparamdb_add_param_long(
			db, params[i], FILTER_PARAMTYPE_LONG, i,
			FILTERPARAM_END));
	}
}

static void check_params(filter_paramdb_t *db)
{
	filter_param_t *param;
	int i = 0;

	filterparamdb_foreach_param(db, param) {
		assert(i < 3);
		assert(strcmp(filterparam_label(param), params[i]) == 0);
		assert(filterparam_val_long(param) == i);
		i++;
	}
	assert(i == 3);
}

static void check_filter(filter_t *filter)
{
	filter_port_t *port;
	int i = 0;

	check_params(filter_paramdb(filter));
	filterportdb_foreach_port(filter_portdb(filter), port) {
		assert(i < 4);
		assert(strcmp(filterport_label(port), ports[i]) == 0);
		check_params(filterport_paramdb(port));
		i++;
	}
	assert(i == 4);
}

int main(void)
{
	filter_t *filter = filter_creat(NULL);
	filter_t *copy, *second;
	int i;

	add_params(filter_paramdb(filter));
	for (i = 0; i < 4; i++) {
		filter_port_t *port = filterportdb_add_port(
			filter_portdb(filter), ports[i],
			FILTER_PORTTYPE_SAMPLE,
			i < 2 ? FILTER_PORTFLAG_INPUT : FILTER_PORTFLAG_OUTPUT,
			FILTERPORT_END);

		assert(port);
		add_params(filterport_paramdb(port));
	}
	assert((copy = filter_creat(filter)));
	assert((second = filter_creat(copy)));

	check_filter(filter);
	check_filter(copy);
	check_filter(second);

	filter_delete(second);
	filter_delete(copy);
	filter_delete(filter);
	return 0;
}
