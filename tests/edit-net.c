/*
 * edit-net.c
 *
 * Tests for the networks that preview, apply, play and record. Fake plugins
 * replace the sound card.
 *
 * usage: edit-net -c SWAPFILE, see run-test.sh
 */

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "util.h"
#include "swapfile.h"
#include "glmid.h"
#include "gpsm.h"
#include "audio_io.h"
#include "edit_net.h"

#define NR_TRACKS 3
#define TRACK_LENGTH 5000
#define START 1000
#define LENGTH 2000
#define END (START + LENGTH)
#define MAX_LENGTH 20000

static const char *swapfile;

/* Every track and the input have a constant value. The sum of any of them tells
 * which ones it contains. */
static const float track_value[NR_TRACKS] = { 0.5, 0.25, 0.125 };
static const float input_value = 0.0625;
#define ENDLESS_INPUT 3000

/* If not 0, the input grows by this with each sample. */
static float input_step;

/* Sample rate of new tracks. */
static int track_rate = GLAME_DEFAULT_SAMPLERATE;


static void check(const char *name, int success)
{
	printf("%s %s.\n", name, success ? "passed" : "failed");
}


/* Simulates a full disk: writes only half of each request. */
static int disk_full;

ssize_t __real_sw_write(swfd_t fd, const void *buf, size_t count);
ssize_t __wrap_sw_write(swfd_t fd, const void *buf, size_t count);

ssize_t __wrap_sw_write(swfd_t fd, const void *buf, size_t count)
{
	return __real_sw_write(fd, buf, disk_full ? count / 2 : count);
}


/* Fake plugins.
 */

static float heard[MAX_LENGTH];
static long heard_length;

/* Stores the sum of the left and right channel in heard. */
static int fake_out_f(filter_t *n)
{
	filter_port_t *in = filterportdb_get_port(filter_portdb(n), PORTNAME_IN);
	filter_param_t *pos = filterparamdb_get_param(filter_paramdb(n),
						      FILTERPARAM_LABEL_POS);
	filter_pipe_t *pipe;
	filter_buffer_t *buf;
	long size, i;

	memset(heard, 0, sizeof(heard));
	heard_length = 0;

	FILTER_AFTER_INIT;

	do {
		FILTER_CHECK_STOP;
		size = 0;
		filterport_foreach_pipe(in, pipe) {
			if (!(buf = sbuf_get(pipe))) {
				continue;
			}
			size = sbuf_size(buf);
			for (i = 0; i < size && heard_length + i < MAX_LENGTH; i++) {
				heard[heard_length + i] += sbuf_buf(buf)[i];
			}
			sbuf_unref(buf);
		}
		heard_length += size;
		filterparam_val_set_pos(pos, heard_length);
	} while (size > 0 && heard_length < MAX_LENGTH);

	FILTER_BEFORE_STOPCLEANUP;
	FILTER_BEFORE_CLEANUP;
	FILTER_RETURN;
}

/* Rounds down like the ALSA plugin. */
static int fake_in_f(filter_t *n)
{
	filter_port_t *out = filterportdb_get_port(filter_portdb(n), PORTNAME_OUT);
	filter_paramdb_t *params = filter_paramdb(n);
	filter_pipe_t *pipe;
	filter_buffer_t *buf;
	long rate = filterparam_val_long(filterparamdb_get_param(params, "rate"));
	long left = (int)(rate * filterparam_val_double(
		filterparamdb_get_param(params, "duration")));
	long pos = 0;
	long size, i;

	if (left == 0) {
		left = ENDLESS_INPUT;
	}
	filterparam_val_long(filterparamdb_get_param(params, "XRUNs")) = 2;

	FILTER_AFTER_INIT;

	for (; left > 0; left -= size, pos += size) {
		FILTER_CHECK_STOP;
		size = MIN(left, GLAME_WBUFSIZE);
		filterport_foreach_pipe(out, pipe) {
			buf = sbuf_make_private(sbuf_alloc(size, n));
			for (i = 0; i < size; i++) {
				sbuf_buf(buf)[i] = input_value
					+ input_step * (pos + i);
			}
			sbuf_queue(pipe, buf);
		}
	}

	FILTER_BEFORE_STOPCLEANUP;
	filterport_foreach_pipe(out, pipe) {
		sbuf_queue(pipe, NULL);
	}
	FILTER_BEFORE_CLEANUP;
	FILTER_RETURN;
}

static int connect_once(filter_port_t *port, filter_pipe_t *pipe)
{
	if (filterport_nrpipes(port) > 0) {
		return -1;
	}
	filterpipe_settype_sample(pipe, GLAME_DEFAULT_SAMPLERATE,
				  FILTER_PIPEPOS_CENTRE);

	return 0;
}

/* Sends half of its input, or fails: after the first buffer, before the network
 * starts, without telling that it is ready, or in the cleanup path. */
enum { HALVE, FAIL, FAIL_INIT, FAIL_SILENTLY, FAIL_CLEANUP };

