/* xscanimage -- a graphical scanner-oriented SANE frontend

   Authors:
   Andreas Beck <becka@sunserver1.rz.uni-duesseldorf.de>
   Tristan Tarrant <ttarrant@etnoteam.it>
   David Mosberger-Tang <davidm@azstarnet.com>

   Copyright (C) 1997, 1998 Andreas Beck, Tristan Tarrant, and David
   Mosberger

   This program is free software; you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation; either version 2 of the License, or
   (at your option) any later version.

   This program is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
   GNU General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with this program; if not, write to the Free Software
   Foundation, Inc., 675 Mass Ave, Cambridge, MA 02139, USA.  */

#ifdef _AIX
# include "../include/lalloca.h"	/* MUST come first for AIX! */
#endif

#include "../include/sane/config.h"
#include "../include/lalloca.h"

#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <gtkglue.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <sys/stat.h>

#include <sane/sane.h>
#include <sane/saneopts.h>
#include "../include/sane/sanei.h"

#define BACKEND_NAME xscanimage
#include "../include/sane/sanei_debug.h"

#include <progress.h>
#include <preferences.h>
#include <preview.h>

#ifndef PATH_MAX
# define PATH_MAX	1024
#endif

#define OUTFILENAME	"out.pnm"

#define DBG_fatal 0
#define DBG_error 1
#define DBG_warning 2
#define DBG_info 3
#define DBG_debug 4

enum
{
  STANDALONE, SANE_GIMP_EXTENSION
};

static struct
{
  GtkWidget *shell;
  GtkWidget *menubar;
  GtkWidget *info_label;
  GtkWidget *preview_button;
  GtkWidget *scan_button;
  Preview *preview;
  gint32 mode;
  /* various scanning related state: */
  size_t num_bytes;
  size_t bytes_read;
  Progress_t *progress;
  int input_tag;
  SANE_Parameters param;
  int x, y;
  /* for standalone mode: */
  GtkWidget *filename_entry;
  FILE *out;
  long header_size;
  gboolean have_odd_byte;
  guint8 odd_byte;
}
scan_win;

static const char *prog_name;
static GtkWidget *choose_device_dialog;
static GSGDialog *dialog;
static const SANE_Device **devlist;
static gint seldev = -1;	/* The selected device */
static gint defdev = -1;	/* The default device */
static gint ndevs;		/* The number of available devices */
static gboolean little_endian;	/* Is this computer little-endian ? */
static struct option long_options[] = {
  {"help", no_argument, NULL, 'h'},
  {"version", no_argument, NULL, 'V'},
  {0, 0, 0, 0}
};


static int gtk_quit_flag;	/* Call quit only if at least one device is found. */
static GMainLoop *main_loop = NULL;	/* GTK4 main loop replacement */

/* forward declarations: */

int main (int argc, char **argv);
static void interface (int argc, char **argv);
static void scan_start (void);
static void scan_done (void);

/* Test if this machine is little endian (from coolscan.c) */
static gboolean
calc_little_endian (void)
{
  SANE_Int testvalue = 255;
  u_int8_t *firstbyte = (u_int8_t *) & testvalue;

  if (*firstbyte == 255)
    return TRUE;
  return FALSE;
}

static SANE_Word
get_resolution (SANE_Handle dev)
{
  SANE_Status status;
  SANE_Word resolution;
  SANE_Int num_options, i;
  const SANE_Option_Descriptor *option_desc;

  DBG (DBG_debug, "get_resolution\n");
  status =
    sane_control_option (dev, 0, SANE_ACTION_GET_VALUE, &num_options, 0);
  if (status != SANE_STATUS_GOOD)
    return 0;

  for (i = 1; i < num_options; i++)
    {
      option_desc = sane_get_option_descriptor (dev, i);
      if (option_desc)
	if (option_desc->name)
	  {
	    if (strncmp (option_desc->name, SANE_NAME_SCAN_RESOLUTION,
			 sizeof (SANE_NAME_SCAN_RESOLUTION)) == 0)
	      {
		status = sane_control_option (dev, i, SANE_ACTION_GET_VALUE,
					      &resolution, 0);
		if (status == SANE_STATUS_GOOD)
		  {
		    if (option_desc->type == SANE_TYPE_INT)
		      return resolution;
		    else if (option_desc->type == SANE_TYPE_FIXED)
		      return (SANE_Word) SANE_UNFIX (resolution);
		  }
		return 0;
	      }
	  }
    }
  DBG (DBG_debug, "get_resolution: finished\n");
  return 0;
}

static void
update_preview (GSGDialog * dialog, void *arg)
{
  if (scan_win.preview)
    preview_update (scan_win.preview);
}

/* Update the info line with the latest size information.  */
static void
update_param (GSGDialog * dialog, void *arg)
{
  SANE_Parameters params;
  gchar buf[200];

  DBG (DBG_debug, "update_param\n");
  if (!scan_win.info_label)
    return;

  if (sane_get_parameters (gsg_dialog_get_device (dialog), &params)
      == SANE_STATUS_GOOD)
    {
      double size = (double) params.bytes_per_line * (double) params.lines;
      const char *unit = "B";

      if (params.lines == -1)
	{
	  snprintf (buf, sizeof (buf), "%dxunknown: unknown size",
		    params.pixels_per_line);
	}
      else
	{
	  if (params.format >= SANE_FRAME_RED
	      && params.format <= SANE_FRAME_BLUE)
	    size *= 3;

	  if (size >= 1024 * 1024)
	    {
	      size /= 1024 * 1024;
	      unit = "MB";
	    }
	  else if (size >= 1024)
	    {
	      size /= 1024;
	      unit = "KB";
	    }
	  snprintf (buf, sizeof (buf), "%dx%d: %1.1f %s",
		    params.pixels_per_line, params.lines, size, unit);
	}
    }
  else
    snprintf (buf, sizeof (buf), "Invalid parameters.");
  gtk_label_set_text (GTK_LABEL (scan_win.info_label), buf);

  if (scan_win.preview)
    preview_update (scan_win.preview);
  DBG (DBG_debug, "update_param: finished\n");
}

