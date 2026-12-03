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
#ifdef HAVE_SYS_TIME_H
#include <sys/time.h>
#endif
#include <gtk/gtk.h>
#include "progress.h"

void
progress_cancel (GtkWidget * widget, gpointer data)
{
  Progress_t *p = (Progress_t *) data;

  (*p->callback) ();
}


Progress_t *
progress_new (char *title, char *text, GtkWindow * parent,
	      GCallback callback, gpointer callback_data)
{
  GtkWidget *button, *label, *vbox, *actions;
  Progress_t *p;

  p = (Progress_t *) malloc (sizeof (Progress_t));
  p->callback = callback;
  p->callback_data = callback_data;
  p->firstTime = 0;

  p->shell = gtk_window_new ();
  gtk_window_set_transient_for (GTK_WINDOW (p->shell), parent);
  gtk_window_set_title (GTK_WINDOW (p->shell), title);
  gtk_window_set_modal (GTK_WINDOW (p->shell), TRUE);

  vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 7);
  gtk_widget_set_margin_top (vbox, 7);
  gtk_widget_set_margin_bottom (vbox, 7);
  gtk_widget_set_margin_start (vbox, 7);
  gtk_widget_set_margin_end (vbox, 7);
  gtk_window_set_child (GTK_WINDOW (p->shell), vbox);

  label = gtk_label_new (text);
  gtk_label_set_xalign(GTK_LABEL(label), 0.0);
  gtk_label_set_yalign(GTK_LABEL(label), 0.5);
  gtk_box_append (GTK_BOX (vbox), label);

  p->pbar = gtk_progress_bar_new ();
  gtk_widget_set_size_request (p->pbar, 200, 20);
  gtk_widget_set_vexpand (p->pbar, TRUE);
  gtk_box_append (GTK_BOX (vbox), p->pbar);

#ifdef HAVE_SYS_TIME_H
  p->etaIndicator = gtk_label_new (ETA_LABEL ": ?");
  gtk_label_set_xalign(GTK_LABEL(p->etaIndicator), 0.0);
  gtk_label_set_yalign(GTK_LABEL(p->etaIndicator), 0.5);
  gtk_box_append (GTK_BOX (vbox), p->etaIndicator);
#else
  p->etaIndicator = NULL;
#endif

  /* no cancel button if no callback */
  if (callback != NULL)
    {
      actions = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
      gtk_widget_set_halign (actions, GTK_ALIGN_END);
      gtk_box_append (GTK_BOX (vbox), actions);

      button = gtk_button_new_with_label ("Cancel");
      g_signal_connect (G_OBJECT (button), "clicked",
			  G_CALLBACK (progress_cancel), p);
      gtk_box_append (GTK_BOX (actions), button);
    }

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
#ifdef HAVE_SYS_TIME_H
  struct timeval tv;
  int now;
  char buff[100];
  int remaining;
#endif

  if (!p)
    {
      return;
    }

  gtk_progress_bar_set_fraction (GTK_PROGRESS_BAR (p->pbar), newval);

#ifdef HAVE_SYS_TIME_H

  gettimeofday (&tv, NULL);
  now = tv.tv_sec * 1000 + tv.tv_usec / 1000;

  if (p->firstTime == 0)
    {
      p->lastTime = p->firstTime = now;
      p->firstVal = newval;
      return;
    }

  if (newval > p->firstVal && now - p->lastTime > 1000)
    {
      remaining =
	(int) ((now - p->firstTime) * (1.0 - newval) / (newval -
							p->firstVal) /
	       1000.0 + 0.9);

      p->lastTime = now;

      if (remaining >= 3600)
	{
	  snprintf (buff, sizeof (buff), ETA_LABEL ": %d h %d min",
		    remaining / 3600, (remaining / 60) % 60);
	}
      else if (remaining >= 600)
	{
	  snprintf (buff, sizeof (buff), ETA_LABEL ": %d min",
		    remaining / 60);
	}
      else if (remaining >= 60)
	{
	  snprintf (buff, sizeof (buff), ETA_LABEL ": %d min %d sec",
		    remaining / 60, remaining % 60);
	}
      else
	{
	  snprintf (buff, sizeof (buff), ETA_LABEL ": %d sec", remaining);
	}

      gtk_label_set_text (GTK_LABEL (p->etaIndicator), buff);
    }
#endif
}