static int fake_effect_f(filter_t *n)
{
	filter_pipe_t *in = filterport_get_pipe(
		filterportdb_get_port(filter_portdb(n), PORTNAME_IN));
	filter_pipe_t *out = filterport_get_pipe(
		filterportdb_get_port(filter_portdb(n), PORTNAME_OUT));
	long mode = filterparam_val_long(filterparamdb_get_param(
		filter_paramdb(n), "mode"));
	filter_buffer_t *buf;

	if (mode == FAIL_INIT) {
		FILTER_ERROR_RETURN("fake error");
	}
	if (mode == FAIL_SILENTLY) {
		filter_set_error(n, "fake error");
		return -1;
	}

	FILTER_AFTER_INIT;

	if (mode == FAIL_CLEANUP) {
		FILTER_ERROR_CLEANUP("fake error");
	}

	while ((buf = sbuf_get(in))) {
		FILTER_CHECK_STOP;
		sbuf_queue(out, sbuf_realloc(sbuf_make_private(buf),
					     sbuf_size(buf) / 2));
		if (mode == FAIL) {
			FILTER_ERROR_STOP("fake error");
		}
	}

	FILTER_BEFORE_STOPCLEANUP;
	sbuf_queue(out, NULL);
	FILTER_BEFORE_CLEANUP;
	FILTER_RETURN;
}

static filter_t *new_fake_effect(long mode)
{
	filter_t *effect = filter_creat(NULL);

	effect->f = fake_effect_f;
	filterportdb_add_port(filter_portdb(effect), PORTNAME_IN,
			      FILTER_PORTTYPE_SAMPLE, FILTER_PORTFLAG_INPUT,
			      FILTERPORT_END);
	filterportdb_add_port(filter_portdb(effect), PORTNAME_OUT,
			      FILTER_PORTTYPE_SAMPLE, FILTER_PORTFLAG_OUTPUT,
			      FILTERPORT_END);
	filterparamdb_add_param_long(filter_paramdb(effect), "mode",
				     FILTER_PARAMTYPE_LONG, mode,
				     FILTERPARAM_END);

	return effect;
}

/* Halves its first channel and copies the second one. */
static int fake_stereo_f(filter_t *n)
{
	static const char *ports[2][2] = { { "in", "out" }, { "in2", "out2" } };
	filter_portdb_t *db = filter_portdb(n);
	filter_buffer_t *buf;
	int channel, i, open;

	FILTER_AFTER_INIT;

	do {
		FILTER_CHECK_STOP;
		open = 0;
		for (channel = 0; channel < 2; channel++) {
			filter_pipe_t *in = filterport_get_pipe(
				filterportdb_get_port(db, ports[channel][0]));
			filter_pipe_t *out = filterport_get_pipe(
				filterportdb_get_port(db, ports[channel][1]));

			if (!in || !(buf = sbuf_get(in))) {
				continue;
			}
			open = 1;
			buf = sbuf_make_private(buf);
			for (i = 0; channel == 0 && i < sbuf_size(buf); i++) {
				sbuf_buf(buf)[i] /= 2;
			}
			sbuf_queue(out, buf);
		}
	} while (open);

	/* The launcher sends the EOF. */
	FILTER_BEFORE_STOPCLEANUP;
	FILTER_BEFORE_CLEANUP;
	FILTER_RETURN;
}

static filter_t *new_fake_stereo(void)
{
	static const char *ports[] = { "in", "in2", "out", "out2" };
	filter_t *effect = filter_creat(NULL);
	int i;

	effect->f = fake_stereo_f;
	for (i = 0; i < 4; i++) {
		filterportdb_add_port(filter_portdb(effect), ports[i],
				      FILTER_PORTTYPE_SAMPLE,
				      i < 2 ? FILTER_PORTFLAG_INPUT
				      : FILTER_PORTFLAG_OUTPUT,
				      FILTERPORT_END);
	}

	return effect;
}

static filter_t *new_effect(const char *plugin, const char *param, double val)
{
	filter_t *effect = filter_instantiate(plugin_get(plugin));

	filterparam_set(filterparamdb_get_param(filter_paramdb(effect), param),
			&val);

	return effect;
}


/* Tracks.
 */

static gpsm_grp_t *new_tracks(void)
{
	gpsm_grp_t *grp = gpsm_newgrp("Test");
	float buf[TRACK_LENGTH];
	int i, j;

	for (i = 0; i < NR_TRACKS; i++) {
		gpsm_swfile_t *track = gpsm_newswfile("Track");
		swfd_t fd = sw_open(gpsm_swfile_filename(track), O_RDWR);

		for (j = 0; j < TRACK_LENGTH; j++) {
			buf[j] = track_value[i];
		}
		sw_write(fd, buf, sizeof(buf));
		sw_close(fd);
		gpsm_swfile_set_samplerate(track, track_rate);
		gpsm_invalidate_swapfile(gpsm_swfile_filename(track));
		gpsm_vbox_insert(grp, (gpsm_item_t *)track, 0, i);
	}
	gpsm_vbox_insert(gpsm_root(), (gpsm_item_t *)grp,
			 0, gpsm_item_vsize(gpsm_root()));

	return grp;
}

static gpsm_item_t *get_track(gpsm_grp_t *grp, int nr)
{
	gpsm_item_t *track = gpsm_grp_first(grp);

	while (nr-- > 0) {
		track = gpsm_grp_next(grp, track);
	}

	return track;
}

/* Checks samples that grow by step, from value at start. */
static int is_ramp(const float *buf, long start, long end, float value,
		   float step)
{
	for (; start < end; start++, value += step) {
		if (buf[start] < value - 1e-5 || buf[start] > value + 1e-5) {
			fprintf(stderr, "sample %li is %f, expected %f\n",
				start, buf[start], value);
			return 0;
		}
	}

	return 1;
}

static int all_equal(const float *buf, long start, long end, float value)
{
	return is_ramp(buf, start, end, value, 0.0);
}

/* Checks that the track has the given length, value from start to end, and the
 * original samples elsewhere. With input_step, value is only the first sample
 * and the others grow. The size known to gpsm must match, too. */
