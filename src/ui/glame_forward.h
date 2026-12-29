/*
 * glame_forward.h - engine signals for the main thread
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_FORWARD_H
#define _GLAME_FORWARD_H

#include "glsignal.h"

/* Engine signals run their handlers in the thread that emits them, which may
 * not touch GTK. The interface uses this instead of glsig_add_handler(). */
typedef struct glame_forward glame_forward_t;

/* The number of values after sig in glsig_emit(). If sigmask selects signals
 * with different numbers, use one forward for each number. */
typedef enum {
	GLAME_FORWARD_1_ARG = 1,
	GLAME_FORWARD_2_ARGS,
	GLAME_FORWARD_3_ARGS
} glame_forward_args_t;

/* Calls handler in the main thread for each signal of emitter in sigmask, as
 * glsig_add_handler() would: get data with glsig_handler_private() and the
 * values with GLSIGH_GETARGS*().
 *
 * - A signal from the main thread arrives before glsig_emit() returns.
 * - A signal from another thread arrives later, in order. By then an object
 *   that it names may be gone, unless only the main thread destroys such
 *   objects. It can also arrive after a newer signal from the main thread.
 *
 * Call this from the main thread. As with glsig_add_handler(), no other
 * thread may use the emitter meanwhile. */
glame_forward_t *glame_forward_new(glsig_emitter_t *emitter, long sigmask,
				   glame_forward_args_t n_args,
				   glsig_callb_t *handler, void *data);

/* Stops forwarding and drops the signals that have not arrived yet. The same
 * rules as for glame_forward_new() apply. The emitter must still exist: free
 * the forward at the latest in the handler for the signal that announces the
 * end of the object, such as GPSM_SIG_ITEM_DESTROY. */
void glame_forward_free(glame_forward_t *forward);

#endif
