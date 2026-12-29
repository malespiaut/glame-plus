/*
 * glame_job.c - long work outside the main thread
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "glame_job.h"

#define TICK_MILLISECONDS 50

struct _GlameJob {
	GObject parent_instance;

	glame_task_t *task;	/* NULL once the work has ended */
	double fraction;
	GError *error;
};

/* Lives until the work has ended, even if the job is dropped before. */
struct glame_task {
	/* Only for the main thread */
	GlameJob *job;		/* NULL once dropped */
	GApplication *app;
	guint tick;
	glame_job_position_t *position;
	GDestroyNotify destroy;

	/* Set before the thread starts */
	glame_job_func_t *func;
	gpointer data;
	filter_t *net;
	int bufsize;

	/* Set by the thread, for the main thread when the work has ended */
	GError *error;

	GMutex lock;		/* protects what follows */
	gboolean cancelled;
	double fraction;
	filter_launchcontext_t *context;	/* while the network runs */
};

enum {
	PROP_0,
	PROP_FRACTION,
	PROP_RUNNING,
	PROP_ERROR,
	N_PROPS
};

static GParamSpec *props[N_PROPS];
static guint finished_signal;

G_DEFINE_FINAL_TYPE(GlameJob, glame_job, G_TYPE_OBJECT)


/*
 * In the thread of the task
 */

static gboolean is_cancelled(glame_task_t *task)
{
	gboolean cancelled;

	g_mutex_lock(&task->lock);
	cancelled = task->cancelled;
	g_mutex_unlock(&task->lock);

	return cancelled;
}

int glame_task_progress(double fraction, void *data)
{
	glame_task_t *task = data;
	int cancelled;

	g_mutex_lock(&task->lock);
	task->fraction = fraction;
	cancelled = task->cancelled;
	g_mutex_unlock(&task->lock);

	return cancelled;
}

/* A filter may be a network itself. */
static void append_errors(GString *errors, filter_t *net)
{
	filter_t *node;

	filter_foreach_node(net, node) {
		if (FILTER_IS_NETWORK(node)) {
			append_errors(errors, node);
		} else if (filter_has_error(node)) {
			g_string_append_printf(errors, "%s%s: %s",
				errors->len > 0 ? "\n" : "", filter_name(node),
				filter_errstr(node) ? filter_errstr(node)
						    : "unknown error");
		}
	}
}

/* Runs the network and waits for its end. Returns 0 on success. */
static int run_context(glame_task_t *task)
{
	filter_launchcontext_t *context;
	int res;

	if (!(context = filter_launch(task->net, task->bufsize))) {
		return -1;
	}

	g_mutex_lock(&task->lock);
	task->context = context;
	if (task->cancelled) {
		filter_cancel(context);
	}
	g_mutex_unlock(&task->lock);

	if ((res = filter_start(context)) == 0) {
		res = filter_wait(context);
	}

	g_mutex_lock(&task->lock);
	task->context = NULL;
	g_mutex_unlock(&task->lock);
	filter_launchcontext_unref(&context);

	return res;
}

static gboolean run_network(glame_task_t *task, gpointer data, GError **error)
{
	GString *errors;
	int res = run_context(task);

	if (is_cancelled(task)) {
		return FALSE;
	}
	if (res == 0) {
		return TRUE;
	}

	errors = g_string_new(NULL);
	append_errors(errors, task->net);
	g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
			    errors->len > 0 ? errors->str
					    : "The network cannot be started");
	g_string_free(errors, TRUE);

	return FALSE;
}

static gboolean finish_task(gpointer data);

static gpointer run_task(gpointer data)
{
	glame_task_t *task = data;

	if (!task->func(task, task->data, &task->error)) {
		if (is_cancelled(task)) {
			g_clear_error(&task->error);
			g_set_error_literal(&task->error, G_IO_ERROR,
					    G_IO_ERROR_CANCELLED, "Cancelled");
		} else if (!task->error) {
			g_set_error_literal(&task->error, G_IO_ERROR,
					    G_IO_ERROR_FAILED, "Unknown error");
		}
	}

	/* The priority of glame_forward.c, to come after its signals. */
	g_idle_add_full(G_PRIORITY_DEFAULT, finish_task, task, NULL);

	return NULL;
}


/*
 * In the main thread
 */

static void set_fraction(GlameJob *job, double fraction)
{
	fraction = CLAMP(fraction, 0.0, 1.0);
	if (fraction == job->fraction) {
		return;
	}
	job->fraction = fraction;
	g_object_notify_by_pspec(G_OBJECT(job), props[PROP_FRACTION]);
}

static gboolean update_fraction(gpointer data)
{
	glame_task_t *task = data;
	double fraction;

	if (task->position) {
		fraction = task->position(task->data);
	} else {
		g_mutex_lock(&task->lock);
		fraction = task->fraction;
		g_mutex_unlock(&task->lock);
	}
	set_fraction(task->job, fraction);

	return G_SOURCE_CONTINUE;
}

