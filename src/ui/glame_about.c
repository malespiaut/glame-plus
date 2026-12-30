/*
 * glame_about.c - who made GLAME
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <config.h>
#include <glib/gi18n.h>
#include "glame_about.h"
#include "glame_application.h"

/* From AUTHORS, CREDITS and the about dialog of GLAME 2.0.1 */
static const char *developers[] = {
	"Alexander Ehlert",
	"Johannes Hirche",
	"Richard Guenther",
	"Daniel Kobras",
	"Joe Navratil",
	NULL
};

static const char *documenters[] = {
	"Richard Guenther",
	"Daniel Kobras",
	"Alexander Ehlert",
	NULL
};

static const char *artists[] = {
	"Jesse Duke",
	"Kristian Korseby",
	NULL
};

static const char *contributors[] = {
	"Richard Furse",
	"Stuart Purdie",
	"Laurent Georget",
	"Tim (timecop)",
	"Martin Glaser",
	"Clinton Ebadi",
	"Mario Lang",
	"Jim Garrison",
	"David A. Bartold",
	"Ben De Rydt",
	"Linus Torvalds",
	"Dirk Staneker",
	NULL
};

void glame_about_show(GtkWidget *parent)
{
	AdwDialog *dialog = adw_about_dialog_new();

	g_object_set(dialog,
		     "application-name", "GLAME",
		     "application-icon", GLAME_APPLICATION_ID,
		     "developer-name", _("The GLAME authors"),
		     "version", VERSION,
		     "comments", _("GNU/Linux Audio Mechanics, an audio "
				   "editor"),
		     "website", "https://github.com/malespiaut/glame-plus",
		     "issue-url",
		     "https://github.com/malespiaut/glame-plus/issues",
		     "copyright", "© 1999-2004 R. Guenther, A. Ehlert, "
		     "J. Hirche, D. Kobras and others",
		     "license-type", GTK_LICENSE_GPL_2_0,
		     "developers", developers,
		     "documenters", documenters,
		     "artists", artists,
		     "translator-credits", "Daniel Kobras\nLaurent Georget\n"
		     "Benno Senoner\nAllan Lyckegaard",
		     NULL);
	adw_about_dialog_add_credit_section(ADW_ABOUT_DIALOG(dialog),
					    _("Contributors"), contributors);
	adw_dialog_present(dialog, parent);
}
