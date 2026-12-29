/* The wave editor edits tracks, also if several windows show them or a job uses
 * them. */

#include <string.h>
#include "clipboard.h"
#include "glame_console.h"
#include "glame_export.h"
#include "glame_import.h"
#include "glame_peaks.h"
#include "glame_swapfile_page.h"
#include "glame_tree.h"
#include "glame_wave_view.h"
#include "glame_wave_window.h"
#include "glame_window.h"
#include "gpsm.h"
#include "swapfile.h"
#include "ui_test.h"

#define RATE 44100
#define FRAMES 3000
#define MAX_FRAMES 10000
#define TRACKS 2

/* Of the clip in the clipboard */
#define CLIP_START 100
#define CLIP_FRAMES 200

/* Of the edits */
#define START 1000
#define LENGTH 500

/* What the user chooses in the file dialog, or NULL */
static GFile *chosen_file;

GFile *__wrap_gtk_file_dialog_open_finish(GtkFileDialog *self,
					  GAsyncResult *result,
					  GError **error);
GFile *__real_gtk_file_dialog_open_finish(GtkFileDialog *self,
					  GAsyncResult *result,
					  GError **error);

GFile *__wrap_gtk_file_dialog_open_finish(GtkFileDialog *self,
					  GAsyncResult *result, GError **error)
{
	g_assert_null(__real_gtk_file_dialog_open_finish(self, result, error));

	return chosen_file ? g_object_ref(chosen_file) : NULL;
}

static GtkWindow *main_window;
static gpsm_grp_t *project;

static gpointer get_child(gpointer widget, GType type, const char *name)
{
	return gtk_widget_get_template_child(widget, type, name);
}


/* The project.
 */

static gboolean is_open(gpointer page)
{
	return glame_swapfile_page_state(page) == GLAME_SWAPFILE_OPEN;
}

/* Exact as a float, also in a sum of two. */
static float sample_at(int track, long pos)
{
	return (track ? -1.0 : 1.0) * (pos % 512 + 1) / 1024;
}

static gpsm_item_t *add_track(gpsm_grp_t *group, int track, long frames)
{
	gpsm_swfile_t *swfile = gpsm_newswfile_with("track", RATE, 0.0);
	SAMPLE *samples = g_new(SAMPLE, frames + 1);
	swfd_t fd = sw_open(gpsm_swfile_filename(swfile), O_RDWR);
	long i;

	for (i = 0; i < frames; i++) {
		samples[i] = sample_at(track, i);
	}
	g_assert_cmpint(sw_write(fd, samples, frames * SAMPLE_SIZE), ==,
			frames * SAMPLE_SIZE);
	sw_close(fd);
	g_free(samples);
	gpsm_invalidate_swapfile(gpsm_swfile_filename(swfile));
	g_assert_cmpint(gpsm_grp_append(group, (gpsm_item_t *)swfile), ==, 0);

	return (gpsm_item_t *)swfile;
}

/* Replaces what is in the swapfile. The clipboard gets a clip of TRACKS
 * tracks. */
static void open_project(GtkWindow *window)
{
	gpointer page = get_child(window, GLAME_TYPE_WINDOW, "swapfile_page");
	int i;

	main_window = window;
	if (glame_swapfile_page_state(page) == GLAME_SWAPFILE_WELCOME) {
		gtk_widget_activate_action(page, "swapfile.create", NULL);
	}
	ui_wait_until(is_open, page);
	while (gpsm_grp_nritems(gpsm_root())) {
		gpsm_item_destroy(gpsm_grp_first(gpsm_root()));
	}
	project = gpsm_add_project("Song");
	for (i = 0; i < TRACKS; i++) {
		add_track(project, i, FRAMES);
	}
	g_assert_cmpint(clipboard_copy((gpsm_item_t *)project, CLIP_START,
				       CLIP_FRAMES), ==, 0);
}


/* What the tracks should have.
 */

typedef struct {
	float samples[TRACKS][MAX_FRAMES];
	long length[TRACKS];
} model_t;

static void init_model(model_t *model)
{
	int track;
	long i;

	for (track = 0; track < TRACKS; track++) {
		for (i = 0; i < FRAMES; i++) {
			model->samples[track][i] = sample_at(track, i);
		}
		model->length[track] = FRAMES;
	}
}

static void model_cut(model_t *model, int track, long pos, long n)
{
	float *samples = model->samples[track];

	memmove(samples + pos, samples + pos + n,
		(model->length[track] - pos - n) * sizeof(float));
	model->length[track] -= n;
}

static void model_paste(model_t *model, int track, long pos)
{
	float *samples = model->samples[track];
	long i;

	memmove(samples + pos + CLIP_FRAMES, samples + pos,
		(model->length[track] - pos) * sizeof(float));
	for (i = 0; i < CLIP_FRAMES; i++) {
		samples[pos + i] = sample_at(track, CLIP_START + i);
	}
	model->length[track] += CLIP_FRAMES;
}

static void expect_model(const model_t *model)
{
	SAMPLE samples[MAX_FRAMES];
	gpsm_item_t *item;
	int track = 0;
	long i;

	gpsm_grp_foreach_item(project, item) {
		const long length = model->length[track];
		swfd_t fd = sw_open(gpsm_swfile_filename(item), O_RDONLY);

		g_assert_cmpint(gpsm_item_hsize(item), ==, length);
		g_assert_cmpint(sw_read(fd, samples, sizeof(samples)), ==,
				length * SAMPLE_SIZE);
		sw_close(fd);
		for (i = 0; i < length; i++) {
			g_assert_cmpfloat(samples[i], ==,
					  model->samples[track][i]);
		}
		track++;
	}
}


