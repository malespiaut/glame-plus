/*
 * glame_swapfile_page.c - from the start of GLAME to an open project
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <errno.h>
#include <glib/gi18n.h>
#include "glame_job.h"
#include "glame_swapfile_page.h"
#include "glconfig.h"
#include "gpsm.h"
#include "swapfile.h"

#define SWAPFILE_NAME ".glameswap"

typedef enum {
	OPERATION_OPEN,
	OPERATION_CREATE,	/* or open what is there already */
	OPERATION_REPAIR
} operation_t;

/* In the order on the page. The first visible one gets the focus. */
typedef enum {
	BUTTON_CONTINUE,
	BUTTON_REPAIR,
	BUTTON_RETRY,
	BUTTON_CREATE,
	BUTTON_CHOOSE,
	NR_BUTTONS
} button_t;

struct _GlameSwapfilePage {
	AdwBin parent_instance;

	AdwStatusPage *status_page;
	GtkWidget *spinner;
	AdwActionRow *location;
	GtkWidget *browse;
	GtkWidget *buttons[NR_BUTTONS];

	glame_swapfile_state_t state;
	operation_t operation;	/* the last one, for "Try Again" */
	char *path;
	GlameJob *job;		/* while opening */
};

G_DEFINE_FINAL_TYPE(GlameSwapfilePage, glame_swapfile_page, ADW_TYPE_BIN)

static guint state_changed_signal;

static const struct {
	const char *icon;
	const char *title;
	const char *description;
	int buttons;
} state_info[] = {
	[GLAME_SWAPFILE_WELCOME] = {
		"audio-x-generic-symbolic",
		N_("Welcome to GLAME"),
		N_("GLAME keeps all your audio in one folder, the swapfile. "
		   "Choose a place with plenty of free space."),
		1 << BUTTON_CONTINUE },
	[GLAME_SWAPFILE_CHOOSE] = {
		"folder-symbolic",
		N_("Choose Another Place"),
		N_("If there is a swapfile in the folder that you choose, "
		   "GLAME opens it. Otherwise it creates one."),
		1 << BUTTON_CONTINUE },
	[GLAME_SWAPFILE_OPENING] = {
		NULL, N_("Opening the Swapfile"), NULL, 0 },
	[GLAME_SWAPFILE_OPEN] = {
		NULL, NULL, NULL, 0 },
	[GLAME_SWAPFILE_MISSING] = {
		"folder-symbolic",
		N_("Swapfile Not Found"),
		N_("It may have been moved or deleted, or its disk is not "
		   "connected."),
		1 << BUTTON_RETRY | 1 << BUTTON_CREATE | 1 << BUTTON_CHOOSE },
	[GLAME_SWAPFILE_NOT_ONE] = {
		"dialog-warning-symbolic",
		N_("Not a Swapfile"),
		N_("There is something else in this place, or parts of the "
		   "swapfile are missing. GLAME did not change it."),
		1 << BUTTON_CHOOSE },
	[GLAME_SWAPFILE_IN_USE] = {
		"changes-prevent-symbolic",
		N_("Swapfile in Use"),
		N_("Another GLAME uses this swapfile. Close it, then try "
		   "again. If there is none, delete the file .lock in the "
		   "swapfile."),
		1 << BUTTON_RETRY | 1 << BUTTON_CHOOSE },
	[GLAME_SWAPFILE_DAMAGED] = {
		"dialog-warning-symbolic",
		N_("Swapfile Needs Repair"),
		N_("GLAME did not close it the last time, or it is damaged. "
		   "Repairing removes what cannot be read. To be safe, copy "
		   "the swapfile first."),
		1 << BUTTON_REPAIR | 1 << BUTTON_CHOOSE },
	[GLAME_SWAPFILE_NO_PERMISSION] = {
		"changes-prevent-symbolic",
		N_("No Permission"),
		N_("You may not read and write everything in this place."),
		1 << BUTTON_RETRY | 1 << BUTTON_CHOOSE },
	[GLAME_SWAPFILE_DISK_FULL] = {
		"drive-harddisk-symbolic",
		N_("Disk Full"),
		N_("Free some space, then try again."),
		1 << BUTTON_RETRY | 1 << BUTTON_CHOOSE },
	[GLAME_SWAPFILE_FAILED] = {
		"dialog-error-symbolic",
		N_("Cannot Open the Swapfile"),
		NULL,	/* the error of the system */
		1 << BUTTON_RETRY | 1 << BUTTON_CHOOSE },
};

