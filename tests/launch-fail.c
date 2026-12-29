/*
 * launch-fail.c
 *
 * Tests that filter_launch() cleans up when it cannot create a pipe or a
 * thread.
 *
 * usage: launch-fail, see run-test.sh
 */

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#define _GNU_SOURCE	/* pipe2() */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "filter.h"
#include "glmid.h"

/* One for each of the three nodes, and the waiter. */
#define NR_THREADS 4
#define NR_PIPES 2
#define REPEAT 50

/* How many calls succeed before one fails, or -1 if none fails. */
static int threads_left = -1;
static int pipes_left = -1;

/* Threads that nobody has joined. */
static int nr_running;

int __real_pthread_create(pthread_t *thread, const pthread_attr_t *attr,
			  void *(*f)(void *), void *arg);
int __wrap_pthread_create(pthread_t *thread, const pthread_attr_t *attr,
			  void *(*f)(void *), void *arg);
int __real_pthread_join(pthread_t thread, void **result);
int __wrap_pthread_join(pthread_t thread, void **result);
int __real_pipe2(int fds[2], int flags);
int __wrap_pipe2(int fds[2], int flags);

int __wrap_pthread_create(pthread_t *thread, const pthread_attr_t *attr,
			  void *(*f)(void *), void *arg)
{
	int res;

	if (threads_left >= 0 && threads_left-- == 0) {
		return EAGAIN;
	}
	if ((res = __real_pthread_create(thread, attr, f, arg)) == 0) {
		nr_running++;
	}
	return res;
}

int __wrap_pthread_join(pthread_t thread, void **result)
{
	int res = __real_pthread_join(thread, result);

	if (res == 0) {
		nr_running--;
	}
	return res;
}

int __wrap_pipe2(int fds[2], int flags)
{
	if (pipes_left >= 0 && pipes_left-- == 0) {
		errno = EMFILE;
		return -1;
	}
	return __real_pipe2(fds, flags);
}

static int sink_f(filter_t *n)
{
	filter_pipe_t *in = filterport_get_pipe(
		filterportdb_get_port(filter_portdb(n), PORTNAME_IN));
	filter_buffer_t *buf;

	FILTER_AFTER_INIT;
	while ((buf = sbuf_get(in))) {
		sbuf_unref(buf);
	}
	FILTER_BEFORE_CLEANUP;
	FILTER_RETURN;
}

static void connect_nodes(filter_t *source, filter_t *dest)
{
	filterport_connect(filterportdb_get_port(filter_portdb(source),
						 PORTNAME_OUT),
			   filterportdb_get_port(filter_portdb(dest),
						 PORTNAME_IN));
}

/* Three nodes, the middle one in a network of its own. */
static filter_t *new_network(void)
{
	filter_t *net = filter_creat(NULL);
	filter_t *source = filter_instantiate(plugin_get("sine"));
	filter_t *effect = filter_instantiate(plugin_get("volume_adjust"));
	filter_t *dest = filter_creat(NULL);
	filter_t *nodes[] = { effect, NULL };

	dest->f = sink_f;
	filterportdb_add_port(filter_portdb(dest), PORTNAME_IN,
			      FILTER_PORTTYPE_SAMPLE, FILTER_PORTFLAG_INPUT,
			      FILTERPORT_END);
	filter_add_node(net, source, "source");
	filter_add_node(net, effect, "effect");
	filter_add_node(net, dest, "dest");
	connect_nodes(source, effect);
	connect_nodes(effect, dest);
	filter_collapse("sub", nodes);

	return net;
}

/* The lowest free descriptor. It changes if a pipe stays open. */
static int free_fd(void)
{
	int fd = dup(STDIN_FILENO);

	close(fd);
	return fd;
}

static int runs(filter_t *net)
{
	filter_launchcontext_t *context = filter_launch(net, 1024);
	int res = context && filter_start(context) == 0
		&& filter_wait(context) == 0;

	if (context) {
		filter_launchcontext_unref(&context);
	}
	return res;
}

/* Launches a network where a call fails after some have succeeded. */
static int cleans_up(int *calls_left, int nr_calls)
{
	filter_t *net = new_network();
	int fd = free_fd();
	filter_launchcontext_t *context;

	*calls_left = nr_calls;
	context = filter_launch(net, 1024);
	if (context || *calls_left != -1 || nr_running != 0
	    || free_fd() != fd || FILTER_IS_LAUNCHED(net)
	    || net->launch_context) {
		/* Do not hang in filter_delete(). */
		*calls_left = -1;
		return 0;
	}
	if (!runs(net) || nr_running != 0 || free_fd() != fd) {
		return 0;
	}
	filter_delete(net);
	return 1;
}

static void check(const char *what, int *calls_left, int nr_calls)
{
	int i;

	for (i = 0; i < REPEAT && cleans_up(calls_left, nr_calls); i++) {
	}
	printf("Clean up without %s %i %s.\n", what, nr_calls + 1,
	       i == REPEAT ? "passed" : "failed");
	fflush(stdout);
}

static void run_tests(void)
{
	int i;

	for (i = 0; i < NR_PIPES; i++) {
		check("pipe", &pipes_left, i);
	}
	for (i = 0; i < NR_THREADS; i++) {
		check("thread", &threads_left, i);
	}
	exit(0);
}

int main(void)
{
	glame_init(run_tests, 0, NULL);
	return 1;
}
