/*
 * glmid.c
 *
 * Copyright (C) 2000, 2001, 2002, 2003 Richard Guenther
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
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307 USA
 *
 */

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <sys/types.h>
#include <sys/stat.h>
#include <dirent.h>
#include <limits.h>
#include <signal.h>
#include <unistd.h>
#include <string.h>
#include <locale.h>
#include <glame_guile_compat.h>
#if 1
#include <ltdl.h>
#endif
#include "glame_hash.h"
#include "swapfile.h"
#include "gpsm.h"
#include "filter.h"
#include "glplugin.h"
#include "glmid.h"
#include "glsimd.h"
#include "glscript.h"
#include "glconfig.h"
#ifdef HAVE_LRDF
#include <lrdf.h>
#endif

/* auto-generated builtin register function, from plugins/builtins.c */
void register_builtins();

/* global atomic mx */
pthread_mutex_t glame_atomic_mx;


static int is_scm(const char *fname)
{
	FILE *f;
	char c;

	if (!(f = fopen(fname, "r")))
		return 0;

	if (fscanf(f, " %c", &c) != 1
	    || (c != '(' && c != ';')) {
		fclose(f);
		return 0;
	}

	fclose(f);
	return 1;
}

int glame_load_plugin(const char *fname)
{
	SCM s_res;

    	/* Shared object plugin type? Just try to load it as such, will
	 * fail if it is not. */
	if (plugin_load(fname) == 0)
		return 0;

	/* Scheme macro plugin type? We really can't detect, if
	 * it is or not... hope guile doesnt choke on random garbage...
	 */
	if (!is_scm(fname))
		return -1;

	glscript_load_mode = 0;
	s_res = glame_gh_safe_eval_file(fname);
	if (gh_boolean_p(s_res) && !gh_scm2bool(s_res))
		return -1;
	return 0;
}

filter_t *glame_load_instance(const char *fname)
{
	filter_t *instance;
	SCM s_res;

	if (!is_scm(fname))
		return NULL;

	glscript_load_mode = 1;
	last_loaded_filter_instance = NULL;
	s_res = glame_gh_safe_eval_file(fname);
	glscript_load_mode = 0;
	instance = last_loaded_filter_instance; /* HACK... */
	last_loaded_filter_instance = NULL;
	if (gh_boolean_p(s_res) && !gh_scm2bool(s_res)) {
		filter_delete(instance);
		return NULL;
	}
	return instance;
}

char *glame_network_script(filter_t *net)
{
	char *text = filter_to_string(net);
	char *name = quote_string(filter_get_property(net, NETWORK_NAME));
	char *category = quote_string(
		filter_get_property(net, NETWORK_CATEGORY));
	char *script = NULL;

	if (text && name && category
	    && asprintf(&script, "(let ((newplugin (glame_plugin_define %s"
			" %s)))\n (if (filter? newplugin) newplugin "
			"(plugin-set! newplugin PLUGIN_CATEGORY %s)))\n",
			text, name, category) == -1) {
		script = NULL;
	}
	free(text);
	free(name);
	free(category);

	return script;
}

static void add_plugin_path(const char *path)
{
	char *tmp, *dir, *p;
	DIR *d;

	if (!path || !(tmp = p = strdup(path)))
		return;

	dir = p;
	do {
		if ((p = strchr(p, ':')))
			*p++ = '\0';

		/* Try to open the directory and add the path to
		 * the plugin subsystem. */
		if ((d = opendir(dir))) {
			closedir(d);
			plugin_add_path(dir);
		}

		dir = p;
	} while (dir);

	free(tmp);
}

typedef enum {
	PLUGIN_SHARED_OBJECT,
	PLUGIN_SCRIPT
} plugin_type_t;

static const char *next_in_path(const char *dir)
{
	const char *p = strchr(dir, ':');

	return p ? p + 1 : NULL;
}

/* Finds the first directory in path with a readable file called name.
 * Returns its position in path and stores the full filename in fname. */
static const char *find_in_path(const char *path, const char *name,
				char *fname, size_t size)
{
	const char *dir;
	struct stat st;

	for (dir = path; dir; dir = next_in_path(dir)) {
		int len = strcspn(dir, ":");

		if (len == 0 || snprintf(fname, size, "%.*s/%s",
					 len, dir, name) >= (int)size) {
			continue;
		}
		if (stat(fname, &st) == 0
		    && S_ISREG(st.st_mode) && (st.st_mode & S_IRUSR)) {
			return dir;
		}
	}

	return NULL;
}

