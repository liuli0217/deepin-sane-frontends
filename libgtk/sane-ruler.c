// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * Customized ruler class for inkscape.  Note that this is a fork of
 * the GimpRuler widget from GIMP: libgimpwidgets/gimpruler.c.
 * The GIMP code was released under the LGPL3+ (which is GPL3 plus extra permissions that may be ignored).
 * The GIMP code itself is a fork of the now-obsolete GtkRuler widget from GTK+ 2.
 *
 * Major differences between implementations in Inkscape and GIMP are
 * as follows:
 *  - We use a 1,2,4,8... scale for inches and 1,2,5,10... for everything
 *    else.  GIMP uses 1,2,5,10... for everything.
 *
 *  - We use a default font size of PANGO_SCALE_X_SMALL for labels,
 *    GIMP uses PANGO_SCALE_SMALL (i.e., a bit larger than ours).
 *
 *  - We abbreviate large numbers in tick-labels (e.g., 10000 -> 10k)
 *
 *  - GtkStateFlags are read from GtkStyleContext objects where appropriate
 *
 * Authors:
 *   Lauris Kaplinski <lauris@kaplinski.com>
 *   Frank Felfe <innerspace@iname.com>
 *   bulia byak <buliabyak@users.sf.net>
 *   Diederik van Lierop <mail@diedenrezi.nl>
 *   Jon A. Cruz <jon@joncruz.org>
 *   Alex Valavanis <valavanisalex@gmail.com>
 *
 * Copyright (C) 1999-2011 authors
 *
 * Released under GNU GPL v3+. Read the file 'COPYING' for more information.
 */

#include <string.h>
#include <math.h>
#include <stdio.h>

#include "sane-ruler.h"

#define ROUND(x) ((int) round(x))

#define GTK_PARAM_READWRITE G_PARAM_READWRITE|G_PARAM_STATIC_NAME|G_PARAM_STATIC_NICK|G_PARAM_STATIC_BLURB

#define DEFAULT_RULER_FONT_SCALE    PANGO_SCALE_X_SMALL
#define MINIMUM_INCR                5
#define IMMEDIATE_REDRAW_THRESHOLD  20

enum {
  PROP_0,
  PROP_ORIENTATION,
  PROP_UNIT,
  PROP_LOWER,
  PROP_UPPER,
  PROP_POSITION,
  PROP_MAX_SIZE
};

typedef struct _GtkSaneRulerMetric GtkSaneRulerMetric;

/* All distances below are in 1/72nd's of an inch. (According to
 * Adobe, that's a point, but points are really 1/72.27 in.)
 */
struct _GtkSaneRulerPrivate
{
  GtkOrientation   orientation;
  GtkSaneRulerMetricUnit unit;
  gdouble          lower;
  gdouble          upper;
  gdouble          position;
  gdouble          max_size;

  PangoLayout     *layout;
  gdouble          font_scale;

  GList *track_widgets;
};

#define GTK_SANE_RULER_GET_PRIVATE(ruler) \
  ((GtkSaneRulerPrivate *) gtk_sane_ruler_get_instance_private (GTK_SANE_RULER (ruler)))



struct _GtkSaneRulerMetric
{
  gdouble ruler_scale[16];
  gint    subdivide[5];
};

GtkSaneRulerMetric ruler_metric;

// Ruler metric for general use.
static const GtkSaneRulerMetric ruler_metric_general = {
  { 1, 2, 5, 10, 25, 50, 100, 250, 500, 1000, 2500, 5000, 10000, 25000, 50000, 100000 },
  { 1, 5, 10, 50, 100 }
};

// Ruler metric for inch scales.
static const GtkSaneRulerMetric ruler_metric_inches = {
  { 1, 2, 4,  8, 16, 32,  64, 128, 256,  512, 1024, 2048, 4096, 8192, 16384, 32768 },
  { 1, 2,  4,  8,  16 }
};
#if 0
static const GtkSaneRulerMetric ruler_metric_feet =
{
  /* 3 feet = 1 yard; 6 feet = 1 fathom */
  { 1, 3, 6, 12, 36, 72, 100, 250, 500, 1000, 2500, 5000, 10000, 25000, 50000, 100000 },

  /* 1 foot = 12 inches, so let's divide up to 12, */
  { 1, 3, 6, 12,
  /* then divide the inch by 2. */
    24 }
};

static const GtkSaneRulerMetric ruler_metric_yards =
{
  /* 1 fathom = 2 yards. Should we go back to base-10 digits? */
  { 1, 2, 5, 10, 25, 50, 100, 250, 500, 1000, 2500, 5000, 10000, 25000, 50000, 100000 },

  /* 1 yard = 3 feet = 36 inches. */
  { 1, 3, 6, 12, 36 }
};
#endif

