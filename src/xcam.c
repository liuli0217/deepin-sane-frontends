/* xcam -- X-based camera frontend
   Uses the SANE library.
   Copyright (C) 1997 David Mosberger and Tristan Tarrant

   Update 2005 Gerard Klaver
   The add_text routine and font_6x11.h file are taken from the (GPLed)
   webcam.c file, part of xawtv,   (c) 1998-2002 Gerd Knorr.
   add_text was modified for this program (xcam_add_text).
   Update 2008 Gerard Klaver
   Added add_text routine to gray images.

   This program is free software; you can redistribute it and/or
   modify it under the terms of the GNU General Public License as
   published by the Free Software Foundation; either version 2 of the
   License, or (at your option) any later version.

   This program is distributed in the hope that it will be useful, but
   WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
   General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with this program; if not, write to the Free Software
   Foundation, Inc., 675 Mass Ave, Cambridge, MA 02139, USA.  */

#include "../include/sane/config.h"

#include "../include/lalloca.h"

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <locale.h>

/* for xcam_add-text routine  */
#include "font_6x11.h"
/*-----------------------*/


#include <sys/types.h>
#include <sys/stat.h>

#include "gtkglue.h"
#include "preferences.h"

#include <sane/sane.h>
#include <sane/saneopts.h>
#include "../include/sane/sanei.h"

#define BACKEND_NAME xcam
#include "../include/sane/sanei_debug.h"

#ifndef PATH_MAX
# define PATH_MAX	1024
#endif

#define OUTFILENAME	"out.pnm"

#ifndef HAVE_ATEXIT
# define atexit(func)	on_exit(func, 0)	/* works for SunOS, at least */
#endif

typedef struct {
    GtkWidget *dialog;
    GtkWidget *spinner;
} ScanUI;

typedef struct Canvas
{
  GtkWidget *preview;
  GdkPixbuf *gdk_image;
}
Canvas;

static const char *prog_name;
static GMainLoop *main_loop;
static const SANE_Device **device;
static GSGDialog *dialog;
static char device_settings_filename[1024] = "device.rc";

#define DBG_fatal 0
#define DBG_error 1
#define DBG_warning 2
#define DBG_info 3
#define DBG_debug 4

static struct
{
  GtkWidget *shell;
  GtkWidget *dialog_box;
  GtkWidget *play_stop_label;
  GtkWidget *info_label;
  GtkWidget *device_info_label;
  GtkWidget *save_frame_label;
  GtkWidget *rgb_bgr_label;
  GtkWidget *txt_label;
  GtkWidget *menubar;		/* the GtkPopoverMenuBar */
  struct
  {
    GMenu *model;		/* the device menu model */
  }
  devices;
  Canvas canvas;
  gint gdk_input_tag;		/* tag returned by gdk_input_add () */
  int playing;			/* are we playing video? */
  int saving;			/* are we saving to file */

  SANE_Byte *buf;
  size_t buf_backend_size;
  size_t remaining;
  SANE_Parameters params;
  gpointer data;		/* image data */
  int x, y;			/* x and y position */
  int input_tag;
/* for standalone mode: */
  GtkWidget *filename_entry;
  FILE *out;
  long header_size;
  gboolean have_odd_byte;
  guint8 odd_byte;

  int num_bytes;
  int bytes_read;
  char picmsg_ps[50];
  int value_rgb;
  int value_txt;

  double fps;
  double fps_av;
  double fps_old1;
  double fps_old2;
  double fps_old3;
  long f_count;
  time_t time1;
  time_t time2;
  int i_time;
}
win;

/* forward declarations: */
int main (int argc, char **argv);

static void rescan_devices (GSimpleAction *action, GVariant *parameter,
			    gpointer data);
static void next_frame (void);

static void save_frame (void);

static void update_param (GSGDialog * dialog, void *arg);

static void load_defaults (int silent);

static struct option long_options[] = {
  {"help", no_argument, NULL, 'h'},
  {"version", no_argument, NULL, 'V'},
  {"buffersize", no_argument, NULL, 'B'},
  {0, 0, 0, 0}
};

static void
canvas_draw (GtkDrawingArea *area, cairo_t *cr, int width, int height,
             gpointer data)
{
  Canvas *canvas = data;

  if (!canvas->gdk_image)
    return;

  gdk_cairo_set_source_pixbuf (cr, canvas->gdk_image, 0, 0);
  cairo_paint (cr);
}

static void
display_image (Canvas * canvas)
{
  if (canvas->gdk_image)
    gtk_widget_queue_draw (canvas->preview);
}

static void
stop_camera (void)
{
  DBG (DBG_debug, "xcam: stop_camera: enter\n");

  if (dialog)
    sane_cancel (gsg_dialog_get_device (dialog));
  if (win.gdk_input_tag >= 0)
    {
      g_source_remove (win.gdk_input_tag);
    }
  else
    win.playing = FALSE;
  win.gdk_input_tag = -1;
  if (!win.playing)
    gtk_label_set_text (GTK_LABEL (win.play_stop_label), " Play ");
  else
    gtk_label_set_text (GTK_LABEL (win.play_stop_label), " Stop ");

  DBG (DBG_debug, "xcam: stop_camera: exit\n");
}

static void
switch_device (const SANE_Device * dev)
{
  char buf[512];

  DBG (DBG_debug, "xcam: switch_device: enter\n");
  if (win.playing)
    {
      win.playing = FALSE;
      stop_camera ();
    }

  if (dialog)
    gsg_destroy_dialog (dialog);

  dialog = gsg_create_dialog (GTK_WIDGET (win.dialog_box), dev->name,
			      0, 0, 0, 0);
  buf[0] = '\0';

  if (dialog)
    sprintf (buf, "%s %s %s", dev->vendor, dev->model, dev->type);
  gtk_label_set_text (GTK_LABEL (win.device_info_label), buf);
  DBG (DBG_debug, "xcam: switch_device: exit\n");
}

static void
switch_device_by_name (const char *device_name)
{
  SANE_Device dev_info;
  int i;

  DBG (DBG_debug, "xcam: switch_device_by_name: enter\n");
  for (i = 0; device[i]; ++i)
    if (strcmp (device[i]->name, device_name) == 0)
      {
	switch_device (device[i]);
	return;
      }

  /* the backends don't know about this device yet---make up an entry: */
  dev_info.name = device_name;
  dev_info.vendor = "Unknown";
  dev_info.model = "";
  dev_info.type = "";
  switch_device (&dev_info);
  DBG (DBG_debug, "xcam: switch_device_by_name: exit\n");
}

static void
save_settings (const char *filename)
{
  int fd;

  DBG (DBG_debug, "xcam: save_settings: enter\n");

  fd = open (filename, O_WRONLY | O_CREAT | O_TRUNC, 0666);
  if (fd < 0)
    {
      char buf[256];

      snprintf (buf, sizeof (buf), "Failed to create file: %s.",
		strerror (errno));
      gsg_error (buf);
      return;
    }
  if (write (fd, dialog->dev_name, strlen (dialog->dev_name)) == -1)
     DBG (DBG_debug, "xcam: save_settings: error write line %d\n", __LINE__);
  if (write (fd, "\n", 1) == -1)
     DBG (DBG_debug, "xcam: save_settings: error write line %d\n", __LINE__);
  sanei_save_values (fd, dialog->dev);
  close (fd);
  DBG (DBG_debug, "xcam: save_settings: exit\n");
}

