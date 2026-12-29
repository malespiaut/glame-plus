/*
 * glame_swapfile_page.h - from the start of GLAME to an open project
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_SWAPFILE_PAGE_H
#define _GLAME_SWAPFILE_PAGE_H

#include <adwaita.h>

typedef enum {
	GLAME_SWAPFILE_WELCOME,		/* first run: choose a place */
	GLAME_SWAPFILE_CHOOSE,		/* choose another place */
	GLAME_SWAPFILE_OPENING,		/* a thread uses the swapfile */
	GLAME_SWAPFILE_OPEN,		/* gpsm is ready */
	GLAME_SWAPFILE_MISSING,
	GLAME_SWAPFILE_NOT_ONE,		/* something else is in its place */
	GLAME_SWAPFILE_IN_USE,
	GLAME_SWAPFILE_DAMAGED,
	GLAME_SWAPFILE_NO_PERMISSION,
	GLAME_SWAPFILE_DISK_FULL,
	GLAME_SWAPFILE_FAILED		/* any other error */
} glame_swapfile_state_t;

/* Opens the configured swapfile as soon as it is created. Shows what goes
 * wrong, and what the user can do about it. Emits "state-changed", without
 * arguments. */
#define GLAME_TYPE_SWAPFILE_PAGE (glame_swapfile_page_get_type())
G_DECLARE_FINAL_TYPE(GlameSwapfilePage, glame_swapfile_page,
		     GLAME, SWAPFILE_PAGE, AdwBin)

glame_swapfile_state_t glame_swapfile_page_state(GlameSwapfilePage *self);

/* Selects a swapfile, or the folder that contains it or will contain it. */
void glame_swapfile_page_select(GlameSwapfilePage *self, const char *folder);

/* Returns the swapfile for a folder that the user chose, see above. */
char *glame_swapfile_in_folder(const char *folder);

/* Returns a short text for what is in errno, such as "Disk Full". */
const char *glame_swapfile_error_text(int error);

#endif
