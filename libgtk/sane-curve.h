/* Copyright (C) 2016 Benoit Touchette
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation version
 * 2.1 of the License.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library. If not, see <http://www.gnu.org/licenses/>.
 */

#ifndef __SANE_CURVE_H__
#define __SANE_CURVE_H__

#include <gtk/gtk.h>

#define GTK_SANE_TYPE_CURVE                  (gtk_sane_curve_get_type ())
#define GTK_SANE_CURVE(obj)                  (G_TYPE_CHECK_INSTANCE_CAST ((obj), GTK_SANE_TYPE_CURVE, GtkSaneCurve))
#define GTK_SANE_IS_CURVE(obj)               (G_TYPE_CHECK_INSTANCE_TYPE ((obj), GTK_SANE_TYPE_CURVE))
#define GTK_SANE_CURVE_CLASS(klass)          (G_TYPE_CHECK_CLASS_CAST  ((klass), GTK_SANE_TYPE_CURVE, GtkSaneCurveClass))
#define GTK_SANE_IS_CURVE_CLASS(klass)       (G_TYPE_CHECK_CLASS_TYPE  ((klass), GTK_SANE_TYPE_CURVE))
#define GTK_SANE_CURVE_GET_CLASS(obj)        (G_TYPE_INSTANCE_GET_CLASS  ((obj), GTK_SANE_TYPE_CURVE, GtkSaneCurveClass))

#define GTK_SANE_TYPE_CURVE_TYPE             (gtk_sane_curve_type_get_type ())

typedef enum
{
  GTK_SANE_CURVE_GRID_MICRO,
  GTK_SANE_CURVE_GRID_SMALL,
  GTK_SANE_CURVE_GRID_MEDIUM,
  GTK_SANE_CURVE_GRID_LARGE,
  GTK_SANE_CURVE_GRID_XLARGE
} GtkSaneCurveGridSize;


typedef enum
{
  GTK_SANE_CURVE_TYPE_LINEAR,       /* linear interpolation */
  GTK_SANE_CURVE_TYPE_SPLINE,       /* spline interpolation */
  GTK_SANE_CURVE_TYPE_FREE          /* free form curve */
} GtkSaneCurveType;

typedef struct _GtkSaneCurve           GtkSaneCurve;
typedef struct _GtkSaneCurveClass      GtkSaneCurveClass;
typedef struct _GtkSaneCurvePrivate    GtkSaneCurvePrivate;
typedef struct _GtkSaneCurveColor      GtkSaneCurveColor;
typedef struct _GtkSaneCurveData       GtkSaneCurveData;
typedef struct _GtkSaneCurveVector     GtkSaneCurveVector;
typedef struct _GtkSaneCurvePoint      GtkSaneCurvePoint;

struct _GtkSaneCurvePoint
{
  gint x;
  gint y;
};

struct _GtkSaneCurveColor
{
  gfloat red;
  gfloat green;
  gfloat blue;
  gfloat alpha;
};

struct _GtkSaneCurveVector
{
  gfloat x;
  gfloat y;
};

struct _GtkSaneCurveData
{
  gchar            *description;

  GtkSaneCurveType     curve_type;

  gint              n_points;
  GtkSaneCurvePoint   *d_point;

  gint              n_cpoints;
  GtkSaneCurveVector  *d_cpoints;
};

struct _GtkSaneCurve
{
  GtkWidget parent_instance;
};

struct _GtkSaneCurveClass
{
  GtkWidgetClass parent_class;

  void (* curve_type_changed) (GtkSaneCurve *curve);

  /* Padding for future expansion */
  gpointer padding[8];
};

GType gtk_sane_curve_type_get_type (void);
GType gtk_sane_curve_get_type (void) G_GNUC_CONST;
GtkWidget*  gtk_sane_curve_new (void);

void gtk_sane_curve_reset                             (GtkWidget         *widget);
void gtk_sane_curve_set_gamma                         (GtkWidget         *widget,
                                                   gfloat             gamma_);
void gtk_sane_curve_set_range                         (GtkWidget         *widget,
                                                   gfloat             min_x,
                                                   gfloat             max_x,
                                                   gfloat             min_y,
                                                   gfloat             max_y);
void gtk_sane_curve_get_vector                        (GtkWidget         *widget,
                                                   gint               veclen,
                                                   gfloat             vector[]);
void gtk_sane_curve_set_vector                        (GtkWidget         *widget,
                                                   gint               veclen,
                                                   gfloat             vector[]);
void gtk_sane_curve_set_curve_type                    (GtkWidget         *widget,
                                                   GtkSaneCurveType      type);

void gtk_sane_curve_set_color_background_rgba         (GtkWidget         *widget,
                                                   gfloat             r,
                                                   gfloat             g,
                                                   gfloat             b,
                                                   gfloat             a);
void gtk_sane_curve_set_color_grid_rgba               (GtkWidget         *widget,
                                                   gfloat             r,
                                                   gfloat             g,
                                                   gfloat             b,
                                                   gfloat             a);
void gtk_sane_curve_set_color_curve_rgba              (GtkWidget         *widget,
                                                   gfloat             r,
                                                   gfloat             g,
                                                   gfloat             b,
                                                   gfloat             a);
void gtk_sane_curve_set_color_cpoint_rgba             (GtkWidget         *widget,
                                                   gfloat             r,
                                                   gfloat             g,
                                                   gfloat             b,
                                                   gfloat             a);

GtkSaneCurveType  gtk_sane_curve_get_curve_type                    (GtkWidget         *widget);

void gtk_sane_curve_set_grid_size                     (GtkWidget          *widget,
                                                   GtkSaneCurveGridSize   size);
GtkSaneCurveGridSize gtk_sane_curve_get_grid_size        (GtkWidget          *widget);

#endif /* __SANE_CURVE_H__ */
