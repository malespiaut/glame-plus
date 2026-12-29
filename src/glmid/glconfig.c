/*
 * glconfig.c
 *
 * $Id: glconfig.c,v 1.4 2004/10/23 13:09:23 richi Exp $
 *
 * Copyright (C) 2001, 2002, 2004 Richard Guenther
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 *
 */

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <limits.h>
#include "glconfig.h"
#include "filter.h"
#include "glplugin.h"
#include "gpsm.h"

/* HACK */
extern void swcluster_set_cache(int, int, int, size_t);

/* The filter that audio_in or audio_out had before it was configured. */
#define PLUGIN_AUTOMATIC "!automatic"


void glame_config_load()
{
	glame_gh_safe_eval_str(
"(map (lambda (file)"
"        (if (file-exists? file)"
"           (begin"
#ifdef DEBUG
"              (display (string-append \"loading \" file)) (newline)"
#endif
"              (primitive-load file))))"
"  `("
"    ,(string-append (getenv \"HOME\") \"/.glamerc\")))");
}

void glame_config_sync()
{
	glame_gh_safe_eval_str(
"(with-output-to-file (string-append (getenv \"HOME\") \"/.glamerc\")"
"                     (lambda () (display \"(define glame-config\n'\")"
"                                (write glame-config)"
"                                (display \")\n\")))");
}


SCM glame_config_get(const char *key, SCM s_default)
{
	SCM s_gcg;
	SCM s_key;

	/* FIXME: catch. */
	s_gcg = gh_lookup("glame-config-get");
	s_key = scm_makfrom0str(key);
	if (SCM_UNBNDP(s_default))
		return gh_call1(s_gcg, s_key);
	return gh_call2(s_gcg, s_key, s_default);
}

void glame_config_set(const char *key, SCM s_value)
{
	SCM s_gcs;
	SCM s_key;

	/* FIXME: catch. */
	s_gcs = gh_lookup("glame-config-set!");
	s_key = gh_symbol2scm(key);
	gh_call2(s_gcs, s_key, s_value);
}




/* Too large integers would also throw an exception. */
static int is_long(SCM s_value)
{
	return scm_is_signed_integer(s_value, LONG_MIN, LONG_MAX);
}

char *glame_config_get_string_with_default(const char *key, const char *def)
{
	char cmd[256];
	int len;
	SCM s_res;
	snprintf(cmd, 255, "(glame-config-get '%s \"%s\")", key, def);
	/* FIXME: execute with catch. */
	s_res = gh_eval_str(cmd);
	if (!gh_string_p(s_res)) {
		return strdup(def);
	}
	return glame_scm2newstr(s_res, &len);
}

int glame_config_get_string(const char *key, char **value)
{
	char cmd[256];
	int len;
	SCM s_res;
	snprintf(cmd, 255, "(glame-config-get '%s)", key);
	/* FIXME: execute with catch. */
	s_res = glame_gh_safe_eval_str(cmd);
	if (!gh_string_p(s_res))
		return -1;
	*value = glame_scm2newstr(s_res, &len);
	return 0;
}

void glame_config_set_string(const char *key, const char *value)
{
	glame_config_set(key, scm_makfrom0str(value));
}

long glame_config_get_long_with_default(const char *key, long def)
{
	char cmd[256];
	SCM s_res;
	snprintf(cmd, 255, "(glame-config-get '%s %li)", key, def);
	/* FIXME: execute with catch. */
	s_res = gh_eval_str(cmd);
	return is_long(s_res) ? glame_scm2long(s_res) : def;
}

int glame_config_get_long(const char *key, long *value)
{
	char cmd[256];
	SCM s_res;
	snprintf(cmd, 255, "(glame-config-get '%s)", key);
	/* FIXME: execute with catch. */
	s_res = glame_gh_safe_eval_str(cmd);
	if (!is_long(s_res))
		return -1;
	*value = glame_scm2long(s_res);
	return 0;
}

void glame_config_set_long(const char *key, long value)
{
	char cmd[256];
	snprintf(cmd, 255, "(glame-config-set! '%s %li)", key, value);
	glame_gh_safe_eval_str(cmd);
}

double glame_config_get_double_with_default(const char *key, double def)
{
	char cmd[256];
	SCM s_res;
	snprintf(cmd, 255, "(glame-config-get '%s %.9f)", key, def);
	/* FIXME: execute with catch. */
	s_res = gh_eval_str(cmd);
	return scm_is_real(s_res) ? gh_scm2double(s_res) : def;
}

