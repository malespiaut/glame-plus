/*
 * cglame.c
 *
 * Copyright (C) 1999, 2000, 2001, 2002, 2003 Richard Guenther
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

#include <stdlib.h>
#include <stdio.h>
#include <glame_guile_compat.h>
#include "glmid.h"
#include "swapfile.h"
#include "filter.h"
#include "util.h"
#include "gpsm.h"
#include "glconfig.h"

int cmd_argc;
char **cmd_argv;
char *swfname;
static int swf_created;


/* Makes the created swapfile the default, unless there is one already. */
static void save_swapfile_path()
{
	char *path;

	if (glame_config_get_string("swapfile/defaultpath", &path) == -1
	    && (path = realpath(swfname, NULL))) {
		glame_config_set_string("swapfile/defaultpath", path);
	}
	free(path);
}


/* just enter a scheme command line.
 */
void sc_main()
{
	long maxundo;
	if (swf_created)
		save_swapfile_path();
	if (!swfname)
		glame_config_get_string("swapfile/defaultpath", &swfname);
	maxundo = glame_config_get_long_with_default("swapfile/maxundo", 5);
	if (swfname && gpsm_init(swfname, maxundo) == -1)
		exit(1);

	/* Use the configuration, and save the defaults. */
	glame_config_apply();
	glame_config_sync();

	/* Interactive mode. */
	if (!cmd_argv) {
		fprintf(stderr,
"    Quick help:\n"
"    (quit) gets you out of here.\n"
"    (help) gets you some additional help.\n\n");

		gh_eval_str_with_catch(
"(use-modules (ice-9 readline))"
"(activate-readline)", scm_handle_by_message_noexit);
		/* Not top-repl: it resets LC_NUMERIC, which we need as "C". */
		gh_eval_str(
"(use-modules (system repl repl) (system repl common))"
"(repl-default-option-set! 'prompt \"glame> \")"
"(sigaction SIGINT"
"  (lambda (sig) (scm-error 'signal #f \"User interrupt\" '() (list sig))))"
"(apply exit (start-repl))");
		/* not reached. */

	/* Non-interactive mode. FIXME - somehow arguments dont
	 * reach the program-arguments procedure. */
	} else {
		char command[1024];
		snprintf(command, 1023,
			 "(primitive-load \"%s\")", cmd_argv[0]);
		gh_eval_str(command);
	}
}

void usage()
{
	fprintf(stderr,
"    Usage: cglame [-(c|s) swapfile] [script-file script-args...]\n\n");
}

int main(int argc, char **argv)
{
	int creat;

	fprintf(stderr, "\n"
"    CGLAME for GLAME version "VERSION", Copyright (C) 1999-2004\n"
"    Alexander Ehlert, Richard Guenther, Johannes Hirche, Daniel Kobras and others.\n"
"    CGLAME and GLAME come with ABSOLUTELY NO WARRANTY. This is free\n"
"    software, and you are welcome to redistribute it under certain\n"
"    conditions.\n\n");

	/* Check, if we have a usage request. */
	if (argc > 1
	    && (strcmp(argv[1], "--help") == 0
		|| strcmp(argv[1], "-h") == 0
		|| strcmp(argv[1], "-?") == 0)) {
		usage();
		exit(0);
	}

	/* Find out the swapfile filename and if we are allowed to
	 * create it. */
	if (argc > 2) {
		swfname = argv[2];
		creat = 0;
		if (!strcmp(argv[1], "-c"))
			creat = 1;
		else if (strcmp(argv[1], "-s"))
			swfname = NULL;
	}

	if (swfname && argc > 3) {
		cmd_argc = argc - 3;
		cmd_argv = &argv[3];
	} else if (!swfname && argc > 1) {
		cmd_argc = argc - 1;
		cmd_argv = &argv[1];
	} else {
		cmd_argc = 0;
		cmd_argv = NULL;
	}

	if (swfname && creat) {
		fprintf(stderr, "Creating swapfile on %s\n", swfname);
		if (swapfile_creat(swfname, 1024) == -1) {
			perror("ERROR: Cannot create swapfile");
			exit(1);
		}
		swf_created = 1;
	}


	if (glame_init(sc_main, cmd_argc, cmd_argv) == -1) {
	        fprintf(stderr, "glame init failed!\n");
		exit(1);
	}

	fprintf(stderr, "quitting.\n");
	gpsm_close();

	return 0;
}
