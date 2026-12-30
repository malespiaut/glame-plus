/*
 * glame_wave_window.c - the wave editor
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <glib/gi18n.h>
#include "clipboard.h"
#include "edit_net.h"
#include "glame_apply.h"
#include "glame_export.h"
#include "glame_item.h"
#include "glame_network_window.h"
#include "glame_operation.h"
#include "glame_wave_view.h"
#include "glame_wave_window.h"
#include "glame_help.h"
#include "glconfig.h"
#include "network_utils.h"

#define DEFAULT_WIDTH 1000
#define MIN_DEFAULT_TRACKS 2	/* leaves enough room for the dialogs */
#define MAX_DEFAULT_TRACKS 6
#define TRACK_HEIGHT 100
#define OTHER_HEIGHT 120	/* header bar, ruler and times */

/* What an action needs. */
typedef enum {
	HAS_SELECTION = 1 << 0,
	HAS_ACTIVE = 1 << 1,	/* an active track */
	HAS_CLIPBOARD = 1 << 2,
	CAN_EDIT = 1 << 3,	/* no job uses the tracks */
	CAN_UNDO = 1 << 4,
	CAN_REDO = 1 << 5,
	CAN_CANCEL = 1 << 6,
	CAN_STOP = 1 << 7,	/* the tracks play or record */
	HAS_AUDIO = 1 << 8,
	HAS_REST = 1 << 9,	/* audio after the marker */
	CAN_PLAY = 1 << 10,	/* the button plays or stops */
	CAN_RECORD = 1 << 11	/* the button records or stops */
} state_t;

typedef struct {
	const char *name;
	state_t needs;
	void (*run)(GlameWaveWindow *self);
	const char *type;	/* of the parameter, or NULL */
} operation_t;

/* Belongs to the job. */
typedef struct {
	clipboard_mix_t *mix;
	long pos, length;
} mix_t;

/* A job that uses tracks. Exists until the job has finished, also if the
 * window is closed before that. */
typedef struct {
	GlameJob *job;
	gpsm_grp_t *tracks;		/* links */
	GlameWaveWindow *owner;		/* NULL once closed */
	glame_run_kind_t kind;
	gboolean plays;			/* or records */
} run_t;

/* Belongs to the job. */
typedef struct {
	edit_net_t net;
	GlameWaveWindow *window;	/* weak */
	int options;			/* edit_net_options_t */
	gboolean scroll;
	gint64 old_marker;		/* to restore it, or -1 */
} play_t;

struct _GlameWaveWindow {
	AdwApplicationWindow parent_instance;

	AdwToolbarView *toolbar_view;
	GtkWidget *content;
	GtkScrolledWindow *scrolled;
	GtkProgressBar *progress;
	AdwSplitButton *play;
	AdwSplitButton *record;
	GtkToggleButton *loop;
	GMenuModel *menu;
	GMenu *operation_menu;
	const char *operation;	/* the chosen plugin of this menu */

	gpsm_grp_t *tracks;	/* links, all at position 0 */
	GlameWaveView *view;
	GtkWidget *popup;	/* the last context menu, or NULL */
	GtkWidget *focus;	/* weak, the last one outside the menus */
	GtkWidget *open_menu;	/* weak, its button, if it has the focus */
	guint update_id;
	GlameJob *shown_job;	/* weak, in the progress bar */

	mix_t *mix;		/* of the running job */
	guint changes;		/* of the tracks, in any window */
	guint exporting;	/* the changes that the running export has */
	guint exported;		/* the changes that the last export has */
};

G_DEFINE_FINAL_TYPE(GlameWaveWindow, glame_wave_window,
		    ADW_TYPE_APPLICATION_WINDOW)

static GPtrArray *runs;		/* of run_t, or NULL */


/* Tracks. Scripts can put groups into the group of a window. Each has a row in
 * the view, but is not a track.
 */

static gboolean has_file(gpsm_grp_t *tracks, long filename)
{
	gpsm_item_t *track;

	gpsm_grp_foreach_item(tracks, track) {
		if (GPSM_ITEM_IS_SWFILE(track)
		    && gpsm_swfile_filename(track) == filename) {
			return TRUE;
		}
	}

	return FALSE;
}

static gboolean has_common(gpsm_grp_t *tracks, gpsm_grp_t *others)
{
	gpsm_item_t *track;

	gpsm_grp_foreach_item(tracks, track) {
		if (GPSM_ITEM_IS_SWFILE(track)
		    && has_file(others, gpsm_swfile_filename(track))) {
			return TRUE;
		}
	}

	return FALSE;
}

/* Returns a job that uses one of the tracks, or NULL. */
static run_t *find_run_of(gpsm_grp_t *tracks)
{
	guint i;

	for (i = 0; runs && i < runs->len; i++) {
		run_t *run = g_ptr_array_index(runs, i);

		if (has_common(tracks, run->tracks)) {
			return run;
		}
	}

	return NULL;
}

static run_t *find_run(GlameWaveWindow *self)
{
	return find_run_of(self->tracks);
}

gboolean glame_wave_window_can_use(gpsm_grp_t *tracks)
{
	return !find_run_of(tracks);
}

gboolean glame_wave_window_can_run(GlameWaveWindow *self)
{
	return !find_run(self);
}

static gboolean owns_edit(GlameWaveWindow *self)
{
	run_t *run = find_run(self);

	return run && run->owner == self && run->kind == GLAME_RUN_EDIT;
}

/* Returns links to all tracks. Destroy them after use. */
static gpsm_item_t *get_tracks(GlameWaveWindow *self)
{
	gpsm_grp_t *tracks = gpsm_grp_link(self->tracks);
	struct glame_list_head *next;
	gpsm_item_t *item;

	gpsm_grp_safe_foreach_item(tracks, next, item) {
		if (GPSM_ITEM_IS_GRP(item)) {
			gpsm_item_destroy(item);
		}
	}

	return (gpsm_item_t *)tracks;
}

static gint64 get_length(GlameWaveWindow *self)
{
	gpsm_item_t *tracks = get_tracks(self);
	const gint64 length = gpsm_item_hsize(tracks);

	gpsm_item_destroy(tracks);

	return length;
}

/* Puts links to the active tracks into a new group. Destroy it after use. */
static gpsm_item_t *get_active(GlameWaveWindow *self)
{
	gpsm_grp_t *active = gpsm_newgrp(gpsm_item_label(self->tracks));
	gpsm_item_t *track;
	guint i = 0;

	gpsm_grp_foreach_item(self->tracks, track) {
		if (glame_wave_view_is_active(self->view, i++)
		    && GPSM_ITEM_IS_SWFILE(track)) {
			gpsm_item_place(active, (gpsm_item_t *)gpsm_swfile_link(
				(gpsm_swfile_t *)track),
				0, gpsm_grp_nritems(active));
		}
	}

	return (gpsm_item_t *)active;
}

static gboolean is_in_project(GlameWaveWindow *self)
{
	gpsm_item_t *track;

	gpsm_grp_foreach_item(self->tracks, track) {
		if (GPSM_ITEM_IS_SWFILE(track)
		    && !gpsm_find_swfile_filename(
			    gpsm_root(), NULL, gpsm_swfile_filename(track))) {
			return FALSE;
		}
	}

	return TRUE;
}

