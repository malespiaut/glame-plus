INCLUDES = -I@top_srcdir@/src/include -I@top_srcdir@/src/gui -I@top_srcdir@/src/gui/edit_filter -I@top_srcdir@/src/filter -I@top_srcdir@/src/swapfile -I@top_srcdir@/src/hash -I@top_srcdir@/src/glmid -I@top_srcdir@/src/gui -DPKGPIXMAPSDIR=\"$(pkgpixmapsdir)\" $(GLAME_GUI_INCLUDEDIR)

EXTRA_DIST = main.c

Multimediadir = $(datadir)/gnome/apps/Multimedia

if BUILD_GUI
#bin_PROGRAMS = edit_filter
noinst_LTLIBRARIES = libeditfilter.la
endif
GLIB_GENMARSHAL=glib-genmarshal
edit_filter_marshal.h: edit_filter_marshal.list
	( GLIB_GENMARSHAL --prefix=edit_filter_marshal edit_filter_marshal.list --header > edit_filter_marshal.tmp \
	&& mv edit_filter_marshal.tmp edit_filter_marshal.h ) \
	|| ( rm -f edit_filter_marshal.tmp && exit 1 )

edit_filter_marshal.c: edit_filter_marshal.h
	( GLIB_GENMARSHAL --prefix=edit_filter_marshal edit_filter_marshal.list --body > edit_filter_marshal.tmp \
	&& mv edit_filter_marshal.tmp edit_filter_marshal.c ) \
	|| ( rm -f edit_filter_marshal.tmp && exit 1 )
						      
libeditfilter_la_SOURCES = canvasfilter.c canvaspipe.c canvasport.c \
	glamecanvas.c canvasitem.h glamecanvas.h \
	filtereditgui.c filtereditgui.h \
	edit_filter_marshal.h edit_filter_marshal.c

$(libeditfilter_la_OBJECTS):	edit_filter_marshal.h

#edit_filter_SOURCES = main.c 
#edit_filter_LDADD = ../../plugins/libglamebuiltins.la ../../glmid/libglame.la \
#	libeditfilter.la ../libglameguiutils.la \
#	$(GLAME_GUI_LIBDIR) $(GLAME_GUI_LIBS)
#edit_filter_LDFLAGS = -export-dynamic

