/* Reads string parameters from text, with and without quotes. */

#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "filter.h"

static void check(filter_param_t *param, const char *text, const char *value)
{
	assert(filterparam_from_string(param, text) == 0);
	assert(strcmp(filterparam_val_string(param), value) == 0);
}

/* Sets a value, and reads it back from what filterparam_to_string() wrote. */
static void check_round_trip(filter_param_t *param, const char *value)
{
	char *text;

	assert(filterparam_set_string(param, value) == 0);
	text = filterparam_to_string(param);
	assert(filterparam_set_string(param, "other") == 0);
	check(param, text, value);
	free(text);
}

int main(void)
{
	filter_t *net = filter_creat(NULL);
	filter_param_t *param = filterparamdb_add_param_string(
		filter_paramdb(net), "text", FILTER_PARAMTYPE_STRING, "start",
		FILTERPARAM_END);
	char long_text[601];

	memset(long_text, 'x', 600);
	long_text[600] = '\0';

	/* Text without quotes around it is the value. */
	check(param, "", "");
	check(param, "plain", "plain");
	check(param, " say \"hi\" ", " say \"hi\" ");
	check(param, "\"a\" and \"b\"", "\"a\" and \"b\"");
	check(param, "\"", "\"");
	check(param, "\"open\\\"", "\"open\\\"");
	check(param, "C:\\dir", "C:\\dir");
	check(param, long_text, long_text);

	/* A quoted string. */
	check(param, "\"\"", "");
	check(param, "\"plain\"", "plain");
	check(param, "\"C:\\dir\"", "C:\\dir");

	check_round_trip(param, "");
	check_round_trip(param, "say \"hi\"");
	check_round_trip(param, "\"quoted\"");
	check_round_trip(param, "\\\"\\\\");
	check_round_trip(param, long_text);

	filter_delete(net);
	return 0;
}
