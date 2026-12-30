/*
 * glame_entry_error.h - says why a text field refuses its text
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_ENTRY_ERROR_H
#define _GLAME_ENTRY_ERROR_H

#include <adwaita.h>

/* Marks an AdwEntryRow and shows the text in the label, also to screen
 * readers. NULL takes both away. */
void glame_entry_set_error(GtkWidget *row, GtkLabel *label, const char *text);

#endif
