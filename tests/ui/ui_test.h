/*
 * ui_test.h - what the tests of the GTK interface share
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _UI_TEST_H
#define _UI_TEST_H

#include <adwaita.h>

/* Each test program defines this. It calls ui_add_test() for its tests. */
void add_tests(void);

/* Adds a test that starts the application, calls body from the running main
 * loop, and checks that closing the window then quits without an error. */
void ui_add_test(const char *path, void (*body)(GtkWindow *window));

/* Runs the main loop until done(data) returns TRUE. Fails after a while. */
void ui_wait_until(gboolean (*done)(gpointer data), gpointer data);

/* Draws the window, with the dialogs inside it, and saves it in the directory
 * of the test program. Menus are surfaces of their own and do not appear. */
void ui_save_png(GtkWindow *window, const char *name);

/* Finds the text of a label or the tooltip of another widget. */
gboolean ui_has_label(GtkWidget *widget, const char *text);

/* Does what the widget has bound to the key. The widget needs no focus. */
void ui_press_key(GtkWidget *widget, guint key, GdkModifierType modifiers);

/* Gives the key to the widget with the focus, and to those around it, in the
 * capture phase and the bubble phase of GTK. */
void ui_type_key(GtkWindow *window, guint key, GdkModifierType modifiers);

#endif