#define MSG_MAXLEN   45
#define TEXT_HEIGHT  11
#define TEXT_WIDTH   6
#define TEXT_START   4

static SANE_Status
xcam_add_text (SANE_Byte * image, int width, int height, char *txt)
{
  SANE_Status status;
  time_t t;
  struct tm *tm;
  char line[MSG_MAXLEN + 1];
  SANE_Byte *ptr;
  int i, x, y, f, len;
  char fmtstring[25] = " %Y-%m-%d %H:%M:%S";
  char fmttxt[46];
  char buf[100];


  DBG (DBG_debug, "xcam_add_text: enter\n");
  time (&t);
  tm = localtime (&t);
  if (strlen (txt) > (MSG_MAXLEN - 23))
    strncpy (fmttxt, txt, (MSG_MAXLEN - 23));
  else
    strcpy (fmttxt, txt);
  strcat (fmttxt, fmtstring);

  len = strftime (line, MSG_MAXLEN, fmttxt, tm);

  switch (win.params.format)
    {
    case SANE_FRAME_RGB:

      for (y = 0; y < TEXT_HEIGHT; y++)
	{
	  ptr = image + 3 * width * (height - TEXT_HEIGHT - 2 + y) + 12;

	  for (x = 0; x < len; x++)
	    {
	      f = fontdata[line[x] * TEXT_HEIGHT + y];
	      for (i = TEXT_WIDTH - 1; i >= 0; i--)
		{
		  if (f & (TEXT_START << i))
		    {
		      ptr[0] = 255;
		      ptr[1] = 255;
		      ptr[2] = 255;
		    }
		  ptr += 3;
		}		/* for i */
	    }			/* for x */
	}			/* for y */
      break;
    case SANE_FRAME_GRAY:

      for (y = 0; y < TEXT_HEIGHT; y++)
	{
	  ptr = image + width * (height - TEXT_HEIGHT - 2 + y) + 12;

	  for (x = 0; x < len; x++)
	    {
	      f = fontdata[line[x] * TEXT_HEIGHT + y];
	      for (i = TEXT_WIDTH - 1; i >= 0; i--)
		{
		  if (f & (TEXT_START << i))
		    {
		      ptr[0] = 255;
		    }
		  ptr += 1;
		}		/* for i */
	    }			/* for x */
	}		/* for y */
      break;

    case SANE_FRAME_RED:
    case SANE_FRAME_GREEN:
    case SANE_FRAME_BLUE:
      snprintf (buf, sizeof (buf),
		"Time stamp for separate channel transfers are not supported");
      break;

    default:
      snprintf (buf, sizeof (buf),
		"Unsupported image format %d", win.params.format);
      DBG (DBG_error, "xcam_add_text: unsupported image format %d\n",
	   win.params.format);
      status = SANE_STATUS_INVAL;
    }
  DBG (DBG_debug, "xcam_add_text: exit vw=%d, vh=%d\n", width, height);
  status = SANE_STATUS_GOOD;
  return status;

}


/* Update the info line with the latest size information.  */
static void
update_param (GSGDialog * dialog, void *arg)
{
  gchar buf[200];

  DBG (DBG_debug, "xcam: update_param: enter\n");

  if (dialog == NULL)
    return;

  if (!win.info_label)
    return;

  if (sane_get_parameters (gsg_dialog_get_device (dialog), &win.params)
      == SANE_STATUS_GOOD)
    {
      double size =
	(double) win.params.bytes_per_line * (double) win.params.lines;
      const char *unit = "B";

      if (win.params.lines == -1)
	{
	  snprintf (buf, sizeof (buf), "%dxunknown: unknown size",
		    win.params.pixels_per_line);
	}
      else
	{
	  if (win.params.format >= SANE_FRAME_RED
	      && win.params.format <= SANE_FRAME_BLUE)
	    size *= 3;

	  if (size >= 1024 * 1024)
	    {
	      size /= 1024 * 1024;
	      unit = "MByte";
	    }
	  else if (size >= 1024)
	    {
	      size /= 1024;
	      unit = "kByte";
	    }
	  snprintf (buf, sizeof (buf),
		    "%dx%d    %1.1f %s \n%6ld f_count\n%2.2f fps   %2.2f fps_av",
		    win.params.pixels_per_line, win.params.lines, size, unit,
		    win.f_count, win.fps, win.fps_av);
	}
    }
  else
    snprintf (buf, sizeof (buf), "Invalid parameters.");
  gtk_label_set_text (GTK_LABEL (win.info_label), buf);

  DBG (DBG_debug, "xcam: update_param: exit\n");
}

static void
pref_xcam_save (void)
{
  char filename[PATH_MAX];
  int fd;

  DBG (DBG_debug, "xcam: pref_xcam_save: enter\n");
  /* first save xcam-specific preferences: */
  gsg_make_path (sizeof (filename), filename, "xcam", "xcam", 0, ".rc");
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
  DBG (DBG_debug, "xcam: pref_xcam_save: exit\n");
}

static void
pref_xcam_restore (void)
{
  char filename[PATH_MAX];
  int fd;

  DBG (DBG_debug, "xcam: pref_xcam_restore: enter\n");
  gsg_make_path (sizeof (filename), filename, "xcam", "xcam", 0, ".rc");
  fd = open (filename, O_RDONLY);
  if (fd >= 0)
    {
      preferences_restore (fd);
      close (fd);
    }
  if (!preferences.filename)
    preferences.filename = strdup (OUTFILENAME);
  DBG (DBG_debug, "xcam: pref_xcam_restore: exit\n");
}


static void
load_settings (const char *filename, int silent)
{
  char buf[2 * PATH_MAX];
  char *end;
  int fd;

  DBG (DBG_debug, "xcam: load_settings: enter\n");

  fd = open (filename, O_RDONLY);
  if (fd < 0)
    {
      if (!silent)
	{
	  snprintf (buf, sizeof (buf), "Failed to open file %s: %s.",
		    filename, strerror (errno));
	  gsg_error (buf);
	}
      return;			/* fail silently */
    }

  /* first, read off the devicename that these settings are for: */
  if (read (fd, buf, sizeof (buf)) == -1)
     DBG (DBG_debug, "xcam: load_settings: error read\n");
  buf[sizeof (buf) - 1] = '\0';
  end = strchr (buf, '\n');
  if (!end)
    {
      if (!silent)
	{
	  snprintf (buf, sizeof (buf), "File %s is malformed.", filename);
	  gsg_error (buf);
	}
      return;
    }
  *end = '\0';
  if (strcmp (dialog->dev_name, buf) != 0)
    switch_device_by_name (buf);

  /* position right behind device name: */
  lseek (fd, strlen (buf) + 1, SEEK_SET);

  sanei_load_values (fd, dialog->dev);
  close (fd);

  gsg_refresh_dialog (dialog);

  DBG (DBG_debug, "xcam: load_settings: exit\n");
}

static int
make_default_filename (size_t buf_size, char *buf, const char *dev_name)
{
  return gsg_make_path (buf_size, buf, "xcam", 0, dev_name, ".rc");
}

