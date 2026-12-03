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

/* Portions of this code Copyright (C) 1997 David Mosberger and
 * Copyright (C) 1997 - 2000 GTK+ Team.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include <gtk/gtk.h>

#include "sane-curve.h"

#ifdef DEBUG
#define DEBUG_INFO g_print
#define DEBUG_ERROR g_printerr
#else
#define DEBUG_INFO(...)
#define DEBUG_ERROR(...)
#endif

static guint curve_type_changed_signal = 0;

#define SANE_CURVE_PARAM_READABLE G_PARAM_READABLE|G_PARAM_STATIC_NAME|G_PARAM_STATIC_NICK|G_PARAM_STATIC_BLURB
#define SANE_CURVE_PARAM_WRITABLE G_PARAM_WRITABLE|G_PARAM_STATIC_NAME|G_PARAM_STATIC_NICK|G_PARAM_STATIC_BLURB
#define SANE_CURVE_PARAM_READWRITE G_PARAM_READWRITE|G_PARAM_STATIC_NAME|G_PARAM_STATIC_NICK|G_PARAM_STATIC_BLURB

#define RADIUS            3 /* radius of the control points */
#define MIN_DISTANCE      8 /* min distance between control points */

/* Cursor names understood by gtk_widget_set_cursor_from_name().  */
#define CURSOR_DEFAULT    "default"
#define CURSOR_GRAB       "grab"
#define CURSOR_CROSSHAIR  "crosshair"
#define CURSOR_PENCIL     "pencil"

struct _GtkSaneCurvePrivate
{
  const gchar *cursor_name;

  gfloat min_x;
  gfloat max_x;
  gfloat min_y;
  gfloat max_y;

  GtkSaneCurveColor background;
  GtkSaneCurveColor cpoint;
  GtkSaneCurveColor grid;
  GtkSaneCurveColor curve;

  gint width;
  gint height;

  gint grab_point;
  gint last;

  gdouble drag_x;
  gdouble drag_y;

  GtkSaneCurveGridSize grid_size;
  GtkSaneCurveData curve_data;

  guint in_curve : 1;
  guint dragging : 1;
};

enum
{
  PROP_0,
  PROP_CURVE_TYPE,
  PROP_MIN_X,
  PROP_MAX_X,
  PROP_MIN_Y,
  PROP_MAX_Y
};

static void gtk_sane_curve_finalize             (GObject              *object);
static void gtk_sane_curve_dispose              (GObject              *object);
static void gtk_sane_curve_get_property         (GObject              *object,
                                                 guint                 param_id,
                                                 GValue               *value,
                                                 GParamSpec           *pspec);
static void gtk_sane_curve_set_property         (GObject              *object,
                                                 guint                 param_id,
                                                 const GValue         *value,
                                                 GParamSpec           *pspec);
static void gtk_sane_curve_size_graph           (GtkSaneCurve         *curve);
static void gtk_sane_curve_reset_vector         (GtkWidget            *widget);
static void gtk_sane_curve_interpolate          (GtkWidget            *widget,
                                                 gint                  width,
                                                 gint                  height);
static int project                              (gfloat                value,
                                                 gfloat                min,
                                                 gfloat                max,
                                                 int                   norm);
static gfloat unproject                         (gint                  value,
                                                 gfloat                min,
                                                 gfloat                max,
                                                 int                   norm);
static void spline_solve                        (int                   n,
                                                 gfloat                x[],
                                                 gfloat                y[],
                                                 gfloat                y2[]);
static gfloat spline_eval                       (int                   n,
                                                 gfloat                x[],
                                                 gfloat                y[],
                                                 gfloat                y2[],
                                                 gfloat                val);
static void gtk_sane_curve_draw_line            (cairo_t              *cr,
                                                 gdouble               x1,
                                                 gdouble               y1,
                                                 gdouble               x2,
                                                 gdouble               y2);
static void gtk_sane_curve_class_init           (GtkSaneCurveClass    *klass);
static void gtk_sane_curve_init                 (GtkSaneCurve         *self);
static void gtk_sane_curve_snapshot             (GtkWidget            *widget,
                                                 GtkSnapshot          *snapshot);
static void gtk_sane_curve_unroot               (GtkWidget            *widget);
static void gtk_sane_curve_drag_begin           (GtkGestureDrag       *gesture,
                                                 double                start_x,
                                                 double                start_y,
                                                 gpointer              data);
static void gtk_sane_curve_drag_update          (GtkGestureDrag       *gesture,
                                                 double                offset_x,
                                                 double                offset_y,
                                                 gpointer              data);
static void gtk_sane_curve_drag_end             (GtkGestureDrag       *gesture,
                                                 double                offset_x,
                                                 double                offset_y,
                                                 gpointer              data);
static void gtk_sane_curve_motion               (GtkEventControllerMotion *controller,
                                                 double                x,
                                                 double                y,
                                                 gpointer              data);
static void gtk_sane_curve_enter                (GtkEventControllerMotion *controller,
                                                 double                x,
                                                 double                y,
                                                 gpointer              data);
static void gtk_sane_curve_leave                (GtkEventControllerMotion *controller,
                                                 gpointer              data);

G_DEFINE_TYPE_WITH_PRIVATE (GtkSaneCurve, gtk_sane_curve, GTK_TYPE_WIDGET)

GType
gtk_sane_curve_type_get_type (void)
{
  static GType etype = 0;
  if (G_UNLIKELY(etype == 0))
    {
      static const GEnumValue values[] =
      {
        { GTK_SANE_CURVE_TYPE_LINEAR, "GTK_SANE_CURVE_TYPE_LINEAR", "linear" },
        { GTK_SANE_CURVE_TYPE_SPLINE, "GTK_SANE_CURVE_TYPE_SPLINE", "spline" },
        { GTK_SANE_CURVE_TYPE_FREE, "GTK_SANE_CURVE_TYPE_FREE", "free" },
        { 0, NULL, NULL }
      };
      etype = g_enum_register_static (g_intern_static_string ("GtkSaneCurveType"),
                                      values);
    }
  return etype;
}

