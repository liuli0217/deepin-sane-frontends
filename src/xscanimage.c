/* xscanimage -- a graphical scanner-oriented SANE frontend

   Authors:
   Andreas Beck <becka@sunserver1.rz.uni-duesseldorf.de>
   Tristan Tarrant <ttarrant@etnoteam.it>
   David Mosberger-Tang <davidm@azstarnet.com>
   Rene Rebe <rene@exactcode.de>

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
#include <glib.h>
#include <sys/stat.h>
#include <locale.h>

#include <sane/sane.h>
#include <sane/saneopts.h>
#include "../include/sane/sanei.h"

#define BACKEND_NAME xscanimage
#include "../include/sane/sanei_debug.h"

#include "progress.h"
#include "preferences.h"
#include "preview.h"

#ifndef PATH_MAX
# define PATH_MAX	1024
#endif

#define OUTFILENAME	"out.pnm"

#define DBG_fatal 0
#define DBG_error 1
#define DBG_warning 2
#define DBG_info 3
#define DBG_debug 4

struct scan_win_t
{
  GtkWidget *shell;
  GtkWidget *menubar;
  GtkWidget *hruler;
  GtkWidget *vruler;
  GtkWidget *info_label;
  GtkWidget *preview_button;
  GtkWidget *scan_button;
  Preview *preview;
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
static const SANE_Device **devlist = NULL;
static gint seldev = -1;	/* The selected device */
static gint defdev = -1;	/* The default device */
static gint ndevs;		/* The number of available devices */
static gboolean little_endian;	/* Is this computer little-endian ? */
static struct option long_options[] = {
  {"help", no_argument, NULL, 'h'},
  {"version", no_argument, NULL, 'V'},
  {0, 0, 0, 0}
};


static int gtk_quit_flag;	/* Quit the main loop only if at least one device
				   was found. */
static GMainLoop *main_loop;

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

typedef struct {
    GtkWidget *dialog;
    GtkWidget *spinner;
} ScanUI;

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
	  snprintf (buf, sizeof (buf), _("%dxunknown: unknown size"),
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
    snprintf (buf, sizeof (buf), _("Invalid parameters."));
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

      snprintf (buf, sizeof (buf), _("Failed to create file: %s."),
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
      scan_win.preview = 0;
    }
  while (gsg_message_dialog_active)
    {
      if (!g_main_context_pending (NULL))
	usleep (100000);
      gsg_pump_events ();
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
scan_win_delete (GtkWindow * window, gpointer data)
{
  quit_xscanimage ();
  return TRUE;
}

static void
preview_window_destroyed (GtkWidget * widget, gpointer call_data)
{
  scan_win.preview = 0;
}

/* Invoked when the preview button is pressed. */

static void
scan_preview (GtkWidget * widget, gpointer call_data)
{
	// GtkWidget *dlg = call_data;
	DBG (DBG_debug, "scan_preview\n");
	if (!scan_win.preview)
	{
		scan_win.preview = preview_new (dialog);
		if (scan_win.preview && scan_win.preview->top)
			g_signal_connect (G_OBJECT (scan_win.preview->top),
					"destroy",
					G_CALLBACK (preview_window_destroyed),
					widget);
		if (scan_win.progress)
			gtk_widget_set_sensitive (scan_win.preview->preview, FALSE);
	}
	else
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

static gboolean
input_available (gpointer data, gint source, GIOCondition cond)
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
gsg_pump_events ();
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
	      snprintf (buf, sizeof (buf), _("Error during read: %s."),
			sane_strstatus (status));
	      gsg_error (buf);
	    }
	  scan_done ();
	  return FALSE;
	}
      if (!len)			/* out of data for now */
	{
	  if (scan_win.input_tag < 0)
	    {
gsg_pump_events ();
	      continue;
	    }
	  else
	    break;
	}

      scan_win.bytes_read += len;
      progress_update (scan_win.progress,
		       scan_win.bytes_read / (gfloat) scan_win.num_bytes);
      if (scan_win.input_tag < 0)
gsg_pump_events ();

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
	  for (i = 0; i < len; ++i)
	    {
	      fwrite (buf + i, 1, 1, scan_win.out);
	      fseek (scan_win.out, 2, SEEK_CUR);
	    }
	  break;

	default:
	  fprintf (stderr, _("%s.input_available: bad frame format %d\n"),
		   prog_name, scan_win.param.format);
	  scan_done ();
	  return FALSE;
	}
    }
  DBG (DBG_debug, "input_available: finished\n");
  return TRUE;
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

  fclose (scan_win.out);
  scan_win.out = 0;
  DBG (DBG_debug, "scan_done: finished\n");
}