static void
load_defaults (int silent)
{
  char filename[PATH_MAX];

  DBG (DBG_debug, "xcam, load_defaults: enter\n");
  if (make_default_filename (sizeof (filename), filename, dialog->dev_name)
      < 0)
    return;

  load_settings (filename, silent);

  DBG (DBG_debug, "xcam, load_defaults: exit\n");
}

void
device_name_dialog_cancel (GtkWidget * widget, gpointer data)
{
  gtk_window_destroy (GTK_WINDOW (data));
}

void
device_name_dialog_ok (GtkWidget * widget, gpointer data)
{
  GtkWidget *text = data;
  const char *name;

  name = gtk_editable_get_text (GTK_EDITABLE (text));
  if (!name)
    return;			/* huh? how come? */
  switch_device_by_name (name);

  gtk_window_destroy (GTK_WINDOW (gtk_widget_get_root (text)));
}

static void
prompt_for_device_name (GtkWidget * widget, gpointer data)
{
  GtkWidget *vbox, *hbox, *label, *text, *actions;
  GtkWidget *button, *dialog;

  DBG (DBG_debug, "xcam: prompt_for_device_name: enter\n");

  dialog = gtk_window_new ();
  gtk_window_set_title (GTK_WINDOW (dialog), "Device name");
  gtk_window_set_transient_for (GTK_WINDOW (dialog), GTK_WINDOW (win.shell));
  gtk_window_set_modal (GTK_WINDOW (dialog), TRUE);

  /* create the main vbox */
  vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 5);
  gtk_box_set_homogeneous (GTK_BOX (vbox), FALSE);
  gtk_widget_set_margin_top (vbox, 5);
  gtk_widget_set_margin_bottom (vbox, 5);
  gtk_widget_set_margin_start (vbox, 5);
  gtk_widget_set_margin_end (vbox, 5);
  gtk_window_set_child (GTK_WINDOW (dialog), vbox);

  hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_box_set_homogeneous (GTK_BOX (hbox), FALSE);
  gtk_box_append (GTK_BOX (vbox), hbox);

  label = gtk_label_new ("Device name:");
  gtk_box_append (GTK_BOX (hbox), label);

  text = gtk_entry_new ();
  gtk_widget_set_hexpand (text, TRUE);
  gtk_widget_set_halign (text, GTK_ALIGN_FILL);
  gtk_box_append (GTK_BOX (hbox), text);

  /* the confirmation buttons */
  actions = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
  gtk_widget_set_halign (actions, GTK_ALIGN_END);
  gtk_box_append (GTK_BOX (vbox), actions);

  button = gtk_button_new_with_label ("OK");
  g_signal_connect (G_OBJECT (button), "clicked",
		      G_CALLBACK (device_name_dialog_ok), text);
  gtk_box_append (GTK_BOX (actions), button);
  gtk_window_set_default_widget (GTK_WINDOW (dialog), button);

  button = gtk_button_new_with_label ("Cancel");
  g_signal_connect (G_OBJECT (button), "clicked",
		      G_CALLBACK (device_name_dialog_cancel), dialog);
  gtk_box_append (GTK_BOX (actions), button);

  gtk_window_present (GTK_WINDOW (dialog));
  DBG (DBG_debug, "xcam: prompt_for_device_name: exit\n");
}

static void
prompt_for_device_name_action (GSimpleAction *action, GVariant *parameter,
                               gpointer data)
{
  prompt_for_device_name (NULL, NULL);
}

static void
exit_callback (GSimpleAction *action, GVariant *parameter, gpointer data)
{
  if (dialog)
    gsg_destroy_dialog (dialog);
  dialog = 0;
  exit (0);
}

static void
save_defaults_callback (GSimpleAction *action, GVariant *parameter,
                        gpointer data)
{
  char buf[PATH_MAX];

  if (make_default_filename (sizeof (buf), buf, dialog->dev_name) < 0)
    return;
  save_settings (buf);
}

static void
load_defaults_callback (GSimpleAction *action, GVariant *parameter,
                        gpointer data)
{
  load_defaults (0);
}

static void
save_as_done (const char *filename, void *arg)
{
  if (!filename)
    return;

  g_strlcpy (device_settings_filename, filename,
             sizeof (device_settings_filename));
  save_settings (device_settings_filename);
}

static void
load_from_done (const char *filename, void *arg)
{
  if (!filename)
    return;

  g_strlcpy (device_settings_filename, filename,
             sizeof (device_settings_filename));
  load_settings (device_settings_filename, 0);
}

static void
save_as_callback (GSimpleAction *action, GVariant *parameter, gpointer data)
{
  gsg_get_filename (GTK_WINDOW (win.shell), "File to save settings to",
                    device_settings_filename, save_as_done, NULL);
}

static void
load_from_callback (GSimpleAction *action, GVariant *parameter, gpointer data)
{
  gsg_get_filename (GTK_WINDOW (win.shell), "File to load settings from",
                    device_settings_filename, load_from_done, NULL);
}

static void
buttons_disable (void)
{

  DBG (DBG_debug, "xcam: buttons_disable: enter\n");

  gsg_set_sensitivity (dialog, FALSE);
  gtk_widget_set_sensitive (gtk_widget_get_parent (win.play_stop_label), FALSE);
  gtk_widget_set_sensitive (gtk_widget_get_parent (win.save_frame_label), FALSE);
  gtk_widget_set_sensitive (gtk_widget_get_parent (win.rgb_bgr_label), FALSE);
  gtk_widget_set_sensitive (gtk_widget_get_parent (win.txt_label), FALSE);

  DBG (DBG_debug, "xcam: buttons_disable: exit\n");
}

static void
buttons_enable (void)
{

  DBG (DBG_debug, "xcam: buttons_enable: enter\n");

  gsg_set_sensitivity (dialog, TRUE);
  gtk_widget_set_sensitive (gtk_widget_get_parent (win.play_stop_label), TRUE);
  gtk_widget_set_sensitive (gtk_widget_get_parent (win.save_frame_label), TRUE);
  gtk_widget_set_sensitive (gtk_widget_get_parent (win.rgb_bgr_label), TRUE);
  gtk_widget_set_sensitive (gtk_widget_get_parent (win.txt_label), TRUE);

  DBG (DBG_debug, "xcam: buttons_enable: exit\n");
}

/* GTK only paints a check mark or a radio dot when the menu item carries a
   target of the type the action expects, so stateful entries need one.  */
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

static GMenu *
build_files_menu (void)
{
  GMenu *menu;

  DBG (DBG_debug, "xcam: build_files_menu: enter\n");

  menu = g_menu_new ();
  menu_append_action_item (menu, "Exit", "win.quit", NULL);

  DBG (DBG_debug, "xcam: build_files_menu: exit\n");
  return menu;
}

static gboolean
delayed_switch (gpointer data)
{
  char *device_name = data;

  switch_device_by_name (device_name);
  load_defaults (1);
  g_free (device_name);
  return G_SOURCE_REMOVE;
}

static void
device_activate_callback (GSimpleAction *action, GVariant *parameter,
                          gpointer data)
{
  g_idle_add (delayed_switch, g_strdup (g_variant_get_string (parameter, NULL)));
}