int glame_config_get_double(const char *key, double *value)
{
	char cmd[256];
	SCM s_res;
	snprintf(cmd, 255, "(glame-config-get '%s)", key);
	/* FIXME: execute with catch. */
	s_res = glame_gh_safe_eval_str(cmd);
	if (!scm_is_real(s_res))
		return -1;
	*value = gh_scm2double(s_res);
	return 0;
}

void glame_config_set_double(const char *key, double value)
{
	char cmd[256];
	snprintf(cmd, 255, "(glame-config-set! '%s %.12f)", key, value);
	glame_gh_safe_eval_str(cmd);
}


/* Returns the filter of an audio plugin as the plugin registered it. */
static filter_t *audio_filter(const char *name)
{
	plugin_t *plugin = plugin_get(name);
	filter_t *filter;

	if (!plugin) {
		return NULL;
	}
	if (!(filter = plugin_query(plugin, PLUGIN_AUTOMATIC))) {
		filter = plugin_query(plugin, PLUGIN_FILTER);
	}
	if (!filter
	    || !filterparamdb_get_param(filter_paramdb(filter), "device")) {
		return NULL;
	}

	return filter;
}

const char *glame_config_default_device(const char *plugin)
{
	filter_t *filter = audio_filter(plugin);
	const char *device = NULL;

	if (filter) {
		device = filterparam_val_string(filterparamdb_get_param(
			filter_paramdb(filter), "device"));
	}

	return device ? device : "";
}

/* Registers the configured plugin and device as generic, which is audio_in
 * or audio_out. */
static void apply_audio(const char *generic, const char *plugin_key,
			const char *device_key, long rate)
{
	plugin_t *plugin = plugin_get(generic);
	char *name, *device;
	filter_t *filter;

	/* Without any audio plugin. */
	if (!plugin || !audio_filter(generic)) {
		return;
	}

	name = glame_config_get_string_with_default(plugin_key, generic);
	if (!audio_filter(name)) {
		DPRINTF("No plugin %s - using %s\n", name, generic);
		free(name);
		name = strdup(generic);
	}
	if (!(filter = filter_creat(audio_filter(name)))) {
		free(name);
		return;
	}

	device = glame_config_get_string_with_default(device_key,
		glame_config_default_device(name));
	filterparam_set_string(filterparamdb_get_param(filter_paramdb(filter),
						       "device"), device);
	/* Only inputs have it. This ignores a missing parameter. */
	filterparam_set(filterparamdb_get_param(filter_paramdb(filter),
						"rate"), &rate);

	if (!plugin_query(plugin, PLUGIN_AUTOMATIC)) {
		plugin_set(plugin, PLUGIN_AUTOMATIC,
			   plugin_query(plugin, PLUGIN_FILTER));
	}
	filter_register(filter, plugin);

	free(device);
	free(name);
}

void glame_config_apply(void)
{
	long maxlru, maxfds, maxmaps, maxvm, rate;

	gpsm_set_max_saved_ops(
		glame_config_get_long_with_default("swapfile/maxundo", 5));

	maxlru = glame_config_get_long_with_default("swapfile/maxlru", 2048);
	maxfds = glame_config_get_long_with_default("swapfile/maxfds", 128);
	maxmaps = glame_config_get_long_with_default("swapfile/maxmaps", 256);
	maxvm = glame_config_get_long_with_default("swapfile/maxvm",
						   256*1024*1024);
	swcluster_set_cache(maxlru, maxfds, maxmaps, maxvm);

	_GLAME_WBUFSIZE = glame_config_get_long_with_default(
		"filter/wbufsize", 1024);

	rate = glame_config_get_long_with_default(
		"audio_io/input_rate", GLAME_DEFAULT_SAMPLERATE);
	apply_audio("audio_out", "audio_io/output_plugin",
		    "audio_io/output_dev", rate);
	apply_audio("audio_in", "audio_io/input_plugin",
		    "audio_io/input_dev", rate);
}

void glame_config_set_cache(long megabytes)
{
	glame_config_set_long("swapfile/maxlru", 2048 * megabytes / 256);
	glame_config_set_long("swapfile/maxfds", 128 * megabytes / 256);
	glame_config_set_long("swapfile/maxmaps", megabytes);
	glame_config_set_long("swapfile/maxvm", megabytes * 1024*1024);
}