static int track_is(gpsm_grp_t *grp, int nr, long length,
		    long start, long end, float value)
{
	gpsm_item_t *track = get_track(grp, nr);
	float buf[MAX_LENGTH];
	struct sw_stat st;
	swfd_t fd = sw_open(gpsm_swfile_filename(track), O_RDONLY);

	sw_fstat(fd, &st);
	if (st.size != length * SAMPLE_SIZE
	    || gpsm_item_hsize(track) != length) {
		fprintf(stderr, "track %i has %li samples, gpsm says %li, "
			"expected %li\n", nr, (long)(st.size / SAMPLE_SIZE),
			gpsm_item_hsize(track), length);
		sw_close(fd);
		return 0;
	}
	sw_read(fd, buf, st.size);
	sw_close(fd);

	return all_equal(buf, 0, start, track_value[nr])
		&& is_ramp(buf, start, end, value, input_step)
		&& all_equal(buf, end, length, track_value[nr]);
}

static int is_original(gpsm_grp_t *grp)
{
	int i, res = 1;

	for (i = 0; i < NR_TRACKS; i++) {
		res &= track_is(grp, i, TRACK_LENGTH, 0, 0, 0.0);
	}

	return res;
}

/* Undoes one step. It must be the only one, and restore all tracks. */
static int undo_restores(gpsm_grp_t *grp)
{
	gpsm_item_t *item = (gpsm_item_t *)grp;

	return gpsm_op_undo_and_forget(item) == 0
		&& !gpsm_op_can_undo(item) && is_original(grp);
}


static int run(edit_net_t *n)
{
	filter_launchcontext_t *context;
	int res;

	if (!(context = filter_launch(n->net, _GLAME_WBUFSIZE))) {
		return -1;
	}
	res = filter_start(context) == 0 && filter_wait(context) == 0 ? 0 : -1;
	filter_launchcontext_unref(&context);

	return res;
}

/* Applies effect to the range and deletes it. */
static int apply(gpsm_grp_t *grp, filter_t *effect, apply_mode_t mode)
{
	edit_net_t n;
	int res = -1;

	if (edit_net_apply(&n, (gpsm_item_t *)grp, START, LENGTH, effect)
	    == EDIT_NET_OK
	    && run(&n) == 0 && edit_net_position(&n) == END) {
		res = edit_net_apply_finish(&n, mode);
	}
	edit_net_cleanup(&n);
	filter_delete(effect);

	return res;
}


static void test_volume(void)
{
	gpsm_grp_t *grp = new_tracks();
	int i, res;

	res = apply(grp, new_effect("volume_adjust", "factor", 0.5),
		    APPLY_KEEP_LENGTH) == 0;
	for (i = 0; i < NR_TRACKS; i++) {
		res &= track_is(grp, i, TRACK_LENGTH, START, END,
				track_value[i] / 2);
	}
	check("Apply volume-adjust to a range", res);
	check("Undo volume-adjust", undo_restores(grp));
	gpsm_item_destroy((gpsm_item_t *)grp);
}

/* A stereo filter takes two tracks. The third track gets its own copy. */
static void test_stereo(void)
{
	gpsm_grp_t *grp = new_tracks();
	filter_t *effect = new_fake_stereo();
	edit_net_t n;
	int res;

	res = edit_net_preview(&n, (gpsm_item_t *)grp, START, LENGTH, effect, 0)
		== EDIT_NET_OK && run(&n) == 0;
	edit_net_cleanup(&n);
	check("Preview a stereo filter on three tracks",
	      res && heard_length == LENGTH
	      && all_equal(heard, 0, LENGTH, 0.25 + 0.25 + 0.0625));

	check("Apply a stereo filter to three tracks",
	      apply(grp, effect, APPLY_KEEP_LENGTH) == 0
	      && track_is(grp, 0, TRACK_LENGTH, START, END, 0.25)
	      && track_is(grp, 1, TRACK_LENGTH, 0, 0, 0.0)
	      && track_is(grp, 2, TRACK_LENGTH, START, END, 0.0625));
	gpsm_item_destroy((gpsm_item_t *)grp);
}

static void test_refused(void)
{
	gpsm_grp_t *grp = new_tracks();
	filter_t *effect = filter_creat(NULL);
	edit_net_t n;

	filterportdb_add_port(filter_portdb(effect), PORTNAME_OUT,
			      FILTER_PORTTYPE_SAMPLE, FILTER_PORTFLAG_OUTPUT,
			      FILTERPORT_END);
	check("Refuse a filter without input",
	      edit_net_apply(&n, (gpsm_item_t *)grp, START, LENGTH, effect)
	      == EDIT_NET_FAILED);
	edit_net_cleanup(&n);
	check("Refuse an empty range",
	      edit_net_apply(&n, (gpsm_item_t *)grp, START, 0, effect)
	      == EDIT_NET_FAILED);
	edit_net_cleanup(&n);
	filter_delete(effect);
	gpsm_item_destroy((gpsm_item_t *)grp);
}