static void          gtk_sane_ruler_dispose              (GObject        *object);
static void          gtk_sane_ruler_set_property         (GObject        *object,
                                                    guint           prop_id,
                                                    const GValue   *value,
                                                    GParamSpec     *pspec);
static void          gtk_sane_ruler_get_property         (GObject        *object,
                                                    guint           prop_id,
                                                    GValue         *value,
                                                    GParamSpec     *pspec);

static void          gtk_sane_ruler_measure              (GtkWidget      *widget,
                                                          GtkOrientation  orientation,
                                                          int             for_size,
                                                          int            *minimum,
                                                          int            *natural,
                                                          int            *minimum_baseline,
                                                          int            *natural_baseline);
static void          gtk_sane_ruler_snapshot             (GtkWidget      *widget,
                                                          GtkSnapshot    *snapshot);
static void          gtk_sane_ruler_size_allocate        (GtkWidget      *widget,
                                                          int             width,
                                                          int             height,
                                                          int             baseline);
static void          gtk_sane_ruler_draw_ticks           (GtkSaneRuler   *ruler,
                                                          cairo_t        *cr);
static GdkRectangle  gtk_sane_ruler_get_pos_rect         (GtkSaneRuler   *ruler,
                                                          gdouble         position);
static void          gtk_sane_ruler_draw_pos             (GtkSaneRuler   *ruler,
                                                          cairo_t        *cr);
static void          gtk_sane_ruler_update_position      (GtkSaneRuler   *ruler,
                                                          gdouble         x,
                                                          gdouble         y);

static PangoLayout * gtk_sane_ruler_get_layout           (GtkWidget      *widget,
                                                          const gchar    *text);


/* One tracked widget: the widget itself plus the motion controller
   we installed on it.  Kept as a record so dispose() can undo both.  */
typedef struct
{
  GtkWidget          *widget;
  GtkEventController *controller;
}
GtkSaneRulerTrack;

static void gtk_sane_ruler_track_destroyed (gpointer data,
                                            GObject *where_the_object_was);

G_DEFINE_TYPE_WITH_PRIVATE (GtkSaneRuler, gtk_sane_ruler, GTK_TYPE_WIDGET)

#define parent_class gtk_sane_ruler_parent_class


static void
gtk_sane_ruler_class_init (GtkSaneRulerClass *klass)
{
  GObjectClass   *object_class  = G_OBJECT_CLASS (klass);
  GtkWidgetClass *widget_class  = GTK_WIDGET_CLASS (klass);

  gtk_widget_class_set_css_name (widget_class, "ruler-widget");

  object_class->dispose              = gtk_sane_ruler_dispose;
  object_class->set_property         = gtk_sane_ruler_set_property;
  object_class->get_property         = gtk_sane_ruler_get_property;

  widget_class->measure              = gtk_sane_ruler_measure;
  widget_class->snapshot             = gtk_sane_ruler_snapshot;
  widget_class->size_allocate        = gtk_sane_ruler_size_allocate;

  g_object_class_install_property (object_class,
                                   PROP_ORIENTATION,
				   g_param_spec_enum ("orientation",
					              ("Orientation"),
						      ("The orientation of the ruler"),
                                                      GTK_TYPE_ORIENTATION,
						      GTK_ORIENTATION_HORIZONTAL,
						      GTK_PARAM_READWRITE));

  /* FIXME: Should probably use g_param_spec_enum */
  g_object_class_install_property (object_class,
                                   PROP_UNIT,
                                   g_param_spec_string ("unit",
						      ("Unit"),
						      ("Unit of the ruler"),
						      "px",
						      GTK_PARAM_READWRITE));
  
  g_object_class_install_property (object_class,
                                   PROP_LOWER,
                                   g_param_spec_double ("lower",
							("Lower"),
							("Lower limit of ruler"),
							-G_MAXDOUBLE,
							G_MAXDOUBLE,
							0.0,
							GTK_PARAM_READWRITE));  

  g_object_class_install_property (object_class,
                                   PROP_UPPER,
                                   g_param_spec_double ("upper",
							("Upper"),
							("Upper limit of ruler"),
							-G_MAXDOUBLE,
							G_MAXDOUBLE,
							0.0,
							GTK_PARAM_READWRITE));  

  g_object_class_install_property (object_class,
                                   PROP_POSITION,
                                   g_param_spec_double ("position",
							("Position"),
							("Position of mark on the ruler"),
							-G_MAXDOUBLE,
							G_MAXDOUBLE,
							0.0,
							GTK_PARAM_READWRITE));  

  g_object_class_install_property (object_class,
                                   PROP_MAX_SIZE,
                                   g_param_spec_double ("max-size",
							("Max Size"),
							("Maximum size of the ruler"),
							-G_MAXDOUBLE,
							G_MAXDOUBLE,
							0.0,
							GTK_PARAM_READWRITE));  

  gtk_widget_class_set_accessible_role (widget_class, GTK_ACCESSIBLE_ROLE_GENERIC);
}