static void finish_job(GlameJob *job, GError *error)
{
	/* A handler may drop the job. */
	g_object_ref(job);

	g_object_freeze_notify(G_OBJECT(job));
	job->task = NULL;
	g_object_notify_by_pspec(G_OBJECT(job), props[PROP_RUNNING]);
	if (error) {
		job->error = error;
		g_object_notify_by_pspec(G_OBJECT(job), props[PROP_ERROR]);
	} else {
		set_fraction(job, 1.0);
	}
	g_object_thaw_notify(G_OBJECT(job));
	g_signal_emit(job, finished_signal, 0);

	g_object_unref(job);
}

static gboolean finish_task(gpointer data)
{
	glame_task_t *task = data;

	g_clear_handle_id(&task->tick, g_source_remove);
	if (task->job) {
		finish_job(task->job, g_steal_pointer(&task->error));
	}
	if (task->destroy) {
		task->destroy(task->data);
	}
	if (task->app) {
		g_application_release(task->app);
		g_object_unref(task->app);
	}

	g_clear_error(&task->error);
	g_mutex_clear(&task->lock);
	g_free(task);

	return G_SOURCE_REMOVE;
}

static GlameJob *start_task(glame_task_t *task)
{
	GlameJob *job = g_object_new(GLAME_TYPE_JOB, NULL);

	job->task = task;
	task->job = job;
	g_mutex_init(&task->lock);

	/* Leaving the main loop would pull the project from under the thread. */
	if ((task->app = g_application_get_default())) {
		g_object_ref(task->app);
		g_application_hold(task->app);
	}
	task->tick = g_timeout_add(TICK_MILLISECONDS, update_fraction, task);
	g_thread_unref(g_thread_new("glame-job", run_task, task));

	return job;
}

GlameJob *glame_job_new(glame_job_func_t *func, gpointer data,
			GDestroyNotify destroy)
{
	glame_task_t *task = g_new0(glame_task_t, 1);

	task->func = func;
	task->data = data;
	task->destroy = destroy;

	return start_task(task);
}

GlameJob *glame_job_new_network(filter_t *net, int bufsize,
				glame_job_position_t *position, gpointer data,
				GDestroyNotify destroy)
{
	glame_task_t *task = g_new0(glame_task_t, 1);

	task->func = run_network;
	task->net = net;
	task->bufsize = bufsize;
	task->position = position;
	task->data = data;
	task->destroy = destroy;

	return start_task(task);
}

void glame_job_cancel(GlameJob *job)
{
	glame_task_t *task = job->task;

	if (!task) {
		return;
	}

	g_mutex_lock(&task->lock);
	task->cancelled = TRUE;
	if (task->context) {
		filter_cancel(task->context);
	}
	g_mutex_unlock(&task->lock);
}

double glame_job_get_fraction(GlameJob *job)
{
	return job->fraction;
}

gboolean glame_job_get_running(GlameJob *job)
{
	return job->task != NULL;
}

const GError *glame_job_get_error(GlameJob *job)
{
	return job->error;
}

static void glame_job_dispose(GObject *object)
{
	GlameJob *job = GLAME_JOB(object);

	if (job->task) {
		glame_job_cancel(job);
		g_clear_handle_id(&job->task->tick, g_source_remove);
		job->task->job = NULL;
		job->task = NULL;
	}

	G_OBJECT_CLASS(glame_job_parent_class)->dispose(object);
}

static void glame_job_finalize(GObject *object)
{
	g_clear_error(&GLAME_JOB(object)->error);

	G_OBJECT_CLASS(glame_job_parent_class)->finalize(object);
}

static void glame_job_get_property(GObject *object, guint id, GValue *value,
				   GParamSpec *pspec)
{
	GlameJob *job = GLAME_JOB(object);

	switch (id) {
	case PROP_FRACTION:
		g_value_set_double(value, glame_job_get_fraction(job));
		break;
	case PROP_RUNNING:
		g_value_set_boolean(value, glame_job_get_running(job));
		break;
	case PROP_ERROR:
		g_value_set_boxed(value, glame_job_get_error(job));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID(object, id, pspec);
	}
}

static void glame_job_class_init(GlameJobClass *class)
{
	GObjectClass *object_class = G_OBJECT_CLASS(class);
	const GParamFlags flags = G_PARAM_READABLE | G_PARAM_STATIC_STRINGS
		| G_PARAM_EXPLICIT_NOTIFY;

	object_class->dispose = glame_job_dispose;
	object_class->finalize = glame_job_finalize;
	object_class->get_property = glame_job_get_property;

	props[PROP_FRACTION] = g_param_spec_double("fraction", NULL, NULL,
						   0.0, 1.0, 0.0, flags);
	props[PROP_RUNNING] = g_param_spec_boolean("running", NULL, NULL,
						   FALSE, flags);
	props[PROP_ERROR] = g_param_spec_boxed("error", NULL, NULL,
					       G_TYPE_ERROR, flags);
	g_object_class_install_properties(object_class, N_PROPS, props);

	finished_signal = g_signal_new("finished", GLAME_TYPE_JOB,
				       G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
				       G_TYPE_NONE, 0);
}

static void glame_job_init(GlameJob *job)
{
}