/* Wave editors.
 */

static AdwDialog *get_dialog(gpointer window)
{
	return adw_application_window_get_visible_dialog(window);
}

/* Lets the main loop run until it has nothing to do. */
static void settle(void)
{
	while (g_main_context_iteration(NULL, FALSE)) {
	}
}

static GtkWindow *find_wave_window(void)
{
	GList *item = gtk_application_get_windows(
		GTK_APPLICATION(g_application_get_default()));

	while (item && !GLAME_IS_WAVE_WINDOW(item->data)) {
		item = item->next;
	}

	return item ? item->data : NULL;
}

static gboolean is_mapped(gpointer widget)
{
	return gtk_widget_get_mapped(widget);
}

static GtkWindow *open_window(gpointer item)
{
	GtkWindow *window;

	glame_wave_window_open(GTK_WIDGET(main_window), item);
	/* The newest one comes first. */
	window = find_wave_window();
	g_assert_nonnull(window);
	ui_wait_until(is_mapped, window);

	return window;
}

static GlameWaveView *get_view(gpointer window)
{
	return GLAME_WAVE_VIEW(gtk_scrolled_window_get_child(
		get_child(window, GLAME_TYPE_WAVE_WINDOW, "scrolled")));
}

/* Finds a button with this action, or returns NULL. */
static GtkWidget *find_button(GtkWidget *widget, const char *action)
{
	GtkWidget *child, *found = NULL;

	if (GTK_IS_BUTTON(widget)
	    && g_strcmp0(gtk_actionable_get_action_name(
				 GTK_ACTIONABLE(widget)), action) == 0) {
		return widget;
	}
	for (child = gtk_widget_get_first_child(widget); child && !found;
	     child = gtk_widget_get_next_sibling(child)) {
		found = find_button(child, action);
	}

	return found;
}

/* A button that is not part of the window shows if the action is enabled. */
static gboolean is_enabled(GtkWindow *window, const char *action)
{
	GtkWidget *button = gtk_button_new();
	GtkWidget *content = get_child(window, GLAME_TYPE_WAVE_WINDOW,
				       "content");
	gboolean enabled;

	settle();
	gtk_actionable_set_action_name(GTK_ACTIONABLE(button), action);
	gtk_widget_set_parent(button, content);
	enabled = gtk_widget_get_sensitive(button);
	gtk_widget_unparent(button);

	return enabled;
}

static void activate(GtkWindow *window, const char *action)
{
	g_assert_true(is_enabled(window, action));
	gtk_widget_activate_action(GTK_WIDGET(window), action, NULL);
}

static gboolean can_edit(gpointer window)
{
	return is_enabled(window, "wave.paste");
}

static void set_active(gpointer window, int track, gboolean active)
{
	GtkWidget *child = gtk_widget_get_first_child(
		GTK_WIDGET(get_view(window)));

	while (!gtk_widget_has_css_class(child, "headers")) {
		child = gtk_widget_get_next_sibling(child);
	}
	child = gtk_widget_get_first_child(child);
	while (track--) {
		child = gtk_widget_get_next_sibling(child);
	}
	gtk_toggle_button_set_active(
		GTK_TOGGLE_BUTTON(gtk_widget_get_first_child(child)), active);
}

static void expect_selection(gpointer window, gint64 start, gint64 length)
{
	gint64 found;

	g_assert_cmpint(glame_wave_view_get_selection(get_view(window), &found),
			==, length);
	if (length > 0) {
		g_assert_cmpint(found, ==, start);
	}
}

static gboolean is_finalized(gpointer object)
{
	return !*(gpointer *)object;
}

/* Clicks on a button of the dialog, and waits until the answer was handled. */
static void answer(gpointer window, const char *response)
{
	AdwDialog *dialog = get_dialog(window);

	g_assert_true(ADW_IS_ALERT_DIALOG(dialog));
	g_object_add_weak_pointer(G_OBJECT(dialog), (gpointer *)&dialog);
	/* In the order of libadwaita. The answer may destroy the window. */
	g_object_ref(dialog);
	adw_dialog_force_close(dialog);
	g_signal_emit(dialog, g_signal_lookup("response", ADW_TYPE_ALERT_DIALOG),
		      g_quark_from_string(response), response);
	g_object_unref(dialog);
	ui_wait_until(is_finalized, &dialog);
}

/* Whether glame_peaks_get() did not know everything */
static gboolean unknown;

gboolean __wrap_glame_peaks_get(GlamePeaks *peaks, gint64 first, int n,
				int zoom, glame_peak_t *result);
gboolean __real_glame_peaks_get(GlamePeaks *peaks, gint64 first, int n,
				int zoom, glame_peak_t *result);

gboolean __wrap_glame_peaks_get(GlamePeaks *peaks, gint64 first, int n,
				int zoom, glame_peak_t *result)
{
	gboolean known = __real_glame_peaks_get(peaks, first, n, zoom, result);

	unknown |= !known;

	return known;
}

/* Returns the waves without marker and selection. */
static GtkWidget *get_wave(gpointer window)
{
	return gtk_widget_get_first_child(GTK_WIDGET(get_view(window)));
}

