/*
 * glame_wave_script.c - Scheme procedures for the wave editor
 *
 * Copyright (C) 2001, 2002, 2003 Richard Guenther
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <math.h>
#include "edit_net.h"
#include "glame_wave_script.h"
#include "glame_wave_window.h"
#include "glscript.h"

/* A double can hold every position up to here. */
#define MAX_POSITION (G_GINT64_CONSTANT(1) << 53)

static gint64 scm2position(SCM s_position, int arg, const char *caller)
{
	SCM_ASSERT(scm_is_exact_integer(s_position), s_position, arg, caller);

	return scm_to_signed_integer(s_position, -MAX_POSITION, MAX_POSITION);
}

static GlameWaveView *get_view(void)
{
	GlameWaveWindow *window = glame_wave_window_get_active();

	return window ? glame_wave_window_get_view(window) : NULL;
}


/* Windows.
 */

static SCM gls_waveedit_new(SCM s_item)
{
	GApplication *app = g_application_get_default();
	GtkWindow *parent;
	gpsm_item_t *item;

	SCM_ASSERT(gpsmitem_p(s_item), s_item, SCM_ARG1, "waveedit-new");
	item = scm2gpsmitem(s_item);
	parent = app ? gtk_application_get_active_window(GTK_APPLICATION(app))
		: NULL;
	if (parent) {
		glame_wave_window_open(GTK_WIDGET(parent), item);
	}

	return SCM_UNSPECIFIED;
}

static SCM gls_waveedit_gpsm_grp(void)
{
	GlameWaveWindow *window = glame_wave_window_get_active();

	if (!window) {
		return SCM_BOOL_F;
	}

	return gpsmitem2scm(
		(gpsm_item_t *)glame_wave_window_get_tracks(window));
}


/* Marker and selection.
 */

static SCM gls_waveedit_get_marker(void)
{
	GlameWaveView *view = get_view();

	if (!view) {
		return SCM_UNSPECIFIED;
	}

	return scm_from_int64(glame_wave_view_get_marker(view));
}

static SCM gls_waveedit_set_marker(SCM s_marker)
{
	const gint64 marker = scm2position(s_marker, SCM_ARG1,
					   "waveedit-set-marker!");
	GlameWaveView *view = get_view();

	if (view) {
		glame_wave_view_set_marker(view, marker);
	}

	return SCM_UNSPECIFIED;
}

static SCM gls_waveedit_get_selection(void)
{
	GlameWaveView *view = get_view();
	gint64 start, length;

	if (!view) {
		return SCM_UNSPECIFIED;
	}
	length = glame_wave_view_get_selection(view, &start);

	return scm_cons(scm_from_int64(start), scm_from_int64(length));
}

static SCM gls_waveedit_set_selection(SCM s_selection)
{
	const char *caller = "waveedit-set-selection!";
	GlameWaveView *view = get_view();
	gint64 start, length;

	SCM_ASSERT(scm_is_pair(s_selection), s_selection, SCM_ARG1, caller);
	start = scm2position(scm_car(s_selection), SCM_ARG1, caller);
	length = scm2position(scm_cdr(s_selection), SCM_ARG1, caller);
	if (view) {
		glame_wave_view_set_selection(view, start, MAX(length, 0));
	}

	return SCM_UNSPECIFIED;
}


/* Zoom and scrolling.
 */

static SCM gls_waveedit_get_zoom(void)
{
	GlameWaveView *view = get_view();

	if (!view) {
		return SCM_UNSPECIFIED;
	}

	return scm_from_double(glame_wave_view_get_zoom(view));
}

static SCM gls_waveedit_set_zoom(SCM s_zoom)
{
	GlameWaveView *view = get_view();

	SCM_ASSERT(scm_is_real(s_zoom) && !isnan(scm_to_double(s_zoom)), s_zoom,
		   SCM_ARG1, "waveedit-set-zoom!");
	if (view) {
		glame_wave_view_set_zoom(view, scm_to_double(s_zoom));
	}

	return SCM_UNSPECIFIED;
}

/* In samples, but the view scrolls in pixels. */
static SCM gls_waveedit_get_scroll(void)
{
	GlameWaveView *view = get_view();
	double values[6];
	SCM s_list = SCM_EOL;
	double zoom;
	guint i;

	if (!view) {
		return SCM_UNSPECIFIED;
	}
	zoom = glame_wave_view_get_zoom(view);
	g_object_get(gtk_scrollable_get_hadjustment(GTK_SCROLLABLE(view)),
		     "lower", &values[0], "upper", &values[1],
		     "value", &values[2], "step-increment", &values[3],
		     "page-increment", &values[4], "page-size", &values[5],
		     NULL);
	for (i = 0; i < G_N_ELEMENTS(values); i++) {
		s_list = scm_cons(scm_from_int64(llround(values[i] * zoom)),
				  s_list);
	}

	return s_list;
}

