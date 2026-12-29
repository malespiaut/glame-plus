/*
 * device-rate.c
 *
 * Tests that the audio plugins refuse a device that cannot run at the sample
 * rate of the network. The device is fake: this program replaces the functions
 * that set it up, for the plugins too.
 *
 * usage: device-rate, see run-test.sh
 */

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include OSS_HEADER
#include "filter.h"
#include "glmid.h"

#define RATE 48000
#define UNSUPPORTED "Unsupported sample rate."

/* The only sample rate of the device. */
static int device_rate;

int ioctl(int fd, unsigned long request, ...)
{
	va_list args;
	int *value;

	va_start(args, request);
	value = va_arg(args, int *);
	va_end(args);

	switch (request) {
	case SNDCTL_DSP_SPEED:
		*value = device_rate;
		return 0;
	case SNDCTL_DSP_GETFMTS:
		*value = AFMT_S16_NE;
		return 0;
	case SNDCTL_DSP_SETFMT:
	case SNDCTL_DSP_CHANNELS:
		return 0;
	}

	/* Without the size of its buffer, no plugin uses the device. */
	errno = ENOTTY;
	return -1;
}

int snd_pcm_hw_params_set_rate_near(void *pcm, void *params,
				    unsigned int *value, int *dir)
{
	*value = device_rate;

	return 0;
}

/* The plugin sets the channels after the rate, and must not get further. */
int snd_pcm_hw_params_set_channels(void *pcm, void *params, unsigned int value)
{
	return -EINVAL;
}

/* Starts a plugin, which must fail with the message. */
static int fails_with(const char *plugin, const char *device, int real_rate,
		      const char *message)
{
	filter_t *net = filter_creat(NULL);
	filter_t *node = filter_instantiate(plugin_get(plugin));
	filter_port_t *port = filterportdb_get_port(filter_portdb(node),
						    PORTNAME_IN);
	filter_t *other = filter_instantiate(plugin_get(port ? "sine"
							: "drop"));
	filter_t *source = port ? other : node;
	filter_t *dest = port ? node : other;
	filter_launchcontext_t *context;
	long rate = RATE;
	int res;

	device_rate = real_rate;
	filter_add_node(net, node, "device");
	filter_add_node(net, other, "other");
	filterparam_set(filterparamdb_get_param(filter_paramdb(node),
						"device"), &device);
	filterparam_set(filterparamdb_get_param(filter_paramdb(source),
						"rate"), &rate);
	res = filterport_connect(
		filterportdb_get_port(filter_portdb(source), PORTNAME_OUT),
		filterportdb_get_port(filter_portdb(dest), PORTNAME_IN)) != NULL;

	context = filter_launch(net, GLAME_BULK_BUFSIZE);
	if (context) {
		filter_start(context);
		res = res && filter_wait(context) == -1;
		filter_launchcontext_unref(&context);
	}
	res = res && filter_errstr(node)
		&& strcmp(filter_errstr(node), message) == 0;
	filter_delete(net);

	return res;
}

/* The message is what the plugin says if it accepts the sample rate. */
static void test_plugin(const char *plugin, const char *device,
			const char *message)
{
	int res;

	if (!plugin_get(plugin)) {
		return;
	}
	res = fails_with(plugin, device, RATE, message)
		&& fails_with(plugin, device, RATE + RATE / 100, message)
		&& fails_with(plugin, device, RATE - RATE / 100, message);
	printf("%s with a rate that fits %s.\n", plugin,
	       res ? "passed" : "failed");
	res = fails_with(plugin, device, RATE + RATE / 100 + 1, UNSUPPORTED)
		&& fails_with(plugin, device, RATE - RATE / 100 - 1,
			      UNSUPPORTED)
		&& fails_with(plugin, device, 44100, UNSUPPORTED);
	printf("%s with another rate %s.\n", plugin,
	       res ? "passed" : "failed");
}

static void run_tests(void)
{
	test_plugin("alsa-audio-in", "null",
		    "configuration of audio device failed");
	test_plugin("alsa-audio-out", "null",
		    "configuration of audio device failed");
	test_plugin("oss-audio-in", "/dev/null", "Couldn't get bufsize!");
	test_plugin("oss-audio-out", "/dev/null",
		    "Couldn't query size of audio buffer.");
	exit(0);
}

int main(int argc, char **argv)
{
	glame_init(run_tests, 0, NULL);

	return 1;
}