static void
gtk_sane_curve_class_init (GtkSaneCurveClass *klass)
{
  GObjectClass *gobject_class;
  GtkWidgetClass *widget_class;

  DEBUG_INFO("class_init [S]\n");

  widget_class = GTK_WIDGET_CLASS (klass);

  widget_class->snapshot = gtk_sane_curve_snapshot;
  widget_class->unroot = gtk_sane_curve_unroot;

  gtk_widget_class_set_accessible_role (widget_class, GTK_ACCESSIBLE_ROLE_GENERIC);

  gobject_class = G_OBJECT_CLASS (klass);

  gobject_class->finalize = gtk_sane_curve_finalize;
  gobject_class->dispose = gtk_sane_curve_dispose;
  gobject_class->set_property = gtk_sane_curve_set_property;
  gobject_class->get_property = gtk_sane_curve_get_property;

  g_object_class_install_property (gobject_class,
                                   PROP_CURVE_TYPE,
                                   g_param_spec_enum ("curve-type",
                                       "Curve type",
                                       "Is this curve linear, spline interpolated, or free-form",
                                       GTK_SANE_TYPE_CURVE_TYPE,
                                       GTK_SANE_CURVE_TYPE_SPLINE,
                                       SANE_CURVE_PARAM_READWRITE));
  g_object_class_install_property (gobject_class,
                                   PROP_MIN_X,
                                   g_param_spec_float ("min-x",
                                       "Minimum X",
                                       "Minimum possible value for X",
                                       -G_MAXFLOAT,
                                       G_MAXFLOAT,
                                       0.0,
                                       SANE_CURVE_PARAM_READWRITE));
  g_object_class_install_property (gobject_class,
                                   PROP_MAX_X,
                                   g_param_spec_float ("max-x",
                                       "Maximum X",
                                       "Maximum possible X value",
                                       -G_MAXFLOAT,
                                       G_MAXFLOAT,
                                       1.0,
                                       SANE_CURVE_PARAM_READWRITE));
  g_object_class_install_property (gobject_class,
                                   PROP_MIN_Y,
                                   g_param_spec_float ("min-y",
                                       "Minimum Y",
                                       "Minimum possible value for Y",
                                       -G_MAXFLOAT,
                                       G_MAXFLOAT,
                                       0.0,
                                       SANE_CURVE_PARAM_READWRITE));
  g_object_class_install_property (gobject_class,
                                   PROP_MAX_Y,
                                   g_param_spec_float ("max-y",
                                       "Maximum Y",
                                       "Maximum possible Y value",
                                       -G_MAXFLOAT,
                                       G_MAXFLOAT,
                                       1.0,
                                       SANE_CURVE_PARAM_READWRITE));

  curve_type_changed_signal =
    g_signal_new ("curve-type-changed",
                  G_OBJECT_CLASS_TYPE (gobject_class),
                  G_SIGNAL_RUN_FIRST,
                  G_STRUCT_OFFSET (GtkSaneCurveClass, curve_type_changed),
                  NULL, NULL,
                  g_cclosure_marshal_VOID__VOID,
                  G_TYPE_NONE, 0);

  DEBUG_INFO("class_init [E]\n");
}

static void
gtk_sane_curve_init (GtkSaneCurve *self)
{
  GtkSaneCurvePrivate *priv;
  GtkGesture *drag;
  GtkEventController *motion;

  DEBUG_INFO("init [S]\n");

  priv = gtk_sane_curve_get_instance_private (self);

  /* Curve Data Points */
  priv->curve_data.description = NULL;
  priv->curve_data.n_points = 0;
  priv->curve_data.d_point = NULL;
  priv->curve_data.n_cpoints = 0;
  priv->curve_data.d_cpoints = NULL;
  priv->curve_data.curve_type = GTK_SANE_CURVE_TYPE_SPLINE;

  /* Misc */
  priv->cursor_name = CURSOR_DEFAULT;
  priv->grid_size = GTK_SANE_CURVE_GRID_LARGE;
  priv->height = 0;
  priv->grab_point = -1;

  /* Min & Max range */
  priv->min_x = 0.0;
  priv->max_x = 1.0;
  priv->min_y = 0.0;
  priv->max_y = 1.0;

  /* Default Colors */
  gtk_sane_curve_set_color_background_rgba (GTK_WIDGET(self), 1.0, 1.0, 1.0, 1.0);
  gtk_sane_curve_set_color_curve_rgba (GTK_WIDGET(self), 0.0, 0.0, 0.0, 1.0);
  gtk_sane_curve_set_color_grid_rgba (GTK_WIDGET(self), 0.0, 0.0, 0.0, 1.0);
  gtk_sane_curve_set_color_cpoint_rgba (GTK_WIDGET(self), 0.2, 0.2, 0.2, 1.0);

  drag = gtk_gesture_drag_new ();
  gtk_gesture_single_set_button (GTK_GESTURE_SINGLE (drag), GDK_BUTTON_PRIMARY);
  g_signal_connect (drag, "drag-begin", G_CALLBACK (gtk_sane_curve_drag_begin), self);
  g_signal_connect (drag, "drag-update", G_CALLBACK (gtk_sane_curve_drag_update), self);
  g_signal_connect (drag, "drag-end", G_CALLBACK (gtk_sane_curve_drag_end), self);
  gtk_widget_add_controller (GTK_WIDGET (self), GTK_EVENT_CONTROLLER (drag));

  motion = gtk_event_controller_motion_new ();
  g_signal_connect (motion, "motion", G_CALLBACK (gtk_sane_curve_motion), self);
  g_signal_connect (motion, "enter", G_CALLBACK (gtk_sane_curve_enter), self);
  g_signal_connect (motion, "leave", G_CALLBACK (gtk_sane_curve_leave), self);
  gtk_widget_add_controller (GTK_WIDGET (self), motion);

  gtk_sane_curve_size_graph (self);

  DEBUG_INFO("init [E]\n");
}

GtkWidget *
gtk_sane_curve_new (void)
{
  return g_object_new (GTK_SANE_TYPE_CURVE, NULL);
}

static void gtk_sane_curve_draw_line (cairo_t *cr,
                                      gdouble x1, gdouble y1,
                                      gdouble x2, gdouble y2)
{
  cairo_move_to (cr, x1, y1);
  cairo_line_to (cr, x2, y2);
  cairo_stroke (cr);
}

