/*
 * glame_peaks.c - minimum and maximum of the samples of a track
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <float.h>
#include "glame_forward.h"
#include "glame_job.h"
#include "glame_peaks.h"
#include "glame_types.h"
#include "swapfile.h"

/* There are two caches. Tiles have the answers for one zoom. Blocks have the
 * extremes of short pieces of the track, and make it fast to compute tiles for
 * another zoom, or after samples were inserted or cut before them. */

#define TILE_BUCKETS 256
#define MAX_TILES 256

/* In samples. Doubles until a track has at most MAX_BLOCKS blocks. */
#define MIN_BLOCK_SIZE 1024
#define MAX_BLOCKS (1 << 18)

/* A job ends after about this many samples, to keep what it has read. */
#define JOB_SAMPLES (1 << 22)

typedef struct {
	gint64 index;
	int zoom;
	guint used;	/* the last request that needed it */
	glame_peak_t peaks[TILE_BUCKETS];
} tile_t;

typedef struct {
	gint64 start;
	int size;
	glame_peak_t peak;
} block_t;

/* Samples that a job reads for one bucket. */
typedef struct {
	block_t block;
	int bucket;
	gboolean keep;	/* it is a whole block */
} piece_t;

/* Belongs to the thread of the job while that runs. */
typedef struct {
	swfd_t fd;
	int block_size;
	GArray *pieces;	/* of piece_t */
	tile_t *tile;	/* filled when the job is planned, and at its end */
	gboolean complete;	/* the pieces are all that the tile needs */
} work_t;

struct _GlamePeaks {
	GObject parent_instance;

	gpsm_swfile_t *track;	/* NULL once destroyed */
	glame_forward_t *sample_signals;
	glame_forward_t *item_signals;
	gint64 length;

	GPtrArray *tiles;	/* of tile_t, in no order */
	GArray *blocks;		/* of block_t, sorted, with gaps */
	int block_size;

	/* The latest request */
	gint64 first_tile, last_tile;
	int zoom;		/* 0 before the first request */
	guint request;

	GlameJob *job;
	work_t *work;		/* belongs to the job */
};

static const glame_peak_t no_samples = { FLT_MAX, -FLT_MAX };

static guint changed_signal;

G_DEFINE_FINAL_TYPE(GlamePeaks, glame_peaks, G_TYPE_OBJECT)


static void add_peak(glame_peak_t *sum, const glame_peak_t *peak)
{
	sum->min = MIN(sum->min, peak->min);
	sum->max = MAX(sum->max, peak->max);
}

static gint64 tile_start(const tile_t *tile)
{
	return tile->index * TILE_BUCKETS * tile->zoom;
}

/* Past the end of the track for the last tile. */
static gint64 tile_end(const tile_t *tile)
{
	return tile_start(tile) + (gint64)TILE_BUCKETS * tile->zoom;
}


/*
 * In the thread of the job
 */

static glame_peak_t measure(const SAMPLE *samples, long n)
{
	glame_peak_t peak = no_samples;
	long i;

	for (i = 0; i < n; i++) {
		/* In this order, NaN is ignored. */
		peak.min = MIN(samples[i], peak.min);
		peak.max = MAX(samples[i], peak.max);
	}

	return peak;
}

/* sw_lseek() and sw_read() are safe here while other threads change the track,
 * because nobody else uses this swfd_t, see swapfile.h. The main thread opens
 * and closes it. What is read during a change may be wrong, also far behind the
 * change, where samples can move for a moment. The signal after the change makes
 * the main thread drop this job, wherever it reads. */
static gboolean read_pieces(glame_task_t *task, gpointer data, GError **error)
{
	work_t *work = data;
	SAMPLE *samples = g_new(SAMPLE, work->block_size);
	gboolean stop = FALSE;
	piece_t *piece;
	ssize_t res;
	guint i;

	for (i = 0; i < work->pieces->len && !stop; i++) {
		piece = &g_array_index(work->pieces, piece_t, i);
		if (!piece->keep && !work->complete) {
			/* It would only be read again by the next job. */
			continue;
		}
		sw_lseek(work->fd, piece->block.start * SAMPLE_SIZE, SEEK_SET);
		res = sw_read(work->fd, samples,
			      piece->block.size * SAMPLE_SIZE);
		piece->block.peak = measure(samples, res / SAMPLE_SIZE);
		stop = glame_task_progress((double)i / work->pieces->len, task);
	}
	g_free(samples);

	return !stop;
}