/* Consumes the snapshot. Returns NULL before the first layout. */
static GBytes *render(gpointer window, GtkSnapshot *snapshot)
{
	GskRenderNode *node = gtk_snapshot_free_to_node(snapshot);
	GtkWidget *wave = get_wave(window);
	GdkTexture *texture;
	GBytes *bytes;

	if (!node || !gtk_widget_get_width(wave)) {
		g_clear_pointer(&node, gsk_render_node_unref);
		return NULL;
	}
	texture = gsk_renderer_render_texture(
		gtk_native_get_renderer(GTK_NATIVE(window)), node,
		&GRAPHENE_RECT_INIT(0, 0, gtk_widget_get_width(wave),
				    gtk_widget_get_height(wave)));
	bytes = gdk_texture_save_to_png_bytes(texture);
	g_object_unref(texture);
	gsk_render_node_unref(node);

	return bytes;
}

/* What is on the screen */
static GBytes *get_picture(gpointer window)
{
	GtkWidget *wave = get_wave(window);
	GdkPaintable *paintable = gtk_widget_paintable_new(wave);
	GtkSnapshot *snapshot = gtk_snapshot_new();

	gdk_paintable_snapshot(paintable, GDK_SNAPSHOT(snapshot),
			       gtk_widget_get_width(wave),
			       gtk_widget_get_height(wave));
	g_object_unref(paintable);

	return render(window, snapshot);
}

/* What should be there. Returns NULL if not all peaks are ready. */
static GBytes *draw_picture(gpointer window)
{
	GtkWidget *wave = get_wave(window);
	GtkSnapshot *snapshot = gtk_snapshot_new();
	GBytes *bytes;

	unknown = FALSE;
	GTK_WIDGET_GET_CLASS(wave)->snapshot(wave, snapshot);
	bytes = render(window, snapshot);
	if (unknown) {
		g_clear_pointer(&bytes, g_bytes_unref);
	}

	return bytes;
}

static gboolean shows(gpointer window, GBytes *expected)
{
	GBytes *picture = get_picture(window);
	gboolean equal = picture && g_bytes_equal(picture, expected);

	g_clear_pointer(&picture, g_bytes_unref);

	return equal;
}

static GtkWindow *windows[2];
static GBytes *old_picture;

/* Both windows show the wave as it is now, and that is not what it was at the
 * last call that returned TRUE. */
static gboolean are_updated(gpointer data)
{
	GBytes *expected;

	/* Rendering can take longer than the timer of ui_wait_until(), which
	 * comes before frames. */
	settle();
	expected = draw_picture(windows[0]);
	if (!expected || (old_picture && g_bytes_equal(expected, old_picture))
	    || !shows(windows[0], expected) || !shows(windows[1], expected)) {
		g_clear_pointer(&expected, g_bytes_unref);
		return FALSE;
	}
	g_clear_pointer(&old_picture, g_bytes_unref);
	old_picture = expected;

	return TRUE;
}


/* Edits.
 */

typedef void (apply_t)(model_t *model, int track);

static void apply_delete(model_t *model, int track)
{
	model_cut(model, track, START, LENGTH);
}

static void apply_crop(model_t *model, int track)
{
	model_cut(model, track, START + LENGTH,
		  model->length[track] - START - LENGTH);
	model_cut(model, track, 0, START);
}

static void apply_paste(model_t *model, int track)
{
	model_paste(model, track, START);
}

static void apply_replace(model_t *model, int track)
{
	model_cut(model, track, START, CLIP_FRAMES);
	model_paste(model, track, START);
}

static void apply_mix(model_t *model, int track)
{
	long i;

	for (i = 0; i < CLIP_FRAMES; i++) {
		model->samples[track][START + i]
			+= sample_at(track, CLIP_START + i);
	}
}

static const struct {
	const char *action;
	apply_t *apply;
	long start, length;	/* the selection afterwards */
} edits[] = {
	{ "wave.delete", apply_delete, 0, 0 },
	{ "wave.crop", apply_crop, 0, LENGTH },
	{ "wave.paste", apply_paste, START, CLIP_FRAMES },
	{ "wave.replace", apply_replace, START, CLIP_FRAMES },
	{ "wave.mix", apply_mix, START, CLIP_FRAMES },
	/* Changes the clipboard */
	{ "wave.cut", apply_delete, 0, 0 },
};

static void prepare_edit(GtkWindow *window)
{
	glame_wave_view_set_marker(get_view(window), START);
	glame_wave_view_set_selection(get_view(window), START, LENGTH);
}

static void test_edits(GtkWindow *window)
{
	model_t *original = g_new0(model_t, 1);
	model_t *model = g_new0(model_t, 1);
	guint i;
	int track;

	open_project(window);
	init_model(original);
	windows[0] = open_window(project);
	windows[1] = open_window(project);
	ui_wait_until(are_updated, NULL);

	for (i = 0; i < G_N_ELEMENTS(edits); i++) {
		g_test_message("%s", edits[i].action);
		*model = *original;
		for (track = 0; track < TRACKS; track++) {
			edits[i].apply(model, track);
		}
		prepare_edit(windows[0]);
		activate(windows[0], edits[i].action);
		ui_wait_until(can_edit, windows[0]);
		expect_model(model);
		expect_selection(windows[0], edits[i].start, edits[i].length);
		ui_wait_until(are_updated, NULL);

		/* The other window has the same history. */
		activate(windows[1], "wave.undo");
		expect_model(original);
		ui_wait_until(are_updated, NULL);
		activate(windows[0], "wave.redo");
		expect_model(model);
		ui_wait_until(are_updated, NULL);
		g_assert_false(is_enabled(windows[1], "wave.redo"));
		activate(windows[0], "wave.undo");
		expect_model(original);
		ui_wait_until(are_updated, NULL);
	}

	/* The clipboard has what was cut. */
	g_assert_cmpint(clipboard_hsize(), ==, LENGTH);
	/* Paste, undo and paste again do the same. */
	glame_wave_view_set_marker(get_view(windows[0]), START);
	activate(windows[0], "wave.paste");
	activate(windows[0], "wave.undo");
	expect_model(original);
	g_assert_cmpint(glame_wave_view_get_marker(get_view(windows[0])), ==,
			START);

	g_clear_pointer(&old_picture, g_bytes_unref);
	g_free(original);
	g_free(model);
}