static void
gtk_sane_curve_snapshot (GtkWidget *widget, GtkSnapshot *snapshot)
{
  GtkSaneCurvePrivate *priv;
  gint              last_x = 0, last_y = 0;
  gint              i;
  gint              width, height;
  GtkSaneCurve     *curve;
  gfloat            grid;
  gfloat            wm, hm;
  graphene_rect_t   bounds;
  cairo_t          *cr;

  curve = GTK_SANE_CURVE (widget);
  priv = gtk_sane_curve_get_instance_private (curve);

  DEBUG_INFO("snapshot [S]\n");

  width = gtk_widget_get_width (widget);
  height = gtk_widget_get_height (widget);

  DEBUG_INFO("%d x %d\n", width, height);

  if (width <= 0 || height <= 0)
    return;

  if (priv->height != height ||
      priv->curve_data.n_points != width)
    {
      gtk_sane_curve_interpolate (widget,
                              width - RADIUS * 2,
                              height - RADIUS * 2);
    }

  graphene_rect_init (&bounds, 0, 0, width, height);
  cr = gtk_snapshot_append_cairo (snapshot, &bounds);

  cairo_set_source_rgba (cr,
                         priv->background.red,
                         priv->background.green,
                         priv->background.blue,
                         priv->background.alpha);
  cairo_paint (cr);

  cairo_set_line_cap (cr, CAIRO_LINE_CAP_ROUND);

  switch (priv->grid_size)
    {
      default:
      case GTK_SANE_CURVE_GRID_MICRO:
        grid = 10.0;
        break;
      case GTK_SANE_CURVE_GRID_SMALL:
        grid = 8.0;
        break;
      case GTK_SANE_CURVE_GRID_MEDIUM:
        grid = 6.0;
        break;
      case GTK_SANE_CURVE_GRID_LARGE:
        grid = 4.0;
        break;
      case GTK_SANE_CURVE_GRID_XLARGE:
        grid = 2.0;
    }

  wm = width - (RADIUS * 2);
  hm = height - (RADIUS * 2);

  /* Draw grid */
  for (i = 0; i < (int)grid+1; i++)
    {
      cairo_set_line_width (cr, 0.5);
      cairo_set_source_rgba (cr,
                             priv->grid.red,
                             priv->grid.green,
                             priv->grid.blue,
                             priv->grid.alpha);
      gdouble x1 = RADIUS;
      gdouble y1 = i * (hm / grid) + RADIUS;
      gdouble x2 = wm + RADIUS;
      gdouble y2 = i * (hm / grid) + RADIUS;
      gtk_sane_curve_draw_line (cr, x1, y1, x2, y2);

      x1 = i * (wm / grid) + RADIUS;
      y1 = RADIUS;
      x2 = i * (wm / grid) + RADIUS;
      y2 = hm + RADIUS;
      gtk_sane_curve_draw_line (cr, x1, y1, x2, y2);
    }

  /* Draw a curve or line or set of lines */
  for (i = 0; i < priv->curve_data.n_points; i++)
    {
      gdouble x = priv->curve_data.d_point[i].x;
      gdouble y = priv->curve_data.d_point[i].y;

      if (i > 0)
        {
          cairo_set_line_width (cr, 0.5);
          cairo_set_source_rgba (cr,
                                 priv->curve.red,
                                 priv->curve.green,
                                 priv->curve.blue,
                                 priv->curve.alpha);
          gtk_sane_curve_draw_line (cr, last_x, last_y, x, y);
        }

      last_x = x;
      last_y = y;
    }

  if (priv->curve_data.curve_type != GTK_SANE_CURVE_TYPE_FREE)
    for (i = 0; i < priv->curve_data.n_cpoints; ++i)
      {
        gdouble x, y;

        if (priv->curve_data.d_cpoints[i].x < priv->min_x)
          continue;

        x = project (priv->curve_data.d_cpoints[i].x,
                     priv->min_x, priv->max_x,
                     wm);
        y = height - project (priv->curve_data.d_cpoints[i].y,
                              priv->min_y,
                              priv->max_y,
                              hm);

        /* draw a bullet */
        cairo_set_source_rgba (cr,
                               priv->cpoint.red,
                               priv->cpoint.green,
                               priv->cpoint.blue,
                               priv->cpoint.alpha);
        cairo_arc (cr,
                   x,
                   y,
                   RADIUS * 1.5,
                   0,
                   2 * M_PI);
        cairo_fill (cr);
      }

  cairo_destroy (cr);

  DEBUG_INFO("snapshot [E]\n");
}

static void
gtk_sane_curve_set_cursor (GtkWidget *widget, const gchar *name)
{
  GtkSaneCurvePrivate *priv = gtk_sane_curve_get_instance_private (GTK_SANE_CURVE (widget));

  if (priv->cursor_name == name)
    return;

  priv->cursor_name = name;
  gtk_widget_set_cursor_from_name (widget, name);
}

static void
gtk_sane_curve_enter (GtkEventControllerMotion *controller,
                      double x, double y, gpointer data)
{
  GtkSaneCurvePrivate *priv = gtk_sane_curve_get_instance_private (GTK_SANE_CURVE (data));

  DEBUG_INFO("enter [S]\n");
  priv->in_curve = TRUE;
  DEBUG_INFO("enter [E]\n");
}

static void
gtk_sane_curve_leave (GtkEventControllerMotion *controller,
                      gpointer data)
{
  GtkSaneCurvePrivate *priv = gtk_sane_curve_get_instance_private (GTK_SANE_CURVE (data));

  DEBUG_INFO("leave [S]\n");
  priv->in_curve = FALSE;
  DEBUG_INFO("leave [E]\n");
}

static void
gtk_sane_curve_drag_begin (GtkGestureDrag *gesture,
                           double start_x, double start_y, gpointer data)
{
  GtkWidget *widget = GTK_WIDGET (data);
  GtkSaneCurvePrivate *priv = gtk_sane_curve_get_instance_private (GTK_SANE_CURVE (widget));
  gint              cx, x, y, width, height, i;
  gint              closest_point = 0;
  gfloat            min_x;
  guint             distance;

  DEBUG_INFO("button press [S]\n");

  priv->dragging = TRUE;
  priv->drag_x = start_x;
  priv->drag_y = start_y;

  width = gtk_widget_get_width (widget) - RADIUS * 2;
  height = gtk_widget_get_height (widget) - RADIUS * 2;

  if ((width < 0) || (height < 0))
    return;

  x = CLAMP ((start_x - RADIUS), 0, width - 1);
  y = CLAMP ((start_y - RADIUS), 0, height - 1);

  DEBUG_INFO("press : xy[%dx%d]\n", x, y);

  min_x = priv->min_x;

  distance = ~0U;
  for (i = 0; i < priv->curve_data.n_cpoints; ++i)
    {
      cx = project (priv->curve_data.d_cpoints[i].x, min_x, priv->max_x, width);
      if ((guint) abs (x - cx) < distance)
        {
          distance = abs (x - cx);
          closest_point = i;
        }
    }

  switch (priv->curve_data.curve_type)
    {
    default:
    case GTK_SANE_CURVE_TYPE_LINEAR:
    case GTK_SANE_CURVE_TYPE_SPLINE:
      if (distance > MIN_DISTANCE)
        {
          /* insert a new control point */
          if (priv->curve_data.n_cpoints > 0)
            {
              cx = project (priv->curve_data.d_cpoints[closest_point].x, min_x,
                            priv->max_x, width);
              if (x > cx)
                ++closest_point;
            }
          ++priv->curve_data.n_cpoints;
          priv->curve_data.d_cpoints =
            g_realloc (priv->curve_data.d_cpoints,
                       priv->curve_data.n_cpoints * sizeof (*priv->curve_data.d_cpoints));
          for (i = priv->curve_data.n_cpoints - 1; i > closest_point; --i)
            memcpy (priv->curve_data.d_cpoints + i, priv->curve_data.d_cpoints + i - 1,
                    sizeof (*priv->curve_data.d_cpoints));
        }
      priv->grab_point = closest_point;
      priv->curve_data.d_cpoints[priv->grab_point].x =
        unproject (x, min_x, priv->max_x, width);
      priv->curve_data.d_cpoints[priv->grab_point].y =
        unproject (height - y, priv->min_y, priv->max_y, height);
      gtk_sane_curve_interpolate (widget, width, height);
      break;

    case GTK_SANE_CURVE_TYPE_FREE:
      priv->curve_data.d_point[x].x = RADIUS + x;
      priv->curve_data.d_point[x].y = RADIUS + y;
      priv->grab_point = x;
      priv->last = y;
      break;
    }

  if (gtk_widget_is_visible (widget))
    {
      DEBUG_INFO("queue draw\n");
      gtk_widget_queue_draw (widget);
    }

  DEBUG_INFO("button press [E]\n");
}