/*
 * In the main thread
 */

static gint64 count_buckets(GlamePeaks *self, int zoom)
{
	return (self->length + zoom - 1) / zoom;
}

static void free_work(gpointer data)
{
	work_t *work = data;

	sw_close(work->fd);
	g_array_unref(work->pieces);
	g_free(work->tile);
	g_free(work);
}

/* Returns the number of the first block that ends after pos. */
static guint find_block(GlamePeaks *self, gint64 pos)
{
	guint low = 0, high = self->blocks->len, middle;
	block_t *block;

	while (low < high) {
		middle = (low + high) / 2;
		block = &g_array_index(self->blocks, block_t, middle);
		if (block->start + block->size > pos) {
			high = middle;
		} else {
			low = middle + 1;
		}
	}

	return low;
}

/* Finds what the tile needs. Known blocks go into the tile at once, and the
 * rest becomes pieces to read. */
static void plan_work(GlamePeaks *self, work_t *work)
{
	tile_t *tile = work->tile;
	const gint64 start = tile_start(tile);
	const gint64 end = MIN(tile_end(tile), self->length);
	const block_t *blocks = (block_t *)self->blocks->data;
	gint64 pos = start, block_start, block_end, stop, kept = 0;
	guint i = find_block(self, start);
	gboolean known;
	piece_t piece;

	while (pos < end && kept < JOB_SAMPLES) {
		piece.bucket = (pos - start) / tile->zoom;
		stop = MIN(start + (piece.bucket + 1) * (gint64)tile->zoom, end);

		/* The block at pos, or the one that a gap has room for. */
		known = i < self->blocks->len && blocks[i].start <= pos;
		if (known) {
			block_start = blocks[i].start;
			block_end = block_start + blocks[i].size;
		} else {
			block_start = pos - pos % self->block_size;
			block_end = MIN(block_start + self->block_size,
					self->length);
			if (i > 0) {
				block_start = MAX(block_start,
					blocks[i - 1].start + blocks[i - 1].size);
			}
			if (i < self->blocks->len) {
				block_end = MIN(block_end, blocks[i].start);
			}
		}

		if (known && block_start == pos && block_end <= stop) {
			add_peak(&tile->peaks[piece.bucket], &blocks[i].peak);
		} else {
			stop = MIN(stop, block_end);
			piece.block.start = pos;
			piece.block.size = stop - pos;
			piece.keep = !known && block_start == pos
				&& block_end == stop;
			g_array_append_val(work->pieces, piece);
			if (piece.keep) {
				kept += piece.block.size;
			}
			block_end = stop;
		}
		pos = block_end;
		if (known && blocks[i].start + blocks[i].size <= pos) {
			i++;
		}
	}
	work->complete = pos >= end;
}

/* Limits the memory. The block size only changes when a track grows beyond
 * hundreds of millions of samples, so it is no problem to start again. */
static void limit_blocks(GlamePeaks *self)
{
	int size = self->block_size;

	while (self->length / size > MAX_BLOCKS) {
		size *= 2;
	}
	/* Each edit can leave smaller blocks behind. */
	if (size != self->block_size || self->blocks->len > 2 * MAX_BLOCKS) {
		self->block_size = size;
		g_array_set_size(self->blocks, 0);
	}
}

static tile_t *find_tile(GlamePeaks *self, gint64 index, int zoom)
{
	tile_t *tile;
	guint i;

	for (i = 0; i < self->tiles->len; i++) {
		tile = g_ptr_array_index(self->tiles, i);
		if (tile->index == index && tile->zoom == zoom) {
			return tile;
		}
	}

	return NULL;
}

/* Returns an empty tile for what is missing of the latest request, or NULL. */
static tile_t *new_missing_tile(GlamePeaks *self)
{
	tile_t *tile;
	gint64 index;
	int i;

	for (index = self->first_tile; index <= self->last_tile; index++) {
		if (index * TILE_BUCKETS >= count_buckets(self, self->zoom)) {
			return NULL;
		}
		if (!find_tile(self, index, self->zoom)) {
			tile = g_new(tile_t, 1);
			tile->index = index;
			tile->zoom = self->zoom;
			tile->used = self->request;
			for (i = 0; i < TILE_BUCKETS; i++) {
				tile->peaks[i] = no_samples;
			}
			return tile;
		}
	}

	return NULL;
}

