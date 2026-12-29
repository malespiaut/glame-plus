/*
 * glame_network_window.c - a window of the network editor
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "glame_forward.h"
#include "glame_network_view.h"
#include "glame_network_window.h"

struct _GlameNetworkWindow {
	AdwApplicationWindow parent_instance;

	GtkScrolledWindow *scrolled;

	filter_t *net;		/* NULL once deleted */
	glame_forward_t *forward;
};

G_DEFINE_FINAL_TYPE(GlameNetworkWindow, glame_network_window,
		    ADW_TYPE_APPLICATION_WINDOW)

static void properties_clicked(GlameNetworkWindow *self)
{
	gtk_widget_activate_action(gtk_scrolled_window_get_child(
					   self->scrolled),
				   "network.network-properties", NULL);
}

static void forget_network(GlameNetworkWindow *self)
{
	g_clear_pointer(&self->forward, glame_forward_free);
	self->net = NULL;
}

static void deleted_signal(glsig_handler_t *handler, long sig, va_list va)
{
	GlameNetworkWindow *self = glsig_handler_private(handler);

	forget_network(self);
	gtk_window_destroy(GTK_WINDOW(self));
}

static void glame_network_window_dispose(GObject *object)
{
	forget_network(GLAME_NETWORK_WINDOW(object));

	G_OBJECT_CLASS(glame_network_window_parent_class)->dispose(object);
}

static void glame_network_window_class_init(GlameNetworkWindowClass *class)
{
	GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(class);

	G_OBJECT_CLASS(class)->dispose = glame_network_window_dispose;

	gtk_widget_class_set_template_from_resource(widget_class,
		"/io/github/malespiaut/Glame/glame_network_window.ui");
	gtk_widget_class_bind_template_child(widget_class, GlameNetworkWindow,
					     scrolled);
	gtk_widget_class_bind_template_callback(widget_class,
						properties_clicked);
}

static void glame_network_window_init(GlameNetworkWindow *self)
{
	gtk_widget_init_template(GTK_WIDGET(self));
}

void glame_network_window_open(GtkWidget *parent, filter_t *net)
{
	GtkApplication *app = gtk_window_get_application(
		GTK_WINDOW(gtk_widget_get_root(parent)));
	GlameNetworkWindow *self;
	GtkWidget *view;
	GList *item;
	char *title;

	for (item = gtk_application_get_windows(app); item;
	     item = item->next) {
		if (GLAME_IS_NETWORK_WINDOW(item->data)
		    && GLAME_NETWORK_WINDOW(item->data)->net == net) {
			gtk_window_present(item->data);
			return;
		}
	}

	title = g_utf8_make_valid(filter_name(net) ? filter_name(net) : "",
				  -1);
	self = g_object_new(GLAME_TYPE_NETWORK_WINDOW, "application", app,
			    "title", title, NULL);
	g_free(title);
	self->net = net;
	self->forward = glame_forward_new(filter_emitter(net),
					  GLSIG_FILTER_DELETED,
					  GLAME_FORWARD_1_ARG,
					  deleted_signal, self);
	view = glame_network_view_new(net);
	gtk_scrolled_window_set_child(self->scrolled, view);
	gtk_window_set_focus(GTK_WINDOW(self), view);
	gtk_window_present(GTK_WINDOW(self));
}