/* Which filters a user can apply. */
static void test_accepts(void)
{
	static const struct {
		const char *plugin;
		int nr_tracks, accepted;
	} cases[] = {
		{ "volume_adjust", 1, 1 },
		{ "volume_adjust", 3, 1 },
		{ "fake_stereo", 1, 0 },
		{ "fake_stereo", 2, 1 },
		{ "fake_stereo", 3, 0 },
		{ "sine", 1, 0 },	/* no input */
		{ "drop", 1, 0 },	/* no output */
		{ "one2n", 1, 0 },	/* routing */
		{ "ping", 1, 0 },
		{ "fake_fft", 1, 0 },	/* its output is not audio */
		{ "normalize", 1, 0 },	/* not a filter */
	};
	plugin_t *stereo = plugin_add("fake_stereo");
	plugin_t *fft = plugin_add("fake_fft");
	filter_t *effect = filter_creat(NULL);
	plugin_t *plugin;
	int res = 1;
	size_t i;

	filter_register(new_fake_stereo(), stereo);
	plugin_set(stereo, PLUGIN_CATEGORY, "Effects");
	filterportdb_add_port(filter_portdb(effect), PORTNAME_IN,
			      FILTER_PORTTYPE_SAMPLE, FILTER_PORTFLAG_INPUT,
			      FILTERPORT_END);
	filterportdb_add_port(filter_portdb(effect), PORTNAME_OUT,
			      FILTER_PORTTYPE_FFT, FILTER_PORTFLAG_OUTPUT,
			      FILTERPORT_END);
	effect->f = fake_effect_f;
	filter_register(effect, fft);
	plugin_set(fft, PLUGIN_CATEGORY, "FFT");
	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		plugin = plugin_get(cases[i].plugin);
		if (!plugin || !edit_net_accepts(plugin, cases[i].nr_tracks)
		    != !cases[i].accepted) {
			printf("# %s, %i tracks\n", cases[i].plugin,
			       cases[i].nr_tracks);
			res = 0;
		}
	}
	check("Choose the filters that can be applied", res);
}

static void test_length(void)
{
	const double time_ms = 500 * 1000.0 / GLAME_DEFAULT_SAMPLERATE + 0.001;
	gpsm_grp_t *grp = new_tracks();
	int i, res;

	/* The result is 500 samples longer. */
	res = apply(grp, new_effect("extend", "time", time_ms),
		    APPLY_KEEP_LENGTH) == 0;
	for (i = 0; i < NR_TRACKS; i++) {
		res &= track_is(grp, i, TRACK_LENGTH, 0, 0, 0.0);
	}
	check("Longer result, length locked", res);
	check("Undo longer result, length locked", undo_restores(grp));

	res = apply(grp, new_effect("extend", "time", time_ms),
		    APPLY_CHANGE_LENGTH) == 0;
	for (i = 0; i < NR_TRACKS; i++) {
		res &= track_is(grp, i, TRACK_LENGTH + 500, END, END + 500, 0.0);
	}
	check("Longer result, length unlocked", res);
	check("Undo longer result, length unlocked", undo_restores(grp));

	/* The result is half as long. */
	res = apply(grp, new_fake_effect(HALVE), APPLY_KEEP_LENGTH) == 0
		&& is_original(grp);
	check("Shorter result, length locked", res);
	check("Undo shorter result, length locked", undo_restores(grp));

	res = apply(grp, new_fake_effect(HALVE), APPLY_CHANGE_LENGTH) == 0;
	for (i = 0; i < NR_TRACKS; i++) {
		res &= track_is(grp, i, TRACK_LENGTH - LENGTH / 2, 0, 0, 0.0);
	}
	check("Shorter result, length unlocked", res);
	check("Undo shorter result, length unlocked", undo_restores(grp));
	gpsm_item_destroy((gpsm_item_t *)grp);
}

/* Tracks that cover only a part of the range. */
static void test_offset(void)
{
	gpsm_grp_t *grp = new_tracks();
	long filename;
	swfd_t fd;
	int res;

	/* The second track starts in the range, the third one after it. */
	gpsm_item_place(grp, get_track(grp, 1), START + 500, 1);
	gpsm_item_place(grp, get_track(grp, 2), END, 2);
	res = apply(grp, new_effect("volume_adjust", "factor", 0.5),
		    APPLY_KEEP_LENGTH) == 0
		&& track_is(grp, 0, TRACK_LENGTH, START, END, 0.25)
		&& track_is(grp, 1, TRACK_LENGTH, 0, LENGTH - 500, 0.125)
		&& track_is(grp, 2, TRACK_LENGTH, 0, 0, 0.0);
	check("Apply to tracks that start later", res);
	gpsm_item_destroy((gpsm_item_t *)grp);

	/* The first track ends in the range. */
	grp = new_tracks();
	filename = gpsm_swfile_filename(get_track(grp, 0));
	fd = sw_open(filename, O_RDWR);
	sw_ftruncate(fd, (END - 500) * SAMPLE_SIZE);
	sw_close(fd);
	gpsm_invalidate_swapfile(filename);
	res = apply(grp, new_effect("volume_adjust", "factor", 0.5),
		    APPLY_KEEP_LENGTH) == 0
		&& track_is(grp, 0, END - 500, START, END - 500, 0.25)
		&& track_is(grp, 1, TRACK_LENGTH, START, END, 0.125);
	check("Apply to a track that ends earlier", res);
	gpsm_item_destroy((gpsm_item_t *)grp);
}

static void test_error(void)
{
	gpsm_grp_t *grp = new_tracks();
	edit_net_t n;
	filter_t *effect = new_fake_effect(FAIL);
	int res;

	res = edit_net_apply(&n, (gpsm_item_t *)grp, START, LENGTH, effect)
		== EDIT_NET_OK
		&& run(&n) != 0
		&& edit_net_apply_finish(&n, APPLY_CHANGE_LENGTH) == -1;
	edit_net_cleanup(&n);
	filter_delete(effect);
	check("Filter error leaves the tracks unchanged",
	      res && is_original(grp)
	      && !gpsm_op_can_undo((gpsm_item_t *)grp));
	gpsm_item_destroy((gpsm_item_t *)grp);
}

/* Filters that fail while the network starts. A mistake in the start only
 * shows sometimes, as a test that hangs. */