static gboolean would_lose_changes(GlameWaveWindow *self)
{
	return (self->changes != self->exported || owns_edit(self))
		&& !is_in_project(self);
}


/* Which actions are possible.
 */

static gboolean is_recording(const run_t *run)
{
	return run->plays && run->kind == GLAME_RUN_EDIT;
}

static state_t get_state(GlameWaveWindow *self)
{
	gpsm_item_t *active = get_active(self);
	gpsm_item_t *all = get_tracks(self);
	run_t *run = find_run(self);
	state_t state = CAN_EDIT;
	gint64 start;

	if (run) {
		state = run->plays ? CAN_STOP : CAN_CANCEL;
	}
	if (glame_wave_view_get_selection(self->view, &start) > 0) {
		state |= HAS_SELECTION;
	}
	if (gpsm_item_hsize(all) > 0) {
		state |= HAS_AUDIO;
	}
	if (glame_wave_view_get_marker(self->view) < gpsm_item_hsize(all)) {
		state |= HAS_REST;
	}
	if ((state & CAN_STOP) || ((state & CAN_EDIT)
				   && (state & (HAS_SELECTION | HAS_REST)))) {
		state |= CAN_PLAY;
	}
	if (!run || is_recording(run)) {
		state |= CAN_RECORD;
	}
	if (gpsm_grp_nritems(active) > 0) {
		state |= HAS_ACTIVE;
	}
	if (!clipboard_is_empty()) {
		state |= HAS_CLIPBOARD;
	}
	if (gpsm_op_can_undo(active) || gpsm_op_can_undo(all)) {
		state |= CAN_UNDO;
	}
	if (gpsm_op_can_redo(active) || gpsm_op_can_redo(all)) {
		state |= CAN_REDO;
	}
	gpsm_item_destroy(active);
	gpsm_item_destroy(all);

	return state;
}

static void show_button(AdwSplitButton *button, const char *icon,
			const char *tooltip)
{
	adw_split_button_set_icon_name(button, icon);
	gtk_widget_set_tooltip_text(GTK_WIDGET(button), tooltip);
}

/* While the tracks play, the buttons stop them. */
static void show_play_buttons(GlameWaveWindow *self, const run_t *run)
{
	const char *stop = "media-playback-stop-symbolic";
	GtkWidget *record = GTK_WIDGET(self->record);

	if (run && run->plays) {
		show_button(self->play, stop, _("Stop"));
	} else {
		show_button(self->play, "media-playback-start-symbolic",
			    _("Play"));
	}
	if (run && is_recording(run)) {
		show_button(self->record, stop, _("Stop"));
		gtk_widget_add_css_class(record, "destructive-action");
	} else {
		show_button(self->record, "media-record-symbolic",
			    _("Record"));
		gtk_widget_remove_css_class(record, "destructive-action");
	}
}

static void show_run(GlameWaveWindow *self)
{
	run_t *run = find_run(self);
	/* The marker shows how far it has played. */
	GlameJob *job = run && !run->plays ? run->job : NULL;

	show_play_buttons(self, run);
	if (job && job != self->shown_job) {
		g_object_bind_property(job, "fraction", self->progress,
				       "fraction", G_BINDING_SYNC_CREATE);
	}
	g_set_weak_pointer(&self->shown_job, job);
	adw_toolbar_view_set_reveal_bottom_bars(self->toolbar_view,
						job != NULL);
}

static void update_actions(GlameWaveWindow *self);

static gboolean update(gpointer data)
{
	GlameWaveWindow *self = data;

	self->update_id = 0;
	update_actions(self);
	show_run(self);
	/* A button that has just been disabled had it. */
	if (!gtk_window_get_focus(GTK_WINDOW(self))) {
		gtk_window_set_focus(GTK_WINDOW(self), GTK_WIDGET(self->view));
	}

	return G_SOURCE_REMOVE;
}

/* Later, because the engine may be in the middle of an edit, but before the
 * next event of the user. */
static void queue_update(GlameWaveWindow *self)
{
	if (self->tracks && !self->update_id) {
		self->update_id = g_idle_add_full(G_PRIORITY_HIGH, update, self,
						  NULL);
	}
}

/* The clipboard, jobs and undo steps are common to all windows. */
static void update_all_windows(void)
{
	GtkApplication *app = GTK_APPLICATION(g_application_get_default());
	GList *item;

	for (item = gtk_application_get_windows(app); item; item = item->next) {
		if (GLAME_IS_WAVE_WINDOW(item->data)) {
			queue_update(item->data);
		}
	}
}


/* Dialogs.
 */

static void show_message(GtkWidget *parent, const char *heading,
			 const char *body)
{
	AdwDialog *dialog = adw_alert_dialog_new(heading, body);

	adw_alert_dialog_add_response(ADW_ALERT_DIALOG(dialog), "close",
				      _("_Close"));
	adw_dialog_present(dialog, parent);
}

static void show_edit_error(GlameWaveWindow *self)
{
	show_message(GTK_WIDGET(self), _("Cannot Edit the Wave"),
		     _("Nothing was changed. Maybe there is no space left on "
		       "the disk."));
}


/* Edits.
 */

/* In every window with these tracks, because each may be the last to close. */
void glame_wave_window_changed(gpsm_grp_t *tracks)
{
	GtkApplication *app = GTK_APPLICATION(g_application_get_default());
	GList *item;

	for (item = gtk_application_get_windows(app); item; item = item->next) {
		if (GLAME_IS_WAVE_WINDOW(item->data)) {
			GlameWaveWindow *other = item->data;

			if (has_common(tracks, other->tracks)) {
				other->changes++;
			}
		}
	}
}

static void count_change(GlameWaveWindow *self)
{
	glame_wave_window_changed(self->tracks);
}

typedef int (*edit_func_t)(gpsm_item_t *item, long pos, long size);

/* Edits the active tracks, as one undo step. */
static gboolean edit(GlameWaveWindow *self, edit_func_t func, gint64 pos,
		     gint64 size)
{
	gpsm_item_t *active = get_active(self);
	gboolean success = FALSE;

	if (gpsm_op_prepare(active) == 0) {
		success = func(active, pos, size) == 0;
		if (!success) {
			gpsm_op_forget(active);
		}
	}
	gpsm_item_destroy(active);
	if (success) {
		count_change(self);
	} else {
		show_edit_error(self);
	}
	update_all_windows();

	return success;
}

static void edit_selection(GlameWaveWindow *self, edit_func_t func)
{
	gint64 start, length;

	length = glame_wave_view_get_selection(self->view, &start);
	if (edit(self, func, start, length)) {
		/* A track that is not active may still have the audio. */
		glame_wave_view_set_selection(self->view, 0, 0);
	}
}

static void cut(GlameWaveWindow *self)
{
	edit_selection(self, clipboard_cut);
}

static void delete(GlameWaveWindow *self)
{
	edit_selection(self, clipboard_delete);
}