static SCM gls_waveedit_set_scroll_pos(SCM s_position)
{
	const gint64 position = scm2position(s_position, SCM_ARG1,
					     "waveedit-set-scroll-position!");
	GlameWaveView *view = get_view();

	if (view) {
		gtk_adjustment_set_value(
			gtk_scrollable_get_hadjustment(GTK_SCROLLABLE(view)),
			position / glame_wave_view_get_zoom(view));
	}

	return SCM_UNSPECIFIED;
}


/* Commands.
 */

/* Returns the option if the argument is #t. */
static int scm2option(SCM s_bool, int arg, int option)
{
	SCM_ASSERT(scm_is_bool(s_bool), s_bool, arg, "waveedit-play");

	return scm_is_true(s_bool) ? option : 0;
}

static SCM gls_waveedit_play(SCM s_start, SCM s_end, SCM s_rec_start,
			     SCM s_restore, SCM s_loop, SCM s_extend,
			     SCM s_record)
{
	const char *caller = "waveedit-play";
	const gint64 start = scm2position(s_start, SCM_ARG1, caller);
	const gint64 end = scm2position(s_end, SCM_ARG2, caller);
	const gint64 rec_start = scm2position(s_rec_start, SCM_ARG3, caller);
	const int restore = scm2option(s_restore, SCM_ARG4, TRUE);
	const int options = scm2option(s_loop, SCM_ARG5, EDIT_NET_LOOP)
		| scm2option(s_extend, SCM_ARG6, EDIT_NET_EXTEND)
		| scm2option(s_record, SCM_ARG7, EDIT_NET_RECORD);
	GlameWaveWindow *window = glame_wave_window_get_active();

	if (window) {
		/* In old scripts, -1 stands for no marker. */
		glame_wave_window_play(window, MAX(start, 0), end,
				       MAX(rec_start, 0), options, restore
				       ? GLAME_MARKER_RETURNS
				       : GLAME_MARKER_STAYS);
	}

	return SCM_UNSPECIFIED;
}

static SCM run_action(const char *name)
{
	GlameWaveWindow *window = glame_wave_window_get_active();

	if (!window) {
		return SCM_BOOL_F;
	}
	glame_wave_window_run_action(window, name);

	return SCM_UNSPECIFIED;
}

static SCM gls_waveedit_cut(void)
{
	return run_action("wave.cut");
}

static SCM gls_waveedit_copy(void)
{
	return run_action("wave.copy");
}

static SCM gls_waveedit_paste(void)
{
	return run_action("wave.paste");
}

static SCM gls_waveedit_delete(void)
{
	return run_action("wave.delete");
}

static SCM gls_waveedit_undo(void)
{
	return run_action("wave.undo");
}

static SCM gls_waveedit_redo(void)
{
	return run_action("wave.redo");
}

static SCM gls_waveedit_export_selection(void)
{
	return run_action("wave.export-selection");
}


void glame_wave_script_init(void)
{
	scm_c_define_gsubr("waveedit-new", 1, 0, 0, gls_waveedit_new);
	scm_c_define_gsubr("waveedit-gpsm-grp", 0, 0, 0, gls_waveedit_gpsm_grp);
	scm_c_define_gsubr("waveedit-get-marker", 0, 0, 0,
			   gls_waveedit_get_marker);
	scm_c_define_gsubr("waveedit-set-marker!", 1, 0, 0,
			   gls_waveedit_set_marker);
	scm_c_define_gsubr("waveedit-get-selection", 0, 0, 0,
			   gls_waveedit_get_selection);
	scm_c_define_gsubr("waveedit-set-selection!", 1, 0, 0,
			   gls_waveedit_set_selection);
	scm_c_define_gsubr("waveedit-get-zoom", 0, 0, 0, gls_waveedit_get_zoom);
	scm_c_define_gsubr("waveedit-set-zoom!", 1, 0, 0,
			   gls_waveedit_set_zoom);
	scm_c_define_gsubr("waveedit-get-scroll", 0, 0, 0,
			   gls_waveedit_get_scroll);
	scm_c_define_gsubr("waveedit-set-scroll-position!", 1, 0, 0,
			   gls_waveedit_set_scroll_pos);
	scm_c_define_gsubr("waveedit-play", 7, 0, 0, gls_waveedit_play);
	scm_c_define_gsubr("waveedit-cut", 0, 0, 0, gls_waveedit_cut);
	scm_c_define_gsubr("waveedit-copy", 0, 0, 0, gls_waveedit_copy);
	scm_c_define_gsubr("waveedit-paste", 0, 0, 0, gls_waveedit_paste);
	scm_c_define_gsubr("waveedit-delete", 0, 0, 0, gls_waveedit_delete);
	scm_c_define_gsubr("waveedit-undo", 0, 0, 0, gls_waveedit_undo);
	scm_c_define_gsubr("waveedit-redo", 0, 0, 0, gls_waveedit_redo);
	scm_c_define_gsubr("waveedit-export-selection", 0, 0, 0,
			   gls_waveedit_export_selection);
}