static void
gtk_sane_ruler_init (GtkSaneRuler *ruler)
{
  GtkSaneRulerPrivate *priv = gtk_sane_ruler_get_instance_private (ruler);

  priv->orientation = GTK_ORIENTATION_HORIZONTAL;
  priv->unit                 = GTK_SANE_RULER_METRIC_INCHES;
  priv->lower                = 0;
  priv->upper                = 0;
  priv->position             = 0;
  priv->max_size             = 0;

  priv->font_scale           = DEFAULT_RULER_FONT_SCALE;
  priv->track_widgets        = NULL;
}

static void
gtk_sane_ruler_dispose (GObject *object)
{
    GtkSaneRuler        *ruler = GTK_SANE_RULER (object);
    GtkSaneRulerPrivate *priv  = GTK_SANE_RULER_GET_PRIVATE (ruler);
    GList               *list;

    /* track_widgets holds GtkSaneRulerTrack records, not the widgets
       themselves: walk them directly and release both the weak reference
       and the controller we installed on each tracked widget.  */
    for (list = priv->track_widgets; list != NULL; list = list->next)
      {
        GtkSaneRulerTrack *track = list->data;

        if (track->widget)
          {
            g_object_weak_unref (G_OBJECT (track->widget),
                                 gtk_sane_ruler_track_destroyed, ruler);
            gtk_widget_remove_controller (track->widget, track->controller);
          }
        g_free (track);
      }
    g_list_free (priv->track_widgets);
    priv->track_widgets = NULL;

    if (priv->layout)
      {
        g_object_unref (priv->layout);
        priv->layout = NULL;
      }

    G_OBJECT_CLASS (parent_class)->dispose (object);
}


/**
 * gtk_sane_ruler_set_range:
 * @ruler: the GtkSaneRuler
 * @lower: the lower limit of the ruler
 * @upper: the upper limit of the ruler
 * @max_size: the maximum size of the ruler used when calculating the space to
 * leave for the text
 *
 * This sets the range of the ruler. 
 */
void
gtk_sane_ruler_set_range (GtkSaneRuler *ruler,
		    gdouble   lower,
		    gdouble   upper,
		    gdouble   max_size)
{
  GtkSaneRulerPrivate *priv;
  
  g_return_if_fail (GTK_SANE_IS_RULER (ruler));

  priv = GTK_SANE_RULER_GET_PRIVATE (ruler);

  g_object_freeze_notify (G_OBJECT (ruler));
  if (priv->lower != lower)
    {
      priv->lower = lower;
      g_object_notify (G_OBJECT (ruler), "lower");
    }
  if (priv->upper != upper)
    {
      priv->upper = upper;
      g_object_notify (G_OBJECT (ruler), "upper");
    }
  if (priv->max_size != max_size)
    {
      priv->max_size = max_size;
      g_object_notify (G_OBJECT (ruler), "max-size");
    }
  g_object_thaw_notify (G_OBJECT (ruler));

  gtk_widget_queue_draw (GTK_WIDGET (ruler));
}

/**
 * gtk_sane_ruler_get_range:
 * @ruler: a #GtkSaneRuler
 * @lower: (allow-none): location to store lower limit of the ruler, or %NULL
 * @upper: (allow-none): location to store upper limit of the ruler, or %NULL
 * @max_size: location to store the maximum size of the ruler used when calculating
 *            the space to leave for the text, or %NULL.
 *
 * Retrieves values indicating the range and current position of a #GtkSaneRuler.
 * See gtk_sane_ruler_set_range().
 **/
void
gtk_sane_ruler_get_range (GtkSaneRuler *ruler,
		     gdouble  *lower,
		     gdouble  *upper,
		     gdouble  *max_size)
{
  GtkSaneRulerPrivate *priv;

  g_return_if_fail (GTK_SANE_IS_RULER (ruler));
  
  priv = GTK_SANE_RULER_GET_PRIVATE (ruler);

  if (lower)
    *lower = priv->lower;
  if (upper)
    *upper = priv->upper;
  if (max_size)
    *max_size = priv->max_size;
}