static void crop(GlameWaveWindow *self)
{
	gint64 start, length;

	length = glame_wave_view_get_selection(self->view, &start);
	if (edit(self, clipboard_crop, start, length)) {
		glame_wave_view_set_selection(self->view, 0, length);
	}
}

static void copy(GlameWaveWindow *self)
{
	gpsm_item_t *active = get_active(self);
	gint64 start, length;

	length = glame_wave_view_get_selection(self->view, &start);
	if (clipboard_copy(active, start, length) == -1) {
		show_message(GTK_WIDGET(self), _("Cannot Copy the Selection"),
			     _("Maybe there is no space left on the disk."));
	}
	gpsm_item_destroy(active);
	update_all_windows();
}

/* Tells the user if not. */
static gboolean can_paste(GlameWaveWindow *self)
{
	gpsm_item_t *active = get_active(self);
	gboolean possible = clipboard_can_paste(active);
	char *text;

	if (!possible) {
		text = g_strdup_printf(
			_("Tracks in the clipboard: %li\n"
			  "Active tracks in this window: %i\n\n"
			  "Both numbers must be the same. Change the active "
			  "tracks with the toggles on their left, or copy "
			  "from as many tracks as you need."),
			clipboard_vsize(), gpsm_grp_nritems(active));
		show_message(GTK_WIDGET(self), _("Different Number of Tracks"),
			     text);
		g_free(text);
	}
	gpsm_item_destroy(active);

	return possible;
}

/* The marker stays where the user has put it, so that undo and paste again do
 * the same. */
static void select_pasted(GlameWaveWindow *self, gint64 pos, gint64 length)
{
	glame_wave_view_set_marker(self->view, pos);
	glame_wave_view_set_selection(self->view, pos, length);
}

static int paste_func(gpsm_item_t *item, long pos, long size)
{
	return clipboard_paste(item, pos);
}

static int replace_func(gpsm_item_t *item, long pos, long size)
{
	return clipboard_replace(item, pos);
}

static void edit_at_marker(GlameWaveWindow *self, edit_func_t func)
{
	const gint64 pos = glame_wave_view_get_marker(self->view);
	const gint64 length = clipboard_hsize();

	if (can_paste(self) && edit(self, func, pos, length)) {
		select_pasted(self, pos, length);
	}
}

static void paste(GlameWaveWindow *self)
{
	edit_at_marker(self, paste_func);
}

static void replace(GlameWaveWindow *self)
{
	edit_at_marker(self, replace_func);
}

/* In the thread of the job. */
static gboolean run_mix(glame_task_t *task, gpointer data, GError **error)
{
	return clipboard_mix_run(((mix_t *)data)->mix, glame_task_progress,
				 task) == 0;
}

static void free_mix(gpointer data)
{
	clipboard_mix_free(((mix_t *)data)->mix);
	g_free(data);
}

static void mix_finished(GlameWaveWindow *self, GlameJob *job)
{
	const GError *error = glame_job_get_error(job);
	mix_t *mix = g_steal_pointer(&self->mix);

	if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
		return;
	}
	if (error || clipboard_mix_commit(mix->mix) == -1) {
		show_edit_error(self);
		return;
	}
	count_change(self);
	select_pasted(self, mix->pos, mix->length);
}

static void mix(GlameWaveWindow *self)
{
	gpsm_item_t *active;
	GlameJob *job;
	mix_t *data;

	if (!can_paste(self)) {
		return;
	}
	data = g_new0(mix_t, 1);
	data->pos = glame_wave_view_get_marker(self->view);
	data->length = clipboard_hsize();
	active = get_active(self);
	data->mix = clipboard_mix_new(active, data->pos);
	gpsm_item_destroy(active);
	if (!data->mix) {
		g_free(data);
		show_edit_error(self);
		return;
	}

	self->mix = data;
	job = glame_job_new(run_mix, data, free_mix);
	g_signal_connect_object(job, "finished", G_CALLBACK(mix_finished), self,
				G_CONNECT_SWAPPED);
	glame_wave_window_run(self, job, GLAME_RUN_EDIT);
}

/* The step of a recording has all tracks, also those that are not active. */
static void step_history(GlameWaveWindow *self, int (*can)(gpsm_item_t *),
			 int (*func)(gpsm_item_t *))
{
	gpsm_item_t *active = get_active(self);
	gpsm_item_t *all = get_tracks(self);

	if (func(can(active) ? active : all) == -1) {
		show_edit_error(self);
	} else {
		count_change(self);
	}
	gpsm_item_destroy(active);
	gpsm_item_destroy(all);
	update_all_windows();
}

static void undo(GlameWaveWindow *self)
{
	step_history(self, gpsm_op_can_undo, gpsm_op_undo);
}

static void redo(GlameWaveWindow *self)
{
	step_history(self, gpsm_op_can_redo, gpsm_op_redo);
}

static void apply_filter(GlameWaveWindow *self)
{
	GlameApply *dialog;
	gint64 start, length;

	length = glame_wave_view_get_selection(self->view, &start);
	dialog = glame_apply_new(get_active(self), start, length);
	g_signal_connect_object(dialog, "applied", G_CALLBACK(count_change),
				self, G_CONNECT_SWAPPED);
	adw_dialog_present(ADW_DIALOG(dialog), GTK_WIDGET(self));
}

static void apply_operation(GlameWaveWindow *self)
{
	gpsm_item_t *tracks = glame_operation_takes_all(self->operation)
		? get_tracks(self) : get_active(self);
	gint64 start, length;

	length = glame_wave_view_get_selection(self->view, &start);
	glame_operation_start(GTK_WIDGET(self), self->operation, tracks, start,
			      length);
	gpsm_item_destroy(tracks);
}

static gboolean add_custom_node(filter_t *node, int x, int y)
{
	char text[16];

	if (!node) {
		return FALSE;
	}
	filter_set_property(node, "immutable", "1");
	g_snprintf(text, sizeof(text), "%d.0", x);
	filter_set_property(node, "canvas_x", text);
	g_snprintf(text, sizeof(text), "%d.0", y);
	filter_set_property(node, "canvas_y", text);

	return TRUE;
}

/* Returns a network that reads and writes the tracks from start on, or NULL. A
 * length of -1 stands for all that follows. */
static filter_t *new_custom_net(gpsm_grp_t *tracks, gint64 start,
				gint64 length)
{
	filter_t *net = filter_creat(NULL);
	gpsm_item_t *track;
	int y = 20;

	gpsm_grp_foreach_item(tracks, track) {
		gpsm_swfile_t *file = (gpsm_swfile_t *)track;

		/* Behind the end there is only something to write. */
		if ((start < gpsm_item_hsize(track)
		     && !add_custom_node(net_add_gpsm_input(net, file, start,
							    length, 0), 20, y))
		    || !add_custom_node(net_add_gpsm_output(net, file, start,
							    length, 0),
					420, y)) {
			filter_delete(net);
			return NULL;
		}
		y += 100;
	}

	return net;
}

