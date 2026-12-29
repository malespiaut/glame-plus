/* FFTW 2 cannot create or destroy plans in several threads at once, but each
 * FFT filter runs in its own thread. Replaces the functions of FFTW.
 *
 * usage: fft-plans, see run-test.sh */

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "srfftw.h"
#include "filter.h"
#include "glmid.h"

#define NR_CHAINS 4
#define NR_PLANS (2 * NR_CHAINS)

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static int running, overlaps, created, destroyed;

/* Take long enough for the other threads to come in. */
static void use_planner(int *count)
{
	pthread_mutex_lock(&lock);
	++*count;
	if (running++ > 0) {
		overlaps++;
	}
	pthread_mutex_unlock(&lock);

	usleep(20000);

	pthread_mutex_lock(&lock);
	running--;
	pthread_mutex_unlock(&lock);
}

rfftw_plan rfftw_create_plan(int n, fftw_direction dir, int flags)
{
	static struct fftw_plan_struct plan;

	use_planner(&created);
	return &plan;
}

void rfftw_destroy_plan(rfftw_plan plan)
{
	use_planner(&destroyed);
}

void rfftw(rfftw_plan plan, int howmany, fftw_real *in, int istride,
	   int idist, fftw_real *out, int ostride, int odist)
{
}

static void add_chain(filter_t *net)
{
	static const char *names[] = { "sine", "fft", "ifft", "null" };
	filter_t *node, *last = NULL;
	int i;

	for (i = 0; i < 4; i++) {
		node = filter_instantiate(plugin_get(names[i]));
		filter_add_node(net, node, names[i]);
		if (last) {
			filterport_connect(
				filterportdb_get_port(filter_portdb(last),
						      PORTNAME_OUT),
				filterportdb_get_port(filter_portdb(node),
						      PORTNAME_IN));
		}
		last = node;
	}
}

static void run_tests(void)
{
	filter_t *net = filter_creat(NULL);
	filter_launchcontext_t *context;
	int i;

	for (i = 0; i < NR_CHAINS; i++) {
		add_chain(net);
	}
	context = filter_launch(net, _GLAME_WBUFSIZE);
	filter_start(context);
	filter_terminate(context);
	filter_launchcontext_unref(&context);
	filter_delete(net);

	printf("Create and destroy all plans %s.\n",
	       created == NR_PLANS && destroyed == NR_PLANS
	       ? "passed" : "failed");
	printf("Use the planner in one thread at a time %s.\n",
	       overlaps == 0 ? "passed" : "failed");
	exit(0);
}

int main(int argc, char **argv)
{
	glame_init(run_tests, 0, NULL);

	return 1;
}