static void
gtk_sane_curve_drag_update (GtkGestureDrag *gesture,
                            double offset_x, double offset_y, gpointer data)
{
  GtkWidget *widget = GTK_WIDGET (data);
  GtkSaneCurvePrivate *priv = gtk_sane_curve_get_instance_private (GTK_SANE_CURVE (widget));
  const gchar      *new_type = priv->cursor_name;
  gint              i, leftbound, rightbound;
  gint              cx, x, y, width, height;
  gfloat            rx, ry, min_x;
  guint             distance;
  gint              x1, x2, y1, y2;
  gdouble           tx, ty;

  DEBUG_INFO("motion_notify [S]\n");

  width = gtk_widget_get_width (widget) - RADIUS * 2;
  height = gtk_widget_get_height (widget) - RADIUS * 2;

  if ((width < 0) || (height < 0))
    return;

  tx = priv->drag_x + offset_x;
  ty = priv->drag_y + offset_y;
  x = CLAMP ((tx - RADIUS), 0, width - 1);
  y = CLAMP ((ty - RADIUS), 0, height - 1);

  DEBUG_INFO("motion : xy[%dx%d]\n", x, y);

  min_x = priv->min_x;

  distance = ~0U;
  for (i = 0; i < priv->curve_data.n_cpoints; ++i)
    {
      cx = project (priv->curve_data.d_cpoints[i].x, min_x, priv->max_x, width);
      if ((guint) abs (x - cx) < distance)
        {
          distance = abs (x - cx);
        }
    }

  switch (priv->curve_data.curve_type)
    {
    default:
    case GTK_SANE_CURVE_TYPE_LINEAR:
    case GTK_SANE_CURVE_TYPE_SPLINE:
      if (priv->grab_point == -1)
        {
          /* if no point is grabbed...  */
          if (distance <= MIN_DISTANCE)
            new_type = CURSOR_GRAB;
          else
            new_type = CURSOR_CROSSHAIR;
        }
      else
        {
          /* drag the grabbed point  */
          new_type = CURSOR_CROSSHAIR;

          leftbound = -MIN_DISTANCE;
          if (priv->grab_point > 0)
            leftbound = project (priv->curve_data.d_cpoints[priv->grab_point - 1].x,
                                 min_x, priv->max_x, width);

          rightbound = width + RADIUS * 2 + MIN_DISTANCE;
          if (priv->grab_point + 1 < priv->curve_data.n_cpoints)
            rightbound = project (priv->curve_data.d_cpoints[priv->grab_point + 1].x,
                                  min_x, priv->max_x, width);

          if (tx <= leftbound || tx >= rightbound
              || ty > height + RADIUS * 2 + MIN_DISTANCE
              || ty < -MIN_DISTANCE)
            priv->curve_data.d_cpoints[priv->grab_point].x = min_x - 1.0;
          else
            {
              rx = unproject (x, min_x, priv->max_x, width);
              ry = unproject (height - y, priv->min_y, priv->max_y, height);
              priv->curve_data.d_cpoints[priv->grab_point].x = rx;
              priv->curve_data.d_cpoints[priv->grab_point].y = ry;
            }
          gtk_sane_curve_interpolate (widget, width, height);
          if (gtk_widget_is_visible (widget))
            {
              DEBUG_INFO("queue draw\n");
              gtk_widget_queue_draw (widget);
            }
        }
      break;

    case GTK_SANE_CURVE_TYPE_FREE:
      if (priv->grab_point != -1)
        {
          if (priv->grab_point > x)
            {
              x1 = x;
              x2 = priv->grab_point;
              y1 = y;
              y2 = priv->last;
            }
          else
            {
              x1 = priv->grab_point;
              x2 = x;
              y1 = priv->last;
              y2 = y;
            }

          if (x2 != x1)
            for (i = x1; i <= x2; i++)
              {
                priv->curve_data.d_point[i].x = RADIUS + i;
                priv->curve_data.d_point[i].y = RADIUS +
                                   (y1 + ((y2 - y1) * (i - x1)) / (x2 - x1));
              }
          else
            {
              priv->curve_data.d_point[x].x = RADIUS + x;
              priv->curve_data.d_point[x].y = RADIUS + y;
            }
          priv->grab_point = x;
          priv->last = y;
          if (gtk_widget_is_visible (widget))
            {
              DEBUG_INFO("queue draw\n");
              gtk_widget_queue_draw (widget);
            }
        }
      new_type = CURSOR_CROSSHAIR;
      break;
    }

  gtk_sane_curve_set_cursor (widget, new_type);

  if (gtk_widget_is_visible (widget))
    {
      DEBUG_INFO("queue draw\n");
      gtk_widget_queue_draw (widget);
    }

  DEBUG_INFO("motion_notify [E]\n");
}

static void
gtk_sane_curve_drag_end (GtkGestureDrag *gesture,
                         double offset_x, double offset_y, gpointer data)
{
  GtkWidget *widget = GTK_WIDGET (data);
  GtkSaneCurvePrivate *priv = gtk_sane_curve_get_instance_private (GTK_SANE_CURVE (widget));
  gint              src, dst, cx, x, width, height, i;
  gfloat            min_x;
  guint             distance;
  gdouble           tx;

  DEBUG_INFO("button release [S]\n");

  priv->dragging = FALSE;

  width = gtk_widget_get_width (widget) - RADIUS * 2;
  height = gtk_widget_get_height (widget) - RADIUS * 2;

  if ((width < 0) || (height < 0))
    return;

  tx = priv->drag_x + offset_x;
  x = CLAMP ((tx - RADIUS), 0, width - 1);

  DEBUG_INFO("release : xy[%dx%d]\n", x, 0);

  min_x = priv->min_x;

  distance = ~0U;
  for (i = 0; i < priv->curve_data.n_cpoints; ++i)
    {
      cx = project (priv->curve_data.d_cpoints[i].x,
                    min_x, priv->max_x, width);
      if ((guint) abs (x - cx) < distance)
        {
          distance = abs (x - cx);
        }
    }

  /* delete inactive points: */
  if (priv->curve_data.curve_type != GTK_SANE_CURVE_TYPE_FREE)
    {
      for (src = dst = 0; src < priv->curve_data.n_cpoints; ++src)
        {
          if (priv->curve_data.d_cpoints[src].x >= min_x)
            {
              memcpy (priv->curve_data.d_cpoints + dst,
                      priv->curve_data.d_cpoints + src,
                      sizeof (*priv->curve_data.d_cpoints));
              ++dst;
            }
        }

      if (dst < src)
        {
          priv->curve_data.n_cpoints -= (src - dst);

          if (priv->curve_data.n_cpoints <= 0)
            {
              priv->curve_data.n_cpoints = 1;
              priv->curve_data.d_cpoints[0].x = min_x;
              priv->curve_data.d_cpoints[0].y = priv->min_y;
              gtk_sane_curve_interpolate (widget, width, height);

              if (gtk_widget_is_visible (widget))
                {
                  DEBUG_INFO("queue draw\n");
                  gtk_widget_queue_draw (widget);
                }
            }

          priv->curve_data.d_cpoints =
            g_realloc (priv->curve_data.d_cpoints,
                       priv->curve_data.n_cpoints *
                         sizeof (*priv->curve_data.d_cpoints));
        }
    }

  priv->grab_point = -1;

  DEBUG_INFO("button release [E]\n");
}

