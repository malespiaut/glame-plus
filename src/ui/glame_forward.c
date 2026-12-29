/*
 * glame_forward.c - engine signals for the main thread
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <glib.h>
#include "glame_forward.h"

struct glame_forward {
	glsig_handler_t *source;	/* in the emitter of the engine */
	glsig_emitter_t target;		/* emits again, in the main thread */
	glame_forward_args_t n_args;
	GThread *main_thread;
};

typedef struct {
	glame_forward_t *forward;
	long sig;
	/* The engine only sends pointers and longs, which are passed alike. */
	void *args[3];
} glame_event_t;

static gboolean deliver_event(gpointer data)
{
	glame_event_t *event = data;

	glsig_emit(&event->forward->target, event->sig,
		   event->args[0], event->args[1], event->args[2]);

	return G_SOURCE_REMOVE;
}

static void free_event(gpointer data)
{
	glame_event_t *event = data;

	g_atomic_rc_box_release(event->forward);
	g_free(event);
}

/* Runs in the thread that emits the signal. */
static void forward_signal(glsig_handler_t *handler, long sig, va_list va)
{
	glame_forward_t *forward = glsig_handler_private(handler);
	glame_event_t *event = g_new0(glame_event_t, 1);
	int i;

	event->forward = g_atomic_rc_box_acquire(forward);
	event->sig = sig;
	for (i = 0; i < (int)forward->n_args; i++) {
		event->args[i] = va_arg(va, void *);
	}

	if (g_thread_self() == forward->main_thread) {
		deliver_event(event);
		free_event(event);
		return;
	}

	g_idle_add_full(G_PRIORITY_DEFAULT, deliver_event, event, free_event);
}

glame_forward_t *glame_forward_new(glsig_emitter_t *emitter, long sigmask,
				   glame_forward_args_t n_args,
				   glsig_callb_t *handler, void *data)
{
	glame_forward_t *forward = g_atomic_rc_box_new0(glame_forward_t);

	forward->n_args = n_args;
	forward->main_thread = g_thread_self();
	INIT_GLSIG_EMITTER(&forward->target);
	glsig_add_handler(&forward->target, ~0L, handler, data);

	/* Copying a filter copies its handlers, which would outlive us. */
	forward->source = glsig_add_handler(emitter, sigmask,
					    forward_signal, forward);
	glsig_dont_copy_handler(forward->source);

	return forward;
}

void glame_forward_free(glame_forward_t *forward)
{
	glsig_delete_handler(forward->source);
	/* Events on their way keep the memory, but reach nobody. */
	glsig_delete_all(&forward->target);
	g_atomic_rc_box_release(forward);
}
