/*
 * glame_item.h - groups and tracks for GTK list widgets
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_ITEM_H
#define _GLAME_ITEM_H

#include <gio/gio.h>
#include "gpsm.h"

/* Stands for a gpsm item, and follows its changes. While somebody references
 * it, glame_item_get() returns the same object, also after the item moved to
 * another group. Use it from the main thread, and change the tree only there.
 *
 * Handlers of its signals, and of the lists, must not change the tree: gpsm may
 * be in the middle of a change. Do it later, for example with g_idle_add().
 *
 * Properties, all read-only:
 * - "label"
 * - "size": in samples
 * - "tracks": the number of tracks, for a group its height in tracks
 * - "duration": in seconds, or -1.0 if there is no common samplerate
 * - "samplerate": in Hz. For a group, the one that all its tracks have, or -1.
 * - "position": the stereo position of a track in radians, from left to right
 *   like FILTER_PIPEPOS_*. 0.0 for groups.
 * - "gone": TRUE once the item is destroyed. The label is then empty, and the
 *   others are like in a group without tracks. */
#define GLAME_TYPE_ITEM (glame_item_get_type())
G_DECLARE_FINAL_TYPE(GlameItem, glame_item, GLAME, ITEM, GObject)

/* Returns a new reference. Do not call this in a handler for
 * GPSM_SIG_ITEM_DESTROY of the same item: a new object would never learn that
 * the item is gone. */
GlameItem *glame_item_get(gpsm_item_t *gpsm);

/* Returns NULL if the item is gone. */
gpsm_item_t *glame_item_get_gpsm(GlameItem *self);

/* A name must not be empty, or that of a special group: the engine finds those
 * by name. The label that the item has already is always fine. */
gboolean glame_item_accepts_label(GlameItem *self, const char *label);

/* Drops spaces around the label. Returns FALSE and changes nothing if the item
 * does not accept it, or is gone. */
gboolean glame_item_set_label(GlameItem *self, const char *label);

/* Returns a new reference to a list of the GlameItems in a group, which
 * follows the group as long as the list exists. It becomes empty when the group
 * is destroyed. Returns NULL for a track or if the item is gone, as
 * GtkTreeListModel expects it. */
GListModel *glame_item_get_children(GlameItem *self);

#endif