static void
xcam_exit (void)
{
  static int active = 0;

  DBG (DBG_debug, "xcam: xcam_exit: enter\n");
  if (active)
    return;

  active = 1;
  pref_xcam_save ();
  sane_exit ();
  /* this has the habit of calling exit itself: */
  if (main_loop)
    g_main_loop_quit (main_loop);
  DBG (DBG_debug, "xcam: xcam_exit: exit\n");
}

/* (Re)fill the device menu model from the current device list.  */
static void
fill_device_menu (void)
{
  int i;

  if (!win.devices.model)
    return;

  g_menu_remove_all (win.devices.model);

  for (i = 0; device && device[i]; ++i)
    menu_append_action_item (win.devices.model, device[i]->name,
                             "win.device",
                             g_variant_new_string (device[i]->name));

  /* A mentioned device list is separated from the maintenance entries by a
     labelled section; GtkPopoverMenu draws no separator itself.  */
  {
    GMenu *section = g_menu_new ();

    menu_append_action_item (section, _("Refresh device list..."),
                             "win.rescan", NULL);
    menu_append_action_item (section, _("Specify device name..."),
                             "win.device-name", NULL);
    g_menu_append_section (win.devices.model, _("Other"), G_MENU_MODEL (section));
    g_object_unref (section);
  }
}

static gboolean on_scan_finished (gpointer data) {
    ScanUI *ui = (ScanUI *)data;

    fill_device_menu ();

    if (device && device[0])
      {
        switch_device (device[0]);
        load_defaults (1);
      }
    else
      {
        DBG (DBG_fatal,
	     "   No vidcams were identified. If you were expecting something\n"
	     "          different, check that the vidcam is plugged in, turned on and\n"
	     "          detected by sane-find-scanner (if appropriate). Please read\n"
	     "          the documentation which came with this software (README, FAQ,\n"
	     "          manpages).\n");
        atexit (xcam_exit);
      }

    if (dialog && gsg_dialog_get_device (dialog)
        && (sane_get_parameters (gsg_dialog_get_device (dialog), &win.params)
	    == SANE_STATUS_GOOD))
      {
        gtk_widget_set_size_request (win.canvas.preview,
		  	    win.params.pixels_per_line, win.params.lines);
      }

    gtk_spinner_stop (GTK_SPINNER (ui->spinner));
    gtk_window_destroy (GTK_WINDOW (ui->dialog));
    g_free (ui);

    return G_SOURCE_REMOVE;
}

static gpointer scan_thread_func(gpointer data) {
    SANE_Status status;
    ScanUI *ui = (ScanUI *)data;

    status = sane_get_devices((const SANE_Device ***)&device, SANE_FALSE);

    if (status != SANE_STATUS_GOOD)
      {
	DBG (DBG_fatal, "init: sane_get_devices failed: %s\n",
	       sane_strstatus (status));
	exit (1);
      }

    g_idle_add (on_scan_finished, ui);
    return NULL;
}