static void set_state(GlameSwapfilePage *self, glame_swapfile_state_t state)
{
	const char *description = state_info[state].description;
	gboolean focused = FALSE;
	int i;

	self->state = state;
	adw_status_page_set_icon_name(self->status_page,
				      state_info[state].icon);
	adw_status_page_set_title(self->status_page,
				  _(state_info[state].title));
	adw_status_page_set_description(self->status_page,
					description ? _(description) : NULL);
	gtk_widget_set_visible(self->spinner,
			       state == GLAME_SWAPFILE_OPENING);
	gtk_widget_set_visible(self->browse,
			       state == GLAME_SWAPFILE_WELCOME
			       || state == GLAME_SWAPFILE_CHOOSE);

	for (i = 0; i < NR_BUTTONS; i++) {
		gboolean visible = (state_info[state].buttons >> i) & 1;

		gtk_widget_set_visible(self->buttons[i], visible);
		if (visible && !focused) {
			gtk_widget_grab_focus(self->buttons[i]);
			focused = TRUE;
		}
	}

	g_signal_emit(self, state_changed_signal, 0);
}

static void set_path(GlameSwapfilePage *self, char *path)
{
	char *name = g_filename_display_name(path);

	g_free(self->path);
	self->path = path;
	adw_action_row_set_subtitle(self->location, name);
	g_free(name);
}

static glame_swapfile_state_t state_for_error(int error)
{
	switch (error) {
	case 0:
		return GLAME_SWAPFILE_OPEN;
	case ENOENT:
		return GLAME_SWAPFILE_MISSING;
	case ENOTDIR:
		return GLAME_SWAPFILE_NOT_ONE;
	case EBUSY:
		return GLAME_SWAPFILE_IN_USE;
	case EUCLEAN:
		return GLAME_SWAPFILE_DAMAGED;
	case EACCES:
	case EPERM:
	case EROFS:
		return GLAME_SWAPFILE_NO_PERMISSION;
	case ENOSPC:
	case EDQUOT:
		return GLAME_SWAPFILE_DISK_FULL;
	default:
		return GLAME_SWAPFILE_FAILED;
	}
}


/* Operations on the swapfile can take long.
 */

typedef struct {
	operation_t operation;
	char *path;
	long maxundo;
} request_t;

static void free_request(gpointer data)
{
	request_t *request = data;

	g_free(request->path);
	g_free(request);
}

/* Returns 0 or what is in errno. */
static int run_request(const request_t *request)
{
	gpsm_repair_t repair = GPSM_NO_REPAIR;

	/* The configuration could not store this name. */
	if (!g_utf8_validate(request->path, -1, NULL)) {
		return EILSEQ;
	}
	if (request->operation == OPERATION_CREATE
	    && swapfile_creat(request->path, 0) == -1 && errno != EEXIST) {
		return errno;
	}
	if (request->operation == OPERATION_REPAIR) {
		repair = GPSM_REPAIR;
	}

	return gpsm_open(request->path, request->maxundo, repair) == -1
		? errno : 0;
}

/* In the thread of the job. The code of the error is what was in errno. */
static gboolean job_func(glame_task_t *task, gpointer data, GError **error)
{
	int err = run_request(data);

	if (err == 0) {
		return TRUE;
	}
	g_set_error_literal(error, g_quark_from_static_string("glame-errno"),
			    err, g_strerror(err));

	return FALSE;
}

