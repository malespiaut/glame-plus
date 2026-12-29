/*
 * glame_ruler.c - steps and labels of a time ruler
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <math.h>
#include <string.h>
#include "glame_ruler.h"

/* Between two labels, in digits. */
#define GAP 3

static const glame_ruler_step_t steps[] = {
	{ 0.000001, 6, 1 }, { 0.000002, 6, 2 }, { 0.000005, 6, 5 },
	{ 0.00001, 5, 5 }, { 0.00002, 5, 4 }, { 0.00005, 5, 5 },
	{ 0.0001, 4, 5 }, { 0.0002, 4, 4 }, { 0.0005, 4, 5 },
	{ 0.001, 3, 5 }, { 0.002, 3, 4 }, { 0.005, 3, 5 },
	{ 0.01, 2, 5 }, { 0.02, 2, 4 }, { 0.05, 2, 5 },
	{ 0.1, 1, 5 }, { 0.2, 1, 4 }, { 0.5, 1, 5 },
	{ 1, 0, 5 }, { 2, 0, 4 }, { 5, 0, 5 },
	{ 10, 0, 5 }, { 15, 0, 3 }, { 30, 0, 3 },
	{ 60, 0, 6 }, { 120, 0, 4 }, { 300, 0, 5 },
	{ 600, 0, 5 }, { 900, 0, 3 }, { 1800, 0, 3 },
	{ 3600, 0, 6 }, { 7200, 0, 4 }, { 10800, 0, 3 },
	{ 21600, 0, 6 }, { 43200, 0, 6 }, { 86400, 0, 4 },
};

glame_ruler_step_t glame_ruler_fit(double pixels_per_second, double end,
				   double digit_width)
{
	glame_ruler_step_t step;
	gboolean fits = FALSE;
	char *label;
	guint i;

	for (i = 0; !fits; i++) {
		if (i < G_N_ELEMENTS(steps)) {
			step = steps[i];
		} else {
			step.seconds *= 2;
		}
		label = glame_ruler_label(&step, ceil(end / step.seconds));
		fits = step.seconds * pixels_per_second
			>= (strlen(label) + GAP) * digit_width;
		g_free(label);
	}

	return step;
}

char *glame_ruler_label(const glame_ruler_step_t *step, gint64 index)
{
	/* In units of the last digit, so that nothing is rounded to 60. */
	const gint64 second = llround(pow(10, step->digits));
	const gint64 time = llround(index * step->seconds * second);
	const gint64 minutes = time / second / 60;
	GString *label = g_string_new(NULL);

	if (minutes >= 60) {
		g_string_append_printf(label, "%" G_GINT64_FORMAT ":%02i",
				       minutes / 60, (int)(minutes % 60));
	} else {
		g_string_append_printf(label, "%i", (int)minutes);
	}
	g_string_append_printf(label, ":%02i", (int)(time / second % 60));
	if (step->digits > 0) {
		g_string_append_printf(label, ".%0*i", step->digits,
				       (int)(time % second));
	}

	return g_string_free(label, FALSE);
}
