if BUILD_GTK_LIB
    noinst_LIBRARIES = libgtksane.a
endif

noinst_HEADERS = sane-curve.h sane-gamma-curve.h sane-ruler.h

libgtksane_a_SOURCES = sane-curve.c \
                        sane-gamma-curve.c \
                        sane-ruler.c

libgtksane_a_CFLAGS = $(GTK_CFLAGS)