static void
gtk_sane_ruler_set_property (GObject      *object,
 			guint         prop_id,
			const GValue *value,
			GParamSpec   *pspec)
{
  GtkSaneRuler *ruler = GTK_SANE_RULER (object);
  GtkSaneRulerPrivate *priv = GTK_SANE_RULER_GET_PRIVATE (ruler);

  switch (prop_id)
    {
    case PROP_ORIENTATION:
      priv->orientation = (GtkOrientation)g_value_get_enum (value);
      gtk_widget_queue_resize (GTK_WIDGET (ruler));
      break;
    
    case PROP_UNIT:
      gtk_sane_ruler_set_unit (ruler, (GtkSaneRulerMetricUnit)g_value_get_int (value));
      break;

    case PROP_LOWER:
      gtk_sane_ruler_set_range (ruler,
                          g_value_get_double (value),
                          priv->upper,
			  priv->max_size);
      break;
    case PROP_UPPER:
      gtk_sane_ruler_set_range (ruler,
                          priv->lower,
                          g_value_get_int (value),
			  priv->max_size);
      break;

    case PROP_POSITION:
      gtk_sane_ruler_set_position (ruler, g_value_get_double (value));
      break;

    case PROP_MAX_SIZE:
      gtk_sane_ruler_set_range (ruler,
                          priv->lower,
                          priv->upper,
			  g_value_get_double (value));
      break;

    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
      break;
    }
}

static void
gtk_sane_ruler_get_property (GObject      *object,
			guint         prop_id,
			GValue       *value,
			GParamSpec   *pspec)
{
  GtkSaneRuler *ruler = GTK_SANE_RULER (object);
  GtkSaneRulerPrivate *priv = GTK_SANE_RULER_GET_PRIVATE (ruler);

  switch (prop_id)
    {
    case PROP_ORIENTATION:
      g_value_set_enum (value, priv->orientation);
      break;
    
    case PROP_UNIT:
      g_value_set_int (value, priv->unit);
      break;
    case PROP_LOWER:
      g_value_set_double (value, priv->lower);
      break;
    case PROP_UPPER:
      g_value_set_double (value, priv->upper);
      break;
    case PROP_POSITION:
      g_value_set_double (value, priv->position);
      break;
    case PROP_MAX_SIZE:
      g_value_set_double (value, priv->max_size);
      break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
      break;
    }
}

static void
gtk_sane_ruler_measure (GtkWidget      *widget,
                        GtkOrientation  orientation,
                        int             for_size,
                        int            *minimum,
                        int            *natural,
                        int            *minimum_baseline,
                        int            *natural_baseline)
{
  GtkSaneRuler        *ruler = GTK_SANE_RULER (widget);
  GtkSaneRulerPrivate *priv  = GTK_SANE_RULER_GET_PRIVATE (ruler);
  PangoLayout    *layout;
  PangoRectangle  ink_rect;
  gint            size;

  layout = gtk_sane_ruler_get_layout (widget, "0123456789");
  pango_layout_get_pixel_extents (layout, &ink_rect, NULL);

  size = 2 + ink_rect.height * 1.7;

  if (priv->orientation == GTK_ORIENTATION_HORIZONTAL)
    {
      if (orientation == GTK_ORIENTATION_HORIZONTAL)
        *minimum = *natural = 1;
      else
        *minimum = *natural = size;
    }
  else
    {
      if (orientation == GTK_ORIENTATION_HORIZONTAL)
        *minimum = *natural = size;
      else
        *minimum = *natural = 1;
    }

  if (minimum_baseline)
    *minimum_baseline = -1;
  if (natural_baseline)
    *natural_baseline = -1;
}

static void
gtk_sane_ruler_size_allocate (GtkWidget *widget,
                              int        width,
                              int        height,
                              int        baseline)
{
  /* The ruler draws to the whole widget; nothing to allocate.  */
}

static void
gtk_sane_ruler_snapshot (GtkWidget *widget, GtkSnapshot *snapshot)
{
  GtkSaneRuler        *ruler = GTK_SANE_RULER (widget);
  gint                 width, height;
  graphene_rect_t      bounds;
  cairo_t             *cr;

  width  = gtk_widget_get_width (widget);
  height = gtk_widget_get_height (widget);

  if (width <= 0 || height <= 0)
    return;

  graphene_rect_init (&bounds, 0, 0, width, height);
  cr = gtk_snapshot_append_cairo (snapshot, &bounds);

  gtk_sane_ruler_draw_ticks (ruler, cr);
  gtk_sane_ruler_draw_pos (ruler, cr);

  cairo_destroy (cr);
}