static void
cancel_action (void)
{
  DBG (DBG_debug, "cancel_action\n");
  sane_cancel (gsg_dialog_get_device (dialog));
  DBG (DBG_debug, "cancel_action: done\n");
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

gsg_pump_events ();

  status = sane_start (dev);
#ifdef SANE_STATUS_WARMING_UP
  if (status == SANE_STATUS_WARMING_UP)
    {
      if (scan_win.progress)
        progress_free (scan_win.progress);
      snprintf (buf, sizeof (buf), _("Scanner is warming up."));
      scan_win.progress = progress_new (_("Warming up ..."), buf, scan_win.shell,
				    G_CALLBACK (cancel_action), NULL);
#ifdef HAVE_SYS_TIME_H
      struct timeval start, current;
      gettimeofday(&start,NULL);
#endif
      while (status == SANE_STATUS_WARMING_UP)
        {
#ifdef HAVE_SYS_TIME_H
      gettimeofday(&current,NULL);
      /* we assume that warming up won't exceed 60 seconds */
      progress_update (scan_win.progress, (gfloat)(current.tv_sec - start.tv_sec) / (gfloat) 60);
#endif
gsg_pump_events ();
          status = sane_start (dev);
	}
      progress_free (scan_win.progress);
      scan_win.progress = 0;
    }
#endif /* SANE_STATUS_WARMING_UP */
  if (status != SANE_STATUS_GOOD)
    {
      gsg_set_sensitivity (dialog, TRUE);
      gtk_widget_set_sensitive (scan_win.scan_button, TRUE);
      snprintf (buf, sizeof (buf), _("Failed to start scanner: %s"),
		sane_strstatus (status));
      gsg_error (buf);
      return;
    }

  status = sane_get_parameters (dev, &scan_win.param);
  if (status != SANE_STATUS_GOOD)
    {
      gsg_set_sensitivity (dialog, TRUE);
      snprintf (buf, sizeof (buf), _("Failed to get parameters: %s"),
		sane_strstatus (status));
      gsg_error (buf);
      scan_done ();
      return;
    }

  if (scan_win.param.lines == -1)
    {
      gsg_set_sensitivity (dialog, TRUE);
      gtk_widget_set_sensitive (scan_win.scan_button, TRUE);
      snprintf (buf, sizeof (buf), _("Hand-Scanner mode not supported"));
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

  {				/* standalone mode */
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
		  gtk_widget_set_sensitive (scan_win.scan_button, TRUE);
		  snprintf (buf, sizeof (buf),
			    _("Separate channel transfers are not supported "
			      "with %d bits/channel."), scan_win.param.depth);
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
      snprintf (buf, sizeof (buf), _("Receiving %s data for `%s'..."),
		frame_type, preferences.filename);
    }
  if (scan_win.progress)
    progress_free (scan_win.progress);
  scan_win.progress = progress_new ("Scanning", buf, GTK_WINDOW(scan_win.shell),
				    G_CALLBACK (cancel_action), 0);

  scan_win.input_tag = -1;
  if (sane_set_io_mode (dev, SANE_TRUE) == SANE_STATUS_GOOD
      && sane_get_select_fd (dev, &fd) == SANE_STATUS_GOOD)
  {
    GIOChannel *chan = g_io_channel_unix_new (fd);
    scan_win.input_tag =
      g_io_add_watch (chan, G_IO_IN | G_IO_HUP | G_IO_ERR | G_IO_PRI,
		      (GIOFunc) input_available, 0);
    g_io_channel_unref(chan);
  }
  else
    {
gsg_pump_events ();
      input_available (0, -1, G_IO_IN);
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
  {				/* standalone mode */
      /* test for pnm formats */
      strncpy (testfilename, preferences.filename, sizeof (testfilename));
      testfilename[sizeof (testfilename) - 1] = 0;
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

#if 0

static void
zoom_in_preview (GtkWidget * widget, gpointer data)
{
  if (Selection.x1 >= Selection.x2
      || Selection.y1 >= Selection.y2 || !Selection.active)
    return;

  Selection.active = FALSE;
  draw_selection (TRUE);

  gtk_ruler_set_range (GTK_RULER (scan_win.hruler), Selection.x1,
		       Selection.x2, 0, 20);
  gtk_ruler_set_range (GTK_RULER (scan_win.vruler), Selection.y1,
		       Selection.y2, 0, 20);
}

static void
zoom_out_preview (GtkWidget * widget, gpointer data)
{
  gtk_ruler_set_range (GTK_RULER (scan_win.hruler), 0,
		       Preview.PhysWidth, 0, 20);
  gtk_ruler_set_range (GTK_RULER (scan_win.vruler), 0,
		       Preview.PhysHeight, 0, 20);
}

#endif /* 0 */

static void
files_exit_callback (GSimpleAction *action, GVariant *parameter, gpointer data)
{
  quit_xscanimage ();
}

static void
pref_set_unit_callback (GSimpleAction *action, GVariant *parameter, gpointer data)
{
  const char *unit = g_variant_get_string (parameter, NULL);
  double unit_conversion_factor = 1.0;

  DBG (DBG_debug, "pref_set_unit_callback\n");

  if (strcmp (unit, "cm") == 0)
    unit_conversion_factor = 10.0;
  else if (strcmp (unit, "in") == 0)
    unit_conversion_factor = 25.4;

  preferences.length_unit = unit_conversion_factor;
  g_simple_action_set_state (action, g_variant_new_string (unit));

  gsg_refresh_dialog (dialog);
  if (scan_win.preview)
    preview_update (scan_win.preview);

  pref_xscanimage_save ();
  DBG (DBG_debug, "pref_set_unit_callback: finished\n");
}

static void
update_int_callback (GtkCheckButton *button, gpointer data)
{
  int *valuep = data;

  *valuep = gtk_check_button_get_active (button);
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
  GtkWindow *dialog = data;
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


  gtk_window_destroy (dialog);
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
  GtkWindow *dialog = data;

  gtk_window_destroy (dialog);
}

static void
preview_options_dialog (GSimpleAction *action, GVariant *parameter, gpointer data)
{
  GtkWidget *dialog, *vbox, *hbox, *button, *label, *text, *actions;
  char buf[64];

  DBG (DBG_debug, "preview_options_dialog\n");
  dialog = gtk_window_new ();
  g_snprintf (buf, sizeof (buf), "%s %s", _("preview options"), prog_name);
  gtk_window_set_title (GTK_WINDOW (dialog), buf);
  gtk_window_set_transient_for (GTK_WINDOW (dialog),
                                GTK_WINDOW (scan_win.shell));
  gtk_window_set_modal (GTK_WINDOW (dialog), TRUE);

  vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 4);
  gtk_widget_set_margin_top (vbox, 6);
  gtk_widget_set_margin_bottom (vbox, 6);
  gtk_widget_set_margin_start (vbox, 6);
  gtk_widget_set_margin_end (vbox, 6);
  gtk_window_set_child (GTK_WINDOW (dialog), vbox);

  /* preserve preview image: */

  hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 2);
  gtk_box_set_homogeneous (GTK_BOX (hbox), FALSE);
  gtk_box_append (GTK_BOX (vbox), hbox);
  button = gtk_check_button_new_with_label ("Preserve preview image");
  g_signal_connect (G_OBJECT (button), "toggled",
		      G_CALLBACK (update_int_callback),
		      &preferences.preserve_preview);
  gtk_check_button_set_active (GTK_CHECK_BUTTON (button),
			       preferences.preserve_preview);
  gtk_box_append (GTK_BOX (hbox), button);

  /* gamma correction value: */

  hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 2);
  gtk_box_set_homogeneous (GTK_BOX (hbox), FALSE);
  gtk_box_append (GTK_BOX (vbox), hbox);

  label = gtk_label_new (_("Gamma correction value"));
  gtk_box_append (GTK_BOX (hbox), label);

  g_snprintf (buf, sizeof (buf), "%g", preferences.preview_gamma);
  text = gtk_entry_new ();
  gtk_editable_set_text (GTK_EDITABLE (text), buf);
  gtk_widget_set_hexpand (text, TRUE);
  gtk_widget_set_halign (text, GTK_ALIGN_FILL);
  gtk_box_append (GTK_BOX (hbox), text);
  g_signal_connect (G_OBJECT (text), "changed",
		      G_CALLBACK (update_double_callback),
		      &preferences.preview_gamma);

  /* fill in action area: */
  actions = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
  gtk_widget_set_halign (actions, GTK_ALIGN_END);
  gtk_box_append (GTK_BOX (vbox), actions);

  button = gtk_button_new_with_label (_("OK"));
  g_signal_connect (G_OBJECT (button), "clicked",
		      G_CALLBACK (preview_options_ok_callback), dialog);
  gtk_box_append (GTK_BOX (actions), button);
  gtk_window_set_default_widget (GTK_WINDOW (dialog), button);

  button = gtk_button_new_with_label (_("Cancel"));
  g_signal_connect (G_OBJECT (button), "clicked",
		      G_CALLBACK (preview_options_cancel_callback),
		      dialog);
  gtk_box_append (GTK_BOX (actions), button);

  gtk_window_present (GTK_WINDOW (dialog));
  DBG (DBG_debug, "preview_options_dialog: finished\n");
}

static void
pref_device_save (GSimpleAction *action, GVariant *parameter, gpointer data)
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
pref_device_restore_action (GSimpleAction *action, GVariant *parameter,
                            gpointer data)
{
  pref_device_restore ();
}

static void
pref_toggle_advanced (GSimpleAction *action, GVariant *parameter, gpointer data)
{
  gboolean value = !g_variant_get_boolean (g_action_get_state (G_ACTION (action)));

  g_simple_action_set_state (action, g_variant_new_boolean (value));
  preferences.advanced = value;
  gsg_set_advanced (dialog, preferences.advanced);
  pref_xscanimage_save ();
}

static void
pref_toggle_tooltips (GSimpleAction *action, GVariant *parameter, gpointer data)
{
  gboolean value = !g_variant_get_boolean (g_action_get_state (G_ACTION (action)));

  g_simple_action_set_state (action, g_variant_new_boolean (value));
  preferences.tooltips_enabled = value;
  gsg_set_tooltips (preferences.tooltips_enabled);
  pref_xscanimage_save ();
}

static void
pref_toggle_twocolumn (GSimpleAction *action, GVariant *parameter, gpointer data)
{
  gboolean value = !g_variant_get_boolean (g_action_get_state (G_ACTION (action)));

  g_simple_action_set_state (action, g_variant_new_boolean (value));
  preferences.twocolumn_enabled = value;
  gsg_set_twocolumn (dialog, preferences.twocolumn_enabled);
  pref_xscanimage_save ();
}

/* Build a GMenu item carrying a real target value.  GTK only paints a
   check mark or an indicator dot when the item has a target of the right
   type, so every stateful action needs one.  */
static void
menu_append_action_item (GMenu *menu, const char *label, const char *action,
                         GVariant *target)
{
  GMenuItem *item = g_menu_item_new (label, action);

  if (target)
    g_menu_item_set_attribute_value (item, "target", target);
  g_menu_append_item (menu, item);
  g_object_unref (item);
}

/* The length unit preference expressed as an action state.  */
static const char *
xscanimage_unit_string (void)
{
  double unit = preferences.length_unit;

  if ((unit > 9.9) && (unit < 10.1))
    return "cm";
  if ((unit > 25.3) && (unit < 25.5))
    return "in";
  return "mm";
}

static GMenu *
pref_build_menu (void)
{
  GMenu *menu, *units;

  DBG (DBG_debug, "pref_build_menu\n");
  menu = g_menu_new ();

  /* Boolean toggles: the target TRUE makes GTK render them as check
     items; the state of the action decides whether they are ticked.  */
  menu_append_action_item (menu, _("Show advanced options"), "win.advanced",
                           g_variant_new_boolean (TRUE));
  menu_append_action_item (menu, _("Show tooltips"), "win.tooltips",
                           g_variant_new_boolean (TRUE));
  menu_append_action_item (menu, _("Show two column display"), "win.twocolumn",
                           g_variant_new_boolean (TRUE));

  /* length unit submenu: a string-valued stateful action gives radio
     items, one dot for the entry matching the current state.  */
  units = g_menu_new ();
  menu_append_action_item (units, _("millimeters"), "win.unit",
                           g_variant_new_string ("mm"));
  menu_append_action_item (units, _("centimeters"), "win.unit",
                           g_variant_new_string ("cm"));
  menu_append_action_item (units, _("inches"), "win.unit",
                           g_variant_new_string ("in"));
  g_menu_append_submenu (menu, _("Length unit"), G_MENU_MODEL (units));
  g_object_unref (units);

  /* preview options: */
  menu_append_action_item (menu, _("Preview options..."), "win.preview-options", NULL);

  /* GTK 4's GtkPopoverMenu draws no separators and renders an unlabelled
     section as an empty clickable row, so group the device entries into a
     labelled section instead.  */
  {
    GMenu *section = g_menu_new ();

    menu_append_action_item (section, _("Save device settings"), "win.device-save", NULL);
    menu_append_action_item (section, _("Restore device settings"), "win.device-restore", NULL);
    g_menu_append_section (menu, _("Device settings"), G_MENU_MODEL (section));
    g_object_unref (section);
  }

  DBG (DBG_debug, "pref_build_menu: finished\n");
  return menu;
}

static void
browse_filename_done (const char *filename, void *arg)
{
  if (!filename)
    return;

  gtk_editable_set_text (GTK_EDITABLE (scan_win.filename_entry), filename);

  if (preferences.filename)
    free ((void *) preferences.filename);
  preferences.filename = strdup (filename);
}

static void
browse_filename_callback (GtkWidget * widget, gpointer data)
{
  char filename[1024];

  DBG (DBG_debug, "browse_filename_callback\n");
  if (preferences.filename)
    {
      g_strlcpy (filename, preferences.filename, sizeof (filename));
    }
  else
    g_strlcpy (filename, OUTFILENAME, sizeof (filename));

  gsg_get_filename (GTK_WINDOW (scan_win.shell), "Output Filename",
                    filename, browse_filename_done, NULL);
  DBG (DBG_debug, "browse_filename_callback: finished\n");
}

static void
filename_changed_callback (GtkWidget * widget, gpointer data)
{
  if (preferences.filename)
    free ((void *) preferences.filename);
  preferences.filename = strdup (gtk_editable_get_text (GTK_EDITABLE (widget)));
}

/* Build the window-scoped action group ("win" prefix) shared by the menu
   model and the menu item targets.  */
static GActionGroup *
build_win_actions (void)
{
  GSimpleActionGroup *group;
  GSimpleAction *action;

  group = g_simple_action_group_new ();

  action = g_simple_action_new ("quit", NULL);
  g_signal_connect (action, "activate", G_CALLBACK (files_exit_callback), NULL);
  g_action_map_add_action (G_ACTION_MAP (group), G_ACTION (action));
  g_object_unref (action);

  action = g_simple_action_new_stateful ("advanced", G_VARIANT_TYPE_BOOLEAN,
                                         g_variant_new_boolean (preferences.advanced));
  g_signal_connect (action, "activate", G_CALLBACK (pref_toggle_advanced), NULL);
  g_action_map_add_action (G_ACTION_MAP (group), G_ACTION (action));
  g_object_unref (action);

  action = g_simple_action_new_stateful ("tooltips", G_VARIANT_TYPE_BOOLEAN,
                                         g_variant_new_boolean (preferences.tooltips_enabled));
  g_signal_connect (action, "activate", G_CALLBACK (pref_toggle_tooltips), NULL);
  g_action_map_add_action (G_ACTION_MAP (group), G_ACTION (action));
  g_object_unref (action);

  action = g_simple_action_new_stateful ("twocolumn", G_VARIANT_TYPE_BOOLEAN,
                                         g_variant_new_boolean (preferences.twocolumn_enabled));
  g_signal_connect (action, "activate", G_CALLBACK (pref_toggle_twocolumn), NULL);
  g_action_map_add_action (G_ACTION_MAP (group), G_ACTION (action));
  g_object_unref (action);

  action = g_simple_action_new_stateful ("unit", G_VARIANT_TYPE_STRING,
                                         g_variant_new_string (xscanimage_unit_string ()));
  g_signal_connect (action, "activate", G_CALLBACK (pref_set_unit_callback), NULL);
  g_action_map_add_action (G_ACTION_MAP (group), G_ACTION (action));
  g_object_unref (action);

  action = g_simple_action_new ("preview-options", NULL);
  g_signal_connect (action, "activate", G_CALLBACK (preview_options_dialog), NULL);
  g_action_map_add_action (G_ACTION_MAP (group), G_ACTION (action));
  g_object_unref (action);

  action = g_simple_action_new ("device-save", NULL);
  g_signal_connect (action, "activate", G_CALLBACK (pref_device_save), NULL);
  g_action_map_add_action (G_ACTION_MAP (group), G_ACTION (action));
  g_object_unref (action);

  action = g_simple_action_new ("device-restore", NULL);
  g_signal_connect (action, "activate", G_CALLBACK (pref_device_restore_action), NULL);
  g_action_map_add_action (G_ACTION_MAP (group), G_ACTION (action));
  g_object_unref (action);

  return G_ACTION_GROUP (group);
}

/* Build the menubar model: File and Preferences.  */
static GMenuModel *
build_menubar_model (void)
{
  GMenu *top, *file;
  GMenu *prefs;
  GMenuItem *item;

  top = g_menu_new ();

  file = g_menu_new ();
  menu_append_action_item (file, _("Exit"), "win.quit", NULL);
  g_menu_append_submenu (top, _("File"), G_MENU_MODEL (file));
  g_object_unref (file);

  prefs = pref_build_menu ();
  item = g_menu_item_new_submenu (_("Preferences"), G_MENU_MODEL (prefs));
  g_menu_append_item (top, item);
  g_object_unref (item);
  g_object_unref (prefs);

  return G_MENU_MODEL (top);
}

/* Create the main dialog box.  */
static void
device_dialog (void)
{
  GtkWidget *vbox, *hbox, *button, *frame, *scrolled_window, *dialog_window,
    *label, *text, *actions;
  GActionGroup *group;
  GMenuModel *model;
  const gchar *devname;

  DBG (DBG_debug, "device_dialog\n");
  /* first, restore xscanimage preferences */
  pref_xscanimage_restore ();

  devname = devlist[seldev]->name;

  /* create the main window */
  scan_win.shell = gtk_window_new ();
  gtk_window_set_title (GTK_WINDOW (scan_win.shell), (char *) devname);
  gtk_window_set_resizable (GTK_WINDOW (scan_win.shell), TRUE);
  gtk_window_set_default_size (GTK_WINDOW (scan_win.shell), 400, 400);
  g_signal_connect (G_OBJECT (scan_win.shell), "close-request",
		      G_CALLBACK (scan_win_delete), NULL);

  /* create the main vbox */
  vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2);
  gtk_window_set_child (GTK_WINDOW (scan_win.shell), vbox);

  /* install the window actions and the menubar */
  group = build_win_actions ();
  gtk_widget_insert_action_group (scan_win.shell, "win", group);
  g_object_unref (group);

  model = build_menubar_model ();
  scan_win.menubar = gtk_popover_menu_bar_new_from_model (model);
  g_object_unref (model);
  gtk_box_append (GTK_BOX (vbox), scan_win.menubar);

  /* provide an output filename box: */
  frame = gtk_frame_new (_("Output"));
  gtk_widget_set_margin_top (frame, 4);
  gtk_widget_set_margin_bottom (frame, 4);
  gtk_widget_set_margin_start (frame, 4);
  gtk_widget_set_margin_end (frame, 4);
  gtk_box_append (GTK_BOX (vbox), frame);

  hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 2);
  gtk_box_set_homogeneous (GTK_BOX (hbox), FALSE);
  gtk_widget_set_margin_top (hbox, 2);
  gtk_widget_set_margin_bottom (hbox, 2);
  gtk_widget_set_margin_start (hbox, 2);
  gtk_widget_set_margin_end (hbox, 2);
  gtk_frame_set_child (GTK_FRAME (frame), hbox);

  label = gtk_label_new (_("Filename"));
  gtk_box_append (GTK_BOX (hbox), label);

  text = gtk_entry_new ();
  gtk_editable_set_text (GTK_EDITABLE (text), (char *) preferences.filename);
  gtk_widget_set_hexpand (text, TRUE);
  gtk_widget_set_halign (text, GTK_ALIGN_FILL);
  gtk_box_append (GTK_BOX (hbox), text);
  g_signal_connect (G_OBJECT (text), "changed",
		     G_CALLBACK (filename_changed_callback), 0);

  scan_win.filename_entry = text;

  button = gtk_button_new_with_label (_("Browse"));
  gtk_box_append (GTK_BOX (hbox), button);
  g_signal_connect (G_OBJECT (button), "clicked",
		     G_CALLBACK (browse_filename_callback), 0);

  /* create  a subwindow so the dialog keeps its position on rebuilds: */
  scrolled_window = gtk_scrolled_window_new ();
  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scrolled_window),
				  GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  dialog_window = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_box_set_homogeneous (GTK_BOX (dialog_window), FALSE);
  gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scrolled_window),
                                 dialog_window);

  gtk_box_append (GTK_BOX (vbox), scrolled_window);
  gtk_widget_set_vexpand (scrolled_window, TRUE);

  dialog = gsg_create_dialog (dialog_window, devname,
			      update_preview, 0, update_param, 0);
  if (!dialog)
    return;

  /* The info row */
  hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 3);
  gtk_box_set_homogeneous (GTK_BOX (hbox), FALSE);
  gtk_widget_set_margin_top (hbox, 3);
  gtk_widget_set_margin_bottom (hbox, 3);
  gtk_widget_set_margin_start (hbox, 3);
  gtk_widget_set_margin_end (hbox, 3);
  gtk_box_append (GTK_BOX (vbox), hbox);

  frame = gtk_frame_new (NULL);
  gtk_box_append (GTK_BOX (hbox), frame);

  hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 5);
  gtk_box_set_homogeneous (GTK_BOX (hbox), FALSE);
  gtk_widget_set_margin_top (hbox, 2);
  gtk_widget_set_margin_bottom (hbox, 2);
  gtk_widget_set_margin_start (hbox, 2);
  gtk_widget_set_margin_end (hbox, 2);
  gtk_frame_set_child (GTK_FRAME (frame), hbox);

  scan_win.info_label = gtk_label_new (_("0x0: 0KB"));
  gtk_box_append (GTK_BOX (hbox), scan_win.info_label);

  update_param (dialog, 0);

  /* The action row */
  actions = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
  gtk_widget_set_halign (actions, GTK_ALIGN_END);
  gtk_widget_set_margin_top (actions, 4);
  gtk_widget_set_margin_bottom (actions, 4);
  gtk_widget_set_margin_start (actions, 4);
  gtk_widget_set_margin_end (actions, 4);
  gtk_box_append (GTK_BOX (vbox), actions);

  /* The Scan button */
  scan_win.scan_button = gtk_button_new_with_label (_("Scan"));
  g_signal_connect (G_OBJECT (scan_win.scan_button), "clicked",
		     G_CALLBACK (scan_dialog), scan_win.shell);
  gtk_widget_set_receives_default (scan_win.scan_button, TRUE);
  gtk_box_append (GTK_BOX (actions), scan_win.scan_button);
  gtk_window_set_default_widget (GTK_WINDOW (scan_win.shell),
                                 scan_win.scan_button);

  /* The Preview button */
  scan_win.preview_button = gtk_button_new_with_label (_("Preview Window"));
  g_signal_connect (G_OBJECT (scan_win.preview_button), "clicked",
		     G_CALLBACK (scan_preview), scan_win.shell);
  gtk_box_append (GTK_BOX (actions), scan_win.preview_button);

  pref_device_restore ();	/* restore device-settings */
  gtk_window_present (GTK_WINDOW (scan_win.shell));
  DBG (DBG_debug, "device_dialog: finished\n");
}