static void
pref_xscanimage_save (void)
{
  char filename[PATH_MAX];
  int fd;

  DBG (DBG_debug, "pref_xscanimage_save\n");
  /* first save xscanimage-specific preferences: */
  gsg_make_path (sizeof (filename), filename, "xscanimage", "xscanimage",
		 0, ".rc");
  fd = open (filename, O_WRONLY | O_CREAT | O_TRUNC, 0666);
  if (fd < 0)
    {
      char buf[256];

      snprintf (buf, sizeof (buf), "Failed to create file: %s.",
		strerror (errno));
      gsg_error (buf);
      return;
    }
  preferences_save (fd);
  close (fd);
  DBG (DBG_debug, "pref_xscanimage_save: finished\n");
}

static void
pref_xscanimage_restore (void)
{
  char filename[PATH_MAX];
  int fd;

  DBG (DBG_debug, "pref_xscanimage_restore\n");
  gsg_make_path (sizeof (filename), filename, "xscanimage", "xscanimage",
		 0, ".rc");
  fd = open (filename, O_RDONLY);
  if (fd >= 0)
    {
      preferences_restore (fd);
      close (fd);
    }
  if (!preferences.filename)
    preferences.filename = strdup (OUTFILENAME);
  DBG (DBG_debug, "pref_xscanimage_restore: finished\n");
}

static void
quit_xscanimage (void)
{
  DBG (DBG_debug, "quit_xscanimage\n");
  if (scan_win.preview)
    {
      Preview *preview = scan_win.preview;
      scan_win.preview = 0;
      preview_destroy (preview);
    }
  while (gsg_message_dialog_active)
    {
      if (!g_main_context_iteration (NULL, FALSE))
	usleep (100000);
    }
  pref_xscanimage_save ();
  if (dialog && gsg_dialog_get_device (dialog))
    sane_close (gsg_dialog_get_device (dialog));
  sane_exit ();
  if (gtk_quit_flag == 1)
    g_main_loop_quit (main_loop);
  DBG (DBG_debug, "quit_xscanimage: exiting\n");
  exit (0);
}

/* Invoked when window manager's "delete" (or "close") function is
   invoked.  */
static gboolean
scan_win_delete (GtkWidget * w, gpointer data)
{
  quit_xscanimage ();
  return FALSE;
}

static void
preview_window_destroyed (GtkWidget * widget, gpointer call_data)
{
  gtk_check_button_set_active (GTK_CHECK_BUTTON (call_data), FALSE);
}

/* Invoked when the preview button is pressed. */

static void
scan_preview (GtkWidget * widget, gpointer call_data)
{
  DBG (DBG_debug, "scan_preview\n");

  if (gtk_check_button_get_active (GTK_CHECK_BUTTON (widget)))
    {
      if (!scan_win.preview)
	{
	  scan_win.preview = preview_new (dialog);
	  if (scan_win.preview && scan_win.preview->top)
	    g_signal_connect (G_OBJECT (scan_win.preview->top),
				"destroy",
				G_CALLBACK (preview_window_destroyed),
				widget);
	  else
	    gtk_check_button_set_active (GTK_CHECK_BUTTON (widget), FALSE);
	  if (scan_win.progress)
	    gtk_widget_set_sensitive (scan_win.preview->preview, FALSE);
	}
    }
  else if (scan_win.preview)
    {
      preview_destroy (scan_win.preview);
      scan_win.preview = 0;
    }
  DBG (DBG_debug, "scan_preview: finished\n");
}

static void
write_swapped_words (FILE * f, char *buf, guint len)
{
  char tmp_buf[2];
  char tmp;
  unsigned int i;

  DBG (DBG_debug, "write_swapped_words\n");
  if (!len)
    return;
  if (scan_win.have_odd_byte)
    {
      tmp_buf[0] = *buf++;
      tmp_buf[1] = scan_win.odd_byte;
      fwrite (tmp_buf, 1, 2, f);
      --len;
      scan_win.have_odd_byte = FALSE;
    }
  if (len)
    {
      for (i = 1; i < len; i += 2)
	{
	  tmp = buf[i];
	  buf[i] = buf[i - 1];
	  buf[i - 1] = tmp;
	}
      fwrite (buf, 1, len & ~1, f);
      if (len & 1)
	{
	  scan_win.have_odd_byte = TRUE;
	  scan_win.odd_byte = buf[len - 1];
	}
    }
  DBG (DBG_debug, "write_swapped_words: finished\n");
}

static void
input_available (GIOChannel * source, GIOCondition cond, gpointer data)
{
  SANE_Handle dev = gsg_dialog_get_device (dialog);
  static char buf[32768];
  SANE_Status status;
  SANE_Int len;
  int i;

  DBG (DBG_debug, "input_available\n");
  while (1)
    {
      status = sane_read (dev, (unsigned char *) buf, sizeof (buf), &len);
      if (status != SANE_STATUS_GOOD)
	{
	  if (status == SANE_STATUS_EOF)
	    {
	      if (!scan_win.param.last_frame)
		{
		  if (scan_win.input_tag < 0)
		    {
		      while (g_main_context_iteration (NULL, FALSE))
			;
		    }
		  else
		    {
		      g_source_remove (scan_win.input_tag);
		      scan_win.input_tag = -1;
		    }
		  scan_start ();
		  break;
		}
	    }
	  else
	    {
	      snprintf (buf, sizeof (buf), "Error during read: %s.",
			sane_strstatus (status));
	      gsg_error (buf);
	    }
	  scan_done ();
	  return;
	}
      if (!len)			/* out of data for now */
	{
	  if (scan_win.input_tag < 0)
	    {
	      while (g_main_context_iteration (NULL, FALSE))
		;
	      continue;
	    }
	  else
	    break;
	}

      scan_win.bytes_read += len;
      if (scan_win.progress)
	progress_update (scan_win.progress,
			 scan_win.bytes_read / (double) scan_win.num_bytes);

      switch (scan_win.param.format)
	{
	case SANE_FRAME_GRAY:
	  if (scan_win.param.depth > 8 && little_endian)
	    write_swapped_words (scan_win.out, buf, len);
	  else
	    fwrite (buf, 1, len, scan_win.out);
	  break;

	case SANE_FRAME_RGB:
	  if (scan_win.param.depth > 8 && little_endian)
	    write_swapped_words (scan_win.out, buf, len);
	  else
	    fwrite (buf, 1, len, scan_win.out);
	  break;

	case SANE_FRAME_RED:
	case SANE_FRAME_GREEN:
	case SANE_FRAME_BLUE:
	  if (scan_win.mode == STANDALONE)
	    for (i = 0; i < len; ++i)
	      {
		fwrite (buf + i, 1, 1, scan_win.out);
		fseek (scan_win.out, 2, SEEK_CUR);
	      }
	  break;

	default:
	  fprintf (stderr, "%s.input_available: bad frame format %d\n",
		   prog_name, scan_win.param.format);
	  scan_done ();
	  return;
	}
    }
  DBG (DBG_debug, "input_available: finished\n");
  return;
}