static void
gtk_sane_ruler_draw_pos (GtkSaneRuler *ruler,
                   cairo_t *cr)
{
  GtkWidget       *widget  = GTK_WIDGET (ruler);

  GdkRGBA          color;
  GtkSaneRulerPrivate  *priv    = GTK_SANE_RULER_GET_PRIVATE (ruler);
  GdkRectangle      pos_rect;

  if (! gtk_widget_is_drawable (widget))
      return;

  pos_rect = gtk_sane_ruler_get_pos_rect (ruler, gtk_sane_ruler_get_position (ruler));

  if ((pos_rect.width > 0) && (pos_rect.height > 0))
    {
      gtk_widget_get_color (widget, &color);
      gdk_cairo_set_source_rgba (cr, &color);

      cairo_move_to (cr, pos_rect.x, pos_rect.y);

      if (priv->orientation == GTK_ORIENTATION_HORIZONTAL)
        {
          cairo_line_to (cr, pos_rect.x + pos_rect.width / 2.0,
                             pos_rect.y + pos_rect.height);
          cairo_line_to (cr, pos_rect.x + pos_rect.width,
                             pos_rect.y);
        }
      else
        {
          cairo_line_to (cr, pos_rect.x + pos_rect.width,

                             pos_rect.y + pos_rect.height / 2.0);
          cairo_line_to (cr, pos_rect.x,
                             pos_rect.y + pos_rect.height);
        }

      cairo_fill (cr);
    }
}

/**
 * gtk_sane_ruler_new:
 * @orientation: the ruler's orientation
 *
 * Creates a new ruler.
 *
 * Return value: a new #GtkSaneRuler widget.
 */
GtkWidget *
gtk_sane_ruler_new (GtkOrientation orientation)
{
  return GTK_WIDGET (g_object_new (GTK_SANE_TYPE_RULER, 
		                   "orientation", orientation,
                                   NULL));
}

static void
gtk_sane_ruler_update_position (GtkSaneRuler *ruler,
                          gdouble  x,
                          gdouble  y)
{
  GtkSaneRulerPrivate *priv = GTK_SANE_RULER_GET_PRIVATE (ruler);
  gint            width, height;
  gdouble         lower;
  gdouble         upper;

  width  = gtk_widget_get_width (GTK_WIDGET (ruler));
  height = gtk_widget_get_height (GTK_WIDGET (ruler));
  gtk_sane_ruler_get_range (ruler, &lower, &upper, NULL);

  if (priv->orientation == GTK_ORIENTATION_HORIZONTAL)
    {
      if (width <= 0)
        return;
      gtk_sane_ruler_set_position (ruler,
                            lower +
                            (upper - lower) * x / width);
    }
  else
    {
      if (height <= 0)
        return;
      gtk_sane_ruler_set_position (ruler,
                            lower +
                            (upper - lower) * y / height);
    }
}

static void
gtk_sane_ruler_track_motion (GtkEventControllerMotion *controller,
                             double x, double y, gpointer data)
{
  GtkSaneRuler *ruler = data;
  graphene_point_t in = GRAPHENE_POINT_INIT ((float) x, (float) y);
  graphene_point_t out;

  if (!gtk_widget_compute_point (gtk_event_controller_get_widget (GTK_EVENT_CONTROLLER (controller)),
                                 GTK_WIDGET (ruler), &in, &out))
    return;

  gtk_sane_ruler_update_position (ruler, out.x, out.y);
}

static void
gtk_sane_ruler_track_destroyed (gpointer data, GObject *where_the_object_was)
{
  GtkSaneRuler    *ruler = data;
  GtkSaneRulerPrivate *priv = GTK_SANE_RULER_GET_PRIVATE (ruler);
  GList           *list;

  for (list = priv->track_widgets; list != NULL; list = list->next)
    {
      GtkSaneRulerTrack *track = list->data;

      if (track->widget == (GtkWidget *) where_the_object_was)
        {
          priv->track_widgets = g_list_remove (priv->track_widgets, track);
          g_free (track);
          return;
        }
    }
}

void
gtk_sane_ruler_add_track_widget (GtkSaneRuler   *ruler,
		           GtkWidget *widget)
{
  GtkSaneRulerPrivate *priv;
  GtkSaneRulerTrack   *track;
  GList               *list;

  g_return_if_fail (GTK_SANE_IS_RULER   (ruler));
  g_return_if_fail (GTK_IS_WIDGET (widget));

  priv = GTK_SANE_RULER_GET_PRIVATE (ruler);

  for (list = priv->track_widgets; list != NULL; list = list->next)
    {
      track = list->data;
      if (track->widget == widget)
        return;
    }

  track = g_new0 (GtkSaneRulerTrack, 1);
  track->widget = widget;
  track->controller = gtk_event_controller_motion_new ();
  g_signal_connect (track->controller, "motion",
                    G_CALLBACK (gtk_sane_ruler_track_motion), ruler);
  gtk_widget_add_controller (widget, track->controller);

  priv->track_widgets = g_list_append (priv->track_widgets, track);

  g_object_weak_ref (G_OBJECT (widget), gtk_sane_ruler_track_destroyed, ruler);
}

