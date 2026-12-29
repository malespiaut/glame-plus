/*
 * glame_export.h - the export dialog
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_EXPORT_H
#define _GLAME_EXPORT_H

#include <adwaita.h>
#include "glame_item.h"

/* Writes a group or a track to an audio file. Starts with the settings of the
 * last export. Closing the dialog cancels a running export.
 *
 * The signal "started" comes when the export has its own copy of the tracks.
 * The file does not get later changes. The signal "exported" comes when the
 * file is complete. */
#define GLAME_TYPE_EXPORT (glame_export_get_type())
G_DECLARE_FINAL_TYPE(GlameExport, glame_export, GLAME, EXPORT, AdwDialog)

/* Exports length samples from start on, for example a selection. Without
 * length, up to the end. */
GlameExport *glame_export_new(GlameItem *item, long start, long length);

/* Exports to this file with the settings of the dialog. Replaces an existing
 * file at the end, without asking. The dialog then closes, or shows the
 * error. */
void glame_export_run(GlameExport *self, const char *filename);

#endif