static void
scan_done (void)
{
  DBG (DBG_debug, "scan_done\n");
  gsg_set_sensitivity (dialog, TRUE);
  if (scan_win.preview)
    gtk_widget_set_sensitive (scan_win.preview->preview, TRUE);
  gtk_widget_set_sensitive (scan_win.scan_button, TRUE);
  gtk_widget_set_sensitive (scan_win.menubar, TRUE);

  if (scan_win.input_tag >= 0)
    {
      g_source_remove (scan_win.input_tag);
      scan_win.input_tag = -1;
    }

  sane_cancel (gsg_dialog_get_device (dialog));

  if (!scan_win.progress)
    return;

  progress_free (scan_win.progress);
  scan_win.progress = 0;
  scan_win.header_size = 0;

  if (scan_win.mode == STANDALONE)
    {
      fclose (scan_win.out);
      scan_win.out = 0;
    }
  DBG (DBG_debug, "scan_done: finished\n");
}

static void
progress_cancel (void)
{
  DBG (DBG_debug, "progress_cancel\n");
  sane_cancel (gsg_dialog_get_device (dialog));
  DBG (DBG_debug, "progress_cancel: done\n");
}

static void
scan_start (void)
{
  SANE_Status status;
  SANE_Handle dev = gsg_dialog_get_device (dialog);
  const char *frame_type = 0;
  char buf[256];
  int fd;

  DBG (DBG_debug, "scan_start\n");

  gsg_set_sensitivity (dialog, FALSE);
  if (scan_win.preview)
    gtk_widget_set_sensitive (scan_win.preview->preview, FALSE);
  gtk_widget_set_sensitive (scan_win.scan_button, FALSE);
  gtk_widget_set_sensitive (scan_win.menubar, FALSE);

  scan_win.x = scan_win.y = 0;

  while (g_main_context_iteration (NULL, FALSE))
    ;
  status = sane_start (dev);
  if (status != SANE_STATUS_GOOD)
    {
      gsg_set_sensitivity (dialog, TRUE);
      snprintf (buf, sizeof (buf), "Failed to start scanner: %s",
		sane_strstatus (status));
      gsg_error (buf);
      return;
    }

  status = sane_get_parameters (dev, &scan_win.param);
  if (status != SANE_STATUS_GOOD)
    {
      gsg_set_sensitivity (dialog, TRUE);
      snprintf (buf, sizeof (buf), "Failed to get parameters: %s",
		sane_strstatus (status));
      gsg_error (buf);
      scan_done ();
      return;
    }

  if (scan_win.param.lines == -1)
    {
      gsg_set_sensitivity (dialog, TRUE);
      snprintf (buf, sizeof (buf), "Hand-Scanner mode not supported");
      gsg_error (buf);
      scan_done ();
      return;
    }

  scan_win.num_bytes = scan_win.param.lines * scan_win.param.bytes_per_line;
  scan_win.bytes_read = 0;
  scan_win.have_odd_byte = FALSE;

  switch (scan_win.param.format)
    {
    case SANE_FRAME_RGB:
      frame_type = "RGB";
      break;
    case SANE_FRAME_RED:
      frame_type = "red";
      break;
    case SANE_FRAME_GREEN:
      frame_type = "green";
      break;
    case SANE_FRAME_BLUE:
      frame_type = "blue";
      break;
    case SANE_FRAME_GRAY:
      frame_type = "gray";
      break;
    }

  if (scan_win.mode == STANDALONE)
    {				/* We are running in standalone mode */
      if (!scan_win.header_size)
	{
	  switch (scan_win.param.format)
	    {
	    case SANE_FRAME_RED:
	    case SANE_FRAME_GREEN:
	    case SANE_FRAME_BLUE:
	      if (scan_win.param.depth > 8)
		{
		  gsg_set_sensitivity (dialog, TRUE);
		  snprintf (buf, sizeof (buf),
			    "Separate channel transfers are not supported "
			    "with %d bits/channel.", scan_win.param.depth);
		  gsg_error (buf);
		  scan_done ();
		  return;
		}
	     /*FALLTHROUGH*/ case SANE_FRAME_RGB:
	      fprintf (scan_win.out, "P6\n# SANE data follows\n%d %d\n%d\n",
		       scan_win.param.pixels_per_line, scan_win.param.lines,
		       (scan_win.param.depth <= 8) ? 255 : 65535);
	      break;

	    case SANE_FRAME_GRAY:
	      if (scan_win.param.depth == 1)
		fprintf (scan_win.out, "P4\n# SANE data follows\n%d %d\n",
			 scan_win.param.pixels_per_line,
			 scan_win.param.lines);
	      else
		fprintf (scan_win.out, "P5\n# SANE data follows\n%d %d\n%d\n",
			 scan_win.param.pixels_per_line, scan_win.param.lines,
			 (scan_win.param.depth <= 8) ? 255 : 65535);
	      break;
	    }
	  scan_win.header_size = ftell (scan_win.out);
	}
      if (scan_win.param.format >= SANE_FRAME_RED
	  && scan_win.param.format <= SANE_FRAME_BLUE)
	fseek (scan_win.out,
	       scan_win.header_size + scan_win.param.format - SANE_FRAME_RED,
	       SEEK_SET);
      snprintf (buf, sizeof (buf), "Receiving %s data for `%s'...",
		frame_type, preferences.filename);
    }

  if (scan_win.progress)
    progress_free (scan_win.progress);
  scan_win.progress = progress_new ("Scanning", buf,
				    G_CALLBACK (progress_cancel), 0);

  scan_win.input_tag = -1;
  if (sane_set_io_mode (dev, SANE_TRUE) == SANE_STATUS_GOOD
      && sane_get_select_fd (dev, &fd) == SANE_STATUS_GOOD)
    scan_win.input_tag =
      g_io_add_watch (g_io_channel_unix_new (fd), G_IO_IN | G_IO_ERR,
		      input_available, NULL);
  else
    {
      while (g_main_context_iteration (NULL, FALSE))
	;
      input_available (NULL, 0, NULL);
    }
  DBG (DBG_debug, "scan_start: finished\n");
}