static void
gtk_sane_curve_motion (GtkEventControllerMotion *controller,
                       double x, double y, gpointer data)
{
  GtkWidget *widget = GTK_WIDGET (data);
  GtkSaneCurvePrivate *priv = gtk_sane_curve_get_instance_private (GTK_SANE_CURVE (widget));
  const gchar      *new_type;
  gint              i, cx, wx, width;
  gint              tx;
  gfloat            min_x;
  guint             distance;

  /* Node dragging is handled by the drag gesture, which keeps working
     outside the widget.  */
  if (priv->dragging)
    return;

  DEBUG_INFO("motion [S]\n");

  width = gtk_widget_get_width (widget) - RADIUS * 2;

  if (width < 0)
    return;

  tx = x;
  wx = CLAMP ((tx - RADIUS), 0, width - 1);

  min_x = priv->min_x;

  distance = ~0U;
  for (i = 0; i < priv->curve_data.n_cpoints; ++i)
    {
      cx = project (priv->curve_data.d_cpoints[i].x, min_x, priv->max_x, width);
      if ((guint) abs (wx - cx) < distance)
        {
          distance = abs (wx - cx);
        }
    }

  switch (priv->curve_data.curve_type)
    {
    default:
    case GTK_SANE_CURVE_TYPE_LINEAR:
    case GTK_SANE_CURVE_TYPE_SPLINE:
      if (distance <= MIN_DISTANCE)
        new_type = CURSOR_GRAB;
      else
        new_type = CURSOR_CROSSHAIR;
      break;

    case GTK_SANE_CURVE_TYPE_FREE:
      new_type = CURSOR_PENCIL;
      break;
    }

  if (new_type != priv->cursor_name)
    {
      gtk_sane_curve_set_cursor (widget, new_type);
      DEBUG_INFO("queue draw\n");
      gtk_widget_queue_draw (widget);
    }

  DEBUG_INFO("motion [E]\n");
}

static void
gtk_sane_curve_unroot (GtkWidget *widget)
{
  DEBUG_INFO("unroot [S]\n");
  gtk_sane_curve_set_cursor (widget, CURSOR_DEFAULT);
  GTK_WIDGET_CLASS (gtk_sane_curve_parent_class)->unroot (widget);
  DEBUG_INFO("unroot [E]\n");
}

static void
gtk_sane_curve_dispose (GObject *object)
{
  G_OBJECT_CLASS (gtk_sane_curve_parent_class)->dispose (object);
}

static void
gtk_sane_curve_finalize (GObject *object)
{
  GtkSaneCurvePrivate *priv;

  g_return_if_fail (GTK_SANE_IS_CURVE (object));

  priv = gtk_sane_curve_get_instance_private (GTK_SANE_CURVE (object));

  if (priv->curve_data.d_point)
    g_free (priv->curve_data.d_point);
  if (priv->curve_data.d_cpoints)
    g_free (priv->curve_data.d_cpoints);

  G_OBJECT_CLASS (gtk_sane_curve_parent_class)->finalize (object);
}

static void
gtk_sane_curve_set_property (GObject              *object,
                         guint                 prop_id,
                         const GValue         *value,
                         GParamSpec           *pspec)
{
  GtkWidget *widget = GTK_WIDGET(object);
  GtkSaneCurvePrivate *priv = gtk_sane_curve_get_instance_private (GTK_SANE_CURVE (object));

  switch (prop_id)
    {
    case PROP_CURVE_TYPE:
      gtk_sane_curve_set_curve_type (widget, g_value_get_enum (value));
      break;

    case PROP_MIN_X:
      gtk_sane_curve_set_range (widget, g_value_get_float (value), priv->max_x,
                            priv->min_y, priv->max_y);
      break;

    case PROP_MAX_X:
      gtk_sane_curve_set_range (widget, priv->min_x, g_value_get_float (value),
                            priv->min_y, priv->max_y);
      break;

    case PROP_MIN_Y:
      gtk_sane_curve_set_range (widget, priv->min_x, priv->max_x,
                            g_value_get_float (value), priv->max_y);
      break;

    case PROP_MAX_Y:
      gtk_sane_curve_set_range (widget, priv->min_x, priv->max_x,
                            priv->min_y, g_value_get_float (value));
      break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
      break;
    }
}

static void
gtk_sane_curve_get_property (GObject              *object,
                         guint                 prop_id,
                         GValue               *value,
                         GParamSpec           *pspec)
{
  GtkSaneCurvePrivate *priv = gtk_sane_curve_get_instance_private (GTK_SANE_CURVE (object));

  switch (prop_id)
    {
    case PROP_CURVE_TYPE:
      g_value_set_enum (value, priv->curve_data.curve_type);
      break;

    case PROP_MIN_X:
      g_value_set_float (value, priv->min_x);
      break;

    case PROP_MAX_X:
      g_value_set_float (value, priv->max_x);
      break;

    case PROP_MIN_Y:
      g_value_set_float (value, priv->min_y);
      break;

    case PROP_MAX_Y:
      g_value_set_float (value, priv->max_y);
      break;

    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
      break;
    }
}

static void
gtk_sane_curve_size_graph (GtkSaneCurve *curve)
{
  GtkSaneCurvePrivate *priv = gtk_sane_curve_get_instance_private (curve);
  GdkRectangle geom;
  gint width, height;
  gfloat aspect;

  GdkDisplay *gdk_display = gdk_display_get_default ();
  GdkMonitor *monitor = g_list_model_get_item (gdk_display_get_monitors (gdk_display), 0);

  if (monitor == NULL)
    return;

  gdk_monitor_get_geometry (monitor, &geom);
  g_object_unref (monitor);

  width  = (priv->max_x - priv->min_x);
  height = (priv->max_y - priv->min_y);
  aspect = width / (gfloat) height;
  if (width > geom.width / 4)
    {
      width  = geom.width / 4;
    }
  if (height > geom.height / 4)
    {
      height = geom.height / 4;
    }

  if (aspect < 1.0)
    {
      width  = height * aspect;
    }
  else
    {
      height = width / aspect;
    }

  DEBUG_INFO("Set requested size to [%dx%d]\n", width, height);

  gtk_widget_set_size_request (GTK_WIDGET (curve), width, height);
}