/* Without a selection, from the marker on. */
static void apply_custom(GlameWaveWindow *self)
{
	gpsm_grp_t *active = (gpsm_grp_t *)get_active(self);
	gint64 start, length;
	filter_t *net;

	length = glame_wave_view_get_selection(self->view, &start);
	if (length == 0) {
		start = glame_wave_view_get_marker(self->view);
		length = -1;
	}
	net = new_custom_net(active, start, length);
	if (!net) {
		gpsm_item_destroy((gpsm_item_t *)active);
		show_message(GTK_WIDGET(self), _("Cannot Create the Network"),
			     _("The filters for the tracks are missing."));
		return;
	}
	glame_network_window_edit(GTK_WIDGET(self), net, NULL, active);
}

static void cancel(GlameWaveWindow *self)
{
	glame_job_cancel(find_run(self)->job);
}


/* Export.
 */

static void export_started(GlameWaveWindow *self)
{
	self->exporting = self->changes;
}

static void exported(GlameWaveWindow *self)
{
	self->exported = self->exporting;
}

/* Exports all tracks, also those that are not active. */
static GlameExport *show_export(GlameWaveWindow *self, gint64 start,
				gint64 length)
{
	GlameItem *item = glame_item_get((gpsm_item_t *)self->tracks);
	GlameExport *dialog = glame_export_new(item, start, length);

	g_object_unref(item);
	adw_dialog_present(ADW_DIALOG(dialog), GTK_WIDGET(self));

	return dialog;
}

static void export(GlameWaveWindow *self)
{
	GlameExport *dialog = show_export(self, 0, 0);

	g_signal_connect_object(dialog, "started", G_CALLBACK(export_started),
				self, G_CONNECT_SWAPPED);
	g_signal_connect_object(dialog, "exported", G_CALLBACK(exported), self,
				G_CONNECT_SWAPPED);
}

static void export_selection(GlameWaveWindow *self)
{
	gint64 start, length;

	length = glame_wave_view_get_selection(self->view, &start);
	show_export(self, start, length);
}


/* Playback and recording.
 */

static run_t *add_run(gpsm_grp_t *tracks, GlameWaveWindow *owner,
		      GlameJob *job, glame_run_kind_t kind);

static const char *get_play_error(edit_net_error_t error)
{
	switch (error) {
	case EDIT_NET_NO_OUTPUT:
		return _("There is no sound system for playback. Choose one in "
			 "the preferences, on the page “Audio”.");
	case EDIT_NET_NO_INPUT:
		return _("There is no sound system for recording. Choose one "
			 "in the preferences, on the page “Audio”.");
	case EDIT_NET_NOTHING_TO_PLAY:
		return _("All tracks are muted. Turn off “Mute” on the left of "
			 "a track.");
	case EDIT_NET_NOTHING_TO_RECORD:
		return _("Turn on “Record” on the left of each track that you "
			 "want to record.");
	case EDIT_NET_TOO_MANY_TRACKS:
		return _("The sound system cannot record that many tracks. "
			 "Turn off “Record” on the left of some of them, or "
			 "choose another sound system in the preferences, on "
			 "the page “Audio”.");
	default:
		return _("Maybe there is no space left on the disk.");
	}
}

static void show_play_error(GlameWaveWindow *self, int options,
			    const char *text)
{
	show_message(GTK_WIDGET(self), options & EDIT_NET_RECORD
		     ? _("Cannot Record") : _("Cannot Play the Wave"), text);
}

/* Whether the view shows the whole range, so that it need not scroll. */
static gboolean shows_range(GlameWaveWindow *self, gint64 start, gint64 length)
{
	GtkAdjustment *adjustment
		= gtk_scrolled_window_get_hadjustment(self->scrolled);

	return glame_wave_view_to_x(self->view, start) >= 0
		&& glame_wave_view_to_x(self->view, start + length)
			<= gtk_adjustment_get_page_size(adjustment);
}

static double get_play_position(gpointer data)
{
	const edit_net_t *net = &((play_t *)data)->net;

	return net->length > 0 ? (double)(edit_net_position(net) - net->start)
		/ net->length : 0.0;
}

static void play_moved(play_t *play)
{
	const gint64 position = edit_net_position(&play->net);
	GlameWaveWindow *self = play->window;

	if (!self) {
		return;
	}
	if (play->scroll
	    && !shows_range(self, play->net.start, play->net.length)) {
		glame_wave_view_follow_marker(self->view, position);
	} else {
		glame_wave_view_set_marker(self->view, position);
	}
}

static void show_play_result(play_t *play, const GError *error, long xruns)
{
	char *text;

	if (error
	    && !g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
		text = g_strdup_printf(_("%s\n\nYou can choose the sound system "
					 "and its device in the preferences, "
					 "on the page “Audio”."),
				       error->message);
		show_play_error(play->window, play->options, text);
		g_free(text);
	} else if (xruns > 0) {
		text = g_strdup_printf(_("Overruns of the sound device: %li\n\n"
					 "Some sound is missing at each of "
					 "them. A larger buffer size may help. "
					 "You can change it in the "
					 "preferences, on the page “Audio”."),
				       xruns);
		show_message(GTK_WIDGET(play->window),
			     _("The Recording Has Gaps"), text);
		g_free(text);
	}
}

/* Also after the window was closed: what was recorded until then stays. */
static void play_finished(GlameJob *job, play_t *play)
{
	const GError *error = glame_job_get_error(job);
	const long xruns = edit_net_play_finish(&play->net);
	gint64 marker = play->old_marker;

	if ((play->options & EDIT_NET_RECORD) && !play->net.undo_saved) {
		glame_wave_window_changed(play->net.tracks);
	}
	if (!play->window) {
		return;
	}
	if (marker == -1) {
		/* The device may not count the last samples. */
		marker = error || (play->options & EDIT_NET_EXTEND)
			? edit_net_position(&play->net)
			: play->net.start + play->net.length;
	}
	glame_wave_view_set_marker(play->window->view, marker);
	show_play_result(play, error, xruns);
}

static void free_play(gpointer data)
{
	play_t *play = data;

	edit_net_cleanup(&play->net);
	g_clear_weak_pointer(&play->window);
	g_free(play);
}

/* The options are edit_net_options_t. */
static void start_play(GlameWaveWindow *self, gint64 start, gint64 end,
		       gint64 rec_start, int options, glame_marker_mode_t mode)
{
	int *flags = g_new(int, gpsm_grp_nritems(self->tracks));
	gpsm_item_t *tracks = get_tracks(self);
	play_t *play = g_new0(play_t, 1);
	edit_net_error_t error;
	gpsm_item_t *item;
	GlameJob *job;
	int row = 0, nr_tracks = 0;

	gpsm_grp_foreach_item(self->tracks, item) {
		if (GPSM_ITEM_IS_SWFILE(item)) {
			flags[nr_tracks++]
				= glame_wave_view_get_flags(self->view, row);
		}
		row++;
	}
	error = edit_net_play(&play->net, tracks, flags, start, end - start,
			      rec_start, options);
	gpsm_item_destroy(tracks);
	g_free(flags);
	if (error != EDIT_NET_OK) {
		free_play(play);
		show_play_error(self, options, get_play_error(error));
		return;
	}

	g_set_weak_pointer(&play->window, self);
	play->options = options;
	play->scroll = glame_config_get_long_with_default("waveedit/scroll", 1);
	play->old_marker = mode == GLAME_MARKER_RETURNS
		? glame_wave_view_get_marker(self->view) : -1;
	/* At the start */
	play_moved(play);
	job = glame_job_new_network(play->net.net, _GLAME_WBUFSIZE,
				    get_play_position, play, free_play);
	g_signal_connect_swapped(job, "notify::fraction",
				 G_CALLBACK(play_moved), play);
	g_signal_connect(job, "finished", G_CALLBACK(play_finished), play);
	add_run(self->tracks, self, job, options & EDIT_NET_RECORD
		? GLAME_RUN_EDIT : GLAME_RUN_READ)->plays = TRUE;
}