/* Invoked when the scan button is pressed */
static void
scan_dialog (GtkWidget * widget, gpointer call_data)
{
  char buf[256];
  char testfilename[256];

  DBG (DBG_debug, "scan_dialog\n");
  if (scan_win.mode == STANDALONE)
    {				/* We are running in standalone mode */
      /* test for pnm formats */
      strncpy (testfilename, preferences.filename, sizeof (testfilename));
      testfilename[sizeof (testfilename)] = 0;
      g_strreverse (testfilename);
      if (!((!strncmp (testfilename, "mnp.", 4)) ||
	    (!strncmp (testfilename, "mgp.", 4)) ||
	    (!strncmp (testfilename, "mbp.", 4)) ||
	    (!strncmp (testfilename, "mpp.", 4)) ||
	    (!strncmp (testfilename, "MNP.", 4)) ||
	    (!strncmp (testfilename, "MGP.", 4)) ||
	    (!strncmp (testfilename, "MBP.", 4)) ||
	    (!strncmp (testfilename, "MPP.", 4))))
	{
	  snprintf (buf, sizeof (buf),
		    "Failed to scan, wrong file extension, use pnm, pgm, pbm or ppm `%s'",
		    preferences.filename);
	  gsg_error (buf);
	  return;
	}
      scan_win.out = fopen (preferences.filename, "w");
      if (!scan_win.out)
	{
	  snprintf (buf, sizeof (buf), "Failed to open `%s': %s",
		    preferences.filename, strerror (errno));
	  gsg_error (buf);
	  return;
	}
    }
  gsg_sync (dialog);
  scan_start ();
  DBG (DBG_debug, "scan_dialog: finished\n");
}

static void
files_exit_callback (GtkWidget * widget, gpointer data)
{
  quit_xscanimage ();
}

static void
pref_set_unit_callback (GtkWidget * widget, gpointer data)
{
  const char *unit = data;
  double unit_conversion_factor = 1.0;

  DBG (DBG_debug, "pref_set_unit_callback\n");

  if (strcmp (unit, "cm") == 0)
    unit_conversion_factor = 10.0;
  else if (strcmp (unit, "in") == 0)
    unit_conversion_factor = 25.4;

  preferences.length_unit = unit_conversion_factor;

  gsg_refresh_dialog (dialog);
  if (scan_win.preview)
    preview_update (scan_win.preview);

  pref_xscanimage_save ();
  DBG (DBG_debug, "pref_set_unit_callback: finished\n");
}

static void
update_int_callback (GtkWidget * widget, gpointer data)
{
  int *valuep = data;

  *valuep = (gtk_check_button_get_active (GTK_CHECK_BUTTON (widget)) != 0);
}

static void
update_double_callback (GtkWidget * widget, gpointer data)
{
  double *valuep = data;
  const char *start;
  char *end;
  double v;

  start = gtk_editable_get_text (GTK_EDITABLE (widget));
  if (!start)
    return;

  v = strtod (start, &end);
  if (end > start)
    *valuep = v;
}

static void
preview_options_ok_callback (GtkWidget * widget, gpointer data)
{
  GtkWidget *dialog = data;
  char buf[1024];

  DBG (DBG_debug, "preview_options_ok_callback\n");

  /* gamma min, max test */
  if (preferences.preview_gamma < 0.0 || preferences.preview_gamma > 255.0)
    {
      snprintf (buf, sizeof (buf),
		"Gamma value %g is < 0 or > 255, please change!",
		preferences.preview_gamma);
      gsg_warning (buf);
      return;
    }


  gtk_window_destroy (GTK_WINDOW (dialog));
  pref_xscanimage_save ();


  snprintf (buf, sizeof (buf),
	    "It is necessary to restart %s for the changes to take effect.",
	    prog_name);
  gsg_warning (buf);
  DBG (DBG_debug, "preview_options_ok_callback: finished\n");
}

static void
preview_options_cancel_callback (GtkWidget * widget, gpointer data)
{
  GtkWidget *dialog = data;

  gtk_window_destroy (GTK_WINDOW (dialog));
}