void show_scan_progress_and_start (void) {
    ScanUI *ui = g_new0 (ScanUI, 1);
    GtkWidget *vbox, *label;

    ui->dialog = gtk_window_new ();
    gtk_window_set_title (GTK_WINDOW (ui->dialog), _("Searching for scanners..."));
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

static GMenu *
build_device_menu (void)
{
  win.devices.model = g_menu_new ();
  fill_device_menu ();
  return win.devices.model;
}

static void
pref_toggle_advanced (GSimpleAction *action, GVariant *parameter, gpointer data)
{
  gboolean value = !g_variant_get_boolean (g_action_get_state (G_ACTION (action)));

  g_simple_action_set_state (action, g_variant_new_boolean (value));
  preferences.advanced = value;
  gsg_set_advanced (dialog, preferences.advanced);
  pref_xcam_save ();
}

static void
pref_toggle_tooltips (GSimpleAction *action, GVariant *parameter, gpointer data)
{
  gboolean value = !g_variant_get_boolean (g_action_get_state (G_ACTION (action)));

  g_simple_action_set_state (action, g_variant_new_boolean (value));
  preferences.tooltips_enabled = value;
  gsg_set_tooltips (preferences.tooltips_enabled);
  pref_xcam_save ();
}

static void
pref_toggle_twocolumn (GSimpleAction *action, GVariant *parameter, gpointer data)
{
  gboolean value = !g_variant_get_boolean (g_action_get_state (G_ACTION (action)));

  g_simple_action_set_state (action, g_variant_new_boolean (value));
  preferences.twocolumn_enabled = value;
  gsg_set_twocolumn (dialog, preferences.twocolumn_enabled);
  pref_xcam_save ();
}

static GMenu *
build_preferences_menu (void)
{
  GMenu *menu, *section;

  /* GTK 4's GtkPopoverMenu has no separator item, and a section without a
     label would be rendered as an empty, clickable row.  Group the entries
     into labelled sections instead, which is the supported replacement.  */
  menu = g_menu_new ();

  section = g_menu_new ();
  menu_append_action_item (section, "Show advanced options", "win.advanced",
                           g_variant_new_boolean (TRUE));
  menu_append_action_item (section, "Show tooltips", "win.tooltips",
                           g_variant_new_boolean (TRUE));
  menu_append_action_item (section, "Show two column display", "win.twocolumn",
                           g_variant_new_boolean (TRUE));
  g_menu_append_section (menu, _("Display"), G_MENU_MODEL (section));
  g_object_unref (section);

  section = g_menu_new ();
  menu_append_action_item (section, "Save as default settings", "win.save-defaults", NULL);
  menu_append_action_item (section, "Load default settings", "win.load-defaults", NULL);
  g_menu_append_section (menu, _("Defaults"), G_MENU_MODEL (section));
  g_object_unref (section);

  section = g_menu_new ();
  menu_append_action_item (section, "Save settings as...", "win.save-as", NULL);
  menu_append_action_item (section, "Load settings from...", "win.load-from", NULL);
  g_menu_append_section (menu, _("Settings file"), G_MENU_MODEL (section));
  g_object_unref (section);

  return menu;
}

static void
rescan_devices (GSimpleAction *action, GVariant *parameter, gpointer data)
{
  ScanUI *ui = g_new0 (ScanUI, 1);
  GtkWidget *vbox, *label;

  ui->dialog = gtk_window_new ();
  gtk_window_set_title (GTK_WINDOW (ui->dialog), _("Searching for scanners..."));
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

#define READ_SANE_PIXEL(buf, buf_end, format, depth, r, g, b)		\
{									\
  switch (format)							\
    {									\
    case SANE_FRAME_GRAY:						\
      switch (depth)							\
	{								\
	case 1:								\
	  if (buf + 1 > buf_end)					\
	    goto end_of_buffer;						\
	  (r) = (g) = (b) = (*buf & src_mask) ? 0x0000 : 0xffff;	\
	  src_mask >>= 1;						\
	  if (src_mask == 0x00)						\
	    {								\
	      ++buf;							\
	      src_mask = 0x80;						\
	    }								\
	  break;							\
									\
	case 8:								\
	  if (buf + 1 > buf_end)					\
	    goto end_of_buffer;						\
	  (r) = (g) = (b) = (*buf++ << 8);				\
	  break;							\
									\
	case 16:							\
	  if (buf + 2 > buf_end)					\
	    goto end_of_buffer;						\
	  (r) = (g) = (b) = *((guint16 *) buf);			\
	  buf += 2;							\
	  break;							\
	}								\
      break;								\
									\
    case SANE_FRAME_RGB:						\
      switch (depth)							\
	{								\
	case 1:								\
	case 8:								\
	  if (buf + 3 > buf_end)					\
	    goto end_of_buffer;						\
	  (r) = buf[0] << 8; (g) = buf[1] << 8; (b) = buf[2] << 8;	\
	  buf += 3;							\
	  break;							\
									\
	case 16:							\
	  if (buf + 3 > buf_end)					\
	    goto end_of_buffer;						\
	  (r) = ((guint16 *)buf)[0];					\
	  (g) = ((guint16 *)buf)[1];					\
	  (b) = ((guint16 *)buf)[2];					\
	  buf += 6;							\
	  break;							\
	}								\
      break;								\
									\
    case SANE_FRAME_RED:						\
    case SANE_FRAME_GREEN:						\
    case SANE_FRAME_BLUE:						\
    default:								\
      fprintf (stderr, "%s: format %d not yet supported\n",		\
	       prog_name, (format));					\
      goto end_of_buffer;						\
    }									\
}

/* Write one RGB triple into a GdkPixbuf row.  The pixbuf uses 8 bit
   R'G'B' without alpha, so the byte order matches gdk_pixbuf_get_pixels().  */
#define PUT_RGB_PIXEL(buf, r, g, b)					\
{									\
  (buf)[0] = (r) >> 8;							\
  (buf)[1] = (g) >> 8;							\
  (buf)[2] = (b) >> 8;							\
  (buf) += 3;								\
}

static gboolean
input_available (gpointer data, gint source, GIOCondition cond)
{
  int x, pixels_per_line, bytes_per_line, src_depth;
  guint32 r = 0, g = 0, b = 0, src_mask;
  size_t buf_size, remaining = win.remaining;
  SANE_Byte *src, *src_end;
  SANE_Frame format;
  SANE_Status status;
  SANE_Int len;
  u_char *dst;

  double max_value = 60;	/* min. 1 frame per min. */
  double frame_time = 50;	/* dummy value */

  DBG (DBG_debug, "xcam: input available: enter\n");

  if (!win.playing)
    /* looks like we got cancelled */
    goto stop_and_exit;

  buf_size = win.buf_backend_size;
  format = win.params.format;
  src_depth = win.params.depth;
  pixels_per_line = win.params.pixels_per_line;
  /* The row stride of the GdkPixbuf, not its bits per sample.  */
  bytes_per_line = gdk_pixbuf_get_rowstride (win.canvas.gdk_image);
  x = win.x;
  dst = win.data;
  src_mask = 0x80;             /* SANE has left most bit is most significant bit */

  while (1)
    {
      DBG (DBG_debug, "input available: enter sane_read\n");
      status = sane_read (gsg_dialog_get_device (dialog),
			  win.buf + remaining, buf_size - remaining, &len);
      if (status != SANE_STATUS_GOOD)
	{
	  if (status == SANE_STATUS_EOF)
	    {
	      display_image (&win.canvas);
	      stop_camera ();
	      if (win.playing)
		{
		  next_frame ();	/* arrange for next frame */
		  return FALSE;
		}
	    }
	  else
	    {
	      char buf[256];
	      sprintf (buf, "Error during read: %s.",
		       sane_strstatus (status));
	      gsg_error (buf);
	    }
	  win.playing = FALSE;
	  stop_camera ();
	  return FALSE;
	}
      win.f_count++;
      update_param (dialog, 0);
      win.i_time++;
      if (win.i_time >= 30)
	{
	  time (&win.time2);	/* time marker */

	  frame_time = difftime (win.time2, win.time1);

	  if (frame_time > max_value)
	    {
	      frame_time = max_value;
	    }

	  win.fps_old3 = win.fps_old2;
	  win.fps_old2 = win.fps_old1;
	  win.fps_old1 = win.fps;
	  win.fps = 30 / frame_time;	/* correction for loop 30 */
	  /* avarage last 4 frames times */
	  win.fps_av =
	    (win.fps_old3 + win.fps_old2 + win.fps_old1 + win.fps) / 4;

	  DBG (DBG_debug,
	       "xcam: input_available fps count=%ld, frame_time * 30 = %2.3f,  fps=%2.3f, fps_av=%2.3f\n",
	       win.f_count, frame_time, win.fps, win.fps_av);
	  win.i_time = 0;

	  time (&win.time1);	/* time marker for new sequence */
	}
      update_param (dialog, 0);

      if (!len)
	break;

      if (win.value_txt == 1)
	{
	  strcpy (win.picmsg_ps, "xcam ");

	  status =
	    xcam_add_text (win.buf, win.params.pixels_per_line,
			   win.params.lines, win.picmsg_ps);
	  if (status != SANE_STATUS_GOOD)
	    {
	      DBG (DBG_info, "xcam: input available status NOK\n");
	      return FALSE;
	    }
	}

      src = win.buf;
      src_end = src + len + remaining;

      while (1)
	{
	  if (win.value_rgb == 0)
	    {
	      READ_SANE_PIXEL (src, src_end, format, src_depth, r, g, b);
	    }
	  else if (win.value_rgb == 1)
	    {
	      READ_SANE_PIXEL (src, src_end, format, src_depth, b, g, r);
	    }
	  PUT_RGB_PIXEL (dst, r, g, b);
	  if (++x >= pixels_per_line)
	    {
	      x = 0;
	      dst += bytes_per_line - pixels_per_line * 3;
	    }
	}
    end_of_buffer:
      remaining = src_end - src;
    }
  win.data = dst;
  win.x = x;
  win.remaining = remaining;
  DBG (DBG_debug, "xcam: input available: exit\n");
  return TRUE;

stop_and_exit:
  win.playing = FALSE;
  stop_camera ();
  DBG (DBG_debug, "xcam: input available: stop and exit\n");
  return FALSE;
}

static void
next_frame (void)
{
  char buf[256];
  SANE_Status status;
  int fd;
  DBG (DBG_debug, "xcam: next frame enter\n");
  buttons_disable ();

  DBG (DBG_debug, "xcam: next frame, start gsg_sync\n");
  gsg_sync (dialog);

#ifdef SANE_STATUS_WARMING_UP
  do
    {
      status = sane_start (gsg_dialog_get_device (dialog));
    }
  while (status == SANE_STATUS_WARMING_UP);
#else
  status = sane_start (gsg_dialog_get_device (dialog));
#endif
  if (status != SANE_STATUS_GOOD)
    {
      sprintf (buf, _("Failed to start webcam: %s."), sane_strstatus (status));
      gsg_error (buf);
      win.playing = FALSE;
      stop_camera ();
      return;
    }

  status = sane_get_parameters (gsg_dialog_get_device (dialog), &win.params);
  if (status != SANE_STATUS_GOOD)
    {
      sprintf (buf, _("Failed to get parameters: %s."), sane_strstatus (status));
      gsg_error (buf);
      win.playing = FALSE;
      stop_camera ();
      return;
    }

  if (!win.canvas.gdk_image
      || gdk_pixbuf_get_width (win.canvas.gdk_image) != win.params.pixels_per_line
      || gdk_pixbuf_get_height (win.canvas.gdk_image) != win.params.lines)
    {
//      GdkImageType image_type = GDK_IMAGE_FASTEST;

      if (win.canvas.gdk_image)
	g_object_unref (win.canvas.gdk_image);
/*
#ifdef __alpha__
      // Some X servers seem to have a problem with shared images that
      //   have a width that is not a multiple of 8.  Duh... ;-(
      if (win.params.pixels_per_line % 8)
	image_type = GDK_IMAGE_NORMAL;
#endif
*/
      /* No alpha: PUT_RGB_PIXEL() writes 3 bytes per pixel and the
         rows are walked with gdk_pixbuf_get_rowstride().  */
      win.canvas.gdk_image =
          gdk_pixbuf_new (
               GDK_COLORSPACE_RGB,
               FALSE,
               8,
               win.params.pixels_per_line,
               win.params.lines);

      gtk_widget_set_size_request (win.canvas.preview,
			    win.params.pixels_per_line, win.params.lines);
    }
  win.data = gdk_pixbuf_get_pixels (win.canvas.gdk_image);
  win.x = 0;
  win.remaining = 0;



  buttons_enable ();
  if (sane_set_io_mode (gsg_dialog_get_device (dialog), SANE_TRUE)
      == SANE_STATUS_GOOD
      && sane_get_select_fd (gsg_dialog_get_device (dialog), &fd)
      == SANE_STATUS_GOOD)
    {
      GIOChannel *chan = g_io_channel_unix_new (fd);
      win.gdk_input_tag = 
         g_io_add_watch (chan, G_IO_IN, (GIOFunc) input_available, 0);
      g_io_channel_unref(chan);
    } 
  else
    input_available (0, -1, 0);

  DBG (DBG_debug, "xcam: next frame: exit\n");
}

static void
play_stop_button (GtkWidget * widget, gpointer client_data,
		  gpointer call_data)
{
  DBG (DBG_debug, "xcam: play_stop_button: enter\n");
  if (!dialog)
    return;

  if (win.playing)
    {
      win.playing = FALSE;
      gtk_label_set_text (GTK_LABEL (win.play_stop_label), _(" Play "));
      DBG (DBG_debug, "xcam: wait for play button to be pushed\n");
    }
  else if (win.gdk_input_tag < 0)
    {
      win.playing = TRUE;
      gtk_label_set_text (GTK_LABEL (win.play_stop_label), _(" Stop "));
      DBG (DBG_debug, "xcam: wait for stop button to be pushed\n");
      next_frame ();
    }
  DBG (DBG_debug, "xcam: play_stop_button: exit\n");
}

/* Invoked when the save frame button is pressed */
static void
save_frame_button (GtkWidget * widget, gpointer client_data,
		   gpointer call_data)
{
  char buf[256];
  char testfilename[256];

  DBG (DBG_debug, "xcam: save_frame_button\n");
  if (!dialog)
    return;

  if (win.saving)
    win.saving = FALSE;
  else if (win.gdk_input_tag < 0)
    {
      win.saving = TRUE;
      gtk_label_set_text (GTK_LABEL (win.save_frame_label), _("Saving started"));
/* ------------------------------------------ */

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
		    _("Failed to scan, wrong file extension, use pnm, pgm, pbm or ppm `%s'"),
		    preferences.filename);
	  gsg_error (buf);
	  return;
	}
      win.out = fopen (preferences.filename, "w");
      if (!win.out)
	{
	  snprintf (buf, sizeof (buf), _("Failed to open `%s': %s"),
		    preferences.filename, strerror (errno));
	  gsg_error (buf);
	  return;
	}
    }
  buttons_disable ();
  save_frame ();
  buttons_enable ();
  gsg_sync (dialog);
  gtk_label_set_text (GTK_LABEL (win.save_frame_label), _("Save\nFrame"));
  DBG (DBG_debug, "xcam: save_frame_button: exit\n");
}

