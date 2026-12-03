/* GTK - The GIMP Toolkit
 * Copyright (C) 1997 David Mosberger
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the
 * Free Software Foundation, Inc., 59 Temple Place - Suite 330,
 * Boston, MA 02111-1307, USA.
 */

/*
 * Modified by the GTK+ Team and others 1997-2000.  See the AUTHORS
 * file for a list of people on the GTK+ Team.  See the ChangeLog
 * files for a list of changes.  These files are distributed with
 * GTK+ at ftp://ftp.gtk.org/pub/gtk/. 
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include <gtk/gtk.h>

#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#include "sane-gamma-curve.h"


/* forward declarations: */
static void gtk_sane_gamma_curve_dispose (GObject *object);

static void curve_type_changed_callback (GtkWidget *w, gpointer data);
static void button_toggled_callback     (GtkWidget *w, gpointer data);
static void button_clicked_callback     (GtkWidget *w, gpointer data);
static void gamma_ok_callback           (GtkWidget *w, gpointer data);
static void gamma_cancel_callback       (GtkWidget *w, gpointer data);

/* XPM */
static const char * spline_xpm[] = {
"16 16 5 1",
" 	c None",
".	c #000000",
"+	c #824141",
"@	c #FF0000",
"#	c #7F7F7F",
"              ..",
"              +.",
"              @ ",
"             @  ",
"             @  ",
"    #.#     @   ",
"    ...     @   ",
"    +.+    @    ",
"    @ @    @    ",
"   @   @  @     ",
"   @   @  @     ",
"  @     @.+     ",
"  @     ...     ",
" @      #.#     ",
".+              ",
"..              "};

/* XPM */
static const char * lineart_xpm[] = {
"16 16 4 1",
" 	c None",
".	c #000000",
"+	c #FF0000",
"@	c #BC2D2D",
"              ..",
"         ++++++.",
"       ++       ",
"     .@         ",
"    ...         ",
"    @.          ",
"    +           ",
"   +            ",
"   +            ",
"  +             ",
"  +             ",
" +              ",
" +              ",
" +              ",
".@              ",
"..              "};

/* XPM */
static const char * free_xpm[] = {
"16 16 2 1",
" 	c None",
".	c #FF0000",
"                ",
"                ",
"      .         ",
"      .         ",
"       .        ",
"       .        ",
"       .        ",
"        .       ",
"        .       ",
"        .       ",
"     .   . .....",
"    .    .      ",
"   .     .      ",
"  .       .     ",
" .        .     ",
".               "};

/* XPM */
static const char * gamma_xpm[] = {
"16 16 10 1",
" 	c None",
".	c #000000",
"+	c #5E5E5E",
"@	c #8C8C8C",
"#	c #464646",
"$	c #171717",
"%	c #BBBBBB",
"&	c #757575",
"*	c #A4A4A4",
"=	c #2F2F2F",
"                ",
"                ",
"                ",
"    .+  @.@     ",
"    #$% &$*     ",
"     &@ ##      ",
"      . .@      ",
"      # #       ",
"      #$@       ",
"      *.        ",
"      &+        ",
"      =.        ",
"      ..        ",
"      .=        ",
"                ",
"                "};

/* XPM */
static const char * reset_xpm[] = {
"16 16 4 1",
" 	c None",
".	c #000000",
"+	c #824141",
"@	c #FF0000",
"              ..",
"              +.",
"             @  ",
"            @   ",
"           @    ",
"          @     ",
"         @      ",
"        @       ",
"       @        ",
"      @         ",
"     @          ",
"    @           ",
"   @            ",
"  @             ",
".+              ",
"..              "};


static const gchar ** button_images[] = {
spline_xpm,
lineart_xpm,
free_xpm,
gamma_xpm,
reset_xpm
};

enum
  {
    LINEAR = 0,
    SPLINE,
    FREE,
    GAMMA,
    RESET,
    NUM_XPMS
  };

G_DEFINE_TYPE (GtkSaneGammaCurve, gtk_sane_gamma_curve, GTK_TYPE_BOX)

static void
gtk_sane_gamma_curve_class_init (GtkSaneGammaCurveClass *class)
{
   GObjectClass *object_class = G_OBJECT_CLASS (class);

   object_class->dispose = gtk_sane_gamma_curve_dispose;
}