/* If a fatal error ended the last GLAME, says so below the description. */
static void add_panic_reason(GlameSwapfilePage *self)
{
	int error;
	char *reason = swapfile_panic_reason(self->path, &error);
	char *valid, *text, *description;

	if (!reason) {
		return;
	}
	valid = g_utf8_make_valid(reason, -1);
	/* Not every fatal error comes from the system. */
	text = error ? g_strdup_printf("%s (%s)", valid, g_strerror(error))
		: g_strdup(valid);
	description = g_markup_printf_escaped("%s\n\n%s\n%s",
		adw_status_page_get_description(self->status_page),
		_("The last GLAME ended because of this error:"), text);
	adw_status_page_set_description(self->status_page, description);
	g_free(description);
	g_free(text);
	g_free(valid);
	free(reason);
}

static void job_finished(GlameSwapfilePage *self, GlameJob *job)
{
	const GError *error = glame_job_get_error(job);

	/* The other operations can be at a new place. */
	if (!error && self->operation != OPERATION_OPEN) {
		glame_config_set_string("swapfile/defaultpath", self->path);
		glame_config_sync();
	}

	/* The window may go away when it hears of the new state. */
	g_object_ref(self);
	g_clear_object(&self->job);
	set_state(self, state_for_error(error ? error->code : 0));
	if (self->state == GLAME_SWAPFILE_FAILED) {
		adw_status_page_set_description(self->status_page,
						error->message);
	}
	if (error) {
		add_panic_reason(self);
	}
	g_object_unref(self);
}

static void start_job(GlameSwapfilePage *self, operation_t operation)
{
	request_t *request;

	if (self->state == GLAME_SWAPFILE_OPENING) {
		return;
	}
	self->operation = operation;
	set_state(self, GLAME_SWAPFILE_OPENING);

	request = g_new0(request_t, 1);
	request->operation = operation;
	request->path = g_strdup(self->path);
	request->maxundo = glame_config_get_long_with_default(
		"swapfile/maxundo", 5);

	self->job = glame_job_new(job_func, request, free_request);
	g_signal_connect_object(self->job, "finished",
				G_CALLBACK(job_finished), self,
				G_CONNECT_SWAPPED);
}


/* Actions.
 */

static void create_action(GtkWidget *widget, const char *name,
			  GVariant *parameter)
{
	start_job(GLAME_SWAPFILE_PAGE(widget), OPERATION_CREATE);
}

static void repair_action(GtkWidget *widget, const char *name,
			  GVariant *parameter)
{
	start_job(GLAME_SWAPFILE_PAGE(widget), OPERATION_REPAIR);
}

static void retry_action(GtkWidget *widget, const char *name,
			 GVariant *parameter)
{
	GlameSwapfilePage *self = GLAME_SWAPFILE_PAGE(widget);

	start_job(self, self->operation);
}

static void choose_action(GtkWidget *widget, const char *name,
			  GVariant *parameter)
{
	set_state(GLAME_SWAPFILE_PAGE(widget), GLAME_SWAPFILE_CHOOSE);
}

static void folder_selected(GObject *dialog, GAsyncResult *result,
			    gpointer data)
{
	GlameSwapfilePage *self = data;
	GFile *file;
	char *folder = NULL;

	file = gtk_file_dialog_select_folder_finish(GTK_FILE_DIALOG(dialog),
						    result, NULL);
	if (file) {
		folder = g_file_get_path(file);
		g_object_unref(file);
	}
	if (folder) {
		glame_swapfile_page_select(self, folder);
	}
	g_free(folder);
	g_object_unref(self);
}

