/*
 * glame_curve.h - an editor for one period of a wave
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_CURVE_H
#define _GLAME_CURVE_H

#include <gtk/gtk.h>

/* Shows samples from -1.0 to 1.0 as a line. The user draws the line by control
 * points, with a natural cubic spline between them:
 *
 * - Mouse: click to add a point, drag to move it, drag it out of the widget to
 *   remove it.
 * - Keyboard: the arrow keys move the selected point, Page Up and Page Down
 *   select another one, Insert or Enter adds one, Delete removes it.
 *
 * The signal "changed" comes after each edit by the user, but not while the
 * mouse button is down, and never from glame_curve_set(). */
#define GLAME_TYPE_CURVE (glame_curve_get_type())
G_DECLARE_FINAL_TYPE(GlameCurve, glame_curve, GLAME, CURVE, GtkWidget)

GtkWidget *glame_curve_new(void);

/* Shows samples that the user has not drawn here. The points, with x from 0.0
 * to 1.0 in rising order, are only taken if they belong to these samples. */
void glame_curve_set(GlameCurve *self, const float *samples, guint n_samples,
		     const graphene_point_t *points, guint n_points);

/* The arrays belong to the curve, and change with it. */
const float *glame_curve_get_samples(GlameCurve *self, guint *n_samples);
const graphene_point_t *glame_curve_get_points(GlameCurve *self,
					       guint *n_points);

#endif