static void
gtk_sane_gamma_curve_init (GtkSaneGammaCurve *curve)
{
  GtkWidget *image = NULL;
  GdkPixbuf *pixbuf = NULL;
  GtkWidget *vbox;
  int i;
  
  gtk_orientable_set_orientation (GTK_ORIENTABLE (curve), GTK_ORIENTATION_VERTICAL);
  
  curve->gamma = 1.0;

  curve->table = gtk_grid_new ();
  gtk_grid_set_column_homogeneous (GTK_GRID (curve->table), FALSE);
  gtk_grid_set_row_homogeneous (GTK_GRID (curve->table), FALSE);
  
  gtk_box_append (GTK_BOX (curve), curve->table);
  
  curve->curve = gtk_sane_curve_new ();
  g_signal_connect (curve->curve, "curve-type-changed",
		    G_CALLBACK (curve_type_changed_callback), curve);
  gtk_grid_attach (GTK_GRID (curve->table), curve->curve,  0, 0 , 1, 1);

  vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, /* spacing */ 3);
  gtk_box_set_homogeneous (GTK_BOX (vbox), FALSE);
  
  gtk_grid_attach (GTK_GRID (curve->table), vbox,  1, 0 , 1, 1);

  /* toggle buttons: */
  for (i = 0; i < 3; ++i)
    {
      GdkTexture *texture;

      curve->button[i] = gtk_toggle_button_new ();
      pixbuf = gdk_pixbuf_new_from_xpm_data(button_images[i]);
      texture = gdk_texture_new_for_pixbuf (pixbuf);
      image = gtk_image_new_from_paintable (GDK_PAINTABLE (texture));

      gtk_button_set_child (GTK_BUTTON (curve->button[i]), image);
      g_object_unref (texture);
      g_object_unref (pixbuf);

      g_object_set_data (G_OBJECT (curve->button[i]), "_GtkSaneGammaCurveIndex",
			 GINT_TO_POINTER (i));
      gtk_box_append (GTK_BOX (vbox), curve->button[i]);
      g_signal_connect (G_OBJECT (curve->button[i]), "toggled",
			G_CALLBACK (button_toggled_callback), curve);
    }

  /* push buttons: */
  for (i = 3; i < 5; ++i)
    {
      GdkTexture *texture;

      curve->button[i] = gtk_button_new ();

      pixbuf = gdk_pixbuf_new_from_xpm_data(button_images[i]);
      texture = gdk_texture_new_for_pixbuf (pixbuf);
      image = gtk_image_new_from_paintable (GDK_PAINTABLE (texture));
      gtk_button_set_child (GTK_BUTTON (curve->button[i]), image);
      g_object_unref (texture);
      g_object_unref (pixbuf);

      g_object_set_data (G_OBJECT (curve->button[i]), "_GtkSaneGammaCurveIndex",
			 GINT_TO_POINTER (i));
      gtk_box_append (GTK_BOX (vbox), curve->button[i]);
      g_signal_connect (G_OBJECT (curve->button[i]), "clicked",
			G_CALLBACK (button_clicked_callback), curve);
    }
}

static void
button_toggled_callback (GtkWidget *w, gpointer data)
{
  GtkSaneGammaCurve *c = data;
  GtkSaneCurveType type;
  int active, i;

  if (!gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (w)))
    return;

  active = GPOINTER_TO_INT (g_object_get_data (G_OBJECT (w), "_GtkSaneGammaCurveIndex"));

  for (i = 0; i < 3; ++i)
    if ((i != active) && gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (c->button[i])))
      break;

  if (i < 3)
    gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (c->button[i]), FALSE);

  switch (active)
    {
    case 0:  type = GTK_SANE_CURVE_TYPE_SPLINE; break;
    case 1:  type = GTK_SANE_CURVE_TYPE_LINEAR; break;
    default: type = GTK_SANE_CURVE_TYPE_FREE; break;
    }
  gtk_sane_curve_set_curve_type (c->curve, type);
}

static void
gamma_cancel_callback (GtkWidget *w, gpointer data)
{
  GtkSaneGammaCurve *c = data;

  gtk_window_destroy (c->gamma_dialog);
  c->gamma_dialog = NULL;
}

static void
gamma_ok_callback (GtkWidget *w, gpointer data)
{
  GtkSaneGammaCurve *c = data;
  const gchar *start;
  gchar *end;
  gfloat v;

  start = gtk_editable_get_text (GTK_EDITABLE (c->gamma_text));
  if (start)
    {
      v = g_strtod (start, &end);
      if (end > start && v > 0.0)
        c->gamma = v;
    }
  gtk_sane_curve_set_gamma (c->curve, c->gamma);
  gamma_cancel_callback (w, data);
}