static void
gtk_sane_curve_reset_vector (GtkWidget *widget)
{
  GtkSaneCurve *curve = GTK_SANE_CURVE (widget);
  GtkSaneCurvePrivate *priv = gtk_sane_curve_get_instance_private (curve);
  gint width, height;

  g_free (priv->curve_data.d_cpoints);

  priv->curve_data.n_cpoints = 2;
  priv->curve_data.d_cpoints = g_malloc (2 * sizeof (priv->curve_data.d_cpoints[0]));
  priv->curve_data.d_cpoints[0].x = priv->min_x;
  priv->curve_data.d_cpoints[0].y = priv->min_y;
  priv->curve_data.d_cpoints[1].x = priv->max_x;
  priv->curve_data.d_cpoints[1].y = priv->max_y;

  width = gtk_widget_get_width (widget) - RADIUS * 2;
  height = gtk_widget_get_height (widget) - RADIUS * 2;
  if (width < RADIUS * 2) return;
  if (height < RADIUS * 2) return;

  if (priv->curve_data.curve_type == GTK_SANE_CURVE_TYPE_FREE)
    {
      priv->curve_data.curve_type = GTK_SANE_CURVE_TYPE_LINEAR;
      gtk_sane_curve_interpolate (widget, width, height);
      priv->curve_data.curve_type = GTK_SANE_CURVE_TYPE_FREE;
    }
  else
    gtk_sane_curve_interpolate (widget, width, height);

  DEBUG_INFO("reset vector\n");

  if (gtk_widget_is_visible (GTK_WIDGET (curve)))
    {
      DEBUG_INFO("queue draw\n");
      gtk_widget_queue_draw (GTK_WIDGET (curve));

    }
}

static void
gtk_sane_curve_interpolate (GtkWidget *widget, gint width, gint height)
{
  GtkSaneCurve *curve = GTK_SANE_CURVE (widget);
  GtkSaneCurvePrivate *priv = gtk_sane_curve_get_instance_private (curve);
  gfloat *vector;
  int i;

  if (width < 0 || height < 0) return;
  vector = g_malloc (width * sizeof (vector[0]));

  gtk_sane_curve_get_vector (widget, width, vector);

  priv->height = height;
  if (priv->curve_data.n_points != width)
    {
      priv->curve_data.n_points = width;
      g_free (priv->curve_data.d_point);
      priv->curve_data.d_point = g_malloc (priv->curve_data.n_points * sizeof (priv->curve_data.d_point[0]));
    }

  for (i = 0; i < width; ++i)
    {
      priv->curve_data.d_point[i].x = RADIUS + i;
      priv->curve_data.d_point[i].y = RADIUS + height
                         - project (vector[i], priv->min_y, priv->max_y, height);
    }

  g_free (vector);
}

/*                          =====================                          */
/* ===========================   YE OLDE MATH   ========================== */
/*                          =====================                          */

/* Solve the tridiagonal equation system that determines the second
   derivatives for the interpolation points.  (Based on Numerical
   Recipies 2nd Edition.) */
static void
spline_solve (int n, gfloat x[], gfloat y[], gfloat y2[])
{
  gfloat p, sig, *u;
  gint i, k;

  u = g_malloc ((n - 1) * sizeof (u[0]));

  y2[0] = u[0] = 0.0; /* set lower boundary condition to "natural" */

  for (i = 1; i < n - 1; ++i)
    {
      sig = (x[i] - x[i - 1]) / (x[i + 1] - x[i - 1]);
      p = sig * y2[i - 1] + 2.0;
      y2[i] = (sig - 1.0) / p;
      u[i] = ((y[i + 1] - y[i])
              / (x[i + 1] - x[i]) - (y[i] - y[i - 1]) / (x[i] - x[i - 1]));
      u[i] = (6.0 * u[i] / (x[i + 1] - x[i - 1]) - sig * u[i - 1]) / p;
    }

  y2[n - 1] = 0.0;
  for (k = n - 2; k >= 0; --k)
    y2[k] = y2[k] * y2[k + 1] + u[k];

  g_free (u);
}

static gfloat
spline_eval (int n, gfloat x[], gfloat y[], gfloat y2[], gfloat val)
{
  gint k_lo, k_hi, k;
  gfloat h, b, a;

  /* do a binary search for the right interval: */
  k_lo = 0;
  k_hi = n - 1;
  while (k_hi - k_lo > 1)
    {
      k = (k_hi + k_lo) / 2;
      if (x[k] > val)
        k_hi = k;
      else
        k_lo = k;
    }

  h = x[k_hi] - x[k_lo];
  g_assert (h > 0.0);

  a = (x[k_hi] - val) / h;
  b = (val - x[k_lo]) / h;
  return a*y[k_lo] + b*y[k_hi] +
         ((a*a*a - a)*y2[k_lo] + (b*b*b - b)*y2[k_hi]) * (h*h)/6.0;
}

static int
project (gfloat value, gfloat min, gfloat max, int norm)
{
  return (norm - 1) * ((value - min) / (max - min)) + 0.5;
}

static gfloat
unproject (gint value, gfloat min, gfloat max, int norm)
{
  return value / (gfloat) (norm - 1) * (max - min) + min;
}

/*                          =====================                           */
/* =========================== PUBLIC FUNCTIONS =========================== */
/*                          =====================                           */

void
gtk_sane_curve_set_gamma (GtkWidget *widget, gfloat gamma)
{
  GtkSaneCurve *curve = GTK_SANE_CURVE (widget);
  GtkSaneCurvePrivate *priv = gtk_sane_curve_get_instance_private (curve);
  gfloat x, one_over_gamma, height;
  GtkSaneCurveType old_type;
  gint i;

  if (priv->curve_data.n_points < 2)
    return;

  old_type = priv->curve_data.curve_type;
  priv->curve_data.curve_type = GTK_SANE_CURVE_TYPE_FREE;

  if (gamma <= 0)
    one_over_gamma = 1.0;
  else
    one_over_gamma = 1.0 / gamma;
  height = priv->height;
  for (i = 0; i < priv->curve_data.n_points; ++i)
    {
      x = (gfloat) i / (priv->curve_data.n_points - 1);
      priv->curve_data.d_point[i].x = RADIUS + i;
      priv->curve_data.d_point[i].y =
        RADIUS + (height * (1.0 - pow (x, one_over_gamma)) + 0.5);
    }

  if (old_type != GTK_SANE_CURVE_TYPE_FREE)
    g_signal_emit (curve, curve_type_changed_signal, 0);

  priv->width = priv->curve_data.n_points;

  DEBUG_INFO("set gamma \n");
  if (gtk_widget_is_visible (GTK_WIDGET (curve)))
    {
      DEBUG_INFO("queue draw \n");
      gtk_widget_queue_draw (GTK_WIDGET (curve));
    }
}