/* Invoked when the TXT button is pressed */
static void
txt_button (GtkWidget * widget, gpointer client_data, gpointer call_data)
{
  DBG (DBG_debug, "xcam: txt_button\n");
  if (!dialog)
    return;

  if (win.saving)
    {
      win.saving = FALSE;
      win.value_txt = 0;
      gtk_label_set_text (GTK_LABEL (win.txt_label), _(" TXT \n OFF "));
    }
  else if (win.gdk_input_tag < 0)
    {
      win.saving = TRUE;
      gtk_label_set_text (GTK_LABEL (win.txt_label), _(" TXT \n ON  "));
      win.value_txt = 1;
    }
  gsg_sync (dialog);
  DBG (DBG_debug, "xcam: txt_button: exit\n");
}

/* Invoked when the RGB-BGR button is pressed */
static void
rgb_bgr_button (GtkWidget * widget, gpointer client_data, gpointer call_data)
{
  DBG (DBG_debug, "xcam: rgb_bgr_button\n");
  if (!dialog)
    return;

  if (win.saving)
    {
      win.saving = FALSE;
      win.value_rgb = 0;
      gtk_label_set_text (GTK_LABEL (win.rgb_bgr_label), "RGB");
    }
  else if (win.gdk_input_tag < 0)
    {
      win.saving = TRUE;
      gtk_label_set_text (GTK_LABEL (win.rgb_bgr_label), "BGR");
      win.value_rgb = 1;
    }
  gsg_sync (dialog);
  DBG (DBG_debug, "xcam: rgb_bgr_button: exit\n");
}

static void
save_frame (void)
{
  SANE_Handle dev = gsg_dialog_get_device (dialog);

  const char *frame_type = 0;
  char buf[256];
  int fd;

  DBG (DBG_debug, "xcam: save_frame: enter\n");

  win.x = win.y = 0;

  win.num_bytes = win.params.lines * win.params.bytes_per_line;
  win.bytes_read = 0;
  win.have_odd_byte = FALSE;

  switch (win.params.format)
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
    default:
      frame_type = "RGB";
    }

  if (!win.header_size)
    {
      switch (win.params.format)
	{
	case SANE_FRAME_RED:
	case SANE_FRAME_GREEN:
	case SANE_FRAME_BLUE:
	  if (win.params.depth > 8)
	    {
	      gsg_set_sensitivity (dialog, TRUE);
	      snprintf (buf, sizeof (buf),
			"Separate channel transfers are not supported "
			"with %d bits/channel.", win.params.depth);
	      gsg_error (buf);

	      buttons_enable ();
	      return;
	    }
	 /*FALLTHROUGH*/ case SANE_FRAME_RGB:
	  fprintf (win.out, "P6\n# SANE data follows\n%d %d\n%d\n",
		   win.params.pixels_per_line, win.params.lines,
		   (win.params.depth <= 8) ? 255 : 65535);
	  break;

	case SANE_FRAME_GRAY:
	  if (win.params.depth == 1)
	    fprintf (win.out, "P4\n# SANE data follows\n%d %d\n",
		     win.params.pixels_per_line, win.params.lines);
	  else
	    fprintf (win.out, "P5\n# SANE data follows\n%d %d\n%d\n",
		     win.params.pixels_per_line, win.params.lines,
		     (win.params.depth <= 8) ? 255 : 65535);
	  break;
	default:
	  snprintf (buf, sizeof (buf),
		    "Unsupported image format %d", win.params.format);
	  DBG (DBG_error, "xcam_add_text: unsupported image format %d\n",
	       win.params.format);
	}
      win.header_size = ftell (win.out);
      fwrite (win.buf, 1, win.num_bytes, win.out);
      fclose (win.out);
      win.out = 0;
    }
  if (win.params.format >= SANE_FRAME_RED
      && win.params.format <= SANE_FRAME_BLUE)
    fseek (win.out,
	   win.header_size + win.params.format - SANE_FRAME_RED, SEEK_SET);
  snprintf (buf, sizeof (buf), "Receiving %s data for `%s'...",
	    frame_type, preferences.filename);

  win.input_tag = -1;
  if (sane_set_io_mode (dev, SANE_TRUE) == SANE_STATUS_GOOD
      && sane_get_select_fd (dev, &fd) == SANE_STATUS_GOOD)
    {
       GIOChannel *chan = g_io_channel_unix_new (fd);
       win.input_tag =
         g_io_add_watch (chan, G_IO_IN | G_IO_HUP | G_IO_ERR | G_IO_PRI,
		         (GIOFunc) input_available, 0);
       g_io_channel_unref(chan);
    }
  else
    {
gsg_pump_events ();
      input_available (0, -1, G_IO_IN);
    }

  DBG (DBG_debug, "xcam: save_frame: exit\n");
}