static void job_finished(GlameJob *job, GlamePeaks *self);

static void start_job(GlamePeaks *self)
{
	tile_t *tile;
	swfd_t fd;

	if (self->job || !self->zoom || !(tile = new_missing_tile(self))) {
		return;
	}
	fd = sw_open(gpsm_swfile_filename(self->track), O_RDONLY);
	if (fd == -1) {
		g_free(tile);
		return;
	}

	limit_blocks(self);
	self->work = g_new0(work_t, 1);
	self->work->fd = fd;
	self->work->block_size = self->block_size;
	self->work->pieces = g_array_new(FALSE, FALSE, sizeof(piece_t));
	self->work->tile = tile;
	plan_work(self, self->work);

	self->job = glame_job_new(read_pieces, self->work, free_work);
	g_signal_connect_object(self->job, "finished",
				G_CALLBACK(job_finished), self, 0);
}

static void drop_job(GlamePeaks *self)
{
	g_clear_object(&self->job);
	self->work = NULL;
}

/* Merges the whole blocks among the pieces into the sorted blocks. */
static void keep_blocks(GlamePeaks *self, GArray *pieces)
{
	GArray *old = self->blocks;
	GArray *new = g_array_sized_new(FALSE, FALSE, sizeof(block_t),
					old->len + pieces->len);
	block_t *block;
	piece_t *piece;
	guint i, next = 0;

	for (i = 0; i < pieces->len; i++) {
		piece = &g_array_index(pieces, piece_t, i);
		if (!piece->keep) {
			continue;
		}
		for (; next < old->len; next++) {
			block = &g_array_index(old, block_t, next);
			if (block->start > piece->block.start) {
				break;
			}
			g_array_append_val(new, *block);
		}
		g_array_append_val(new, piece->block);
	}
	if (next < old->len) {
		g_array_append_vals(new, &g_array_index(old, block_t, next),
				    old->len - next);
	}
	self->blocks = new;
	g_array_unref(old);
}

static void keep_tile(GlamePeaks *self, work_t *work)
{
	tile_t *tile;
	piece_t *piece;
	guint i;

	for (i = 0; i < work->pieces->len; i++) {
		piece = &g_array_index(work->pieces, piece_t, i);
		add_peak(&work->tile->peaks[piece->bucket], &piece->block.peak);
	}

	/* Drop the oldest. The latest request needs fewer than MAX_TILES. */
	for (i = 0; self->tiles->len >= MAX_TILES; ) {
		tile = g_ptr_array_index(self->tiles, i);
		if (tile->used != self->request) {
			g_ptr_array_remove_index(self->tiles, i);
		} else {
			i++;
		}
	}
	g_ptr_array_add(self->tiles, g_steal_pointer(&work->tile));
}

static void job_finished(GlameJob *job, GlamePeaks *self)
{
	work_t *work = self->work;

	/* A handler may drop us. */
	g_object_ref(self);

	keep_blocks(self, work->pieces);
	if (work->complete) {
		keep_tile(self, work);
	}
	/* The data stays until all handlers of "finished" have run. */
	drop_job(self);
	if (work->complete) {
		g_signal_emit(self, changed_signal, 0);
	}
	if (self->track) {
		start_job(self);
	}

	g_object_unref(self);
}

/* The samples from pos to pos + removed are gone, and there are added new ones
 * in their place. */
static void replace_samples(GlamePeaks *self, gint64 pos, gint64 removed,
			    gint64 added)
{
	const gint64 end = added == removed ? pos + removed : G_MAXINT64;
	block_t *block;
	tile_t *tile;
	guint i, first, last;

	for (i = self->tiles->len; i-- > 0; ) {
		tile = g_ptr_array_index(self->tiles, i);
		if (tile_end(tile) > pos && tile_start(tile) < end) {
			g_ptr_array_remove_index_fast(self->tiles, i);
		}
	}
	/* It may have read samples that a change had moved for a moment, for
	 * example between the two steps of replacing. "changed" makes the user
	 * ask again, which starts a new one. */
	drop_job(self);

	/* The blocks behind the change move, but stay valid. */
	first = last = find_block(self, pos);
	for (i = first; i < self->blocks->len; i++) {
		block = &g_array_index(self->blocks, block_t, i);
		if (block->start < pos + removed) {
			last = i + 1;
		} else {
			block->start += added - removed;
		}
	}
	g_array_remove_range(self->blocks, first, last - first);
	self->length += added - removed;
}

