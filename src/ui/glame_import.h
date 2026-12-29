/*
 * glame_import.h - the import dialog
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _GLAME_IMPORT_H
#define _GLAME_IMPORT_H

#include <adwaita.h>
#include "glame_item.h"

/* Shows information about files, and imports them on request. Closes when all
 * files are imported. If there is something to tell about one, it stays open
 * and says so in the row of the file. Cancelling keeps the files that are
 * already imported. */
#define GLAME_TYPE_IMPORT (glame_import_get_type())
G_DECLARE_FINAL_TYPE(GlameImport, glame_import, GLAME, IMPORT, AdwDialog)

/* The list has a GFile for each file. Each becomes a group at the end of the
 * group target. */
GlameImport *glame_import_new(GListModel *files, GlameItem *target);

#endif