static int get_loop(GlameWaveWindow *self)
{
	return gtk_toggle_button_get_active(self->loop) ? EDIT_NET_LOOP : 0;
}

static void play_all(GlameWaveWindow *self)
{
	start_play(self, 0, get_length(self), 0, get_loop(self),
		   GLAME_MARKER_RETURNS);
}

static void play_marker(GlameWaveWindow *self)
{
	start_play(self, glame_wave_view_get_marker(self->view),
		   get_length(self), 0, get_loop(self), GLAME_MARKER_STAYS);
}

/* The selection, or everything. */
static void play_range(GlameWaveWindow *self, int options)
{
	gint64 start, length;

	length = glame_wave_view_get_selection(self->view, &start);
	if (length == 0) {
		start = 0;
		length = get_length(self);
	}
	start_play(self, start, start + length, 0, options,
		   GLAME_MARKER_RETURNS);
}

static void play_selection(GlameWaveWindow *self)
{
	play_range(self, get_loop(self));
}

static void loop_selection(GlameWaveWindow *self)
{
	play_range(self, EDIT_NET_LOOP);
}

static gboolean has_selection(GlameWaveWindow *self)
{
	gint64 start;

	return glame_wave_view_get_selection(self->view, &start) > 0;
}

/* The button in the title bar */
static void play(GlameWaveWindow *self)
{
	if (find_run(self)) {
		cancel(self);
	} else if (has_selection(self)) {
		play_selection(self);
	} else {
		play_marker(self);
	}
}

/* Until the user stops it, also past the end. */
static void record_marker(GlameWaveWindow *self)
{
	const gint64 marker = glame_wave_view_get_marker(self->view);

	start_play(self, marker, gpsm_item_hsize(self->tracks), marker,
		   EDIT_NET_RECORD | EDIT_NET_EXTEND, GLAME_MARKER_STAYS);
}

/* If the marker is before the selection, playback starts there. */
static void record_selection(GlameWaveWindow *self)
{
	gint64 start, length;

	length = glame_wave_view_get_selection(self->view, &start);
	start_play(self, MIN(start, glame_wave_view_get_marker(self->view)),
		   start + length, start, EDIT_NET_RECORD,
		   GLAME_MARKER_RETURNS);
}

/* The button in the title bar */
static void record(GlameWaveWindow *self)
{
	if (find_run(self)) {
		cancel(self);
	} else if (has_selection(self)) {
		record_selection(self);
	} else {
		record_marker(self);
	}
}

static gboolean is_playable(gint64 start, gint64 end, gint64 rec_start,
			    int options)
{
	if (!(options & EDIT_NET_RECORD)) {
		return start < end;
	}

	return start <= rec_start
		&& (rec_start < end || (options & EDIT_NET_EXTEND));
}

void glame_wave_window_play(GlameWaveWindow *self, gint64 start, gint64 end,
			    gint64 rec_start, int options,
			    glame_marker_mode_t mode)
{
	const state_t state = get_state(self);

	if (adw_application_window_get_visible_dialog(
		    ADW_APPLICATION_WINDOW(self))) {
		return;
	}
	if (state & CAN_STOP) {
		cancel(self);
		return;
	}
	if (!(options & EDIT_NET_RECORD)) {
		options &= ~EDIT_NET_EXTEND;
		end = MIN(end, get_length(self));
	}
	if (!(state & CAN_EDIT)
	    || !is_playable(start, end, rec_start, options)) {
		gtk_widget_error_bell(GTK_WIDGET(self));
		return;
	}
	start_play(self, start, MAX(start, end), rec_start,
		   options | get_loop(self), mode);
}


/* The view.
 */

static void select_all(GlameWaveWindow *self)
{
	glame_wave_view_set_selection(self->view, 0,
				      gpsm_item_hsize(self->tracks));
}

static void select_none(GlameWaveWindow *self)
{
	glame_wave_view_set_selection(self->view, 0, 0);
}

static void zoom_in(GlameWaveWindow *self)
{
	glame_wave_view_set_zoom(self->view,
				 glame_wave_view_get_zoom(self->view) / 2);
}

static void zoom_out(GlameWaveWindow *self)
{
	glame_wave_view_set_zoom(self->view,
				 glame_wave_view_get_zoom(self->view) * 2);
}

static void zoom_to_selection(GlameWaveWindow *self)
{
	gint64 start, length;

	length = glame_wave_view_get_selection(self->view, &start);
	glame_wave_view_zoom_to(self->view, start, length);
}

static void view_all(GlameWaveWindow *self)
{
	glame_wave_view_set_zoom(self->view, G_MAXDOUBLE);
}

static void go_to_marker(GlameWaveWindow *self)
{
	glame_wave_view_follow_marker(self->view,
				      glame_wave_view_get_marker(self->view));
}


/* Actions.
 */

static const operation_t operations[] = {
	{ "wave.cut", HAS_SELECTION | HAS_ACTIVE | CAN_EDIT, cut },
	{ "wave.copy", HAS_SELECTION | HAS_ACTIVE, copy },
	/* These explain it if the active tracks do not match. */
	{ "wave.paste", HAS_CLIPBOARD | CAN_EDIT, paste },
	{ "wave.replace", HAS_CLIPBOARD | CAN_EDIT, replace },
	{ "wave.mix", HAS_CLIPBOARD | CAN_EDIT, mix },
	{ "wave.delete", HAS_SELECTION | HAS_ACTIVE | CAN_EDIT, delete },
	{ "wave.crop", HAS_SELECTION | HAS_ACTIVE | CAN_EDIT, crop },
	{ "wave.undo", CAN_UNDO | CAN_EDIT, undo },
	{ "wave.redo", CAN_REDO | CAN_EDIT, redo },
	{ "wave.apply-filter", HAS_SELECTION | HAS_ACTIVE | CAN_EDIT,
	  apply_filter },
	{ "wave.apply-operation", HAS_SELECTION | HAS_ACTIVE | CAN_EDIT,
	  apply_operation, "s" },
	{ "wave.play", CAN_PLAY, play },
	{ "wave.play-all", HAS_AUDIO | CAN_EDIT, play_all },
	{ "wave.play-selection", HAS_SELECTION | CAN_EDIT, play_selection },
	{ "wave.play-marker", HAS_REST | CAN_EDIT, play_marker },
	{ "wave.record", CAN_RECORD, record },
	{ "wave.record-marker", CAN_EDIT, record_marker },
	{ "wave.record-selection", HAS_SELECTION | CAN_EDIT,
	  record_selection },
	{ "wave.stop", CAN_STOP, cancel },
	/* Only for the keyboard. Without a selection, they play everything. */
	{ "wave.play-range", HAS_AUDIO | CAN_EDIT, play_selection },
	{ "wave.loop-range", HAS_AUDIO | CAN_EDIT, loop_selection },
	{ "wave.apply-custom", HAS_ACTIVE, apply_custom },
	{ "wave.export", 0, export },
	{ "wave.export-selection", HAS_SELECTION, export_selection },
	{ "wave.select-all", 0, select_all },
	{ "wave.select-none", HAS_SELECTION, select_none },
	{ "wave.zoom-in", 0, zoom_in },
	{ "wave.zoom-out", 0, zoom_out },
	{ "wave.zoom-to-selection", HAS_SELECTION, zoom_to_selection },
	{ "wave.view-all", 0, view_all },
	{ "wave.go-to-marker", 0, go_to_marker },
	{ "wave.cancel", CAN_CANCEL, cancel },
};