static void
preview_options_dialog (GtkWidget * widget, gpointer data)
{
  GtkWidget *dialog, *vbox, *hbox, *button, *label, *text, *action_area;
  char buf[64];

  DBG (DBG_debug, "preview_options_dialog\n");
  dialog = gtk_window_new ();
  sprintf (buf, "%s preview options", prog_name);
  gtk_window_set_title (GTK_WINDOW (dialog), buf);

  vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  gtk_window_set_child (GTK_WINDOW (dialog), vbox);

  /* preserve preview image: */

  hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_box_append (GTK_BOX (vbox), hbox);
  button = gtk_check_button_new_with_label ("Preserve preview image");
  g_signal_connect (G_OBJECT (button), "toggled",
		    G_CALLBACK (update_int_callback),
		    &preferences.preserve_preview);
  gtk_check_button_set_active (GTK_CHECK_BUTTON (button),
			       preferences.preserve_preview);
  gtk_box_append (GTK_BOX (hbox), button);

  /* private colormap: */

  hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_box_append (GTK_BOX (vbox), hbox);
  button = gtk_check_button_new_with_label ("Use private colormap");
  g_signal_connect (G_OBJECT (button), "toggled",
		    G_CALLBACK (update_int_callback),
		    &preferences.preview_own_cmap);
  gtk_check_button_set_active (GTK_CHECK_BUTTON (button),
			       preferences.preview_own_cmap);
  gtk_box_append (GTK_BOX (hbox), button);

  /* gamma correction value: */

  hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_box_append (GTK_BOX (vbox), hbox);

  label = gtk_label_new ("Gamma correction value");
  gtk_box_append (GTK_BOX (hbox), label);

  sprintf (buf, "%g", preferences.preview_gamma);
  text = gtk_entry_new ();
  gtk_editable_set_text (GTK_EDITABLE (text), buf);
  gtk_box_append (GTK_BOX (hbox), text);
  g_signal_connect (G_OBJECT (text), "changed",
		    G_CALLBACK (update_double_callback),
		    &preferences.preview_gamma);

  /* fill in action area: */
  action_area = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_box_append (GTK_BOX (vbox), action_area);

  button = gtk_button_new_with_label ("OK");
  g_signal_connect (G_OBJECT (button), "clicked",
		    G_CALLBACK (preview_options_ok_callback), dialog);
  gtk_box_append (GTK_BOX (action_area), button);

  button = gtk_button_new_with_label ("Cancel");
  g_signal_connect (G_OBJECT (button), "clicked",
		    G_CALLBACK (preview_options_cancel_callback),
		    dialog);
  gtk_box_append (GTK_BOX (action_area), button);

  gtk_window_present (GTK_WINDOW (dialog));

  DBG (DBG_debug, "preview_options_dialog: finished\n");
}

static void
pref_device_save (GtkWidget * widget, gpointer data)
{
  char filename[PATH_MAX];
  int fd;

  DBG (DBG_debug, "pref_device_save\n");
  gsg_make_path (sizeof (filename), filename,
		 "xscanimage", 0, dialog->dev_name, ".rc");
  fd = open (filename, O_WRONLY | O_CREAT | O_TRUNC, 0666);
  if (fd < 0)
    {
      char buf[256];

      snprintf (buf, sizeof (buf), "Failed to create file: %s.",
		strerror (errno));
      gsg_error (buf);
      return;
    }
  gsg_sync (dialog);
  sanei_save_values (fd, dialog->dev);
  close (fd);
  DBG (DBG_debug, "pref_device_save: finished\n");
}

static void
pref_device_restore (void)
{
  char filename[PATH_MAX];
  int fd;

  DBG (DBG_debug, "pref_device_restore\n");
  gsg_make_path (sizeof (filename), filename,
		 "xscanimage", 0, dialog->dev_name, ".rc");
  fd = open (filename, O_RDONLY);
  if (fd < 0)
    return;
  sanei_load_values (fd, dialog->dev);
  close (fd);

  gsg_refresh_dialog (dialog);
  DBG (DBG_debug, "pref_device_restore: finished\n");
}

static void
pref_toggle_advanced (GtkWidget * widget, gpointer data)
{
  preferences.advanced = (gtk_check_button_get_active (GTK_CHECK_BUTTON (widget)) != 0);
  gsg_set_advanced (dialog, preferences.advanced);
  pref_xscanimage_save ();
}

static void
pref_toggle_tooltips (GtkWidget * widget, gpointer data)
{
  preferences.tooltips_enabled = (gtk_check_button_get_active (GTK_CHECK_BUTTON (widget)) != 0);
  gsg_set_tooltips (dialog, preferences.tooltips_enabled);
  pref_xscanimage_save ();
}

static void
pref_toggle_twocolumn (GtkWidget * widget, gpointer data)
{
  preferences.twocolumn_enabled = (gtk_check_button_get_active (GTK_CHECK_BUTTON (widget)) != 0);
  gsg_set_twocolumn (dialog, preferences.twocolumn_enabled);
  pref_xscanimage_save ();
}

/* Build a preferences box with check buttons and buttons.
   Returns a GtkWidget box. */