static void test_fail_at_once(void)
{
	static const struct {
		const char *name;
		long mode;
	} fails[] = {
		{ "Fail after the first buffer", FAIL },
		{ "Fail before the start", FAIL_INIT },
		{ "Fail without being ready", FAIL_SILENTLY },
		{ "Fail after being ready", FAIL_CLEANUP },
	};
	gpsm_grp_t *grp = new_tracks();
	size_t i;
	int j, res;

	for (i = 0; i < sizeof(fails) / sizeof(fails[0]); i++) {
		res = 1;
		for (j = 0; j < 500; j++) {
			res &= apply(grp, new_fake_effect(fails[i].mode),
				     APPLY_KEEP_LENGTH) == -1;
		}
		check(fails[i].name, res && is_original(grp));
	}
	gpsm_item_destroy((gpsm_item_t *)grp);
}

/* Tells that a node runs, and ends. */
static volatile int node_runs;

static int fake_node_f(filter_t *n)
{
	FILTER_AFTER_INIT;
	node_runs = 1;
	FILTER_BEFORE_CLEANUP;
	FILTER_RETURN;
}

/* A network waits for filter_start(), however late, and then ends. */
static int waits_for_start(filter_t *net)
{
	filter_launchcontext_t *context;
	int waited, res;

	node_runs = 0;
	if (!(context = filter_launch(net, _GLAME_WBUFSIZE))) {
		return 0;
	}
	usleep(1000);
	waited = !node_runs && !filter_is_ready(context);
	res = filter_start(context) == 0
		&& filter_wait(context) == 0
		&& filter_is_ready(context);
	filter_launchcontext_unref(&context);

	return waited && res;
}

static void test_start(void)
{
	filter_t *net = filter_creat(NULL);
	filter_t *nodes[NR_TRACKS];
	int i, res = 1;

	for (i = 0; i < NR_TRACKS; i++) {
		nodes[i] = filter_creat(NULL);
		nodes[i]->f = fake_node_f;
		filter_add_node(net, nodes[i], "node");
	}
	for (i = 0; i < 200; i++) {
		res &= waits_for_start(net);
	}
	check("Nodes wait for the start", res);

	/* It stays a network without its nodes. */
	for (i = 0; i < NR_TRACKS; i++) {
		filter_delete(nodes[i]);
	}
	res = 1;
	for (i = 0; i < 200; i++) {
		res &= waits_for_start(net);
	}
	check("Start a network without nodes", res);
	filter_delete(net);
}

/* Takes a while to stop. */
static int slow_node_f(filter_t *n)
{
	FILTER_AFTER_INIT;
	while (1) {
		FILTER_CHECK_STOP;
		usleep(1000);
	}
	FILTER_BEFORE_STOPCLEANUP;
	FILTER_BEFORE_CLEANUP;
	usleep(50000);
	FILTER_RETURN;
}

/* Returns NULL if the network still runs. */
static void *terminate(void *context)
{
	filter_terminate(context);

	return filter_is_ready(context) ? context : NULL;
}

/* A script and the GUI may both stop a network. */
static int both_stop(filter_t *net, int is_started)
{
	filter_launchcontext_t *context = filter_launch(net, _GLAME_WBUFSIZE);
	pthread_t thread;
	void *thread_res;
	int res;

	if (!context || (is_started && filter_start(context) == -1)
	    || pthread_create(&thread, NULL, terminate, context) != 0) {
		return 0;
	}
	res = terminate(context) != NULL;
	pthread_join(thread, &thread_res);
	filter_launchcontext_unref(&context);

	return res && thread_res;
}

static void test_two_stops(void)
{
	filter_t *net = filter_creat(NULL);
	filter_t *node = filter_creat(NULL);

	node->f = slow_node_f;
	filter_add_node(net, node, "node");
	check("Two threads stop a network", both_stop(net, 1));
	check("Two threads stop a network before its start",
	      both_stop(net, 0));
	filter_delete(net);
}

/* Applies a fake effect like a GUI, which must not wait. Returns -3 if
 * filter_wait() has another result for the finished network. */
static int apply_polling(gpsm_grp_t *grp, long mode)
{
	filter_t *effect = new_fake_effect(mode);
	filter_launchcontext_t *context;
	edit_net_t n;
	int res = -2, wait_res;

	if (edit_net_apply(&n, (gpsm_item_t *)grp, START, LENGTH, effect)
	    == EDIT_NET_OK
	    && (context = filter_launch(n.net, _GLAME_WBUFSIZE))) {
		filter_start(context);
		while (!filter_is_ready(context)) {
			usleep(1000);
		}
		wait_res = filter_wait(context);
		filter_launchcontext_unref(&context);
		res = edit_net_apply_finish(&n, APPLY_CHANGE_LENGTH);
		if ((wait_res == 0) != (res == 0)) {
			res = -3;
		}
	}
	edit_net_cleanup(&n);
	filter_delete(effect);

	return res;
}

static void test_polling(void)
{
	gpsm_grp_t *grp = new_tracks();
	int i, res;

	res = apply_polling(grp, HALVE) == 0;
	for (i = 0; i < NR_TRACKS; i++) {
		res &= track_is(grp, i, TRACK_LENGTH - LENGTH / 2, 0, 0, 0.0);
	}
	check("Apply with polling", res);
	check("Undo apply with polling", undo_restores(grp));
	check("Filter error with polling",
	      apply_polling(grp, FAIL) == -1 && is_original(grp)
	      && !gpsm_op_can_undo((gpsm_item_t *)grp));
	gpsm_item_destroy((gpsm_item_t *)grp);
}