static void browse_action(GtkWidget *widget, const char *name,
			  GVariant *parameter)
{
	GtkFileDialog *dialog = gtk_file_dialog_new();

	gtk_file_dialog_set_title(dialog, _("Folder for the Swapfile"));
	gtk_file_dialog_select_folder(dialog,
				      GTK_WINDOW(gtk_widget_get_root(widget)),
				      NULL, folder_selected,
				      g_object_ref(widget));
	g_object_unref(dialog);
}

glame_swapfile_state_t glame_swapfile_page_state(GlameSwapfilePage *self)
{
	return self->state;
}

void glame_swapfile_page_select(GlameSwapfilePage *self, const char *folder)
{
	set_path(self, glame_swapfile_in_folder(folder));
}

char *glame_swapfile_in_folder(const char *folder)
{
	char *data = g_build_filename(folder, "clusters.data", NULL);
	gboolean is_swapfile = g_file_test(data, G_FILE_TEST_IS_DIR);

	g_free(data);

	return is_swapfile ? g_strdup(folder)
		: g_build_filename(folder, SWAPFILE_NAME, NULL);
}

const char *glame_swapfile_error_text(int error)
{
	return _(state_info[state_for_error(error)].title);
}

static void glame_swapfile_page_finalize(GObject *object)
{
	GlameSwapfilePage *self = GLAME_SWAPFILE_PAGE(object);

	g_clear_object(&self->job);
	g_free(self->path);

	G_OBJECT_CLASS(glame_swapfile_page_parent_class)->finalize(object);
}

static void glame_swapfile_page_class_init(GlameSwapfilePageClass *class)
{
	static const char *button_names[NR_BUTTONS] = {
		[BUTTON_CONTINUE] = "continue_button",
		[BUTTON_REPAIR] = "repair_button",
		[BUTTON_RETRY] = "retry_button",
		[BUTTON_CREATE] = "create_button",
		[BUTTON_CHOOSE] = "choose_button",
	};
	GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(class);
	int i;

	G_OBJECT_CLASS(class)->finalize = glame_swapfile_page_finalize;

	state_changed_signal = g_signal_new("state-changed",
		G_TYPE_FROM_CLASS(class), G_SIGNAL_RUN_LAST, 0, NULL, NULL,
		NULL, G_TYPE_NONE, 0);

	gtk_widget_class_set_template_from_resource(widget_class,
		"/io/github/malespiaut/Glame/glame_swapfile_page.ui");
	gtk_widget_class_bind_template_child(widget_class, GlameSwapfilePage,
					     status_page);
	gtk_widget_class_bind_template_child(widget_class, GlameSwapfilePage,
					     spinner);
	gtk_widget_class_bind_template_child(widget_class, GlameSwapfilePage,
					     location);
	gtk_widget_class_bind_template_child(widget_class, GlameSwapfilePage,
					     browse);
	for (i = 0; i < NR_BUTTONS; i++) {
		gtk_widget_class_bind_template_child_full(widget_class,
			button_names[i], FALSE,
			G_STRUCT_OFFSET(GlameSwapfilePage, buttons[i]));
	}

	gtk_widget_class_install_action(widget_class, "swapfile.create", NULL,
					create_action);
	gtk_widget_class_install_action(widget_class, "swapfile.repair", NULL,
					repair_action);
	gtk_widget_class_install_action(widget_class, "swapfile.retry", NULL,
					retry_action);
	gtk_widget_class_install_action(widget_class, "swapfile.choose", NULL,
					choose_action);
	gtk_widget_class_install_action(widget_class, "swapfile.browse", NULL,
					browse_action);
}

static void glame_swapfile_page_init(GlameSwapfilePage *self)
{
	char *path;

	gtk_widget_init_template(GTK_WIDGET(self));

	if (glame_config_get_string("swapfile/defaultpath", &path) == -1) {
		glame_swapfile_page_select(self, g_get_home_dir());
		set_state(self, GLAME_SWAPFILE_WELCOME);
		return;
	}
	set_path(self, g_strdup(path));
	free(path);
	start_job(self, OPERATION_OPEN);
}
