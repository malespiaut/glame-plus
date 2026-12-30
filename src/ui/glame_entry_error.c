/*
 * glame_entry_error.c - says why a text field refuses its text
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "glame_entry_error.h"

void glame_entry_set_error(GtkWidget *row, GtkLabel *label, const char *text)
{
	/* Screen readers ignore errors of a widget without the focus, and the
	 * text inside of the row has it. */
	GtkAccessible *focus = GTK_ACCESSIBLE(gtk_editable_get_delegate(
		GTK_EDITABLE(row)));

	gtk_label_set_text(label, text ? text : "");
	gtk_widget_set_visible(GTK_WIDGET(label), text != NULL);
	if (text) {
		gtk_widget_add_css_class(row, "error");
	} else {
		gtk_widget_remove_css_class(row, "error");
	}
	/* Before 4.16, GTK cannot pass on the relation to an error message:
	 * it takes one widget, but reads a list. */
	if (gtk_check_version(4, 16, 0)) {
		gtk_accessible_update_property(focus,
			GTK_ACCESSIBLE_PROPERTY_DESCRIPTION, text ? text : "",
			-1);
	} else {
		gtk_accessible_update_relation(focus,
			GTK_ACCESSIBLE_RELATION_ERROR_MESSAGE, label, NULL, -1);
	}
	gtk_accessible_update_state(focus, GTK_ACCESSIBLE_STATE_INVALID, text
				    ? GTK_ACCESSIBLE_INVALID_TRUE
				    : GTK_ACCESSIBLE_INVALID_FALSE, -1);
}