static void test_active_tracks(GtkWindow *window)
{
	model_t *model = g_new0(model_t, 1);
	AdwDialog *dialog;

	open_project(window);
	init_model(model);
	window = open_window(project);
	set_active(window, 0, FALSE);
	prepare_edit(window);
	activate(window, "wave.delete");
	model_cut(model, 1, START, LENGTH);
	expect_model(model);
	expect_selection(window, 0, 0);

	/* The clipboard has two tracks. */
	prepare_edit(window);
	activate(window, "wave.paste");
	dialog = get_dialog(window);
	g_assert_cmpstr(adw_alert_dialog_get_heading(ADW_ALERT_DIALOG(dialog)),
			==, "Different Number of Tracks");
	g_assert_true(g_str_has_prefix(
		adw_alert_dialog_get_body(ADW_ALERT_DIALOG(dialog)),
		"Tracks in the clipboard: 2\n"
		"Active tracks in this window: 1\n"));
	ui_save_png(window, "wave-window-mismatch.png");
	/* The keyboard must not edit below the dialog. */
	ui_press_key(GTK_WIDGET(window), GDK_KEY_x, GDK_CONTROL_MASK);
	expect_model(model);
	answer(window, "close");
	activate(window, "wave.mix");
	answer(window, "close");
	activate(window, "wave.replace");
	answer(window, "close");
	expect_model(model);

	/* From one track to one */
	activate(window, "wave.copy");
	expect_model(model);
	g_assert_cmpint(clipboard_vsize(), ==, 1);
	set_active(window, 1, FALSE);
	set_active(window, 0, TRUE);
	/* The last edit was of the other track. */
	g_assert_false(is_enabled(window, "wave.undo"));
	activate(window, "wave.paste");
	g_assert_null(get_dialog(window));
	g_assert_cmpint(gpsm_item_hsize(gpsm_grp_first(project)), ==,
			FRAMES + LENGTH);

	/* No active track at all */
	set_active(window, 0, FALSE);
	prepare_edit(window);
	g_assert_false(is_enabled(window, "wave.cut"));
	g_assert_false(is_enabled(window, "wave.copy"));
	g_assert_false(is_enabled(window, "wave.undo"));
	activate(window, "wave.paste");
	answer(window, "close");
	g_free(model);
}

static void test_enabled(GtkWindow *window)
{
	static const char *selection_actions[] = {
		"wave.cut", "wave.copy", "wave.delete", "wave.crop",
		"wave.export-selection", "wave.select-none",
		"wave.zoom-to-selection"
	};
	guint i;

	open_project(window);
	clipboard_empty();
	window = open_window(gpsm_grp_first(project));
	for (i = 0; i < G_N_ELEMENTS(selection_actions); i++) {
		g_assert_false(is_enabled(window, selection_actions[i]));
	}
	g_assert_false(is_enabled(window, "wave.paste"));
	g_assert_false(is_enabled(window, "wave.undo"));
	g_assert_false(is_enabled(window, "wave.redo"));
	g_assert_false(is_enabled(window, "wave.cancel"));

	activate(window, "wave.select-all");
	expect_selection(window, 0, FRAMES);
	for (i = 0; i < G_N_ELEMENTS(selection_actions); i++) {
		g_assert_true(is_enabled(window, selection_actions[i]));
	}
	activate(window, "wave.select-none");
	expect_selection(window, 0, 0);
	g_assert_false(is_enabled(window, "wave.cut"));

	/* Right after a change, the keyboard is not a step behind. */
	glame_wave_view_set_selection(get_view(window), START, LENGTH);
	settle();
	ui_press_key(GTK_WIDGET(window), GDK_KEY_k, GDK_CONTROL_MASK);
	g_assert_cmpint(gpsm_item_hsize(gpsm_grp_first(project)), ==,
			FRAMES - LENGTH);
	settle();
	ui_press_key(GTK_WIDGET(window), GDK_KEY_z, GDK_CONTROL_MASK);
	g_assert_cmpint(gpsm_item_hsize(gpsm_grp_first(project)), ==, FRAMES);
}

