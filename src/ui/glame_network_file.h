/*
 * glame_network_file.h - files with networks and plugins
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_NETWORK_FILE_H
#define _GLAME_NETWORK_FILE_H

#include <gtk/gtk.h>

/* Returns the folder for the networks of the user, and creates it if it does
 * not exist. */
GFile *glame_network_file_get_folder(void);

/* Replaces the file, or leaves it as it is and returns FALSE. */
gboolean glame_network_file_write(const char *filename, const char *text,
				  GError **error);

typedef enum {
	GLAME_OPEN_NETWORK,	/* opens a window for the network */
	GLAME_LOAD_PLUGIN	/* registers the plugins in the file */
} glame_load_t;

/* Lets the user choose a file, and loads it. A file can run any code, so this
 * asks again if it is not in the folder of the user. */
void glame_network_file_choose(GtkWindow *parent, glame_load_t what);

#endif