void
gtk_sane_curve_set_range (GtkWidget *widget,
                      gfloat    min_x,
                      gfloat    max_x,
                      gfloat    min_y,
                      gfloat    max_y)
{
  GtkSaneCurve *curve = GTK_SANE_CURVE (widget);
  GtkSaneCurvePrivate *priv = gtk_sane_curve_get_instance_private (curve);

  DEBUG_INFO("set range [S]\n");

  DEBUG_INFO("min_x[%0.1f] max_x[%0.1f]\n", min_x, max_x);
  DEBUG_INFO("min_y[%0.1f] max_y[%0.1f]\n", min_y, max_y);

  g_object_freeze_notify (G_OBJECT (curve));

  if (priv->min_x != min_x)
    {
      priv->min_x = min_x;
      g_object_notify (G_OBJECT (curve), "min-x");
    }

  if (priv->max_x != max_x)
    {
      priv->max_x = max_x;
      g_object_notify (G_OBJECT (curve), "max-x");
    }

  if (priv->min_y != min_y)
    {
      priv->min_y = min_y;
      g_object_notify (G_OBJECT (curve), "min-y");
    }

  if (priv->max_y != max_y)
    {
      priv->max_y = max_y;
      g_object_notify (G_OBJECT (curve), "max-y");
    }

  g_object_thaw_notify (G_OBJECT (curve));

  gtk_sane_curve_size_graph (curve);
  gtk_sane_curve_reset_vector (widget);

  DEBUG_INFO("set range [E]\n");
}

void
gtk_sane_curve_get_vector (GtkWidget *widget, int veclen, gfloat vector[])
{
  GtkSaneCurve *curve = GTK_SANE_CURVE (widget);
  GtkSaneCurvePrivate *priv = gtk_sane_curve_get_instance_private (curve);
  gfloat rx, ry, dx, dy, min_x, delta_x, *mem, *xv, *yv, *y2v, prev;
  gint dst, i, x, next, num_active_ctlpoints = 0, first_active = -1;

  min_x = priv->min_x;

  if (priv->curve_data.curve_type != GTK_SANE_CURVE_TYPE_FREE)
    {
      /* count active points: */
      prev = min_x - 1.0;
      for (i = num_active_ctlpoints = 0; i < priv->curve_data.n_cpoints; ++i)
        if (priv->curve_data.d_cpoints[i].x > prev)
          {
            if (first_active < 0)
              first_active = i;
            prev = priv->curve_data.d_cpoints[i].x;
            ++num_active_ctlpoints;
          }

      /* handle degenerate case: */
      if (num_active_ctlpoints < 2)
        {
          if (num_active_ctlpoints > 0)
            ry = priv->curve_data.d_cpoints[first_active].y;
          else
            ry = priv->min_y;
          if (ry < priv->min_y) ry = priv->min_y;
          if (ry > priv->max_y) ry = priv->max_y;
          for (x = 0; x < veclen; ++x)
            vector[x] = ry;
          return;
        }
    }

  switch (priv->curve_data.curve_type)
    {
    default:
    case GTK_SANE_CURVE_TYPE_SPLINE:
      mem = g_malloc (3 * num_active_ctlpoints * sizeof (gfloat));
      xv  = mem;
      yv  = mem + num_active_ctlpoints;
      y2v = mem + 2*num_active_ctlpoints;

      prev = min_x - 1.0;
      for (i = dst = 0; i < priv->curve_data.n_cpoints; ++i)
        if (priv->curve_data.d_cpoints[i].x > prev)
          {
            prev    = priv->curve_data.d_cpoints[i].x;
            xv[dst] = priv->curve_data.d_cpoints[i].x;
            yv[dst] = priv->curve_data.d_cpoints[i].y;
            ++dst;
          }

      spline_solve (num_active_ctlpoints, xv, yv, y2v);

      rx = min_x;
      dx = (priv->max_x - min_x) / (veclen - 1);
      for (x = 0; x < veclen; ++x, rx += dx)
        {
          ry = spline_eval (num_active_ctlpoints, xv, yv, y2v, rx);
          if (ry < priv->min_y) ry = priv->min_y;
          if (ry > priv->max_y) ry = priv->max_y;
          vector[x] = ry;
        }

      g_free (mem);
      break;

    case GTK_SANE_CURVE_TYPE_LINEAR:
      dx = (priv->max_x - min_x) / (veclen - 1);
      rx = min_x;
      ry = priv->min_y;
      dy = 0.0;
      i  = first_active;
      for (x = 0; x < veclen; ++x, rx += dx)
        {
          if (rx >= priv->curve_data.d_cpoints[i].x)
            {
              if (rx > priv->curve_data.d_cpoints[i].x)
                ry = priv->min_y;
              dy = 0.0;
              next = i + 1;
              while (next < priv->curve_data.n_cpoints
                     && priv->curve_data.d_cpoints[next].x <= priv->curve_data.d_cpoints[i].x)
                ++next;
              if (next < priv->curve_data.n_cpoints)
                {
                  delta_x = priv->curve_data.d_cpoints[next].x - priv->curve_data.d_cpoints[i].x;
                  dy = ((priv->curve_data.d_cpoints[next].y - priv->curve_data.d_cpoints[i].y)
                        / delta_x);
                  dy *= dx;
                  ry = priv->curve_data.d_cpoints[i].y;
                  i = next;
                }
            }
          vector[x] = ry;
          ry += dy;
        }
      break;

    case GTK_SANE_CURVE_TYPE_FREE:
      if (priv->curve_data.d_point)
        {
          rx = 0.0;
          dx = priv->curve_data.n_points / (double) veclen;
          for (x = 0; x < veclen; ++x, rx += dx)
            vector[x] = unproject (RADIUS + priv->height - priv->curve_data.d_point[(int) rx].y,
                                   priv->min_y, priv->max_y,
                                   priv->height);
        }
      else
        memset (vector, 0, veclen * sizeof (vector[0]));
      break;
    }
}

void
gtk_sane_curve_set_vector (GtkWidget *widget, int veclen, gfloat vector[])
{
  GtkSaneCurve *curve = GTK_SANE_CURVE (widget);
  GtkSaneCurvePrivate *priv = gtk_sane_curve_get_instance_private (curve);
  GtkSaneCurveType old_type;
  GdkRectangle geom;
  gfloat rx, dx, ry;
  gint i, height;
  GdkDisplay *gdk_display = gdk_display_get_default ();
  GdkMonitor *monitor = g_list_model_get_item (gdk_display_get_monitors (gdk_display), 0);

  if (monitor == NULL)
    return;

  gdk_monitor_get_geometry (monitor, &geom);
  g_object_unref (monitor);

  old_type = priv->curve_data.curve_type;
  priv->curve_data.curve_type = GTK_SANE_CURVE_TYPE_FREE;

  if (priv->curve_data.d_point)
    height = gtk_widget_get_height (GTK_WIDGET (curve)) - RADIUS * 2;
  else
    {
      height = (priv->max_y - priv->min_y);
      if (height >geom.height / 4)
        height = geom.height / 4;

      priv->height = height;
      priv->curve_data.n_points = veclen;
      priv->curve_data.d_point = g_malloc (priv->curve_data.n_points * sizeof (priv->curve_data.d_point[0]));
    }
  rx = 0;
  dx = (veclen - 1.0) / (priv->curve_data.n_points - 1.0);

  for (i = 0; i < priv->curve_data.n_points; ++i, rx += dx)
    {
      ry = vector[(int) (rx + 0.5)];
      if (ry > priv->max_y) ry = priv->max_y;
      if (ry < priv->min_y) ry = priv->min_y;
      priv->curve_data.d_point[i].x = RADIUS + i;
      priv->curve_data.d_point[i].y =
        RADIUS + height - project (ry, priv->min_y, priv->max_y, height);
    }
  if (old_type != GTK_SANE_CURVE_TYPE_FREE)
    {
      g_signal_emit (curve, curve_type_changed_signal, 0);
      g_object_notify (G_OBJECT (curve), "curve-type");
    }

  DEBUG_INFO("set vector \n");

  priv->width = priv->curve_data.n_points;

  if (gtk_widget_is_visible (GTK_WIDGET (curve)))
    {
      DEBUG_INFO("queue draw\n");
      gtk_widget_queue_draw (GTK_WIDGET (curve));
    }
}