static void
ok_choose_dialog_callback (GtkButton *button, gpointer data)
{
  gtk_window_destroy (GTK_WINDOW (choose_device_dialog));
  choose_device_dialog = NULL;
  device_dialog ();
}

static void
device_button_pressed (GtkGestureClick *gesture, int n_press,
                       double x, double y, gpointer data)
{
  if (n_press == 2)
    ok_choose_dialog_callback (NULL, NULL);
}

static void
choose_device_cancel_clicked (GtkButton *button, gpointer data)
{
  quit_xscanimage ();
}

static gboolean
choose_device_close_request (GtkWindow *window, gpointer data)
{
  choose_device_cancel_clicked (NULL, NULL);
  return TRUE;
}

static void
group_change_callback (GtkCheckButton *button,
                       gpointer data)
{
  if (gtk_check_button_get_active (button))
    {
      seldev = GPOINTER_TO_INT (data);
    }
}

static gint32
choose_device (void)
{
  GtkWidget *main_vbox, *vbox, *button = NULL, *prev = NULL, *actions;
  const SANE_Device *adev;
  gint i;

  DBG (DBG_debug, "choose_device\n");
  choose_device_dialog = gtk_window_new ();
  gtk_window_set_title (GTK_WINDOW (choose_device_dialog), _("Select device"));
  g_signal_connect (G_OBJECT (choose_device_dialog), "close-request",
		      G_CALLBACK (choose_device_close_request), NULL);

  main_vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 4);
  gtk_widget_set_margin_top (main_vbox, 6);
  gtk_widget_set_margin_bottom (main_vbox, 6);
  gtk_widget_set_margin_start (main_vbox, 6);
  gtk_widget_set_margin_end (main_vbox, 6);
  gtk_window_set_child (GTK_WINDOW (choose_device_dialog), main_vbox);

  /* The list of drivers */
  vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 5);
  gtk_box_set_homogeneous (GTK_BOX (vbox), FALSE);
  gtk_widget_set_margin_top (vbox, 3);
  gtk_widget_set_margin_bottom (vbox, 3);
  gtk_widget_set_margin_start (vbox, 3);
  gtk_widget_set_margin_end (vbox, 3);
  gtk_box_append (GTK_BOX (main_vbox), vbox);
  gtk_widget_set_vexpand (vbox, TRUE);

  /* The radio buttons */
  for (i = 0; i < ndevs; i++)
    {
      GtkGesture *click;

      adev = devlist[i];

      button = gtk_check_button_new_with_label ((char *) adev->name);
      if (prev)
        gtk_check_button_set_group (GTK_CHECK_BUTTON (button),
                                    GTK_CHECK_BUTTON (prev));
      prev = button;

      click = gtk_gesture_click_new ();
      gtk_gesture_single_set_button (GTK_GESTURE_SINGLE (click),
                                     GDK_BUTTON_PRIMARY);
      g_signal_connect (click, "pressed",
                        G_CALLBACK (device_button_pressed), GINT_TO_POINTER (i));
      gtk_widget_add_controller (button, GTK_EVENT_CONTROLLER (click));

      g_signal_connect (G_OBJECT (button), "toggled",
                          G_CALLBACK (group_change_callback),
                          GINT_TO_POINTER (i));
      gtk_box_append (GTK_BOX (vbox), button);
      if (i == defdev)
	gtk_check_button_set_active (GTK_CHECK_BUTTON (button), TRUE);
      else if (i == seldev)
	gtk_check_button_set_active (GTK_CHECK_BUTTON (button), TRUE);
    }

  if (button == NULL)
    {
      gsg_error (_("No scanners were identified."));
      quit_xscanimage ();
      return 0;
    }

  /* action row */
  actions = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
  gtk_widget_set_halign (actions, GTK_ALIGN_END);
  gtk_box_append (GTK_BOX (main_vbox), actions);

  /* The OK button */
  button = gtk_button_new_with_label (_("OK"));
  g_signal_connect (G_OBJECT (button), "clicked",
		      G_CALLBACK (ok_choose_dialog_callback), NULL);
  gtk_box_append (GTK_BOX (actions), button);
  gtk_window_set_default_widget (GTK_WINDOW (choose_device_dialog), button);

  /* The Cancel button */
  button = gtk_button_new_with_label (_("Cancel"));
  g_signal_connect (G_OBJECT (button), "clicked",
		      G_CALLBACK (choose_device_cancel_clicked), NULL);
  gtk_box_append (GTK_BOX (actions), button);

  gtk_window_present (GTK_WINDOW (choose_device_dialog));
  DBG (DBG_debug, "choose_device: finished\n");
  return 0;
}