/**
 * gtk_sane_ruler_remove_track_widget:
 * @ruler: an #GtkSaneRuler
 * @widget: the track widget to remove
 *
 * Removes a previously added track widget from the ruler. See
 * gtk_sane_ruler_add_track_widget().
 */
void
gtk_sane_ruler_remove_track_widget (GtkSaneRuler   *ruler,
                              GtkWidget *widget)
{
  GtkSaneRulerPrivate *priv;
  GList               *list;

  if (!GTK_SANE_IS_RULER (ruler)) return;

  priv = GTK_SANE_RULER_GET_PRIVATE (ruler);

  for (list = priv->track_widgets; list != NULL; list = list->next)
    {
      GtkSaneRulerTrack *track = list->data;

      if (track->widget == widget)
        {
          g_object_weak_unref (G_OBJECT (widget),
                               gtk_sane_ruler_track_destroyed, ruler);
          gtk_widget_remove_controller (widget, track->controller);
          priv->track_widgets = g_list_remove (priv->track_widgets, track);
          g_free (track);
          return;
        }
    }
}

/**
 * gtk_sane_ruler_set_unit:
 * @ruler: a #GtkSaneRuler
 * @unit: the #SPMetric to set the ruler to
 *
 * This sets the unit of the ruler.
 */
void
gtk_sane_ruler_set_unit (GtkSaneRuler  *ruler,
                   GtkSaneRulerMetricUnit unit)
{
  GtkSaneRulerPrivate *priv = GTK_SANE_RULER_GET_PRIVATE (ruler);
  
  g_return_if_fail (GTK_SANE_IS_RULER (ruler));

  if (priv->unit != unit)
    {
	  priv->unit = unit;
	  switch (unit)
	  {
		  case GTK_SANE_RULER_METRIC_INCHES:
	         ruler_metric = ruler_metric_inches;
		     break;
#if 0
		  case GTK_SANE_RULER_METRIC_FEET:
	         ruler_metric = ruler_metric_feet;
		     break;
		  case GTK_SANE_RULER_METRIC_YARDS:
	         ruler_metric = ruler_metric_yards;
		     break;
#endif
		  default :
	         ruler_metric = ruler_metric_general;
		     break;
	  } 
      g_object_notify(G_OBJECT(ruler), "unit");

      gtk_widget_queue_draw (GTK_WIDGET (ruler));
    }
}

/**
 * gtk_sane_ruler_get_unit:
 * @ruler: a #GtkSaneRuler
 *
 * Return value: the unit currently used in the @ruler widget.
 **/
GtkSaneRulerMetricUnit
gtk_sane_ruler_get_unit (GtkSaneRuler *ruler)
{
  return GTK_SANE_RULER_GET_PRIVATE (ruler)->unit;
}

/**
 * gtk_sane_ruler_set_position:
 * @ruler: a #GtkSaneRuler
 * @position: the position to set the ruler to
 *
 * This sets the position of the ruler.
 */
void
gtk_sane_ruler_set_position (GtkSaneRuler *ruler,
                       gdouble  position)
{
    GtkSaneRulerPrivate *priv;

    g_return_if_fail (GTK_SANE_IS_RULER (ruler));

    priv = GTK_SANE_RULER_GET_PRIVATE (ruler);

    if (priv->position != position)
      {
        priv->position = position;
        g_object_notify (G_OBJECT (ruler), "position");

        /* GTK 4 only supports invalidating the whole widget.  */
        gtk_widget_queue_draw (GTK_WIDGET (ruler));
      }
}

/**
 * gtk_sane_ruler_get_position:
 * @ruler: a #GtkSaneRuler
 *
 * Return value: the current position of the @ruler widget.
 */
gdouble
gtk_sane_ruler_get_position (GtkSaneRuler *ruler)
{
    g_return_val_if_fail (GTK_SANE_IS_RULER (ruler), 0.0);

    return GTK_SANE_RULER_GET_PRIVATE (ruler)->position;
}

