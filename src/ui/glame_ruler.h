/*
 * glame_ruler.h - steps and labels of a time ruler
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_RULER_H
#define _GLAME_RULER_H

#include <glib.h>

typedef struct {
	double seconds;	/* from one label to the next */
	int digits;	/* of a label, after the decimal point */
	int parts;	/* that smaller ticks divide a step into */
} glame_ruler_step_t;

/* Returns the smallest step that leaves room for all labels up to end, in
 * seconds. */
glame_ruler_step_t glame_ruler_fit(double pixels_per_second, double end,
				   double digit_width);

/* Returns the time after index steps, such as "0:07.25" or "1:02:03". Free
 * it. */
char *glame_ruler_label(const glame_ruler_step_t *step, gint64 index);

#endif