/* Invoked when window manager's "delete" (or "close") function is
   invoked.  */
static gboolean
xcam_win_delete (GtkWindow *window, gpointer data)
{
  xcam_exit ();
  return TRUE;
}

static void
browse_filename_done (const char *filename, void *arg)
{
  if (!filename)
    return;

  gtk_editable_set_text (GTK_EDITABLE (win.filename_entry), filename);

  if (preferences.filename)
    free ((void *) preferences.filename);
  preferences.filename = strdup (filename);
}

static void
browse_filename_callback (GtkWidget * widget, gpointer data)
{
  char filename[1024];

  DBG (DBG_debug, "xcam: browse_filename_callback\n");
  if (preferences.filename)
    {
      g_strlcpy (filename, preferences.filename, sizeof (filename));
    }
  else
    g_strlcpy (filename, OUTFILENAME, sizeof (filename));

  gsg_get_filename (GTK_WINDOW (win.shell), _("Output Filename"), filename,
                    browse_filename_done, NULL);
  DBG (DBG_debug, "xcam: browse_filename_callback: exit\n");
}

static void
filename_changed_callback (GtkWidget * widget, gpointer data)
{
  DBG (DBG_debug, "xcam: filename_changed_callback\n");
  if (preferences.filename)
    free ((void *) preferences.filename);
  preferences.filename = strdup (gtk_editable_get_text (GTK_EDITABLE (widget)));
  pref_xcam_save ();
  DBG (DBG_debug, "xcam: filename_changed_callbackcallback: exit\n");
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
-B, --buffersize           set buffersize 1024 * 1024\n\
-V, --version              print version information\n"), prog_name);
}

