/* The GIMP -- an image manipulation program
 * Copyright (C) 1995 Spencer Kimball and Peter Mattis
 * Hacked (C) 1996 Tristan Tarrant
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 675 Mass Ave, Cambridge, MA 02139, USA.
 */
#include "../include/sane/config.h"

#include <stdlib.h>
#include <string.h>
#include <gtk/gtk.h>
#include "progress.h"

static const int progress_x = 5;
static const int progress_y = 5;

void
progress_cancel (GtkWidget * widget, gpointer data)
{
  Progress_t *p = (Progress_t *) data;

  (*p->callback) ();
}


Progress_t *
progress_new (char *title, char *text,
	      GCallback callback, gpointer callback_data)
{
  GtkWidget *button, *label;
  GtkWidget *vbox, *hbox;
  Progress_t *p;

  p = (Progress_t *) malloc (sizeof (Progress_t));
  p->callback = callback;

  p->shell = gtk_window_new ();
  gtk_window_set_title (GTK_WINDOW (p->shell), title);

  vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 5);
  gtk_widget_set_margin_start (vbox, 7);
  gtk_widget_set_margin_end (vbox, 7);
  gtk_widget_set_margin_top (vbox, 7);
  gtk_widget_set_margin_bottom (vbox, 7);
  gtk_window_set_child (GTK_WINDOW (p->shell), vbox);

  label = gtk_label_new (text);
  gtk_widget_set_halign (label, GTK_ALIGN_START);
  gtk_widget_set_valign (label, GTK_ALIGN_CENTER);
  gtk_box_append (GTK_BOX (vbox), label);

  p->pbar = gtk_progress_bar_new ();
  gtk_widget_set_size_request (p->pbar, 200, 20);
  gtk_box_append (GTK_BOX (vbox), p->pbar);

  hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 5);
  gtk_box_append (GTK_BOX (vbox), hbox);

  button = gtk_toggle_button_new_with_label ("Cancel");
  g_signal_connect (G_OBJECT (button), "clicked",
		    G_CALLBACK (progress_cancel), p);
  gtk_box_append (GTK_BOX (hbox), button);

  gtk_progress_bar_set_fraction (GTK_PROGRESS_BAR (p->pbar), 0.0);

  gtk_window_present (GTK_WINDOW (p->shell));

  return p;
}

void
progress_free (Progress_t * p)
{
  if (p)
    {
      gtk_window_destroy (GTK_WINDOW (p->shell));
      free (p);
    }
}

void
progress_update (Progress_t * p, gfloat newval)
{
  if (p)
    gtk_progress_bar_set_fraction (GTK_PROGRESS_BAR (p->pbar), newval);
}