/* Loads the plugins of the directory at position dir in path. */
static void load_plugins_from_directory(const char *path, const char *dir,
					plugin_type_t type)
{
	char fname[PATH_MAX];
	DIR *d;
	struct dirent *e;

	/* Try to open the directory. */
	snprintf(fname, sizeof(fname), "%.*s", (int)strcspn(dir, ":"), dir);
	if (!(d = opendir(fname))) {
		return;
	}

	/* Try to load every file as plugin. */
	while ((e = readdir(d))) {
		char *ext;

		if (!(ext = strrchr(e->d_name, '.'))) {
			continue;
		}
		if (type == PLUGIN_SHARED_OBJECT
		    && strcmp(ext, ".la") != 0 && strcmp(ext, ".so") != 0) {
			continue;
		}
		/* glscript_init() loads glame.scm. */
		if (type == PLUGIN_SCRIPT
		    && (strcmp(ext, ".scm") != 0
			|| strcmp(e->d_name, "glame.scm") == 0)) {
			continue;
		}

		/* A file of the same name in an earlier directory wins. */
		if (find_in_path(path, e->d_name, fname, sizeof(fname)) != dir) {
			continue;
		}
		glame_load_plugin(fname);
	}

	closedir(d);
}

static void load_plugins_from_path(const char *path, plugin_type_t type)
{
	const char *dir;

	for (dir = path; dir; dir = next_in_path(dir)) {
		load_plugins_from_directory(path, dir, type);
	}
}

static int plugins_register()
{
	/* Add plugin paths. */
	add_plugin_path(getenv("GLAME_PLUGIN_PATH"));
	add_plugin_path(PKGLIBDIR);
#ifdef HAVE_LADSPA
	add_plugin_path(getenv("LADSPA_PATH"));
	add_plugin_path("/usr/lib/ladspa");
	add_plugin_path("/usr/local/lib/ladspa");
#endif

	/* First initialize the builtin plugins */
	register_builtins();

	/* Plugins from the user's path first, then from default paths. */
	load_plugins_from_path(getenv("GLAME_PLUGIN_PATH"), PLUGIN_SHARED_OBJECT);
	load_plugins_from_path(PKGLIBDIR, PLUGIN_SHARED_OBJECT);
#ifdef HAVE_LADSPA
	load_plugins_from_path(getenv("LADSPA_PATH"), PLUGIN_SHARED_OBJECT);
	load_plugins_from_path("/usr/lib/ladspa", PLUGIN_SHARED_OBJECT);
	load_plugins_from_path("/usr/local/lib/ladspa", PLUGIN_SHARED_OBJECT);
#endif

	return 0;
}

/* Loads the .scm plugins, from the user's path before the installed ones. */
static void scripts_register()
{
	const char *user = getenv("GLAME_SCRIPT_PATH");
	char *path;

	if (!user) {
		user = "";
	}
	if (!(path = malloc(strlen(user) + sizeof(":" PKGSCRIPTSDIR)))) {
		return;
	}
	sprintf(path, "%s:" PKGSCRIPTSDIR, user);
	add_plugin_path(path);
	load_plugins_from_path(path, PLUGIN_SCRIPT);
	free(path);
}

static void glame_cleanup()
{
	/* Saves the project tree. Does nothing without one. */
	gpsm_close();
	swapfile_close();
}

static void (*glame_main)();
static void init_after_guile(int argc, char **argv)
{
#if !defined NDEBUG
	/* We dont like guiles signal handlers for debugging
	 * purposes. */
	scm_restore_signals();
#endif

	lt_dlinit();

	/* Init lowlevel GLAME subsystems. */
	glsimd_init(0);
	if (hash_alloc() == -1)
		exit(1);
	atexit(glame_cleanup);

	/* Init LADSPA rdf library, if available. */
#ifdef HAVE_LRDF
	lrdf_init();
	lrdf_read_file("file:/usr/share/ladspa/rdf/swh-plugins.rdf"); /* FIXME */
#endif

	/* Load non-scheme plugins. */
	if (plugins_register() == -1)
		exit(1);

	/* Init scripting. */
	if (glscript_init() == -1)
		exit(1);
	scripts_register();

	/* Load configuration. */
	glame_config_load();

	/* Set defaults, where we dont have any reasonable place/time
	 * to do this. */
	glame_config_get_long_with_default("swapfile/maxundo", 5);
	_GLAME_WBUFSIZE = glame_config_get_long_with_default(
		"filter/wbufsize", 1024);

	glame_main();
}

int glame_init(void (*main)(void), int argc, char **argv)
{
	sigset_t sset;

	/* global atomic mx */
	pthread_mutex_init(&glame_atomic_mx, NULL);

	sigemptyset(&sset);
	sigaddset(&sset, SIGPIPE);
	sigprocmask(SIG_BLOCK, &sset, NULL);

	glame_main = main;
	setlocale(LC_CTYPE, "");
	setlocale(LC_NUMERIC, "C");
	gh_enter(argc, argv, init_after_guile);
	return 0;
}

plugin_t *glame_create_plugin(filter_t *filter, const char *name)
{
	plugin_t *plugin;

	if (!name || !filter)
		return NULL;
	if (!(plugin = plugin_add(name)))
		return NULL;
	if (filter_register(filter, plugin) == -1) {
		_plugin_delete(plugin);
		return NULL;
	}
	return plugin;
}