static void test_zoom(GtkWindow *window)
{
	GlameWaveView *view;
	GtkWidget *scrolled;
	double zoom;

	open_project(window);
	window = open_window(project);
	view = get_view(window);
	ui_save_png(window, "wave-window.png");
	zoom = glame_wave_view_get_zoom(view);
	activate(window, "wave.zoom-in");
	g_assert_cmpfloat(glame_wave_view_get_zoom(view), ==, zoom / 2);
	activate(window, "wave.zoom-in");
	activate(window, "wave.zoom-out");
	g_assert_cmpfloat(glame_wave_view_get_zoom(view), ==, zoom / 2);
	activate(window, "wave.view-all");
	g_assert_cmpfloat(glame_wave_view_get_zoom(view), ==, zoom);
	/* Before the scrolled window can use the keys */
	scrolled = get_child(window, GLAME_TYPE_WAVE_WINDOW, "scrolled");
	ui_press_key(scrolled, GDK_KEY_Page_Down, 0);
	g_assert_cmpfloat(glame_wave_view_get_zoom(view), ==, zoom / 2);
	ui_press_key(scrolled, GDK_KEY_Page_Up, 0);
	g_assert_cmpfloat(glame_wave_view_get_zoom(view), ==, zoom);

	glame_wave_view_set_selection(view, START, LENGTH);
	activate(window, "wave.zoom-to-selection");
	g_assert_cmpfloat_with_epsilon(glame_wave_view_get_zoom(view),
				       zoom * LENGTH / FRAMES, 1e-9);
	g_assert_cmpfloat_with_epsilon(glame_wave_view_to_sample(view, 0),
				       START, 1e-6);
	ui_save_png(window, "wave-window-selection.png");

	glame_wave_view_set_marker(view, 2500);
	activate(window, "wave.go-to-marker");
	g_assert_cmpfloat(glame_wave_view_to_x(view, 2500), >, 0);
	g_assert_cmpfloat(glame_wave_view_to_sample(view, 0), >, START);
	g_assert_cmpfloat(glame_wave_view_to_sample(view, 0), <, 2500);
}


/* Opening from the project tree.
 */

static void expect_problem(gpointer item, const char *start)
{
	AdwDialog *dialog;

	glame_wave_window_open(GTK_WIDGET(main_window), item);
	g_assert_null(find_wave_window());
	dialog = get_dialog(main_window);
	g_assert_true(ADW_IS_ALERT_DIALOG(dialog));
	if (!g_str_has_prefix(adw_alert_dialog_get_body(
				      ADW_ALERT_DIALOG(dialog)), start)) {
		g_error("Unexpected: %s", adw_alert_dialog_get_body(
				ADW_ALERT_DIALOG(dialog)));
	}
	answer(main_window, "close");
}

static void test_problems(GtkWindow *window)
{
	gpsm_grp_t *group;
	gpsm_item_t *track;

	open_project(window);
	expect_problem(gpsm_root(), "The group contains other groups.");
	group = gpsm_add_project("Empty");
	expect_problem(group, "The group has no tracks.");
	track = add_track(group, 0, 100);
	add_track(group, 1, 100);
	gpsm_swfile_set_samplerate((gpsm_swfile_t *)track, 8000);
	expect_problem(group, "The tracks have different sample rates.");
	gpsm_swfile_set_samplerate((gpsm_swfile_t *)track, RATE);
	gpsm_item_place(group, track, 10, 0);
	expect_problem(group, "The tracks do not start at the same time.");
	gpsm_item_place(group, track, 0, 0);
	gpsm_grp_append(group, (gpsm_item_t *)gpsm_swfile_link(
				(gpsm_swfile_t *)track));
	expect_problem(group, "Two of the tracks are links");
}

static void test_tree(GtkWindow *window)
{
	GtkWidget *tree;
	GtkColumnView *view;

	open_project(window);
	tree = get_child(window, GLAME_TYPE_WINDOW, "tree");
	view = get_child(tree, GLAME_TYPE_TREE, "view");
	gtk_selection_model_select_item(gtk_column_view_get_model(view), 0,
					TRUE);
	ui_press_key(tree, GDK_KEY_w, 0);
	window = find_wave_window();
	g_assert_cmpstr(gtk_window_get_title(window), ==, "Song");
	gtk_window_close(window);
	g_assert_null(find_wave_window());

	/* Double click or Enter */
	g_signal_emit_by_name(view, "activate", 0);
	window = find_wave_window();
	g_assert_cmpstr(gtk_window_get_title(window), ==, "Song");
	gtk_window_close(window);

	/* The main menu, see tree-actions.c for the context menu. */
	gtk_menu_button_popup(get_child(main_window, GLAME_TYPE_WINDOW,
					"menu_button"));
	gtk_widget_activate_action(GTK_WIDGET(main_window), "tree.edit", NULL);
	g_assert_nonnull(find_wave_window());
	gtk_menu_button_popdown(get_child(main_window, GLAME_TYPE_WINDOW,
					  "menu_button"));
}

static void test_context_menu(GtkWindow *window)
{
	GtkWidget *popup;

	open_project(window);
	window = open_window(project);
	ui_press_key(GTK_WIDGET(window), GDK_KEY_F10, GDK_SHIFT_MASK);
	popup = gtk_widget_get_last_child(get_child(
		window, GLAME_TYPE_WAVE_WINDOW, "content"));
	g_assert_true(GTK_IS_POPOVER_MENU(popup));
	ui_wait_until(is_mapped, popup);
	/* Again, while it is open */
	ui_press_key(GTK_WIDGET(window), GDK_KEY_Menu, 0);
}


/* Jobs.
 */

/* Runs until it is cancelled, and then until the test releases it. */
typedef struct {
	int cancelled, released;	/* atomic */
	gboolean freed;
} slow_t;

static gboolean run_slow(glame_task_t *task, gpointer data, GError **error)
{
	slow_t *slow = data;

	while (!glame_task_progress(0.5, task)) {
		g_usleep(1000);
	}
	g_atomic_int_set(&slow->cancelled, TRUE);
	while (!g_atomic_int_get(&slow->released)) {
		g_usleep(1000);
	}

	return FALSE;
}

static void free_slow(gpointer data)
{
	((slow_t *)data)->freed = TRUE;
}

