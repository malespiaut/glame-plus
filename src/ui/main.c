/*
 * main.c
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <stdlib.h>
#include "glame_application.h"

static int cmd_argc;
static char **cmd_argv;

static void run_application(void)
{
	GlameApplication *app = glame_application_new();
	int status;

	status = g_application_run(G_APPLICATION(app), cmd_argc, cmd_argv);
	g_object_unref(app);

	exit(status);
}

int main(int argc, char **argv)
{
	cmd_argc = argc;
	cmd_argv = argv;

	return glame_ui_init(run_application, argc, argv);
}