static void test_preview(void)
{
	gpsm_grp_t *grp = new_tracks();
	gpsm_item_t *item = (gpsm_item_t *)grp;
	filter_t *effect = new_effect("volume_adjust", "factor", 1.0);
	filter_launchcontext_t *context;
	double factor = 0.5;
	edit_net_t n;
	int res;

	/* Set after building, so it must reach all three nodes. */
	res = edit_net_preview(&n, item, START, LENGTH, effect, 0)
		== EDIT_NET_OK
		&& filterparam_set(filterparamdb_get_param(
			filter_paramdb(effect), "factor"), &factor) == 0
		&& run(&n) == 0
		&& edit_net_position(&n) == END;
	edit_net_cleanup(&n);
	check("Preview with a changed parameter",
	      res && heard_length == LENGTH
	      && all_equal(heard, 0, LENGTH, 0.4375));

	/* The fake output stops listening, so the loop needs a stop. */
	res = edit_net_preview(&n, item, START, LENGTH, effect, EDIT_NET_LOOP)
		== EDIT_NET_OK
		&& (context = filter_launch(n.net, _GLAME_WBUFSIZE))
		&& filter_start(context) == 0;
	if (res) {
		while (*(volatile long *)&heard_length < MAX_LENGTH) {
			usleep(1000);
		}
		res = !filter_is_ready(context);
		filter_terminate(context);
		filter_launchcontext_unref(&context);
		res &= edit_net_position(&n) >= START
			&& edit_net_position(&n) < END;
	}
	edit_net_cleanup(&n);
	check("Loop a preview until stopped",
	      res && all_equal(heard, 0, MAX_LENGTH, 0.4375));
	check("Preview leaves the tracks unchanged",
	      is_original(grp) && !gpsm_op_can_undo(item));

	filter_delete(effect);
	gpsm_item_destroy(item);
}

/* Which tracks play and record. */
static const struct {
	const char *name;
	int options;
	int tracks[NR_TRACKS];
	edit_net_error_t error;
	int plays;	/* bit i for track i, bit NR_TRACKS for the input */
	int records;	/* bit i for track i */
} rules[] = {
#define P 0
#define R EDIT_NET_RECORD
#define REC TRACK_RECORD
#define MUT TRACK_MUTE
#define SOL TRACK_SOLO
#define IN 8
	{ "Play all", P, { 0, 0, 0 }, EDIT_NET_OK, 7, 0 },
	{ "Play, one muted", P, { MUT, 0, 0 }, EDIT_NET_OK, 6, 0 },
	{ "Play, one solo", P, { 0, SOL, 0 }, EDIT_NET_OK, 2, 0 },
	{ "Play, two solo", P, { SOL, SOL, 0 }, EDIT_NET_OK, 3, 0 },
	{ "Play, solo and muted", P, { MUT | SOL, 0, 0 }, EDIT_NET_OK, 1, 0 },
	{ "Play, one solo, all muted", P, { MUT, MUT | SOL, MUT },
		EDIT_NET_OK, 2, 0 },
	{ "Play ignores record", P, { REC, REC | MUT, 0 }, EDIT_NET_OK, 5, 0 },
	{ "Play, solo beats record", P, { SOL, REC, 0 }, EDIT_NET_OK, 1, 0 },
	{ "Play, all muted", P, { MUT, MUT, MUT },
		EDIT_NET_NOTHING_TO_PLAY, 0, 0 },
	{ "Record one", R, { REC, 0, 0 }, EDIT_NET_OK, 6 | IN, 1 },
	{ "Record one muted", R, { REC | MUT, 0, 0 }, EDIT_NET_OK, 6, 1 },
	{ "Record ignores loop", R | EDIT_NET_LOOP, { REC, MUT, 0 }, EDIT_NET_OK, 4 | IN, 1 },
	{ "Record, another solo", R, { REC, SOL, 0 }, EDIT_NET_OK, 2 | IN, 1 },
	{ "Record muted, another solo", R, { REC | MUT, SOL, 0 },
		EDIT_NET_OK, 2, 1 },
	{ "Record solo", R, { REC | SOL, 0, 0 }, EDIT_NET_OK, IN, 1 },
	{ "Record solo and muted", R, { REC | SOL | MUT, MUT, MUT },
		EDIT_NET_OK, IN, 1 },
	{ "Record two muted", R, { REC | MUT, REC | MUT, 0 },
		EDIT_NET_OK, 4, 3 },
	{ "Record without playing", R, { REC | MUT, MUT, MUT },
		EDIT_NET_OK, 0, 1 },
	{ "Record none", R, { 0, MUT, SOL }, EDIT_NET_NOTHING_TO_RECORD, 0, 0 },
#undef P
#undef R
#undef REC
#undef MUT
#undef SOL
};

static int rule_holds(int nr)
{
	gpsm_grp_t *grp = new_tracks();
	gpsm_item_t *item = (gpsm_item_t *)grp;
	float expected = rules[nr].plays & IN ? input_value : 0.0;
	edit_net_t n;
	int i, res;

	heard_length = 0;
	res = edit_net_play(&n, item, rules[nr].tracks, START, LENGTH, START,
			    rules[nr].options) == rules[nr].error;
	if (rules[nr].error == EDIT_NET_OK) {
		res = res && run(&n) == 0;
		res = res && edit_net_play_finish(&n)
			== (rules[nr].records ? 2 : 0);
	}
	edit_net_cleanup(&n);

	for (i = 0; i < NR_TRACKS; i++) {
		if (rules[nr].plays & (1 << i)) {
			expected += track_value[i];
		}
		if (rules[nr].records & (1 << i)) {
			res = res && track_is(grp, i, TRACK_LENGTH, START, END,
					      input_value);
		} else {
			res = res && track_is(grp, i, TRACK_LENGTH, 0, 0, 0.0);
		}
	}
	if (rules[nr].plays) {
		res = res && heard_length >= LENGTH
			&& all_equal(heard, 0, LENGTH, expected);
	} else {
		res = res && heard_length == 0;
	}
	if (rules[nr].records) {
		res = res && undo_restores(grp);
	} else {
		res = res && !gpsm_op_can_undo(item);
	}
	gpsm_item_destroy(item);

	return res;
}