static void
gtk_sane_ruler_draw_ticks (GtkSaneRuler *ruler,
                           cairo_t      *cr)
{
    GtkWidget       *widget  = GTK_WIDGET (ruler);

    GdkRGBA          color;

    GtkSaneRulerPrivate  *priv    = GTK_SANE_RULER_GET_PRIVATE (ruler);
    gint             i;
    gint             width, height;
    gint             length, ideal_length;
    gdouble          lower, upper; /* Upper and lower limits, in ruler units */
    gdouble          increment;    /* Number of pixels per unit */
    guint            scale;        /* Number of units per major unit */
    gdouble          start, end, cur;
    gchar            unit_str[32];
    gint             digit_height;
    gint             digit_offset;
    gchar            digit_str[2] = { '\0', '\0' };
    gint             text_size;
    gdouble          pos;
    gdouble          max_size;
    GtkSaneRulerMetricUnit unit;
    GtkSaneRulerMetric    ruler_metric = ruler_metric_general; /* The metric to use for this unit system */
    PangoLayout     *layout;
    PangoRectangle   logical_rect, ink_rect;
    
    if (! gtk_widget_is_drawable (widget))
      return;

    layout = gtk_sane_ruler_get_layout (widget, "0123456789");
    pango_layout_get_extents (layout, &ink_rect, &logical_rect);
    
    digit_height = PANGO_PIXELS (ink_rect.height) + 2;
    digit_offset = ink_rect.y;
    
    if (priv->orientation == GTK_ORIENTATION_HORIZONTAL)
     {
        width = gtk_widget_get_width (widget);
        height = gtk_widget_get_height (widget);
     }
    else
     {
        width = gtk_widget_get_height (widget);
        height = gtk_widget_get_width (widget);
     }

    cairo_set_line_width (cr, 1.0);

    gtk_widget_get_color (widget, &color);
    gdk_cairo_set_source_rgba (cr, &color);

    if (priv->orientation == GTK_ORIENTATION_HORIZONTAL)
      {
        cairo_rectangle (cr,
                         0,
                         height,
                         width,
                         1);
      }
    else
      {
        cairo_rectangle (cr,
                         height,
                         0,
                         1,
                         width);
      }

    gtk_sane_ruler_get_range (ruler, &lower, &upper, &max_size);

    if ((upper - lower) == 0)
        return;

    increment = (gdouble) width / (upper - lower);

    /* determine the scale
    *    Use the maximum extents of the ruler to determine the largest
    *    possible number to be displayed.  Calculate the height in pixels
    *    of this displayed text. Use this height to find a scale which
    *    leaves sufficient room for drawing the ruler.
    *
    *    We calculate the text size as for the vruler instead of
    *    actually measuring the text width, so that the result for the
    *    scale looks consistent with an accompanying vruler
    */
    scale = ceil (priv->max_size);
    sprintf (unit_str, "%d", scale);
    text_size = strlen (unit_str) * digit_height + 1;

    /* Inkscape change to ruler: Use a 1,2,4,8... scale for inches
     * or a 1,2,5,10... scale for everything else */
    if (gtk_sane_ruler_get_unit (ruler) == GTK_SANE_RULER_METRIC_INCHES)
      ruler_metric = ruler_metric_inches;

    for (scale = 0; scale < G_N_ELEMENTS (ruler_metric.ruler_scale); scale++)
        if (ruler_metric.ruler_scale[scale] * fabs (increment) > 2 * text_size)
            break;

    if (scale == G_N_ELEMENTS (ruler_metric.ruler_scale))
        scale = G_N_ELEMENTS (ruler_metric.ruler_scale) - 1;

    unit = gtk_sane_ruler_get_unit (ruler);

    /* drawing starts here */
    length = 0;
    for (i = G_N_ELEMENTS (ruler_metric.subdivide) - 1; i >= 0; i--)
      {
        gdouble subd_incr;
       
        /* hack to get proper subdivisions at full pixels */
        if (unit == GTK_SANE_RULER_METRIC_INCHES && scale == 1 && i == 1)
          subd_incr = 1.0;
        else
          subd_incr = ((gdouble) ruler_metric.ruler_scale[scale] / 
                       (gdouble) ruler_metric.subdivide[i]);

        if (subd_incr * fabs (increment) <= MINIMUM_INCR) 
            continue;

        /* Calculate the length of the tickmarks. Make sure that
        * this length increases for each set of ticks
        */
        ideal_length = height / (i + 1) - 1;
        if (ideal_length > ++length)
            length = ideal_length;

        if (lower < upper)
          {
            start = floor (lower / subd_incr) * subd_incr;
            end   = ceil  (upper / subd_incr) * subd_incr;
          }
        else
          {
            start = floor (upper / subd_incr) * subd_incr;
            end   = ceil  (lower / subd_incr) * subd_incr;
          }

        gint tick_index = 0;

        for (cur = start; cur <= end; cur += subd_incr)
          {
            pos = floor((cur - lower) * increment) + 0.5;

            if (priv->orientation == GTK_ORIENTATION_HORIZONTAL)
             {
               cairo_move_to(cr, pos, height - length);
               cairo_line_to(cr, pos, height);
             }
            else 
             {
               cairo_move_to(cr, height - length, pos);
               cairo_line_to(cr, height         , pos);
             }
             cairo_stroke(cr);

            /* draw label */
            double label_spacing_px = fabs(increment*(double)ruler_metric.ruler_scale[scale]/ruler_metric.subdivide[i]);
            if (i == 0 && 
                (label_spacing_px > 6*digit_height || tick_index%2 == 0 || cur == 0) && 
                (label_spacing_px > 3*digit_height || tick_index%4 == 0 || cur == 0))
              {
                if (abs((int)cur) >= 2000 && (((int) cur)/1000)*1000 == ((int) cur))
                    sprintf (unit_str, "%dk", ((int) cur)/1000);
                else
                    sprintf (unit_str, "%d", (int) cur);

                if (priv->orientation == GTK_ORIENTATION_HORIZONTAL)
                  {
                    pango_layout_set_text (layout, unit_str, -1);
                    pango_layout_get_extents (layout, &logical_rect, NULL);

                    cairo_move_to (cr,
                                   pos + 2,
                                   PANGO_PIXELS (logical_rect.y - digit_offset));

                    pango_cairo_show_layout(cr, layout);
                  }
                else
                  {
                    gint j;

                    for (j = 0; j < (int) strlen (unit_str); j++)
                      {
                        digit_str[0] = unit_str[j];
                        pango_layout_set_text (layout, digit_str, 1);
                        pango_layout_get_extents (layout, NULL, &logical_rect);

                        cairo_move_to (cr,
                                       1,
                                       pos + digit_height * j + 2 + PANGO_PIXELS (logical_rect.y - digit_offset));
                        pango_cairo_show_layout (cr, layout);
                      }
                  }
              }
        
            ++tick_index;
          }
      }

    cairo_fill (cr);
}