int
main (int argc, char **argv)
{
  GtkWidget *preview_vbox;
  GtkWidget *hbox, *vbox, *button, *frame, *label, *text,
    *scrolled_window;
  int ch;
  SANE_Status status;

  DBG_INIT ();

  DBG (DBG_debug, "xcam: main\n");
  DBG (DBG_error, "xcam (version: %s, package: %s) starting\n", VERSION,
       PACKAGE);

  win.buf_backend_size = (32 * 1024);

  pref_xcam_restore ();

  prog_name = strrchr (argv[0], '/');
  if (prog_name)
    ++prog_name;
  else
    prog_name = argv[0];

  setlocale(LC_ALL, "");
  textdomain("sane-frontends");

  /* turn on by default as we don't support graphical geometry selection */
  preferences.advanced = 1;

  status = sane_init (0, 0);
  if (status != SANE_STATUS_GOOD)
    {
      DBG (DBG_fatal, "init: sane_main failed: %s\n",
	   sane_strstatus (status));
      exit (1);
    }

  if (argc > 1)
    {

      while ((ch = getopt_long (argc, argv, "hBV", long_options, 0)) != EOF)
	{
	  switch (ch)
	    {
	    case 'V':
	      printf ("xcam (%s) %s\n", PACKAGE, VERSION);
	      exit (0);

	    case 'B':
	      win.buf_backend_size = 1024 * 1024;
	      break;
	    case 'h':
	    default:
	      usage ();
	      exit (0);
	    }
	}
    }

  DBG (DBG_debug, "xcam.main: buf_backend_size 0x%x\n",
       (unsigned) win.buf_backend_size);

  win.buf = malloc (win.buf_backend_size);

  gtk_init ();

  atexit (xcam_exit);

  win.gdk_input_tag = -1;
  win.shell = gtk_window_new ();
  gtk_window_set_title (GTK_WINDOW (win.shell), (char *) prog_name);
  g_signal_connect (G_OBJECT (win.shell), "close-request",
		      G_CALLBACK (xcam_win_delete), NULL);

  vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  gtk_box_set_homogeneous (GTK_BOX (vbox), FALSE);
  gtk_window_set_child (GTK_WINDOW (win.shell), vbox);

  /* install window actions and build the menubar */
  {
    GSimpleActionGroup *group = g_simple_action_group_new ();
    GSimpleAction *action;
    GMenu *top, *file, *prefs;

    action = g_simple_action_new ("quit", NULL);
    g_signal_connect (action, "activate", G_CALLBACK (exit_callback), NULL);
    g_action_map_add_action (G_ACTION_MAP (group), G_ACTION (action));
    g_object_unref (action);

    action = g_simple_action_new ("device", G_VARIANT_TYPE_STRING);
    g_signal_connect (action, "activate",
                      G_CALLBACK (device_activate_callback), NULL);
    g_action_map_add_action (G_ACTION_MAP (group), G_ACTION (action));
    g_object_unref (action);

    action = g_simple_action_new ("rescan", NULL);
    g_signal_connect (action, "activate", G_CALLBACK (rescan_devices), NULL);
    g_action_map_add_action (G_ACTION_MAP (group), G_ACTION (action));
    g_object_unref (action);

    action = g_simple_action_new ("device-name", NULL);
    g_signal_connect (action, "activate",
                      G_CALLBACK (prompt_for_device_name_action), NULL);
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

    action = g_simple_action_new ("save-defaults", NULL);
    g_signal_connect (action, "activate", G_CALLBACK (save_defaults_callback), NULL);
    g_action_map_add_action (G_ACTION_MAP (group), G_ACTION (action));
    g_object_unref (action);

    action = g_simple_action_new ("load-defaults", NULL);
    g_signal_connect (action, "activate", G_CALLBACK (load_defaults_callback), NULL);
    g_action_map_add_action (G_ACTION_MAP (group), G_ACTION (action));
    g_object_unref (action);

    action = g_simple_action_new ("save-as", NULL);
    g_signal_connect (action, "activate", G_CALLBACK (save_as_callback), NULL);
    g_action_map_add_action (G_ACTION_MAP (group), G_ACTION (action));
    g_object_unref (action);

    action = g_simple_action_new ("load-from", NULL);
    g_signal_connect (action, "activate", G_CALLBACK (load_from_callback), NULL);
    g_action_map_add_action (G_ACTION_MAP (group), G_ACTION (action));
    g_object_unref (action);

    gtk_widget_insert_action_group (win.shell, "win", G_ACTION_GROUP (group));
    g_object_unref (group);

    top = g_menu_new ();

    file = build_files_menu ();
    g_menu_append_submenu (top, _("File"), G_MENU_MODEL (file));
    g_object_unref (file);

    g_menu_append_submenu (top, _("Devices"),
                           G_MENU_MODEL (build_device_menu ()));

    prefs = build_preferences_menu ();
    g_menu_append_submenu (top, _("Preferences"), G_MENU_MODEL (prefs));
    g_object_unref (prefs);

    win.menubar = gtk_popover_menu_bar_new_from_model (G_MENU_MODEL (top));
    g_object_unref (top);
    gtk_box_append (GTK_BOX (vbox), win.menubar);
  }

  /* add device info at top: */
  frame = gtk_frame_new (0);
  gtk_widget_set_margin_top (frame, 8);
  gtk_widget_set_margin_bottom (frame, 8);
  gtk_widget_set_margin_start (frame, 8);
  gtk_widget_set_margin_end (frame, 8);
  gtk_box_append (GTK_BOX (vbox), frame);

  win.device_info_label = gtk_label_new ("");
  gtk_frame_set_child (GTK_FRAME (frame), win.device_info_label);

  hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_box_set_homogeneous (GTK_BOX (hbox), FALSE);
  gtk_box_append (GTK_BOX (vbox), hbox);

  /* create the device dialog box: */
  win.dialog_box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  gtk_box_set_homogeneous (GTK_BOX (win.dialog_box), FALSE);

  DBG (DBG_debug, "xcam main, preview vbox on the left hand side \n");
  /* the preview vbox on the left hand side: */
  preview_vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  gtk_box_set_homogeneous (GTK_BOX (preview_vbox), FALSE);
  gtk_box_append (GTK_BOX (hbox), preview_vbox);
  gtk_widget_set_hexpand (preview_vbox, TRUE);

  frame = gtk_frame_new (_("Image view"));
  gtk_widget_set_margin_top (frame, 8);
  gtk_widget_set_margin_bottom (frame, 8);
  gtk_widget_set_margin_start (frame, 8);
  gtk_widget_set_margin_end (frame, 8);
  gtk_box_append (GTK_BOX (preview_vbox), frame);

  win.canvas.preview = gtk_drawing_area_new ();
  gtk_widget_set_size_request (GTK_WIDGET (win.canvas.preview), 320, 200);
  gtk_drawing_area_set_draw_func (GTK_DRAWING_AREA (win.canvas.preview),
                                  canvas_draw, &win.canvas, NULL);
  gtk_frame_set_child (GTK_FRAME (frame), win.canvas.preview);

  DBG (DBG_debug, "xcam main, use a scrolled window \n");

  /* use a scrolled window to show the device options, as in xscanimage */
  scrolled_window = gtk_scrolled_window_new ();
  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scrolled_window),
				  GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scrolled_window),
                                 win.dialog_box);
  gtk_box_append (GTK_BOX (hbox), scrolled_window);

  /* The bottom row */

  DBG (DBG_debug, "xcam main, button row: info\n");

  /* The info row */
  hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 5);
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

  win.info_label =
    gtk_label_new ("0 x 0 0 kByte \n0 f_count \n0 fps  0 fps_av");
  gtk_box_append (GTK_BOX (hbox), win.info_label);

  win.f_count = 0;
  win.fps = 0;
  win.fps_av = 0;
  win.i_time = 0;
  time (&win.time1);		/* first time marker */
  update_param (dialog, 0);

  DBG (DBG_debug, "xcam main, bottom row: rgb-bgr button\n");

  /* The TXT button */
  button = gtk_button_new_with_label (" TXT ");
  win.txt_label = gtk_button_get_child (GTK_BUTTON (button));
  g_signal_connect (G_OBJECT (button), "clicked",
		      G_CALLBACK (txt_button), dialog);
  gtk_box_append (GTK_BOX (hbox), button);
  DBG (DBG_debug, "xcam main, bottom row: txt button\n");

  /* The RGB-BGR button */
  button = gtk_button_new_with_label ("RGB");
  win.rgb_bgr_label = gtk_button_get_child (GTK_BUTTON (button));
  g_signal_connect (G_OBJECT (button), "clicked",
		      G_CALLBACK (rgb_bgr_button), dialog);
  gtk_box_append (GTK_BOX (hbox), button);

  DBG (DBG_debug, "xcam main, bottom row: play button\n");

  /* The Play button */
  button = gtk_button_new_with_label (" Play ");
  win.play_stop_label = gtk_button_get_child (GTK_BUTTON (button));
  g_signal_connect (G_OBJECT (button), "clicked",
		      G_CALLBACK (play_stop_button), dialog);
  gtk_box_append (GTK_BOX (hbox), button);

  DBG (DBG_debug, "xcam main, bottom row: save frame button\n");

  /* The Save Frame button */
  button = gtk_button_new_with_label ("Save\nFrame");
  win.save_frame_label = gtk_button_get_child (GTK_BUTTON (button));
  g_signal_connect (G_OBJECT (button), "clicked",
		      G_CALLBACK (save_frame_button), dialog);
  gtk_box_append (GTK_BOX (hbox), button);

  DBG (DBG_debug, "xcam main, bottom row: output filename part\n");

  /*  output filename  part */
  frame = gtk_frame_new ("Output");
  gtk_widget_set_margin_top (frame, 4);
  gtk_widget_set_margin_bottom (frame, 4);
  gtk_widget_set_margin_start (frame, 4);
  gtk_widget_set_margin_end (frame, 4);
  gtk_box_append (GTK_BOX (hbox), frame);

  hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 2);
  gtk_box_set_homogeneous (GTK_BOX (hbox), FALSE);
  gtk_widget_set_margin_top (hbox, 2);
  gtk_widget_set_margin_bottom (hbox, 2);
  gtk_widget_set_margin_start (hbox, 2);
  gtk_widget_set_margin_end (hbox, 2);
  gtk_frame_set_child (GTK_FRAME (frame), hbox);

  label = gtk_label_new ("Filename");
  gtk_box_append (GTK_BOX (hbox), label);

  text = gtk_entry_new ();
  gtk_editable_set_text (GTK_EDITABLE (text), (char *) preferences.filename);
  gtk_widget_set_hexpand (text, TRUE);
  gtk_widget_set_halign (text, GTK_ALIGN_FILL);
  gtk_box_append (GTK_BOX (hbox), text);
  g_signal_connect (G_OBJECT (text), "changed",
		      G_CALLBACK (filename_changed_callback), 0);

  win.filename_entry = text;

  button = gtk_button_new_with_label ("Browse");
  gtk_box_append (GTK_BOX (hbox), button);
  g_signal_connect (G_OBJECT (button), "clicked",
		      G_CALLBACK (browse_filename_callback), 0);

  gtk_window_present (GTK_WINDOW (win.shell));

  main_loop = g_main_loop_new (NULL, FALSE);
  g_main_loop_run (main_loop);
  g_main_loop_unref (main_loop);
  main_loop = NULL;

  pref_xcam_save ();

  DBG (DBG_debug, "xcam main exit\n");
  return 0;
}