static gboolean on_scan_finished(gpointer data) {
    ScanUI *ui = (ScanUI *)data;
    char *defdevname;

    gtk_spinner_stop(GTK_SPINNER(ui->spinner));
    gtk_window_destroy (GTK_WINDOW (ui->dialog));
    g_free(ui);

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
    for (ndevs = 0; devlist && devlist[ndevs]; ++ndevs);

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
    return G_SOURCE_REMOVE;
}

static gpointer scan_thread_func(gpointer data) {
    SANE_Status status;
    ScanUI *ui = (ScanUI *)data;

    status = sane_get_devices((const SANE_Device ***)&devlist, SANE_FALSE);

    // Appeler ici la suite du traitement si besoin
    if (status != SANE_STATUS_GOOD)
      {
	DBG (DBG_fatal, "init: sane_get_devices failed: %s\n",
	       sane_strstatus (status));
	exit (1);
      }

    // Retourner à l’UI
    g_idle_add(on_scan_finished, ui);
    return NULL;
}

void show_scan_progress_and_start (void)
{
    ScanUI *ui = g_new0 (ScanUI, 1);
    GtkWidget *vbox, *label;

    ui->dialog = gtk_window_new ();
    gtk_window_set_title (GTK_WINDOW (ui->dialog), _("Search for scanners ..."));
    gtk_window_set_modal (GTK_WINDOW (ui->dialog), TRUE);

    vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 5);
    gtk_widget_set_margin_top (vbox, 5);
    gtk_widget_set_margin_bottom (vbox, 5);
    gtk_widget_set_margin_start (vbox, 5);
    gtk_widget_set_margin_end (vbox, 5);
    gtk_window_set_child (GTK_WINDOW (ui->dialog), vbox);

    label = gtk_label_new (_("Search for devices in progress..."));
    gtk_box_append (GTK_BOX (vbox), label);

    ui->spinner = gtk_spinner_new ();
    gtk_box_append (GTK_BOX (vbox), ui->spinner);

    gtk_window_present (GTK_WINDOW (ui->dialog));
    gtk_spinner_start (GTK_SPINNER (ui->spinner));

    g_thread_new ("scan_thread", scan_thread_func, ui);
}