static void test_record(void)
{
	static const int one[NR_TRACKS] = { TRACK_RECORD };
	static const int two[NR_TRACKS] = { TRACK_RECORD, TRACK_RECORD };
	gpsm_grp_t *grp = new_tracks();
	gpsm_item_t *item = (gpsm_item_t *)grp;
	const long written = _GLAME_WBUFSIZE / 2;
	filter_port_t *port;
	edit_net_t n;
	int (*connect)(filter_port_t *, filter_pipe_t *);
	int res;

	/* From the end of the track until the input stops. */
	res = edit_net_play(&n, item, one, TRACK_LENGTH, 0, TRACK_LENGTH,
			    EDIT_NET_RECORD | EDIT_NET_EXTEND) == EDIT_NET_OK
		&& run(&n) == 0;
	if (res) {
		edit_net_play_finish(&n);
	}
	edit_net_cleanup(&n);
	check("Record past the end",
	      res && track_is(grp, 0, TRACK_LENGTH + ENDLESS_INPUT, TRACK_LENGTH,
			      TRACK_LENGTH + ENDLESS_INPUT, input_value));
	check("Undo recording past the end", undo_restores(grp));

	/* The input lasts longer than the rest of the track. */
	res = edit_net_play(&n, item, one, END, TRACK_LENGTH - END, END,
			    EDIT_NET_RECORD | EDIT_NET_EXTEND) == EDIT_NET_OK
		&& run(&n) == 0;
	if (res) {
		edit_net_play_finish(&n);
	}
	edit_net_cleanup(&n);
	check("Record across the end",
	      res && track_is(grp, 0, END + ENDLESS_INPUT, END,
			      END + ENDLESS_INPUT, input_value));
	check("Undo recording across the end", undo_restores(grp));

	/* The first write fails, but it changes and extends the track. */
	res = edit_net_play(&n, item, one, TRACK_LENGTH - 100, 0,
			    TRACK_LENGTH - 100,
			    EDIT_NET_RECORD | EDIT_NET_EXTEND) == EDIT_NET_OK;
	disk_full = 1;
	res = res && run(&n) == -1;
	disk_full = 0;
	if (res) {
		edit_net_play_finish(&n);
	}
	edit_net_cleanup(&n);
	check("Record on a full disk",
	      res && track_is(grp, 0, TRACK_LENGTH - 100 + written,
			      TRACK_LENGTH - 100, TRACK_LENGTH - 100 + written,
			      input_value));
	check("Undo recording on a full disk", undo_restores(grp));

	/* A network that never ran. */
	res = edit_net_play(&n, item, one, START, LENGTH, START,
			    EDIT_NET_RECORD) == EDIT_NET_OK;
	if (res) {
		edit_net_play_finish(&n);
	}
	edit_net_cleanup(&n);
	check("No undo step if nothing was recorded",
	      res && !gpsm_op_can_undo(item) && is_original(grp));

	res = edit_net_play(&n, item, one, START, LENGTH, START - 1,
			    EDIT_NET_RECORD) == EDIT_NET_FAILED;
	edit_net_cleanup(&n);
	res = res && edit_net_play(&n, item, one, START, LENGTH, END,
				   EDIT_NET_RECORD) == EDIT_NET_FAILED;
	edit_net_cleanup(&n);
	check("Refuse to record outside the range", res);

	/* An input that can only record one track. */
	port = filterportdb_get_port(filter_portdb((filter_t *)plugin_query(
		plugin_get("audio_in"), PLUGIN_FILTER)), PORTNAME_OUT);
	connect = port->connect;
	port->connect = connect_once;
	res = edit_net_play(&n, item, two, START, LENGTH, START,
			    EDIT_NET_RECORD) == EDIT_NET_TOO_MANY_TRACKS;
	port->connect = connect;
	edit_net_cleanup(&n);
	check("Refuse more tracks than the input has", res);
	gpsm_item_destroy(item);
}

/* Records from rec_start, but plays from START. The recorded track begins at
 * track_start. Input before both must not get into it. It is the last track,
 * because gpsm_collect_swfiles() may put one that starts later after others. */
static int records_late(int flags, long track_start, long rec_start,
			int options, long new_length)
{
	const int tracks[NR_TRACKS] = { flags, flags, TRACK_RECORD | flags };
	long input_end = START
		+ (options & EDIT_NET_EXTEND ? ENDLESS_INPUT : LENGTH);
	long first = MAX(rec_start, track_start);
	gpsm_grp_t *grp = new_tracks();
	gpsm_item_t *item = (gpsm_item_t *)grp;
	edit_net_t n;
	int res;

	gpsm_item_place(grp, get_track(grp, 2), track_start, 2);
	input_step = 1.0 / 4096;
	res = edit_net_play(&n, item, tracks, START, LENGTH, rec_start,
			    EDIT_NET_RECORD | options) == EDIT_NET_OK
		&& run(&n) == 0;
	if (res) {
		edit_net_play_finish(&n);
		/* The played tracks may end before the input does. */
		res = !flags || edit_net_position(&n) == input_end;
	}
	edit_net_cleanup(&n);
	res = res && track_is(grp, 2, new_length, first - track_start,
			      input_end - track_start,
			      input_value + input_step * (first - START));
	input_step = 0.0;
	res = res && undo_restores(grp);
	gpsm_item_destroy(item);

	return res;
}