static GtkWidget *
pref_build_menu (void)
{
  GtkWidget *box, *button, *unit_box;
  GtkWidget *unit_mm, *unit_cm, *unit_in;
  double unit;

  DBG (DBG_debug, "pref_build_menu\n");
  box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2);

  /* advanced user option: */
  button = gtk_check_button_new_with_label ("Show advanced options");
  gtk_check_button_set_active (GTK_CHECK_BUTTON (button),
			       preferences.advanced);
  gtk_box_append (GTK_BOX (box), button);
  g_signal_connect (G_OBJECT (button), "toggled",
		    G_CALLBACK (pref_toggle_advanced), NULL);

  /* tooltips option: */
  button = gtk_check_button_new_with_label ("Show tooltips");
  gtk_check_button_set_active (GTK_CHECK_BUTTON (button),
			       preferences.tooltips_enabled);
  gtk_box_append (GTK_BOX (box), button);
  g_signal_connect (G_OBJECT (button), "toggled",
		    G_CALLBACK (pref_toggle_tooltips), NULL);

  /* two column option: */
  button = gtk_check_button_new_with_label ("Show two column display");
  gtk_check_button_set_active (GTK_CHECK_BUTTON (button),
			       preferences.twocolumn_enabled);
  gtk_box_append (GTK_BOX (box), button);
  g_signal_connect (G_OBJECT (button), "toggled",
		    G_CALLBACK (pref_toggle_twocolumn), NULL);

  /* length unit radio buttons: */
  unit_box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 5);
  gtk_box_append (GTK_BOX (box), unit_box);

  unit_mm = gtk_check_button_new_with_label ("millimeters");
  gtk_box_append (GTK_BOX (unit_box), unit_mm);

  unit_cm = gtk_check_button_new_with_label ("centimeters");
  gtk_check_button_set_group (GTK_CHECK_BUTTON (unit_cm),
			      GTK_CHECK_BUTTON (unit_mm));
  gtk_box_append (GTK_BOX (unit_box), unit_cm);

  unit_in = gtk_check_button_new_with_label ("inches");
  gtk_check_button_set_group (GTK_CHECK_BUTTON (unit_in),
			      GTK_CHECK_BUTTON (unit_mm));
  gtk_box_append (GTK_BOX (unit_box), unit_in);

  unit = preferences.length_unit;
  if ((unit > 9.9) && (unit < 10.1))
    gtk_check_button_set_active (GTK_CHECK_BUTTON (unit_cm), TRUE);
  else if ((unit > 25.3) && (unit < 25.5))
    gtk_check_button_set_active (GTK_CHECK_BUTTON (unit_in), TRUE);
  else
    {
      gtk_check_button_set_active (GTK_CHECK_BUTTON (unit_mm), TRUE);
      preferences.length_unit = 1.0;
    }
  g_signal_connect (G_OBJECT (unit_mm), "toggled",
		    G_CALLBACK (pref_set_unit_callback), "mm");
  g_signal_connect (G_OBJECT (unit_cm), "toggled",
		    G_CALLBACK (pref_set_unit_callback), "cm");
  g_signal_connect (G_OBJECT (unit_in), "toggled",
		    G_CALLBACK (pref_set_unit_callback), "in");

  /* preview options: */
  button = gtk_button_new_with_label ("Preview options...");
  gtk_box_append (GTK_BOX (box), button);
  g_signal_connect (G_OBJECT (button), "clicked",
		    G_CALLBACK (preview_options_dialog), NULL);

  /* separator */
  button = gtk_separator_new (GTK_ORIENTATION_HORIZONTAL);
  gtk_box_append (GTK_BOX (box), button);

  /* save/restore device settings: */
  button = gtk_button_new_with_label ("Save device settings");
  gtk_box_append (GTK_BOX (box), button);
  g_signal_connect (G_OBJECT (button), "clicked",
		    G_CALLBACK (pref_device_save), NULL);

  button = gtk_button_new_with_label ("Restore device settings");
  gtk_box_append (GTK_BOX (box), button);
  g_signal_connect (G_OBJECT (button), "clicked",
		    G_CALLBACK (pref_device_restore), NULL);

  DBG (DBG_debug, "pref_build_menu: finished\n");
  return box;
}

static void
browse_filename_callback (GtkWidget * widget, gpointer data)
{
  char filename[1024];

  DBG (DBG_debug, "browse_filename_callback\n");
  if (preferences.filename)
    {
      strncpy (filename, preferences.filename, sizeof (filename));
      filename[sizeof (filename) - 1] = '\0';
    }
  else
    strcpy (filename, OUTFILENAME);
  gsg_get_filename ("Output Filename", filename, sizeof (filename), filename);
  gtk_editable_set_text (GTK_EDITABLE (scan_win.filename_entry), filename);

  if (preferences.filename)
    free ((void *) preferences.filename);
  preferences.filename = strdup (filename);
  DBG (DBG_debug, "browse_filename_callback: finished\n");
}

static void
filename_changed_callback (GtkWidget * widget, gpointer data)
{
  if (preferences.filename)
    free ((void *) preferences.filename);
  preferences.filename = strdup (gtk_editable_get_text (GTK_EDITABLE (widget)));
}