static gboolean is_cancelled(gpointer data)
{
	return g_atomic_int_get(&((slow_t *)data)->cancelled);
}

static gboolean is_freed(gpointer data)
{
	return ((slow_t *)data)->freed;
}

static void run_job(gpointer window, slow_t *slow)
{
	*slow = (slow_t){ 0 };
	glame_wave_window_run(window, glame_job_new(run_slow, slow,
						    free_slow),
			      GLAME_RUN_EDIT);
}

static void expect_edits(GtkWindow *window, gboolean enabled)
{
	static const char *actions[] = {
		"wave.cut", "wave.paste", "wave.replace", "wave.mix",
		"wave.delete", "wave.crop", "wave.undo"
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(actions); i++) {
		g_test_message("%s", actions[i]);
		g_assert_cmpint(is_enabled(window, actions[i]), ==, enabled);
	}
}

static gboolean shows_half(gpointer window)
{
	return gtk_progress_bar_get_fraction(
		get_child(window, GLAME_TYPE_WAVE_WINDOW, "progress")) == 0.5;
}

static void test_job(GtkWindow *window)
{
	GtkWindow *other_window;
	AdwToolbarView *view;
	gpsm_grp_t *other;
	slow_t slow;
	int i;

	open_project(window);
	other = gpsm_add_project("Other");
	add_track(other, 0, FRAMES);
	other_window = open_window(other);
	windows[0] = open_window(project);
	/* Only one of the tracks */
	windows[1] = open_window(gpsm_grp_first(project));
	/* One undo step for each of them */
	for (i = 0; i < 2; i++) {
		prepare_edit(windows[i]);
		activate(windows[i], "wave.copy");
		activate(windows[i], "wave.paste");
		activate(windows[i], "wave.paste");
	}
	prepare_edit(windows[0]);
	prepare_edit(windows[1]);

	run_job(windows[1], &slow);
	expect_edits(windows[1], FALSE);
	expect_edits(windows[0], FALSE);
	g_assert_true(is_enabled(windows[0], "wave.copy"));
	g_assert_true(is_enabled(other_window, "wave.paste"));
	view = get_child(windows[0], GLAME_TYPE_WAVE_WINDOW, "toolbar_view");
	g_assert_true(adw_toolbar_view_get_reveal_bottom_bars(view));
	ui_wait_until(shows_half, windows[0]);
	ui_save_png(windows[0], "wave-window-job.png");

	/* It ends later than the window. */
	gtk_window_close(windows[1]);
	ui_wait_until(is_cancelled, &slow);
	g_assert_false(can_edit(windows[0]));
	g_atomic_int_set(&slow.released, TRUE);
	ui_wait_until(is_freed, &slow);
	g_assert_true(can_edit(windows[0]));
	g_assert_false(is_enabled(windows[0], "wave.cancel"));
	g_assert_false(adw_toolbar_view_get_reveal_bottom_bars(view));

	/* The button cancels it. */
	run_job(windows[0], &slow);
	g_assert_false(can_edit(windows[0]));
	g_atomic_int_set(&slow.released, TRUE);
	g_signal_emit_by_name(find_button(GTK_WIDGET(windows[0]),
					  "wave.cancel"), "clicked");
	ui_wait_until(is_freed, &slow);
	g_assert_true(can_edit(windows[0]));
}

/* The application ends only after the job. */
static slow_t last_job;

static gboolean release_job(gpointer data)
{
	g_atomic_int_set(&last_job.released, TRUE);

	return G_SOURCE_REMOVE;
}

static void test_quit_during_job(GtkWindow *window)
{
	open_project(window);
	run_job(open_window(project), &last_job);
	g_timeout_add(100, release_job, NULL);
}

static void test_job_was_freed(GtkWindow *window)
{
	g_assert_true(last_job.freed);
}

/* The window closes while the mix runs, or just after that. */
static void test_close_during_mix(GtkWindow *window)
{
	const long frames = 4000000;
	gpsm_item_t *track;
	SAMPLE sample;
	swfd_t fd;
	int i;

	open_project(window);
	track = add_track(gpsm_add_project("Long"), 0, frames);
	clipboard_copy(track, 0, frames);
	for (i = 0; i < 5; i++) {
		window = open_window(track);
		activate(window, "wave.mix");
		if (i % 2) {
			g_usleep(20000);
		}
		gtk_window_close(window);
		g_assert_null(find_wave_window());
		window = open_window(track);
		ui_wait_until(can_edit, window);
		g_assert_false(is_enabled(window, "wave.undo"));
		gtk_window_close(window);
	}
	fd = sw_open(gpsm_swfile_filename(track), O_RDONLY);
	sw_read(fd, &sample, sizeof(sample));
	sw_close(fd);
	g_assert_cmpfloat(sample, ==, sample_at(0, 0));
}


/* A wave that is not in the project tree.
 */

static GtkWindow *open_temporary(void)
{
	gpsm_grp_t *group = gpsm_newgrp("File");
	GtkWindow *window;

	add_track(group, 0, FRAMES);
	window = open_window(group);
	gpsm_item_destroy((gpsm_item_t *)group);
	glame_wave_view_set_selection(get_view(window), START, LENGTH);

	return window;
}

static gboolean has_no_dialog(gpointer window)
{
	return !get_dialog(window);
}