static void test_record_late(void)
{
	const int extend = EDIT_NET_EXTEND;
	const int mute = TRACK_MUTE;
	const long next_buffer = START + _GLAME_WBUFSIZE;

	check("Record after the start",
	      records_late(0, 0, START + 500, 0, TRACK_LENGTH));
	check("Record after the start without playing",
	      records_late(mute, 0, START + 500, 0, TRACK_LENGTH));
	check("Record after the first buffer",
	      records_late(mute, 0, next_buffer, 0, TRACK_LENGTH));
	check("Record in the second buffer",
	      records_late(mute, 0, next_buffer + 100, 0, TRACK_LENGTH));
	check("Record after the start until the input stops",
	      records_late(mute, 0, START + 500, extend, TRACK_LENGTH));
	check("Record into a track that starts later",
	      records_late(mute, START + 500, START, 0, TRACK_LENGTH));
	check("Record after the start into a track that starts later",
	      records_late(mute, START + 600, START + 500, 0, TRACK_LENGTH));
}

/* The input must have the sample rate of the tracks. */
static void test_record_rate(void)
{
	int muted = 1;
	int played = 1;
	size_t i;

	track_rate = 48000;
	for (i = 0; i < sizeof(rules) / sizeof(rules[0]); i++) {
		if (rules[i].plays) {
			played &= rule_holds(i);
		} else {
			muted &= rule_holds(i);
		}
	}
	check("Record at 48000 Hz without playing", muted);
	check("Play and record at 48000 Hz", played);
	check("Record at 48000 Hz until the input stops",
	      records_late(0, 0, START + 500, EDIT_NET_EXTEND, TRACK_LENGTH));
	track_rate = GLAME_DEFAULT_SAMPLERATE;
}

/* Nothing to write, because the track starts after the range. */
static void test_record_outside(void)
{
	static const int tracks[NR_TRACKS] = {
		TRACK_MUTE, TRACK_MUTE, TRACK_RECORD | TRACK_MUTE
	};
	gpsm_grp_t *grp = new_tracks();
	gpsm_item_t *item = (gpsm_item_t *)grp;
	edit_net_t n;
	int res;

	gpsm_item_place(grp, get_track(grp, 2), END + 500, 2);
	res = edit_net_play(&n, item, tracks, START, LENGTH, START + 500,
			    EDIT_NET_RECORD) == EDIT_NET_OK
		&& run(&n) == 0;
	if (res) {
		edit_net_play_finish(&n);
	}
	edit_net_cleanup(&n);
	check("Record into a track that starts after the range",
	      res && is_original(grp) && !gpsm_op_can_undo(item));
	gpsm_item_destroy(item);
}

static void test_no_plugins(void)
{
	static const int tracks[NR_TRACKS] = { TRACK_RECORD | TRACK_MUTE };
	static const int muted[NR_TRACKS] = {
		TRACK_RECORD | TRACK_MUTE, TRACK_MUTE, TRACK_MUTE
	};
	gpsm_grp_t *grp = new_tracks();
	gpsm_item_t *item = (gpsm_item_t *)grp;
	filter_t *effect = new_effect("volume_adjust", "factor", 0.5);
	edit_net_t n;
	int res;

	plugin_set(plugin_get("audio_in"), PLUGIN_FILTER, NULL);
	plugin_set(plugin_get("audio_out"), PLUGIN_FILTER, NULL);
	res = edit_net_play(&n, item, tracks, START, LENGTH, START, 0)
		== EDIT_NET_NO_OUTPUT;
	edit_net_cleanup(&n);
	res = res && edit_net_preview(&n, item, START, LENGTH, effect, 0)
		== EDIT_NET_NO_OUTPUT;
	edit_net_cleanup(&n);
	check("No audio output", res);
	res = edit_net_play(&n, item, muted, START, LENGTH, START,
			    EDIT_NET_RECORD) == EDIT_NET_NO_INPUT;
	edit_net_cleanup(&n);
	check("No audio input", res);
	filter_delete(effect);
	gpsm_item_destroy(item);
}

static void run_tests(void)
{
	size_t i;

	if (gpsm_init(swapfile, 5) == -1) {
		exit(1);
	}

	/* Replace the audio plugins, or add them if there are none. */
	aio_generic_register_output(plugin_get("audio_out"), "audio_out",
				    fake_out_f, "");
	aio_generic_register_input(plugin_get("audio_in"), "audio_in",
				   fake_in_f, "");

	test_volume();
	test_stereo();
	test_refused();
	test_accepts();
	test_length();
	test_offset();
	test_error();
	test_fail_at_once();
	test_start();
	test_two_stops();
	test_polling();
	test_preview();
	for (i = 0; i < sizeof(rules) / sizeof(rules[0]); i++) {
		check(rules[i].name, rule_holds(i));
	}
	test_record();
	test_record_late();
	test_record_rate();
	test_record_outside();
	test_no_plugins();

	gpsm_close();
	exit(0);
}

int main(int argc, char **argv)
{
	if (argc != 3 || swapfile_creat(argv[2], 1024) == -1) {
		return 1;
	}
	swapfile = argv[2];
	glame_init(run_tests, 0, NULL);

	return 1;
}