static GdkRectangle
gtk_sane_ruler_get_pos_rect (GtkSaneRuler *ruler,
                       gdouble  position)
{
  GtkWidget        *widget = GTK_WIDGET (ruler);
  GtkSaneRulerPrivate   *priv   = GTK_SANE_RULER_GET_PRIVATE (ruler);
  gint              width, height;
  gdouble           upper, lower;
  gdouble           increment;
  GdkRectangle      rect = { 0, 0, 0, 0 };

  if (! gtk_widget_is_drawable (widget))
    return rect;

  if (priv->orientation == GTK_ORIENTATION_HORIZONTAL)
    {
      width  = gtk_widget_get_width (widget);
      height = gtk_widget_get_height (widget);

      rect.width = height / 2 + 2;
      rect.width |= 1;  /* make sure it's odd */
      rect.height = rect.width / 2 + 1;
    }
  else
    {
      width  = gtk_widget_get_width (widget);
      height = gtk_widget_get_height (widget);

      rect.height = width / 2 + 2;
      rect.height |= 1;  /* make sure it's odd */
      rect.width = rect.height / 2 + 1;
    }

  gtk_sane_ruler_get_range (ruler, &lower, &upper, NULL);

  if ((upper - lower) == 0)
    return rect;

  if (priv->orientation == GTK_ORIENTATION_HORIZONTAL)
    {
      increment = (gdouble) width / (upper - lower);

      rect.x = ROUND ((position - lower) * increment) - rect.width / 2 - 1;
      rect.y = (height + rect.height) / 2;
    }
  else
    {
      increment = (gdouble) height / (upper - lower);

      rect.x = (width + rect.width) / 2;
      rect.y = ROUND ((position - lower) * increment) - rect.height / 2 - 1;
    }

  return rect;
}

static PangoLayout*
gtk_sane_ruler_create_layout (GtkWidget   *widget,
                        const gchar *text)
{
  GtkSaneRuler        *ruler = GTK_SANE_RULER (widget);
  GtkSaneRulerPrivate *priv  = GTK_SANE_RULER_GET_PRIVATE (ruler);
  PangoLayout    *layout;
  PangoAttrList  *attrs;
  PangoAttribute *attr;

  layout = gtk_widget_create_pango_layout (widget, text);

  attrs = pango_attr_list_new ();

  attr = pango_attr_scale_new (priv->font_scale);
  attr->start_index = 0;
  attr->end_index   = -1;
  pango_attr_list_insert (attrs, attr);

  pango_layout_set_attributes (layout, attrs);
  pango_attr_list_unref (attrs);

  return layout;
}

static PangoLayout *
gtk_sane_ruler_get_layout (GtkWidget   *widget,
                     const gchar *text)
{
  GtkSaneRuler        *ruler = GTK_SANE_RULER (widget);
  GtkSaneRulerPrivate *priv  = GTK_SANE_RULER_GET_PRIVATE (ruler);

  if (priv->layout)
    {
      pango_layout_set_text (priv->layout, text, -1);
      return priv->layout;
    }

  priv->layout = gtk_sane_ruler_create_layout (widget, text);

  return priv->layout;
}