/* Create the main dialog box.  */
static void
device_dialog (void)
{
  GtkWidget *vbox, *hbox, *button, *frame, *scrolled_window, *dialog_window,
    *label, *text;
  GtkWidget *menubar_box, *file_box, *pref_box, *popover_btn;
  GtkWidget *popover;
  GtkWidget *action_area;
  const gchar *devname;

  DBG (DBG_debug, "device_dialog\n");
  /* first, restore xscanimage preferences */
  pref_xscanimage_restore ();

  devname = devlist[seldev]->name;

  /* create the window */
  scan_win.shell = gtk_window_new ();
  gtk_window_set_title (GTK_WINDOW (scan_win.shell), (char *) devname);
  gtk_window_set_resizable (GTK_WINDOW (scan_win.shell), TRUE);
  gtk_window_set_default_size (GTK_WINDOW (scan_win.shell), 400, 400);
  g_signal_connect (G_OBJECT (scan_win.shell), "close-request",
		    G_CALLBACK (scan_win_delete), NULL);

  /* create the main vbox */
  vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  gtk_window_set_child (GTK_WINDOW (scan_win.shell), vbox);

  /* create the menubar — simplified as a horizontal box of buttons */
  scan_win.menubar = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 2);
  gtk_box_append (GTK_BOX (vbox), scan_win.menubar);

  /* "File" button: just Exit */
  file_box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  button = gtk_button_new_with_label ("Exit");
  g_signal_connect (G_OBJECT (button), "clicked",
		    G_CALLBACK (files_exit_callback), NULL);
  gtk_box_append (GTK_BOX (file_box), button);

  popover_btn = gtk_menu_button_new ();
  gtk_menu_button_set_label (GTK_MENU_BUTTON (popover_btn), "File");
  popover = gtk_popover_new ();
  gtk_popover_set_child (GTK_POPOVER (popover), file_box);
  gtk_menu_button_set_popover (GTK_MENU_BUTTON (popover_btn), popover);
  gtk_box_append (GTK_BOX (scan_win.menubar), popover_btn);

  /* "Preferences" button */
  pref_box = pref_build_menu ();
  popover_btn = gtk_menu_button_new ();
  gtk_menu_button_set_label (GTK_MENU_BUTTON (popover_btn), "Preferences");
  popover = gtk_popover_new ();
  gtk_popover_set_child (GTK_POPOVER (popover), pref_box);
  gtk_menu_button_set_popover (GTK_MENU_BUTTON (popover_btn), popover);
  gtk_box_append (GTK_BOX (scan_win.menubar), popover_btn);

  /* if we're running in standalone mode, provide a output filename box: */
  if (scan_win.mode == STANDALONE)
    {
      frame = gtk_frame_new ("Output");
      gtk_widget_set_margin_start (frame, 4);
      gtk_widget_set_margin_end (frame, 4);
      gtk_widget_set_margin_top (frame, 4);
      gtk_widget_set_margin_bottom (frame, 4);
      gtk_box_append (GTK_BOX (vbox), frame);

      hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 2);
      gtk_widget_set_margin_start (hbox, 2);
      gtk_widget_set_margin_end (hbox, 2);
      gtk_widget_set_margin_top (hbox, 2);
      gtk_widget_set_margin_bottom (hbox, 2);
      gtk_frame_set_child (GTK_FRAME (frame), hbox);

      label = gtk_label_new ("Filename");
      gtk_box_append (GTK_BOX (hbox), label);

      text = gtk_entry_new ();
      gtk_editable_set_text (GTK_EDITABLE (text), (char *) preferences.filename);
      gtk_box_append (GTK_BOX (hbox), text);
      g_signal_connect (G_OBJECT (text), "changed",
			G_CALLBACK (filename_changed_callback), NULL);

      scan_win.filename_entry = text;

      button = gtk_button_new_with_label ("Browse");
      gtk_box_append (GTK_BOX (hbox), button);
      g_signal_connect (G_OBJECT (button), "clicked",
			G_CALLBACK (browse_filename_callback), NULL);
    }

  /* create a subwindow so the dialog keeps its position on rebuilds: */
  scrolled_window = gtk_scrolled_window_new ();
  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scrolled_window),
				  GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  dialog_window = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scrolled_window),
				 dialog_window);

  gtk_box_append (GTK_BOX (vbox), scrolled_window);
  gtk_widget_set_hexpand (scrolled_window, TRUE);
  gtk_widget_set_vexpand (scrolled_window, TRUE);

  dialog = gsg_create_dialog (dialog_window, devname,
			      update_preview, 0, update_param, 0);
  if (!dialog)
    return;

  /* The info row */
  hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 5);
  gtk_widget_set_margin_start (hbox, 3);
  gtk_widget_set_margin_end (hbox, 3);
  gtk_box_append (GTK_BOX (vbox), hbox);

  frame = gtk_frame_new (NULL);
  gtk_box_append (GTK_BOX (hbox), frame);

  hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 5);
  gtk_widget_set_margin_start (hbox, 2);
  gtk_widget_set_margin_end (hbox, 2);
  gtk_widget_set_margin_top (hbox, 2);
  gtk_widget_set_margin_bottom (hbox, 2);
  gtk_frame_set_child (GTK_FRAME (frame), hbox);

  scan_win.info_label = gtk_label_new ("0x0: 0KB");
  gtk_box_append (GTK_BOX (hbox), scan_win.info_label);

  update_param (dialog, 0);

  /* The bottom row of buttons */
  action_area = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_box_append (GTK_BOX (vbox), action_area);

  /* The Scan button */
  scan_win.scan_button = gtk_button_new_with_label ("Scan");
  g_signal_connect (G_OBJECT (scan_win.scan_button), "clicked",
		    G_CALLBACK (scan_dialog), NULL);
  gtk_box_append (GTK_BOX (action_area), scan_win.scan_button);

  /* The Preview button */
  scan_win.preview_button =
    gtk_toggle_button_new_with_label ("Preview Window");
  g_signal_connect (G_OBJECT (scan_win.preview_button), "clicked",
		    G_CALLBACK (scan_preview), NULL);
  gtk_box_append (GTK_BOX (action_area), scan_win.preview_button);

  pref_device_restore ();	/* restore device-settings */

  gtk_window_present (GTK_WINDOW (scan_win.shell));

  DBG (DBG_debug, "device_dialog: finished\n");
}

static void
ok_choose_dialog_callback (void)
{
  gtk_window_destroy (GTK_WINDOW (choose_device_dialog));
  device_dialog ();
}

static void
select_device_click (GtkGestureClick * gesture, gint n_press,
		     gdouble x, gdouble y, gpointer data)
{
  seldev = (long) data;
  if (n_press == 2)
    ok_choose_dialog_callback ();
}

static gint32
choose_device (void)
{
  GtkWidget *main_vbox, *vbox, *hbox, *button, *radio;
  GtkWidget *action_area;
  GtkCheckButton *group_owner = NULL;
  const SANE_Device *adev;
  gint i;

  DBG (DBG_debug, "choose_device\n");
  choose_device_dialog = gtk_window_new ();
  gtk_window_set_title (GTK_WINDOW (choose_device_dialog), "Select device");
  g_signal_connect (G_OBJECT (choose_device_dialog), "close-request",
		    G_CALLBACK (files_exit_callback), NULL);

  main_vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  gtk_window_set_child (GTK_WINDOW (choose_device_dialog), main_vbox);

  /* The list of drivers */
  vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 5);
  gtk_widget_set_margin_start (vbox, 3);
  gtk_widget_set_margin_end (vbox, 3);
  gtk_widget_set_margin_top (vbox, 3);
  gtk_widget_set_margin_bottom (vbox, 3);
  gtk_box_append (GTK_BOX (main_vbox), vbox);

  /* The radio buttons */
  for (i = 0; i < ndevs; i++)
    {
      GtkGestureClick *click;

      adev = devlist[i];

      radio = gtk_check_button_new_with_label ((char *) adev->name);
      if (group_owner)
	gtk_check_button_set_group (GTK_CHECK_BUTTON (radio), group_owner);
      else
	group_owner = GTK_CHECK_BUTTON (radio);

      click = gtk_gesture_click_new ();
      gtk_widget_add_controller (radio, GTK_EVENT_CONTROLLER (click));
      g_signal_connect (G_OBJECT (click), "pressed",
			G_CALLBACK (select_device_click), (void *) (long) i);

      gtk_box_append (GTK_BOX (vbox), radio);
      if (i == defdev)
	gtk_check_button_set_active (GTK_CHECK_BUTTON (radio), TRUE);
    }

  /* The bottom row of buttons */
  action_area = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_box_append (GTK_BOX (main_vbox), action_area);

  /* The OK button */
  button = gtk_button_new_with_label ("OK");
  g_signal_connect (G_OBJECT (button), "clicked",
		    G_CALLBACK (ok_choose_dialog_callback), NULL);
  gtk_box_append (GTK_BOX (action_area), button);

  /* The Cancel button */
  button = gtk_button_new_with_label ("Cancel");
  g_signal_connect (G_OBJECT (button), "clicked",
		    G_CALLBACK (files_exit_callback), NULL);
  gtk_box_append (GTK_BOX (action_area), button);

  gtk_window_present (GTK_WINDOW (choose_device_dialog));

  DBG (DBG_debug, "choose_device: finished\n");
  return 0;
}

