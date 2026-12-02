EXTRA_PROGRAMS = xscanimage xcam
bin_PROGRAMS = scanadf $(GUI_PROGS) 

noinst_HEADERS = font_6x11.h gtkglue.h preferences.h preview.h progress.h xscanimage-gimp-1_0-compat.h

xscanimage_SOURCES = xscanimage.c progress.c preview.c preferences.c gtkglue.c gettext.h
xscanimage_CPPFLAGS = $(SANE_CFLAGS) $(GIMP_CFLAGS) $(GTK_CFLAGS) -I$(top_srcdir)/include
xscanimage_LDADD = $(top_builddir)/sanei/libsanei.a $(top_builddir)/libgtk/libgtksane.a $(SANE_LIBS) $(GIMP_LIBS) $(GTK_LIBS)

xcam_SOURCES = xcam.c preferences.c gtkglue.c gettext.h
xcam_CPPFLAGS = $(SANE_CFLAGS) $(GTK_CFLAGS) -I$(top_srcdir)/include
xcam_LDADD =  $(top_builddir)/sanei/libsanei.a $(top_builddir)/libgtk/libgtksane.a $(SANE_LIBS) $(GTK_LIBS)

scanadf_SOURCES = scanadf.c gettext.h
scanadf_CPPFLAGS = $(SANE_CFLAGS) -I$(top_srcdir)/include
scanadf_LDADD =  $(top_builddir)/sanei/libsanei.a $(SANE_LIBS)