static void
usage (void)
{
  printf (_("Usage: %s [OPTION]... [DEVICE]\n\
\n\
Start up graphical user interface to access SANE (Scanner Access Now\n\
Easy) devices.\n\
\n\
-h, --help                 display this help message and exit\n\
-V, --version              print version information\n"), prog_name);
}

static void
init (int argc, char **argv)
{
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

      while ((ch = getopt_long (argc, argv, "hV", long_options, 0)) != EOF)
	{
	  switch (ch)
	    {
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
      /* No device on the command line: enumerate the backends in a
         worker thread and continue in on_scan_finished().  */
      show_scan_progress_and_start ();
    }
  else
    {
      /* The device was named explicitly, so there is nothing to search
         for: open its dialog right away.  */
      ndevs = 1;
      defdev = 0;
      device_dialog ();
      if (!dialog)
	quit_xscanimage ();
    }
  DBG (DBG_debug, "init: finished\n");
}

static void
interface (int argc, char **argv)
{
  scan_win.info_label = NULL;

  DBG (DBG_debug, "interface\n");
  init (argc, argv);

  gtk_quit_flag = 1;
  main_loop = g_main_loop_new (NULL, FALSE);
  DBG (DBG_debug, "interface: now running the main loop\n");
  g_main_loop_run (main_loop);
  g_main_loop_unref (main_loop);
  main_loop = NULL;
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
  gtk_quit_flag = 0;
  prog_name = strrchr (argv[0], '/');
  if (prog_name)
    ++prog_name;
  else
    prog_name = argv[0];

  setlocale(LC_ALL, "");
  textdomain("sane-frontends");

  interface (argc, argv);
  DBG (DBG_debug, "main: finished\n");
  return 0;
}