static void
usage (void)
{
  printf ("Usage: %s [OPTION]... [DEVICE]\n\
\n\
Start up graphical user interface to access SANE (Scanner Access Now\n\
Easy) devices.\n\
\n\
-h, --help                 display this help message and exit\n\
-V, --version              print version information\n", prog_name);
}

static void
init (int argc, char **argv)
{
  char filename[PATH_MAX];
  struct stat st;
  SANE_Status status;

  DBG_INIT ();

  DBG (DBG_debug, "init\n");
  gtk_init ();

  status = sane_init (0, 0);
  if (status != SANE_STATUS_GOOD)
    {
      DBG (DBG_fatal, "init: sane_init failed: %s\n",
	   sane_strstatus (status));
      exit (1);
    }

  if (argc > 1)
    {
      static SANE_Device dev;
      static const SANE_Device *device_list[] = { &dev, 0 };
      int ch;

      while ((ch = getopt_long (argc, argv, "ghV", long_options, 0)) != EOF)
	{
	  switch (ch)
	    {
	    case 'g':
	      printf ("%s: GIMP support missing.\n", argv[0]);
	      exit (0);

	    case 'V':
	      printf ("xscanimage (%s) %s\n", PACKAGE, VERSION);
	      exit (0);

	    case 'h':
	    default:
	      usage ();
	      exit (0);
	    }
	}

      if (optind < argc)
	{
	  memset (&dev, 0, sizeof (dev));
	  dev.name = argv[argc - 1];
	  dev.vendor = "Unknown";
	  dev.type = "unknown";
	  dev.model = "unknown";

	  devlist = device_list;
	  seldev = 0;
	}
    }

  if (seldev < 0)
    {
      char *defdevname;

      status = sane_get_devices (&devlist, SANE_FALSE);
      if (status != SANE_STATUS_GOOD)
	{
	  DBG (DBG_fatal, "init: sane_get_devices failed: %s\n",
	       sane_strstatus (status));
	  exit (1);
	}

      if ((defdevname = getenv ("SANE_DEFAULT_DEVICE")) != NULL)
	{
	  int i;

	  for (i = 0; devlist[i] != 0; i++)
	    {
	      if (strcmp (devlist[i]->name, defdevname) == 0)
		{
		  defdev = i;
		  break;
		}
	    }
	  if (defdev < 0)
	    DBG (DBG_error, "default device is `%s' wasn't found by "
		 "sane_get_devices() \n", defdevname);
	  else
	    DBG (DBG_info, "default device is `%s'\n", defdevname);
	}
    }
  DBG (DBG_debug, "init: finished\n");
}

static void
interface (int argc, char **argv)
{
  scan_win.info_label = NULL;

  DBG (DBG_debug, "interface\n");
  init (argc, argv);

  for (ndevs = 0; devlist[ndevs]; ++ndevs);

  if (seldev >= 0)
    {
      if (seldev >= ndevs)
	{
	  fprintf (stderr, "%s: device %d is unavailable.\n",
		   prog_name, seldev);
	  quit_xscanimage ();
	}
      device_dialog ();
      if (!dialog)
	quit_xscanimage ();
    }
  else
    {
      if (ndevs > 0)
	{
	  seldev = 0;
	  if (ndevs == 1)
	    {
	      device_dialog ();
	      if (!dialog)
		quit_xscanimage ();
	    }
	  else
	    choose_device ();
	}
      else
	{
	  DBG (DBG_fatal,
	       "No scanners were identified. If you were expecting something\n"
	       "          different, check that the scanner is plugged in, turned on and\n"
	       "          detected by sane-find-scanner (if appropriate). Please read\n"
	       "          the documentation which came with this software (README, FAQ,\n"
	       "          manpages).\n");
	  quit_xscanimage ();
	}
    }
  gtk_quit_flag = 1;
  DBG (DBG_debug, "interface: now running gtk_main ()\n");
  main_loop = g_main_loop_new (NULL, FALSE);
  g_main_loop_run (main_loop);
  sane_exit ();
  DBG (DBG_debug, "interface: finished\n");
}

int
main (int argc, char **argv)
{
  DBG_INIT ();
  DBG (DBG_debug, "main\n");
  DBG (DBG_error, "xscanimage (version: %s, package: %s) starting\n", VERSION,
       PACKAGE);
  little_endian = calc_little_endian ();
  scan_win.mode = STANDALONE;
  gtk_quit_flag = 0;
  prog_name = strrchr (argv[0], '/');
  if (prog_name)
    ++prog_name;
  else
    prog_name = argv[0];

  interface (argc, argv);
  DBG (DBG_debug, "main: finished\n");
  return 0;
}
