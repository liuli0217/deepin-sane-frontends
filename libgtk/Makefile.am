if BUILD_GTK_LIB
    noinst_LIBRARIES = libgtksane.a
endif

noinst_HEADERS = gtk3curve.h gtk3gamma.h gtk3ruler.h utils-gtk.h

libgtksane_a_SOURCES = gtk3curve.c \
                        gtk3gamma.c \
                        gtk3ruler.c \
                        utils-gtk.c

libgtksane_a_CFLAGS = $(GTK_CFLAGS)