void
gtk_sane_curve_set_curve_type (GtkWidget *widget, GtkSaneCurveType new_type)
{
  GtkSaneCurve *curve = GTK_SANE_CURVE (widget);
  GtkSaneCurvePrivate *priv = gtk_sane_curve_get_instance_private (curve);
  gfloat rx, dx;
  gint x, i;

  if (new_type != priv->curve_data.curve_type)
    {
      gint width, height;

      width = gtk_widget_get_width (widget) - RADIUS * 2;
      height = gtk_widget_get_height (widget) - RADIUS * 2;

      if (new_type == GTK_SANE_CURVE_TYPE_FREE)
        {
          gtk_sane_curve_interpolate (widget, width, height);
          priv->curve_data.curve_type = new_type;
        }
      else if (priv->curve_data.curve_type == GTK_SANE_CURVE_TYPE_FREE)
        {
          g_free (priv->curve_data.d_cpoints);
          priv->curve_data.n_cpoints = 9;
          priv->curve_data.d_cpoints = g_malloc (priv->curve_data.n_cpoints * sizeof (*priv->curve_data.d_cpoints));

          rx = 0.0;
          dx = (width - 1) / (gfloat) (priv->curve_data.n_cpoints - 1);

          for (i = 0; i < priv->curve_data.n_cpoints; ++i, rx += dx)
            {
              x = (int) (rx + 0.5);
              priv->curve_data.d_cpoints[i].x =
                unproject (x, priv->min_x, priv->max_x, width);
              priv->curve_data.d_cpoints[i].y =
                unproject (RADIUS + height - priv->curve_data.d_point[x].y,
                           priv->min_y, priv->max_y, height);
            }

          priv->curve_data.curve_type = new_type;
          gtk_sane_curve_interpolate (widget, width, height);
        }
      else
        {
          priv->curve_data.curve_type = new_type;
          gtk_sane_curve_interpolate (widget, width, height);
        }

      g_signal_emit (curve, curve_type_changed_signal, 0);
      g_object_notify (G_OBJECT (curve), "curve-type");

      DEBUG_INFO("set curve type\n");

      if (gtk_widget_is_visible (GTK_WIDGET (curve)))
        {
          DEBUG_INFO("queue draw\n");
          gtk_widget_queue_draw (GTK_WIDGET (curve));
        }
    }
}

void gtk_sane_curve_set_color_background_rgba (GtkWidget *widget, gfloat r,
                                           gfloat g, gfloat b, gfloat a)
{
  GtkSaneCurvePrivate *priv = gtk_sane_curve_get_instance_private (GTK_SANE_CURVE (widget));
  priv->background.red = r;
  priv->background.green = g;
  priv->background.blue = b;
  priv->background.alpha = a;
  if (gtk_widget_is_visible (widget))
    {
      DEBUG_INFO("queue draw\n");
      gtk_widget_queue_draw (widget);
    }
}

void gtk_sane_curve_set_color_grid_rgba (GtkWidget *widget, gfloat r,
                                     gfloat g, gfloat b, gfloat a)
{
  GtkSaneCurvePrivate *priv = gtk_sane_curve_get_instance_private (GTK_SANE_CURVE (widget));
  priv->grid.red = r;
  priv->grid.green = g;
  priv->grid.blue = b;
  priv->grid.alpha = a;
  if (gtk_widget_is_visible (widget))
    {
      DEBUG_INFO("queue draw\n");
      gtk_widget_queue_draw (widget);
    }
}

void gtk_sane_curve_set_color_curve_rgba (GtkWidget *widget, gfloat r,
                                      gfloat g, gfloat b, gfloat a)
{
  GtkSaneCurvePrivate *priv = gtk_sane_curve_get_instance_private (GTK_SANE_CURVE (widget));
  priv->curve.red = r;
  priv->curve.green = g;
  priv->curve.blue = b;
  priv->curve.alpha = a;
  if (gtk_widget_is_visible (widget))
    {
      DEBUG_INFO("queue draw\n");
      gtk_widget_queue_draw (widget);
    }
}

void gtk_sane_curve_set_color_cpoint_rgba (GtkWidget *widget, gfloat r,
                                       gfloat g, gfloat b, gfloat a)
{
  GtkSaneCurvePrivate *priv = gtk_sane_curve_get_instance_private (GTK_SANE_CURVE (widget));
  priv->cpoint.red = r;
  priv->cpoint.green = g;
  priv->cpoint.blue = b;
  priv->cpoint.alpha = a;
  if (gtk_widget_is_visible (widget))
    {
      DEBUG_INFO("queue draw\n");
      gtk_widget_queue_draw (widget);
    }
}

GtkSaneCurveType gtk_sane_curve_get_curve_type (GtkWidget *widget)
{
  GtkSaneCurvePrivate *priv = gtk_sane_curve_get_instance_private (GTK_SANE_CURVE (widget));
  return  priv->curve_data.curve_type;
}

void gtk_sane_curve_set_grid_size(GtkWidget *widget, GtkSaneCurveGridSize size)
{
  GtkSaneCurvePrivate *priv = gtk_sane_curve_get_instance_private (GTK_SANE_CURVE (widget));
  priv->grid_size = size;
}

GtkSaneCurveGridSize gtk_sane_curve_get_grid_size(GtkWidget *widget)
{
  GtkSaneCurvePrivate *priv = gtk_sane_curve_get_instance_private (GTK_SANE_CURVE (widget));
  return priv->grid_size;
}

void
gtk_sane_curve_reset (GtkWidget *widget)
{
  GtkSaneCurve *curve = GTK_SANE_CURVE (widget);
  GtkSaneCurvePrivate *priv = gtk_sane_curve_get_instance_private (curve);
  GtkSaneCurveType old_type;

  old_type = priv->curve_data.curve_type;
  priv->curve_data.curve_type = GTK_SANE_CURVE_TYPE_SPLINE;
  gtk_sane_curve_reset_vector (widget);

  if (old_type != GTK_SANE_CURVE_TYPE_SPLINE)
    {
       g_signal_emit (curve, curve_type_changed_signal, 0);
       g_object_notify (G_OBJECT (curve), "curve-type");
    }
}
