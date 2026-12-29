/*
 * glame_knob.h - a dial for a number
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_KNOB_H
#define _GLAME_KNOB_H

#include <gtk/gtk.h>

/* Shows and changes the value of an adjustment, with the value above the dial
 * and the limits below it. Drag it up or down, or use the arrow keys, Page Up,
 * Page Down, Home and End. */
#define GLAME_TYPE_KNOB (glame_knob_get_type())
G_DECLARE_FINAL_TYPE(GlameKnob, glame_knob, GLAME, KNOB, GtkWidget)

/* Returns the text for a value. The caller frees it. */
typedef char *(glame_knob_format_t)(double value, gpointer data);

/* The data must live as long as the knob. */
GtkWidget *glame_knob_new(GtkAdjustment *adjustment,
			  glame_knob_format_t *format, gpointer data);

#endif