static void
button_clicked_callback (GtkWidget *w, gpointer data)
{
  GtkSaneGammaCurve *c = data;
  int active;

  active = GPOINTER_TO_INT (g_object_get_data (G_OBJECT (w), "_GtkSaneGammaCurveIndex"));
  if (active == 3)
    {
      /* set gamma */
      if (c->gamma_dialog)
	return;
      else
	{
	  GtkWidget *vbox, *hbox, *actions, *label, *ok, *cancel;
	  gchar buf[64];

	  c->gamma_dialog = GTK_WINDOW (gtk_window_new ());
	  gtk_window_set_title (c->gamma_dialog, "Gamma");
	  gtk_window_set_transient_for (c->gamma_dialog,
	                                GTK_WINDOW (gtk_widget_get_root (w)));
	  gtk_window_set_modal (c->gamma_dialog, TRUE);
	  gtk_window_set_destroy_with_parent (c->gamma_dialog, TRUE);

	  g_object_add_weak_pointer (G_OBJECT (c->gamma_dialog),
	                             (gpointer *)&c->gamma_dialog);

	  vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, /* spacing */ 6);
	  gtk_widget_set_margin_top (vbox, 6);
	  gtk_widget_set_margin_bottom (vbox, 6);
	  gtk_widget_set_margin_start (vbox, 6);
	  gtk_widget_set_margin_end (vbox, 6);
	  gtk_window_set_child (c->gamma_dialog, vbox);

	  hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, /* spacing */ 0);
	  gtk_box_set_homogeneous (GTK_BOX (hbox), FALSE);
	  gtk_box_append (GTK_BOX (vbox), hbox);

	  label = gtk_label_new_with_mnemonic ("_Gamma value");
	  gtk_box_append (GTK_BOX (hbox), label);

	  g_snprintf (buf, sizeof (buf), "%g", c->gamma);
	  c->gamma_text = gtk_entry_new ();
	  gtk_label_set_mnemonic_widget (GTK_LABEL (label), c->gamma_text);
	  gtk_editable_set_text (GTK_EDITABLE (c->gamma_text), buf);
	  gtk_widget_set_hexpand (c->gamma_text, TRUE);
	  gtk_widget_set_halign (c->gamma_text, GTK_ALIGN_FILL);
	  gtk_box_append (GTK_BOX (hbox), c->gamma_text);

	  /* fill in action area: */
	  actions = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
	  gtk_widget_set_halign (actions, GTK_ALIGN_END);
	  gtk_box_append (GTK_BOX (vbox), actions);

	  ok = gtk_button_new_with_label ("Ok");
	  g_signal_connect (ok, "clicked", G_CALLBACK (gamma_ok_callback), c);
	  gtk_box_append (GTK_BOX (actions), ok);
	  gtk_window_set_default_widget (c->gamma_dialog, ok);

	  cancel = gtk_button_new_with_label ("Cancel");
	  g_signal_connect (cancel, "clicked",
	                    G_CALLBACK (gamma_cancel_callback), c);
	  gtk_box_append (GTK_BOX (actions), cancel);

	  gtk_window_present (c->gamma_dialog);
	}
    }
  else
    {
      /* reset */
      gtk_sane_curve_reset (c->curve);
    }
}

static void
curve_type_changed_callback (GtkWidget *w, gpointer data)
{
  GtkSaneGammaCurve *c = data;
  GtkSaneCurveType new_type;
  int active;

  new_type = gtk_sane_curve_get_curve_type (w);
  switch (new_type)
    {
    case GTK_SANE_CURVE_TYPE_SPLINE: active = 0; break;
    case GTK_SANE_CURVE_TYPE_LINEAR: active = 1; break;
    default:		        active = 2; break;
    }
  if (!gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (c->button[active])))
    gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (c->button[active]), TRUE);
}

GtkWidget*
gtk_sane_gamma_curve_new (void)
{
  return g_object_new (GTK_SANE_TYPE_GAMMA_CURVE, NULL);
  
}

static void
gtk_sane_gamma_curve_dispose (GObject *object)
{
  GtkSaneGammaCurve *c = GTK_SANE_GAMMA_CURVE (object);

  if (c->gamma_dialog)
    gtk_window_destroy (c->gamma_dialog);

  G_OBJECT_CLASS (gtk_sane_gamma_curve_parent_class)->dispose (object);
}