/* From src/gui/default-accels and doc/gui.texi, and what is usual today. */
static const struct {
	guint key;
	GdkModifierType modifiers;
	const char *action;
} keys[] = {
	{ GDK_KEY_x, GDK_CONTROL_MASK, "wave.cut" },
	{ GDK_KEY_c, GDK_CONTROL_MASK, "wave.copy" },
	{ GDK_KEY_v, GDK_CONTROL_MASK, "wave.paste" },
	{ GDK_KEY_k, GDK_CONTROL_MASK, "wave.delete" },
	{ GDK_KEY_Delete, 0, "wave.delete" },
	{ GDK_KEY_z, GDK_CONTROL_MASK, "wave.undo" },
	{ GDK_KEY_r, GDK_CONTROL_MASK, "wave.redo" },
	{ GDK_KEY_z, GDK_CONTROL_MASK | GDK_SHIFT_MASK, "wave.redo" },
	{ GDK_KEY_s, GDK_CONTROL_MASK, "wave.export-selection" },
	{ GDK_KEY_e, GDK_CONTROL_MASK, "wave.export" },
	{ GDK_KEY_a, GDK_CONTROL_MASK, "wave.select-all" },
	{ GDK_KEY_a, GDK_CONTROL_MASK | GDK_SHIFT_MASK, "wave.select-none" },
	{ GDK_KEY_Page_Up, 0, "wave.zoom-out" },
	{ GDK_KEY_Page_Down, 0, "wave.zoom-in" },
};

/* While the tracks play, each of these keys stops them. */
static const struct {
	guint key;
	GdkModifierType modifiers;
	const char *action;
} play_keys[] = {
	{ GDK_KEY_space, 0, "wave.play-marker" },
	{ GDK_KEY_space, GDK_CONTROL_MASK, "wave.play-range" },
	{ GDK_KEY_space, GDK_SHIFT_MASK, "wave.loop-range" },
	{ GDK_KEY_r, 0, "wave.record-marker" },
};

static void update_actions(GlameWaveWindow *self)
{
	const state_t state = get_state(self);
	guint i;

	for (i = 0; i < G_N_ELEMENTS(operations); i++) {
		gtk_widget_action_set_enabled(GTK_WIDGET(self),
			operations[i].name,
			(operations[i].needs & ~state) == 0);
	}
}

static void run_operation(GtkWidget *widget, const char *name,
			  GVariant *parameter)
{
	GlameWaveWindow *self = GLAME_WAVE_WINDOW(widget);
	const operation_t *operation = operations;

	/* The keyboard shortcuts also work while a dialog is open. */
	if (adw_application_window_get_visible_dialog(
		    ADW_APPLICATION_WINDOW(self))) {
		return;
	}
	while (!g_str_equal(operation->name, name)) {
		operation++;
	}
	/* The update may still be to come. */
	if (operation->needs & ~get_state(self)) {
		gtk_widget_error_bell(widget);
		return;
	}
	self->operation = parameter ? g_variant_get_string(parameter, NULL)
		: NULL;
	operation->run(self);
}

void glame_wave_window_run_action(GlameWaveWindow *self, const char *name)
{
	run_operation(GTK_WIDGET(self), name, NULL);
}

static gboolean play_key_pressed(GtkWidget *widget, GVariant *args,
				 gpointer action)
{
	GtkWidget *self = GTK_WIDGET(gtk_widget_get_root(widget));
	const gboolean stops = get_state(GLAME_WAVE_WINDOW(self)) & CAN_STOP;

	run_operation(self, stops ? "wave.stop" : action, NULL);

	return GDK_EVENT_STOP;
}

/* Not as bindings of the window, because GtkWindow has one for the space bar,
 * which comes first. */
static void add_play_keys(GlameWaveWindow *self)
{
	GtkEventController *controller = gtk_shortcut_controller_new();
	guint i;

	for (i = 0; i < G_N_ELEMENTS(play_keys); i++) {
		gtk_shortcut_controller_add_shortcut(
			GTK_SHORTCUT_CONTROLLER(controller), gtk_shortcut_new(
				gtk_keyval_trigger_new(play_keys[i].key,
						       play_keys[i].modifiers),
				gtk_callback_action_new(play_key_pressed,
					(gpointer)play_keys[i].action, NULL)));
	}
	gtk_widget_add_controller(GTK_WIDGET(self->toolbar_view), controller);
}

/* A button with the focus takes the space bar, so a click leaves the focus
 * where it was. There is no other access to the parts of a split button. */
static void keep_focus_on_click(GtkWidget *widget)
{
	GtkWidget *child;

	gtk_widget_set_focus_on_click(widget, FALSE);
	for (child = gtk_widget_get_first_child(widget); child;
	     child = gtk_widget_get_next_sibling(child)) {
		keep_focus_on_click(child);
	}
}

/* GTK moves the focus from a menu that closes to its button. It belongs where
 * it was before the menu opened. */
static void focus_changed(GlameWaveWindow *self)
{
	GtkWidget *focus = gtk_window_get_focus(GTK_WINDOW(self));
	GtkWidget *menu, *button;

	if (!focus) {
		return;
	}
	menu = gtk_widget_get_ancestor(focus, GTK_TYPE_POPOVER);
	button = menu ? gtk_widget_get_parent(menu) : NULL;
	if (button && GTK_IS_MENU_BUTTON(button)) {
		g_set_weak_pointer(&self->open_menu, button);
		return;
	}
	button = self->open_menu;
	g_clear_weak_pointer(&self->open_menu);
	if (button && self->focus && gtk_widget_is_ancestor(focus, button)) {
		gtk_widget_grab_focus(self->focus);
		return;
	}
	g_set_weak_pointer(&self->focus, focus);
}


/* The context menu.
 */

