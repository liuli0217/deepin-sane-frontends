// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef __GTK_SANE_RULER_H__
#define __GTK_SANE_RULER_H__

/*
 * Customized ruler class for inkscape
 *
 * Authors:
 *   Lauris Kaplinski <lauris@kaplinski.com>
 *   Frank Felfe <innerspace@iname.com>
 *
 * Copyright (C) 1999-2002 authors
 *
 * Released under GNU GPL v2+, read the file 'COPYING' for more information.
 */

#include <gtk/gtk.h>
#include <glib.h>

G_BEGIN_DECLS

#define GTK_SANE_TYPE_RULER            (gtk_sane_ruler_get_type ())
#define GTK_SANE_RULER(obj)            (G_TYPE_CHECK_INSTANCE_CAST ((obj), GTK_SANE_TYPE_RULER, GtkSaneRuler))
#define GTK_SANE_RULER_CLASS(klass)    (G_TYPE_CHECK_CLASS_CAST ((klass), GTK_SANE_TYPE_RULER, GtkSaneRulerClass))
#define GTK_SANE_IS_RULER(obj)         (G_TYPE_CHECK_INSTANCE_TYPE ((obj), GTK_SANE_TYPE_RULER))
#define GTK_SANE_IS_RULER_CLASS(klass) (G_TYPE_CHECK_CLASS_TYPE ((klass), GTK_SANE_TYPE_RULER))
#define GTK_SANE_RULER_GET_CLASS(obj)  (G_TYPE_INSTANCE_GET_CLASS ((obj), GTK_SANE_TYPE_RULER, GtkSaneRulerClass))

typedef struct _GtkSaneRuler         GtkSaneRuler;
typedef struct _GtkSaneRulerClass    GtkSaneRulerClass;
typedef struct _GtkSaneRulerPrivate GtkSaneRulerPrivate;

struct _GtkSaneRuler
{
  GtkWidget parent_instance;
};

struct _GtkSaneRulerClass
{
  GtkWidgetClass parent_class;
};

typedef enum
{
  GTK_SANE_RULER_METRIC_DECIMAL = 0,
  GTK_SANE_RULER_METRIC_INCHES,
#if 0
  GTK_SANE_RULER_METRIC_FEET,
  GTK_SANE_RULER_METRIC_YARDS,
#endif
} GtkSaneRulerMetricUnit;

GType           gtk_sane_ruler_get_type            (void) G_GNUC_CONST;

GtkWidget*      gtk_sane_ruler_new                 (GtkOrientation  orientation);

void            gtk_sane_ruler_add_track_widget    (GtkSaneRuler        *ruler,
		                              GtkWidget      *widget);
void            gtk_sane_ruler_remove_track_widget (GtkSaneRuler        *ruler,
		                              GtkWidget      *widget);

void            gtk_sane_ruler_set_unit            (GtkSaneRuler        *ruler,
                                              GtkSaneRulerMetricUnit unit);
GtkSaneRulerMetricUnit gtk_sane_ruler_get_unit            (GtkSaneRuler        *ruler);
void            gtk_sane_ruler_set_position        (GtkSaneRuler        *ruler,
                                              gdouble         set_position);
gdouble         gtk_sane_ruler_get_position        (GtkSaneRuler        *ruler);
void            gtk_sane_ruler_set_range           (GtkSaneRuler        *ruler,
                                              gdouble         lower,
                                              gdouble         upper,
                                              gdouble         max_size);
void            gtk_sane_ruler_get_range           (GtkSaneRuler        *ruler,
                                              gdouble        *lower,
                                              gdouble        *upper,
                                              gdouble        *max_size);

G_END_DECLS

#endif /* __GTK_SANE_RULER_H__ */