/* Does what Enter does in the dialog, and waits until that was handled. */
static void press_enter(gpointer window)
{
	AdwDialog *dialog = get_dialog(window);

	g_object_add_weak_pointer(G_OBJECT(dialog), (gpointer *)&dialog);
	g_assert_true(gtk_widget_activate(gtk_window_get_focus(window)));
	ui_wait_until(is_finalized, &dialog);
}

static void test_unsaved(GtkWindow *window)
{
	GtkWindow *temporary;
	char *path = g_build_filename(g_get_home_dir(), "file.wav", NULL);

	open_project(window);

	/* Nothing to lose */
	temporary = open_temporary();
	gtk_window_close(temporary);
	g_assert_null(find_wave_window());
	window = open_window(project);
	prepare_edit(window);
	activate(window, "wave.delete");
	gtk_window_close(window);
	g_assert_null(find_wave_window());

	temporary = open_temporary();
	activate(temporary, "wave.delete");
	gtk_window_close(temporary);
	ui_save_png(temporary, "wave-window-discard.png");
	press_enter(temporary);
	g_assert_true(find_wave_window() == temporary);
	/* The main window asks, too, and closes no other window before. */
	window = open_window(project);
	gtk_window_close(main_window);
	g_assert_true(gtk_widget_get_visible(GTK_WIDGET(main_window)));
	g_assert_nonnull(get_dialog(temporary));
	answer(temporary, "cancel");
	g_assert_true(find_wave_window() != NULL);

	/* Only the dialog of the main window closes. */
	gtk_widget_activate_action(GTK_WIDGET(main_window), "win.preferences",
				   NULL);
	gtk_window_close(main_window);
	ui_wait_until(has_no_dialog, main_window);
	g_assert_null(get_dialog(temporary));
	g_assert_true(find_wave_window() == window);
	gtk_window_close(window);

	/* A selection is not everything. */
	activate(temporary, "wave.select-all");
	activate(temporary, "wave.export-selection");
	glame_export_run(GLAME_EXPORT(get_dialog(temporary)), path);
	ui_wait_until(has_no_dialog, temporary);
	gtk_window_close(temporary);
	answer(temporary, "cancel");
	activate(temporary, "wave.export");
	glame_export_run(GLAME_EXPORT(get_dialog(temporary)), path);
	ui_wait_until(has_no_dialog, temporary);
	gtk_window_close(temporary);
	g_assert_null(find_wave_window());

	/* Its tracks leave the project tree while the window is open. */
	temporary = open_window(project);
	prepare_edit(temporary);
	activate(temporary, "wave.delete");
	gpsm_item_destroy((gpsm_item_t *)project);
	gtk_window_close(temporary);
	answer(temporary, "discard");
	g_assert_null(find_wave_window());

	g_free(path);
}

/* Closing the window asks. It stays open. */
static void expect_modified(GtkWindow *window)
{
	gtk_window_close(window);
	answer(window, "cancel");
}

static void export_wave(GtkWindow *window)
{
	char *path = g_build_filename(g_get_home_dir(), "wave.wav", NULL);

	activate(window, "wave.export");
	glame_export_run(GLAME_EXPORT(get_dialog(window)), path);
	g_free(path);
}

/* Every window with the wave knows that it has changed since the export. */
static void test_unsaved_changes(GtkWindow *window)
{
	static const char *actions[] = {
		"wave.delete", "wave.undo", "wave.redo", "wave.mix"
	};
	gpsm_grp_t *group;
	guint i, j;

	open_project(window);
	clipboard_copy(gpsm_grp_first(project), CLIP_START, CLIP_FRAMES);
	group = gpsm_newgrp("File");
	add_track(group, 0, FRAMES);
	for (i = 0; i < G_N_ELEMENTS(windows); i++) {
		windows[i] = open_window(group);
	}
	gpsm_item_destroy((gpsm_item_t *)group);

	for (i = 0; i < G_N_ELEMENTS(actions); i++) {
		g_test_message("%s", actions[i]);
		prepare_edit(windows[0]);
		activate(windows[0], actions[i]);
		ui_wait_until(can_edit, windows[0]);
		for (j = 0; j < G_N_ELEMENTS(windows); j++) {
			expect_modified(windows[j]);
			export_wave(windows[j]);
			ui_wait_until(has_no_dialog, windows[j]);
		}
	}

	/* The file does not have what changes during the export. */
	prepare_edit(windows[1]);
	g_assert_true(is_enabled(windows[1], "wave.delete"));
	export_wave(windows[0]);
	gtk_widget_activate_action(GTK_WIDGET(windows[1]), "wave.delete", NULL);
	g_assert_nonnull(get_dialog(windows[0]));
	ui_wait_until(has_no_dialog, windows[0]);
	expect_modified(windows[0]);

	/* The mix has not changed the wave yet. */
	export_wave(windows[0]);
	ui_wait_until(has_no_dialog, windows[0]);
	activate(windows[0], "wave.mix");
	expect_modified(windows[0]);
	for (i = 0; i < G_N_ELEMENTS(windows); i++) {
		gtk_window_close(windows[i]);
		answer(windows[i], "discard");
	}
	g_assert_null(find_wave_window());
}

/* Types (quit) in the console. */
static void enter_quit(void)
{
	GListModel *toplevels = gtk_window_get_toplevels();
	gpointer console = NULL;
	GtkWidget *entry;
	guint i;

	for (i = 0; !GLAME_IS_CONSOLE(console); i++) {
		console = g_list_model_get_item(toplevels, i);
		g_assert_nonnull(console);
		g_object_unref(console);
	}
	entry = get_child(console, GLAME_TYPE_CONSOLE, "entry");
	gtk_editable_set_text(GTK_EDITABLE(entry), "(quit)");
	g_signal_emit_by_name(entry, "activate");
}