static void show_popup(GlameWaveWindow *self, double x, double y)
{
	GtkWidget *popup = gtk_popover_menu_new_from_model(self->menu);

	g_clear_pointer(&self->popup, gtk_widget_unparent);
	self->popup = popup;
	gtk_widget_set_parent(popup, self->content);
	gtk_widget_set_halign(popup, GTK_ALIGN_START);
	gtk_popover_set_has_arrow(GTK_POPOVER(popup), FALSE);
	gtk_popover_set_pointing_to(GTK_POPOVER(popup),
				    &(GdkRectangle){ x, y, 1, 1 });
	g_signal_connect_object(popup, "closed",
				G_CALLBACK(gtk_widget_grab_focus), self->view,
				G_CONNECT_SWAPPED);
	gtk_popover_popup(GTK_POPOVER(popup));
}

static void right_pressed(GtkGestureClick *gesture, int n_press, double x,
			  double y, GlameWaveWindow *self)
{
	gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
	show_popup(self, x, y);
}

static void popup_action(GtkWidget *widget, const char *name,
			 GVariant *parameter)
{
	GlameWaveWindow *self = GLAME_WAVE_WINDOW(widget);

	if (!adw_application_window_get_visible_dialog(
		    ADW_APPLICATION_WINDOW(self))) {
		show_popup(self, 0, 0);
	}
}


/* Jobs.
 */

static void free_run(gpointer data)
{
	run_t *run = data;

	gpsm_item_destroy((gpsm_item_t *)run->tracks);
	g_object_unref(run->job);
	g_free(run);
}

static void run_finished(GlameJob *job, run_t *run)
{
	g_ptr_array_remove_fast(runs, run);
	update_all_windows();
}

static run_t *add_run(gpsm_grp_t *tracks, GlameWaveWindow *owner,
		      GlameJob *job, glame_run_kind_t kind)
{
	run_t *run = g_new0(run_t, 1);

	run->job = job;
	run->tracks = gpsm_grp_link(tracks);
	run->owner = owner;
	run->kind = kind;
	if (!runs) {
		runs = g_ptr_array_new_with_free_func(free_run);
	}
	g_ptr_array_add(runs, run);
	g_signal_connect(job, "finished", G_CALLBACK(run_finished), run);
	update_all_windows();

	return run;
}

void glame_wave_window_run(GlameWaveWindow *self, GlameJob *job,
			   glame_run_kind_t kind)
{
	add_run(self->tracks, self, job, kind);
}

void glame_wave_window_use(gpsm_grp_t *tracks, GlameWaveWindow *owner,
			   GlameJob *job, glame_run_kind_t kind)
{
	add_run(tracks, owner, job, kind);
}

static void leave_runs(GlameWaveWindow *self)
{
	guint i;

	for (i = 0; runs && i < runs->len; i++) {
		run_t *run = g_ptr_array_index(runs, i);

		if (run->owner == self) {
			run->owner = NULL;
			glame_job_cancel(run->job);
		}
	}
}


/* Closing.
 */

static void ask_to_discard(GlameWaveWindow *self)
{
	AdwAlertDialog *dialog = ADW_ALERT_DIALOG(adw_alert_dialog_new(
		_("Discard Changes?"),
		_("This wave is not in a project. If you close the window "
		  "without exporting it, your changes are lost.")));

	adw_alert_dialog_add_responses(dialog, "cancel", _("_Cancel"),
				       "discard", _("_Discard"), NULL);
	adw_alert_dialog_set_response_appearance(dialog, "discard",
						 ADW_RESPONSE_DESTRUCTIVE);
	adw_alert_dialog_set_default_response(dialog, "cancel");
	adw_alert_dialog_set_close_response(dialog, "cancel");
	/* In a low window, libadwaita would focus "Discard" instead. */
	adw_dialog_set_focus(ADW_DIALOG(dialog),
			     adw_dialog_get_default_widget(ADW_DIALOG(dialog)));
	/* No reference to the window: a signal can destroy it before the user
	 * answers, and that has to cancel its jobs. */
	g_signal_connect_object(dialog, "response::discard",
				G_CALLBACK(gtk_window_destroy), self,
				G_CONNECT_SWAPPED);
	adw_dialog_present(ADW_DIALOG(dialog), GTK_WIDGET(self));
}

static gboolean glame_wave_window_close_request(GtkWindow *window)
{
	GlameWaveWindow *self = GLAME_WAVE_WINDOW(window);

	/* If there is a dialog, only that closes. */
	if (!adw_application_window_get_visible_dialog(
		    ADW_APPLICATION_WINDOW(self))
	    && would_lose_changes(self)) {
		ask_to_discard(self);
		return GDK_EVENT_STOP;
	}

	return GTK_WINDOW_CLASS(glame_wave_window_parent_class)
		->close_request(window);
}

static gboolean has_changes(gpointer window)
{
	return (GLAME_IS_WAVE_WINDOW(window) && would_lose_changes(window))
		|| (GLAME_IS_NETWORK_WINDOW(window)
		    && glame_network_window_unsaved(window));
}

gboolean glame_wave_window_close_all(GtkApplication *app)
{
	/* A network closes the windows of its nodes. */
	GList *windows = g_list_copy_deep(gtk_application_get_windows(app),
					  (GCopyFunc)g_object_ref, NULL);
	gboolean possible = TRUE;
	GList *item;

	for (item = windows; item && possible; item = item->next) {
		if (has_changes(item->data)) {
			gtk_window_present(item->data);
			/* Closing would only close a dialog that is open. */
			if (!adw_application_window_get_visible_dialog(
				    item->data)) {
				gtk_window_close(item->data);
			}
			possible = FALSE;
		}
	}
	for (item = windows; item && possible; item = item->next) {
		if (GLAME_IS_WAVE_WINDOW(item->data)
		    || GLAME_IS_NETWORK_WINDOW(item->data)) {
			gtk_window_destroy(item->data);
		}
	}
	g_list_free_full(windows, g_object_unref);

	return possible;
}


/* Life cycle.
 */

static void glame_wave_window_dispose(GObject *object)
{
	GlameWaveWindow *self = GLAME_WAVE_WINDOW(object);

	leave_runs(self);
	g_clear_pointer(&self->popup, gtk_widget_unparent);
	g_clear_weak_pointer(&self->shown_job);
	g_clear_weak_pointer(&self->focus);
	g_clear_weak_pointer(&self->open_menu);
	g_clear_handle_id(&self->update_id, g_source_remove);
	/* This frees the audio, if it is nowhere else. */
	gpsm_item_destroy((gpsm_item_t *)g_steal_pointer(&self->tracks));

	G_OBJECT_CLASS(glame_wave_window_parent_class)->dispose(object);
}

