/*
 * tsan_glib.c - tells ThreadSanitizer how GLib synchronizes threads
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

/* ThreadSanitizer does not see the futexes in GLib and would report a race for
 * everything that a GMutex or the main loop passes on to another thread. */

#include <glib.h>
#include <sanitizer/tsan_interface.h>

typedef struct {
	GSourceFunc func;
	gpointer data;
	GDestroyNotify destroy;
} idle_t;

/* GLib was built without ThreadSanitizer, so what it does itself with memory
 * that it allocated says nothing. */
const char *__tsan_default_suppressions(void);
const char *__tsan_default_suppressions(void)
{
	return "called_from_lib:libglib-2.0.so\n";
}

void __real_g_mutex_lock(GMutex *mutex);
void __real_g_mutex_unlock(GMutex *mutex);
guint __real_g_idle_add_full(gint priority, GSourceFunc func, gpointer data,
			     GDestroyNotify destroy);

void __wrap_g_mutex_lock(GMutex *mutex)
{
	__real_g_mutex_lock(mutex);
	__tsan_acquire(mutex);
}

void __wrap_g_mutex_unlock(GMutex *mutex)
{
	__tsan_release(mutex);
	__real_g_mutex_unlock(mutex);
}

static gboolean run_idle(gpointer data)
{
	idle_t *idle = data;

	__tsan_acquire(idle);

	return idle->func(idle->data);
}

static void destroy_idle(gpointer data)
{
	idle_t *idle = data;

	if (idle->destroy) {
		idle->destroy(idle->data);
	}
	g_free(idle);
}

guint __wrap_g_idle_add_full(gint priority, GSourceFunc func, gpointer data,
			     GDestroyNotify destroy)
{
	idle_t *idle = g_new(idle_t, 1);

	*idle = (idle_t){ func, data, destroy };
	__tsan_release(idle);

	return __real_g_idle_add_full(priority, run_idle, idle, destroy_idle);
}