static void handle_samples(glsig_handler_t *handler, long sig, va_list va)
{
	GlamePeaks *self = glsig_handler_private(handler);
	gpsm_swfile_t *track;
	long pos, size;

	GLSIGH_GETARGS3(va, track, pos, size);
	switch (sig) {
	case GPSM_SIG_SWFILE_INSERT:
		replace_samples(self, pos, 0, size);
		break;
	case GPSM_SIG_SWFILE_CUT:
		replace_samples(self, pos, size, 0);
		break;
	default:
		replace_samples(self, pos, size, size);
	}
	g_signal_emit(self, changed_signal, 0);
}

static void detach(GlamePeaks *self)
{
	g_clear_pointer(&self->sample_signals, glame_forward_free);
	g_clear_pointer(&self->item_signals, glame_forward_free);
	drop_job(self);
	self->track = NULL;
}

static void handle_destroy(glsig_handler_t *handler, long sig, va_list va)
{
	GlamePeaks *self = glsig_handler_private(handler);

	detach(self);
	replace_samples(self, 0, self->length, 0);
	g_signal_emit(self, changed_signal, 0);
}

gboolean glame_peaks_get(GlamePeaks *self, gint64 first, int n, int zoom,
			 glame_peak_t *peaks)
{
	gboolean complete = TRUE;
	tile_t *tile = NULL;
	gint64 bucket;
	int i;

	g_return_val_if_fail(GLAME_IS_PEAKS(self), FALSE);
	g_return_val_if_fail(first >= 0 && zoom > 0, FALSE);
	g_return_val_if_fail(n > 0 && n <= GLAME_PEAKS_MAX_BUCKETS, FALSE);

	self->request++;
	self->zoom = zoom;
	self->first_tile = first / TILE_BUCKETS;
	self->last_tile = (first + n - 1) / TILE_BUCKETS;

	for (i = 0; i < n; i++) {
		bucket = first + i;
		peaks[i] = no_samples;
		if (bucket >= count_buckets(self, zoom)) {
			continue;
		}
		if (i == 0 || bucket % TILE_BUCKETS == 0) {
			tile = find_tile(self, bucket / TILE_BUCKETS, zoom);
		}
		if (tile) {
			tile->used = self->request;
			peaks[i] = tile->peaks[bucket % TILE_BUCKETS];
		} else {
			complete = FALSE;
		}
	}
	if (!complete) {
		start_job(self);
	}

	return complete;
}

GlamePeaks *glame_peaks_new(gpsm_swfile_t *track)
{
	GlamePeaks *self = g_object_new(GLAME_TYPE_PEAKS, NULL);

	self->track = track;
	self->length = gpsm_item_hsize(track);
	self->sample_signals = glame_forward_new(gpsm_item_emitter(track),
		GPSM_SIG_SWFILE_INSERT | GPSM_SIG_SWFILE_CUT
		| GPSM_SIG_SWFILE_CHANGED,
		GLAME_FORWARD_3_ARGS, handle_samples, self);
	self->item_signals = glame_forward_new(gpsm_item_emitter(track),
		GPSM_SIG_ITEM_DESTROY,
		GLAME_FORWARD_1_ARG, handle_destroy, self);

	return self;
}

static void glame_peaks_dispose(GObject *object)
{
	detach(GLAME_PEAKS(object));

	G_OBJECT_CLASS(glame_peaks_parent_class)->dispose(object);
}

static void glame_peaks_finalize(GObject *object)
{
	GlamePeaks *self = GLAME_PEAKS(object);

	g_ptr_array_unref(self->tiles);
	g_array_unref(self->blocks);

	G_OBJECT_CLASS(glame_peaks_parent_class)->finalize(object);
}

static void glame_peaks_class_init(GlamePeaksClass *class)
{
	GObjectClass *object_class = G_OBJECT_CLASS(class);

	object_class->dispose = glame_peaks_dispose;
	object_class->finalize = glame_peaks_finalize;

	changed_signal = g_signal_new("changed", GLAME_TYPE_PEAKS,
				      G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
				      G_TYPE_NONE, 0);
}

static void glame_peaks_init(GlamePeaks *self)
{
	self->tiles = g_ptr_array_new_with_free_func(g_free);
	self->blocks = g_array_new(FALSE, FALSE, sizeof(block_t));
	self->block_size = MIN_BLOCK_SIZE;
}
