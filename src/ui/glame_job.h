/*
 * glame_job.h - long work outside the main thread
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_JOB_H
#define _GLAME_JOB_H

#include <gio/gio.h>
#include "filter.h"

/* Runs a filter network, or an engine function in a thread, without blocking
 * the main loop. The job starts when it is created. Use it from the main thread.
 *
 * Properties, all read-only:
 * - "fraction": the finished part, from 0.0 to 1.0
 * - "running": FALSE once the work has ended
 * - "error": NULL while running and after success. G_IO_ERROR_CANCELLED after
 *   glame_job_cancel(), other codes if the work failed.
 *
 * The signal "finished" comes once, always from the main loop, after the
 * properties have changed. So connecting right after creating the job is early
 * enough. Engine signals sent through glame_forward_new() arrive before it.
 *
 * Dropping the last reference cancels the job, and "finished" never comes. The
 * work may still take a moment to stop. The application does not quit before.
 *
 * In all cases, destroy (or NULL) gets data in the main thread when the work
 * has stopped and the handlers of "finished" have run. Free there what the work
 * uses, such as the network, and not earlier. */
#define GLAME_TYPE_JOB (glame_job_get_type())
G_DECLARE_FINAL_TYPE(GlameJob, glame_job, GLAME, JOB, GObject)

/* What the running function knows of its job. */
typedef struct glame_task glame_task_t;

/* Runs in a thread of its own, so it must not use GTK or Scheme. Returns TRUE on
 * success, even if the job was cancelled too late. Returns FALSE on error, or
 * if it stopped because glame_task_progress() said so. */
typedef gboolean (glame_job_func_t)(glame_task_t *task, gpointer data,
				    GError **error);

/* Returns the finished part of a network. Runs in the main thread. */
typedef double (glame_job_position_t)(gpointer data);

GlameJob *glame_job_new(glame_job_func_t *func, gpointer data,
			GDestroyNotify destroy);

/* Launches net with buffers of bufsize samples, such as GLAME_BULK_BUFSIZE.
 * Without position, the fraction stays 0.0 until the end. If filters fail, the
 * message of the error has a line "name: reason" for each of them. */
GlameJob *glame_job_new_network(filter_t *net, int bufsize,
				glame_job_position_t *position, gpointer data,
				GDestroyNotify destroy);

/* Asks the work to stop, and returns at once. "finished" follows. */
void glame_job_cancel(GlameJob *job);

double glame_job_get_fraction(GlameJob *job);
gboolean glame_job_get_running(GlameJob *job);
const GError *glame_job_get_error(GlameJob *job);

/* For the function: sets the fraction, and returns nonzero if it has to stop.
 * Engine functions accept this as their progress function, with the task as
 * its data. */
int glame_task_progress(double fraction, void *task);

#endif