static void test_console_quit(GtkWindow *window)
{
	GtkWindow *temporary;
	AdwDialog *question;

	open_project(window);
	temporary = open_temporary();
	activate(temporary, "wave.delete");
	enter_quit();
	question = get_dialog(temporary);
	g_assert_nonnull(question);

	/* It stays if the user tries again, in any way. */
	enter_quit();
	gtk_window_close(window);
	g_assert_true(get_dialog(temporary) == question);
	answer(temporary, "discard");
	g_assert_null(find_wave_window());

	/* Nothing to lose. For run_body(), which closes the window again. */
	open_temporary();
	g_object_ref(window);
	enter_quit();
	g_assert_null(gtk_application_get_windows(
		GTK_APPLICATION(g_application_get_default())));
}

static GtkWindow *find_chooser(void)
{
	GListModel *toplevels = gtk_window_get_toplevels();
	GtkWindow *chooser = NULL;
	guint i;

	for (i = 0; i < g_list_model_get_n_items(toplevels); i++) {
		GtkWindow *window = g_list_model_get_item(toplevels, i);

		if (gtk_window_get_transient_for(window) == main_window) {
			chooser = window;
		}
		g_object_unref(window);
	}

	return chooser;
}

static gboolean has_no_chooser(gpointer data)
{
	return !find_chooser();
}

static void edit_file(void)
{
	gtk_widget_activate_action(GTK_WIDGET(main_window), "win.edit-file",
				   NULL);
	gtk_window_close(find_chooser());
	ui_wait_until(has_no_chooser, NULL);
	settle();
}

static gboolean can_import(gpointer button)
{
	return gtk_widget_get_sensitive(button);
}

static void test_edit_file(GtkWindow *window)
{
	char *path = g_build_filename(g_get_home_dir(), "edit.wav", NULL);
	AdwDialog *dialog;
	GtkWidget *button;

	open_project(window);
	window = open_window(project);
	activate(window, "wave.export");
	glame_export_run(GLAME_EXPORT(get_dialog(window)), path);
	ui_wait_until(has_no_dialog, window);
	gtk_window_close(window);

	edit_file();
	g_assert_null(get_dialog(main_window));

	chosen_file = g_file_new_for_path(path);
	edit_file();
	dialog = get_dialog(main_window);
	button = get_child(dialog, GLAME_TYPE_IMPORT, "import_button");
	ui_wait_until(can_import, button);
	adw_dialog_close(dialog);
	ui_wait_until(has_no_dialog, main_window);
	settle();
	g_assert_null(find_wave_window());

	edit_file();
	dialog = get_dialog(main_window);
	button = get_child(dialog, GLAME_TYPE_IMPORT, "import_button");
	ui_wait_until(can_import, button);
	g_signal_emit_by_name(button, "clicked");
	ui_wait_until(has_no_dialog, main_window);
	settle();
	window = find_wave_window();
	g_assert_cmpstr(gtk_window_get_title(window), ==, "edit.wav");
	/* Only the project of the test */
	g_assert_cmpint(gpsm_grp_nritems(gpsm_root()), ==, 1);
	activate(window, "wave.select-all");
	expect_selection(window, 0, FRAMES);
	activate(window, "wave.delete");
	gtk_window_close(window);
	answer(window, "discard");
	g_assert_null(find_wave_window());

	g_clear_object(&chosen_file);
	g_free(path);
}

static void test_record_wave(GtkWindow *window)
{
	open_project(window);
	gtk_widget_activate_action(GTK_WIDGET(window), "win.record-wave", NULL);
	window = find_wave_window();
	g_assert_cmpstr(gtk_window_get_title(window), ==, "New wave");
	g_assert_cmpint(gpsm_grp_nritems(gpsm_root()), ==, 1);
	gtk_window_close(window);
	g_assert_null(find_wave_window());

	gtk_widget_activate_action(GTK_WIDGET(main_window), "win.record-wave",
				   NULL);
	window = find_wave_window();
	activate(window, "wave.zoom-in");
	activate(window, "wave.view-all");
	activate(window, "wave.paste");
	expect_selection(window, 0, CLIP_FRAMES);
	ui_save_png(window, "wave-window-new.png");
	gtk_window_close(window);
	answer(window, "discard");
	g_assert_null(find_wave_window());
}

void add_tests(void)
{
	ui_add_test("/wave-window/edit-file", test_edit_file);
	ui_add_test("/wave-window/record-wave", test_record_wave);
	ui_add_test("/wave-window/edits", test_edits);
	ui_add_test("/wave-window/active-tracks", test_active_tracks);
	ui_add_test("/wave-window/enabled", test_enabled);
	ui_add_test("/wave-window/zoom", test_zoom);
	ui_add_test("/wave-window/problems", test_problems);
	ui_add_test("/wave-window/tree", test_tree);
	ui_add_test("/wave-window/context-menu", test_context_menu);
	ui_add_test("/wave-window/job", test_job);
	ui_add_test("/wave-window/quit-during-job", test_quit_during_job);
	ui_add_test("/wave-window/job-was-freed", test_job_was_freed);
	ui_add_test("/wave-window/close-during-mix", test_close_during_mix);
	ui_add_test("/wave-window/unsaved", test_unsaved);
	ui_add_test("/wave-window/unsaved-changes", test_unsaved_changes);
	ui_add_test("/wave-window/console-quit", test_console_quit);
}