static void glame_wave_window_class_init(GlameWaveWindowClass *class)
{
	GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(class);
	guint i;

	G_OBJECT_CLASS(class)->dispose = glame_wave_window_dispose;
	GTK_WINDOW_CLASS(class)->close_request
		= glame_wave_window_close_request;

	gtk_widget_class_set_template_from_resource(widget_class,
		"/io/github/malespiaut/Glame/glame_wave_window.ui");
	gtk_widget_class_bind_template_child(widget_class, GlameWaveWindow,
					     toolbar_view);
	gtk_widget_class_bind_template_child(widget_class, GlameWaveWindow,
					     content);
	gtk_widget_class_bind_template_child(widget_class, GlameWaveWindow,
					     scrolled);
	gtk_widget_class_bind_template_child(widget_class, GlameWaveWindow,
					     progress);
	gtk_widget_class_bind_template_child(widget_class, GlameWaveWindow,
					     play);
	gtk_widget_class_bind_template_child(widget_class, GlameWaveWindow,
					     record);
	gtk_widget_class_bind_template_child(widget_class, GlameWaveWindow,
					     loop);
	gtk_widget_class_bind_template_child(widget_class, GlameWaveWindow,
					     menu);
	gtk_widget_class_bind_template_child(widget_class, GlameWaveWindow,
					     operation_menu);
	gtk_widget_class_bind_template_callback(widget_class, queue_update);
	gtk_widget_class_bind_template_callback(widget_class, focus_changed);
	gtk_widget_class_bind_template_callback(widget_class, right_pressed);

	for (i = 0; i < G_N_ELEMENTS(operations); i++) {
		gtk_widget_class_install_action(widget_class,
						operations[i].name,
						operations[i].type,
						run_operation);
	}
	for (i = 0; i < G_N_ELEMENTS(keys); i++) {
		gtk_widget_class_add_binding_action(widget_class, keys[i].key,
						    keys[i].modifiers,
						    keys[i].action, NULL);
	}
	gtk_widget_class_install_action(widget_class, "menu.popup", NULL,
					popup_action);
	gtk_widget_class_add_binding_action(widget_class, GDK_KEY_F10,
					    GDK_SHIFT_MASK, "menu.popup", NULL);
	gtk_widget_class_add_binding_action(widget_class, GDK_KEY_Menu, 0,
					    "menu.popup", NULL);
	glame_help_bind(widget_class, "The Wave Editor");
}

static void glame_wave_window_init(GlameWaveWindow *self)
{
	GPropertyAction *loop;

	gtk_widget_init_template(GTK_WIDGET(self));
	loop = g_property_action_new("loop", self->loop, "active");
	g_action_map_add_action(G_ACTION_MAP(self), G_ACTION(loop));
	g_object_unref(loop);
	add_play_keys(self);
	keep_focus_on_click(GTK_WIDGET(self->toolbar_view));
	glame_operation_fill_menu(self->operation_menu,
				  "wave.apply-operation");
}

GlameWaveWindow *glame_wave_window_get_active(void)
{
	GApplication *app = g_application_get_default();
	GList *item = app ? gtk_application_get_windows(GTK_APPLICATION(app))
		: NULL;

	/* The one with the latest focus comes first. */
	while (item && !GLAME_IS_WAVE_WINDOW(item->data)) {
		item = item->next;
	}

	return item ? item->data : NULL;
}

GlameWaveView *glame_wave_window_get_view(GlameWaveWindow *self)
{
	return self->view;
}

gpsm_grp_t *glame_wave_window_get_tracks(GlameWaveWindow *self)
{
	return self->tracks;
}

/* A script has destroyed the group, or the window is closing already. */
static void tracks_gone(GlameWaveWindow *self)
{
	if (self->tracks) {
		self->tracks = NULL;
		gtk_window_destroy(GTK_WINDOW(self));
	}
}

/* Returns why the wave editor cannot show the item, or NULL. */
static const char *find_problem(gpsm_item_t *item)
{
	gpsm_item_t *first, *track, *other;

	if (GPSM_ITEM_IS_SWFILE(item)) {
		return NULL;
	}
	first = gpsm_grp_first(item);
	if (!first) {
		return _("The group has no tracks. Add one first.");
	}
	gpsm_grp_foreach_item(item, track) {
		if (GPSM_ITEM_IS_GRP(track)) {
			return _("The group contains other groups. Edit one of "
				 "those, or flatten this group first.");
		}
	}
	gpsm_grp_foreach_item(item, track) {
		if (gpsm_swfile_samplerate(track)
		    != gpsm_swfile_samplerate(first)) {
			return _("The tracks have different sample rates. Edit "
				 "each of them alone.");
		}
		if (gpsm_item_hposition(track) != gpsm_item_hposition(first)) {
			return _("The tracks do not start at the same time. "
				 "Edit each of them alone, or flatten the "
				 "group first.");
		}
		gpsm_grp_foreach_item(item, other) {
			if (other != track && gpsm_swfile_filename(other)
			    == gpsm_swfile_filename(track)) {
				return _("Two of the tracks are links to the "
					 "same audio, so each edit would "
					 "change it twice. Edit one of them "
					 "alone.");
			}
		}
	}

	return NULL;
}

/* Returns links to the track, or to those in the group. */
static gpsm_grp_t *link_tracks(gpsm_item_t *item)
{
	gpsm_grp_t *tracks = gpsm_newgrp(gpsm_item_label(item));
	gpsm_item_t *track;
	int i = 0;

	if (GPSM_ITEM_IS_SWFILE(item)) {
		gpsm_item_place(tracks, (gpsm_item_t *)gpsm_swfile_link(
			(gpsm_swfile_t *)item), 0, 0);
		return tracks;
	}
	gpsm_grp_foreach_item(item, track) {
		gpsm_item_place(tracks, (gpsm_item_t *)gpsm_swfile_link(
			(gpsm_swfile_t *)track), 0, i++);
	}

	return tracks;
}

void glame_wave_window_open(GtkWidget *parent, gpsm_item_t *item)
{
	const char *problem = find_problem(item);
	GlameWaveWindow *self;
	GlameItem *group;
	char *heading;
	int tracks;

	if (problem) {
		heading = g_strdup_printf(_("Cannot Edit “%s”"),
					  gpsm_item_label(item));
		show_message(parent, heading, problem);
		g_free(heading);
		return;
	}

	self = g_object_new(GLAME_TYPE_WAVE_WINDOW,
			    "application", gtk_window_get_application(
				    GTK_WINDOW(gtk_widget_get_root(parent))),
			    "title", gpsm_item_label(item), NULL);
	self->tracks = link_tracks(item);
	self->view = GLAME_WAVE_VIEW(glame_wave_view_new(self->tracks));
	/* The view keeps a reference to it. */
	group = glame_item_get((gpsm_item_t *)self->tracks);
	g_signal_connect_object(group, "notify::gone", G_CALLBACK(tracks_gone),
				self, G_CONNECT_SWAPPED);
	g_object_unref(group);
	gtk_scrolled_window_set_child(self->scrolled, GTK_WIDGET(self->view));
	g_signal_connect_object(self->view, "changed", G_CALLBACK(queue_update),
				self, G_CONNECT_SWAPPED);
	tracks = CLAMP(gpsm_grp_nritems(self->tracks), MIN_DEFAULT_TRACKS,
		       MAX_DEFAULT_TRACKS);
	gtk_window_set_default_size(GTK_WINDOW(self), DEFAULT_WIDTH,
				    OTHER_HEIGHT + tracks * TRACK_HEIGHT);
	update_actions(self);
	gtk_window_set_focus(GTK_WINDOW(self), GTK_WIDGET(self->view));
	gtk_window_present(GTK_WINDOW(self));
}
