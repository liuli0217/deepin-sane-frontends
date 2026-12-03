/* gtk/SANE-glue -- gtk interfacing routines for SANE
   Uses the SANE library.
   Copyright (C) 1997 David Mosberger and Tristan Tarrant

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

#ifdef _AIX
# include "../include/lalloca.h"	/* MUST come first for AIX! */
#endif

#include "../include/sane/config.h"
#include "../include/lalloca.h"

#include <assert.h>
#include <errno.h>
#include <memory.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <sys/types.h>		/* Apollo/DomainOS needs this _before_ sys/stat.h */
#include <sys/stat.h>

#include "gtkglue.h"
#include "../libgtk/sane-curve.h"
#include "../libgtk/sane-gamma-curve.h"
#include "preferences.h"
#include <sane/sane.h>
#include <sane/saneopts.h>

#define DBG_fatal 0
#define DBG_error 1
#define DBG_warning 2
#define DBG_info 3
#define DBG_debug 4

#define BACKEND_NAME gtkglue
#include "../include/sane/sanei_debug.h"

int gsg_message_dialog_active = 0;

/* forward declarations: */
static void panel_rebuild (GSGDialog * dialog);

static const char *
unit_string (SANE_Unit unit)
{
  double d;

  switch (unit)
    {
    case SANE_UNIT_NONE:
      return "none";
    case SANE_UNIT_PIXEL:
      return "pixel";
    case SANE_UNIT_BIT:
      return "bit";
    case SANE_UNIT_DPI:
      return "dpi";
    case SANE_UNIT_PERCENT:
      return "%";
    case SANE_UNIT_MM:
      d = preferences.length_unit;
      if (d > 9.9 && d < 10.1)
	return "cm";
      else if (d > 25.3 && d < 25.5)
	return "in";
      return "mm";
    case SANE_UNIT_MICROSECOND:
      return "us";
    }
  return 0;
}

static void
gsg_box_append (GtkWidget *box, GtkWidget *child, gboolean expand,
                gboolean fill, guint padding)
{
  GtkOrientation orientation = gtk_orientable_get_orientation (GTK_ORIENTABLE (box));

  gtk_box_append (GTK_BOX (box), child);

  if (padding > 0)
    {
      gtk_widget_set_margin_start (child, padding);
      gtk_widget_set_margin_end (child, padding);
    }

  if (expand)
    {
      if (orientation == GTK_ORIENTATION_HORIZONTAL)
        gtk_widget_set_hexpand (child, TRUE);
      else
        gtk_widget_set_vexpand (child, TRUE);
    }

  if (!fill)
    {
      if (orientation == GTK_ORIENTATION_HORIZONTAL)
        gtk_widget_set_halign (child, GTK_ALIGN_CENTER);
      else
        gtk_widget_set_valign (child, GTK_ALIGN_CENTER);
    }
}

/* Emulate gtk_box_pack_end() for a GtkBox.

   GTK3 inserted each pack_end() child at the front of the trailing group,
   i.e. directly behind the last pack_start() child, so the sequence
   "pack_start S; pack_end A; pack_end B" displayed as "S B A".  Appending
   and then moving the child right behind the leading group reproduces that
   order exactly.  Children added with gsg_box_pack_start() are marked, so
   the anchor can be found without keeping a pointer around.  */
static GtkWidget *
gsg_box_find_anchor (GtkWidget *box)
{
  GtkWidget *child = gtk_widget_get_first_child (box);
  GtkWidget *anchor = NULL;

  while (child != NULL)
    {
      if (g_object_get_data (G_OBJECT (child), "gsg-pack-start"))
        anchor = child;
      child = gtk_widget_get_next_sibling (child);
    }

  return anchor;
}

static void
gsg_box_pack_start (GtkWidget *box, GtkWidget *child, gboolean expand,
                    gboolean fill, guint padding)
{
  gsg_box_append (box, child, expand, fill, padding);
  g_object_set_data (G_OBJECT (child), "gsg-pack-start", GINT_TO_POINTER (1));
}

static void
gsg_box_pack_end (GtkWidget *box, GtkWidget *child, gboolean expand,
                  gboolean fill, guint padding)
{
  GtkWidget *anchor;

  gsg_box_append (box, child, expand, fill, padding);

  anchor = gsg_box_find_anchor (box);
  if (anchor != child)
    gtk_box_reorder_child_after (GTK_BOX (box), child, anchor);
}

void
gsg_widget_placement(GtkWidget *w,
                     GtkAlign halign,
                     GtkAlign valign,
                     int top,
                     int start,
                     int end,
                     int bottom)
{
         gtk_widget_set_halign(w, halign);
         gtk_widget_set_valign(w, valign);
         gtk_widget_set_margin_top (w, top);
         gtk_widget_set_margin_start (w, start);
         gtk_widget_set_margin_end (w, end);
         gtk_widget_set_margin_bottom (w, bottom);
}

static void
set_tooltip (GtkWidget * widget, const char *desc)
{
  if (desc && desc[0])
    gtk_widget_set_tooltip_text (widget, desc);

}

int
gsg_make_path (size_t buf_size, char *buf,
	       const char *prog_name,
	       const char *prefix, const char *dev_name, const char *postfix)
{
  struct passwd *pw;
  size_t len, extra;
  int i;

  /* first, make sure ~/.sane exists: */
  pw = getpwuid (getuid ());
  if (!pw)
    {
      snprintf (buf, buf_size, _("Failed to determine home directory: %s."),
		strerror (errno));
      gsg_error (buf);
      return -1;
    }
  snprintf (buf, buf_size, "%s/.sane", pw->pw_dir);
  mkdir (buf, 0777);		/* ensure ~/.sane directory exists */

  len = strlen (buf);

  if (prog_name)
    {
      extra = strlen (prog_name);
      if (len + extra + 1 >= buf_size)
	goto filename_too_long;

      buf[len++] = '/';
      memcpy (buf + len, prog_name, extra);
      len += extra;
      buf[len] = '\0';
      mkdir (buf, 0777);	/* ensure ~/.sane/PROG_NAME directory exists */
    }
  if (len >= buf_size)
    goto filename_too_long;

  buf[len++] = '/';

  if (prefix)
    {
      extra = strlen (prefix);
      if (len + extra >= buf_size)
	goto filename_too_long;

      memcpy (buf + len, prefix, extra);
      len += extra;
    }

  if (dev_name)
    {
      /* Turn devicename into valid filename by replacing slashes by
         "+-".  A lonely `+' gets translated into "++" so we can tell
         it from a substituted slash.  */

      for (i = 0; dev_name[i]; ++i)
	{
	  if (len + 2 >= buf_size)
	    goto filename_too_long;

	  switch (dev_name[i])
	    {
	    case '/':
	      buf[len++] = '+';
	      buf[len++] = '-';
	      break;

#ifdef HAVE_OS2_H
	    case ':':		/* OS2 can not handle colons in filenames */
	      buf[len++] = '+';
	      buf[len++] = '_';
	      break;
#endif

	    case '+':
	      buf[len++] = '+';
	    default:
	      buf[len++] = dev_name[i];
	      break;
	    }
	}
    }

  if (postfix)
    {
      extra = strlen (postfix);
      if (len + extra >= buf_size)
	goto filename_too_long;
      memcpy (buf + len, postfix, extra);
      len += extra;
    }
  if (len >= buf_size)
    goto filename_too_long;

  buf[len++] = '\0';
  return 0;

filename_too_long:
  gsg_error ("Filename too long.");
  errno = E2BIG;
  return -1;
}

static void
set_option (GSGDialog * dialog, int opt_num, void *val, SANE_Action action)
{
  SANE_Status status;
  SANE_Int info;
  char buf[256];

  status = sane_control_option (dialog->dev, opt_num, action, val, &info);
  if (status != SANE_STATUS_GOOD)
    {
      snprintf (buf, sizeof (buf), _("Failed to set value of option %s: %s."),
		sane_get_option_descriptor (dialog->dev, opt_num)->name,
		sane_strstatus (status));
      gsg_error (buf);
      return;
    }
  if (info & SANE_INFO_RELOAD_OPTIONS)
    {
      panel_rebuild (dialog);
      if (dialog->option_reload_callback)
	(*dialog->option_reload_callback) (dialog, dialog->option_reload_arg);
    }
  if ((info & SANE_INFO_RELOAD_PARAMS) && dialog->param_change_callback)
    (*dialog->param_change_callback) (dialog, dialog->param_change_arg);
}

void
gsg_pump_events (void)
{
  while (g_main_context_pending (NULL))
    g_main_context_iteration (NULL, FALSE);
}

/* Return the last toplevel window of the default display, or NULL if
   there is none.  The caller owns a reference to the returned window.  */
static GtkWindow *
gsg_current_toplevel (void)
{
  GListModel *toplevels = gtk_window_get_toplevels ();
  guint n_items = g_list_model_get_n_items (toplevels);
  GtkWindow *window;

  if (n_items == 0)
    return NULL;

  window = g_list_model_get_item (toplevels, n_items - 1);
  return window;
}

static void
gsg_message_done (GObject *source, GAsyncResult *result, gpointer data)
{
  GtkAlertDialog *alert = GTK_ALERT_DIALOG (source);
  GError *error = NULL;

  gtk_alert_dialog_choose_finish (alert, result, &error);
  if (error)
    g_error_free (error);

  g_object_unref (alert);

  gsg_message_dialog_active = 0;
}

void
gsg_message (const gchar * title, const gchar * message)
{
  GtkAlertDialog *alert;
  GtkWindow *parent;

  if (gsg_message_dialog_active)
    {
      fprintf (stderr, "%s: %s\n", title, message);
      return;
    }
  gsg_message_dialog_active = 1;

  alert = gtk_alert_dialog_new ("%s", title);
  gtk_alert_dialog_set_detail (alert, message);
  gtk_alert_dialog_set_modal (alert, TRUE);

  parent = gsg_current_toplevel ();
  gtk_alert_dialog_choose (alert, parent, NULL, gsg_message_done, NULL);
  if (parent)
    g_object_unref (parent);
}

void
gsg_error (const gchar * error)
{
  gsg_message ("Error", error);
}

void
gsg_warning (const gchar * warning)
{
  gsg_message ("Warning", warning);
}

typedef struct
{
  GSGFilenameFunc callback;
  void *arg;
}
GSGFilenameRequest;

static void
gsg_get_filename_done (GObject *source, GAsyncResult *result, gpointer data)
{
  GtkFileDialog *dialog = GTK_FILE_DIALOG (source);
  GSGFilenameRequest *request = data;
  GError *error = NULL;
  GFile *file;
  char *filename = NULL;
  char *path = NULL;

  file = gtk_file_dialog_save_finish (dialog, result, &error);
  if (file == NULL)
    {
      if (error)
        g_error_free (error);
      (*request->callback) (NULL, request->arg);
      goto out;
    }

  path = g_file_get_path (file);
  if (path == NULL)
    {
      /* Non-local file: not supported.  */
      (*request->callback) (NULL, request->arg);
      goto out;
    }

  /* Strip the current working directory prefix, matching the behaviour
     of the former synchronous implementation.  */
  {
    const char *cwd = g_get_current_dir ();
    size_t cwd_len = strlen (cwd);

    if (strncmp (path, cwd, cwd_len) == 0 && path[cwd_len] == '/')
      filename = g_strdup (path + cwd_len + 1);
    else
      filename = g_strdup (path);

    g_free ((gpointer) cwd);
  }

  (*request->callback) (filename, request->arg);

out:
  g_free (filename);
  g_free (path);
  g_clear_object (&file);
  g_object_unref (dialog);
  g_free (request);
}

void
gsg_get_filename (GtkWindow *parent, const char *title,
		  const char *initial_name,
		  GSGFilenameFunc callback, void *arg)
{
  GtkFileDialog *dialog;
  GSGFilenameRequest *request;

  dialog = gtk_file_dialog_new ();
  if (title)
    gtk_file_dialog_set_title (dialog, title);
  gtk_file_dialog_set_modal (dialog, TRUE);

  if (initial_name && initial_name[0])
    {
      char *dir = g_path_get_dirname (initial_name);
      char *base = g_path_get_basename (initial_name);

      if (strcmp (dir, ".") != 0)
        {
          GFile *folder = g_file_new_for_path (dir);

          gtk_file_dialog_set_initial_folder (dialog, folder);
          g_object_unref (folder);
        }
      gtk_file_dialog_set_initial_name (dialog, base);

      g_free (dir);
      g_free (base);
    }

  request = g_new0 (GSGFilenameRequest, 1);
  request->callback = callback;
  request->arg = arg;

  gtk_file_dialog_save (dialog, parent, NULL, gsg_get_filename_done, request);
}

static gint
autobutton_update (GtkWidget * widget, GSGDialogElement * elem)
{
  GSGDialog *dialog = elem->dialog;
  GtkWidget *scale;
  int opt_num = elem - dialog->element;
  const SANE_Option_Descriptor *opt;
  SANE_Status status;
  SANE_Word val;
  char buf[256];

  scale = g_object_get_data(G_OBJECT(widget), "scale");
  opt = sane_get_option_descriptor (dialog->dev, opt_num);
  if (gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (widget)))
    {
      set_option (dialog, opt_num, 0, SANE_ACTION_SET_AUTO);
      gtk_widget_set_sensitive(GTK_WIDGET (scale), FALSE);
    }
  else
    {
      gtk_widget_set_sensitive(GTK_WIDGET (scale), TRUE);
      status = sane_control_option (dialog->dev, opt_num,
				    SANE_ACTION_GET_VALUE, &val, 0);
      if (status != SANE_STATUS_GOOD)
	{
	  snprintf (buf, sizeof (buf),
		    _("Failed to obtain value of option %s: %s."),
		    opt->name, sane_strstatus (status));
	  gsg_error (buf);
	}
      set_option (dialog, opt_num, &val, SANE_ACTION_SET_VALUE);
    }
  g_signal_emit_by_name (G_OBJECT (elem->data), "value-changed");
  return FALSE;
}

static void
autobutton_new (GtkWidget * parent, GSGDialogElement * elem,
		GtkWidget * label)
{
  GtkWidget *button;

  button = gtk_check_button_new ();
  g_object_set_data(G_OBJECT(button), "scale", label);
  
  gtk_widget_set_size_request (button, 20, 20);
  g_signal_connect (G_OBJECT (button), "toggled",
		      G_CALLBACK (autobutton_update), elem);
  set_tooltip (button, _("Turns on automatic mode."));

  gsg_box_pack_end (parent, label, FALSE, FALSE, 0);
  gsg_box_pack_end (parent, button, FALSE, FALSE, 2);

}

static gint
button_update (GtkWidget * widget, GSGDialogElement * elem)
{
  GSGDialog *dialog = elem->dialog;
  int opt_num = elem - dialog->element;
  SANE_Word val = SANE_FALSE;

  if (gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (widget)))
    val = SANE_TRUE;
  set_option (dialog, opt_num, &val, SANE_ACTION_SET_VALUE);
  return FALSE;
}

static void
button_new (GtkWidget * parent, const char *name, SANE_Word val,
	    GSGDialogElement * elem, const char *desc,
	    gint is_settable)
{
  GtkWidget *button;

  button = gtk_check_button_new_with_label ((char *) name);
  gtk_check_button_set_active (GTK_CHECK_BUTTON (button), val);
  g_signal_connect (G_OBJECT (button), "toggled",
		      G_CALLBACK (button_update), elem);
  gsg_box_pack_start (parent, button, FALSE, TRUE, 0);
  if (!is_settable)
    gtk_widget_set_sensitive (GTK_WIDGET (button), FALSE);
  set_tooltip (button, desc);

  elem->widget = button;
}

static void
scale_update (GtkAdjustment * adj_data, GSGDialogElement * elem)
{
  const SANE_Option_Descriptor *opt;
  GSGDialog *dialog = elem->dialog;
  SANE_Word val, new_val;
  int opt_num;
  double d;
  SANE_Status status;

  DBG_INIT ();

  DBG (DBG_debug, "scale_update\n");


  opt_num = elem - dialog->element;
  opt = sane_get_option_descriptor (dialog->dev, opt_num);
  switch (opt->type)
    {
    case SANE_TYPE_INT:
      val = gtk_adjustment_get_value (adj_data) + 0.5;
      break;

    case SANE_TYPE_FIXED:
      d = gtk_adjustment_get_value (adj_data);
      if (opt->unit == SANE_UNIT_MM)
	d *= preferences.length_unit;
      val = SANE_FIX (d);
      break;

    default:
      fprintf (stderr, "scale_update: unknown type %d\n", opt->type);
      return;
    }
  set_option (dialog, opt_num, &val, SANE_ACTION_SET_VALUE);
  status =
    sane_control_option (dialog->dev, opt_num, SANE_ACTION_GET_VALUE,
			 &new_val, 0);
  if (status != SANE_STATUS_GOOD)
    {
      DBG (DBG_fatal, "scale_update: sane_control_option failed: %s\n",
	   sane_strstatus (status));
      return;
    }

  if (new_val != val)
    {
      val = new_val;
      goto value_changed;
    }
  return;			/* value didn't change */

value_changed:
  switch (opt->type)
    {
    case SANE_TYPE_INT:
      gtk_adjustment_set_value (adj_data, val);
      break;

    case SANE_TYPE_FIXED:
      d = SANE_UNFIX (val);
      if (opt->unit == SANE_UNIT_MM)
	d /= preferences.length_unit;
      gtk_adjustment_set_value (adj_data, d);
      break;

    default:
      break;
    }
  /* Let widget know that value changed _again_.  This must converge
     quickly---otherwise things would get very slow very quickly (as
     in "infinite recursion"): */
  g_signal_emit_by_name (G_OBJECT (adj_data), "value-changed", 0);
  return;
}

static void
scale_new (GtkWidget * parent, const char *name, gfloat val,
	   gfloat min, gfloat max, gfloat quant, int automatic,
	   GSGDialogElement * elem, const char *desc,
	   gint is_settable)
{
  GtkWidget *hbox, *label, *scale;

  hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 5);
  gtk_box_set_homogeneous (GTK_BOX (hbox), FALSE);
  
  gsg_box_pack_start (parent, hbox, FALSE, FALSE, 0);

  label = gtk_label_new ((char *) name);
  gsg_box_pack_start (hbox, label, FALSE, FALSE, 2);

  elem->data = gtk_adjustment_new (val, min, max, quant, 1.0, 0.0);
  scale = gtk_scale_new (GTK_ORIENTATION_HORIZONTAL, GTK_ADJUSTMENT(elem->data));
  /*
  scale = gtk_scale_new_with_range (GTK_ORIENTATION_HORIZONTAL, min, max, quant);
  elem->data = gtk_range_get_adjustment (GTK_RANGE (scale));
  */
  gtk_adjustment_set_value (GTK_ADJUSTMENT(elem->data), val);
  set_tooltip (scale, desc);
  gtk_widget_set_size_request (scale, 200, 0);

  if (automatic)
    autobutton_new (hbox, elem, scale);
  else
    gsg_box_pack_end (hbox, scale, FALSE, FALSE, 0);

  gtk_scale_set_value_pos (GTK_SCALE (scale), GTK_POS_TOP);
  gtk_scale_set_draw_value (GTK_SCALE (scale), TRUE);
  if (quant - (int) quant == 0.0)
    gtk_scale_set_digits (GTK_SCALE (scale), 0);
  else
    /* one place behind decimal point */
    gtk_scale_set_digits (GTK_SCALE (scale), 1);

  g_signal_connect (G_OBJECT (elem->data), "value-changed",
		    G_CALLBACK (scale_update), elem);

  if (!is_settable)
     gtk_widget_set_sensitive (GTK_WIDGET (hbox), FALSE);


  elem->widget = scale;
}

static void
push_button_callback (GtkWidget * widget, gpointer data)
{
  GSGDialogElement *elem = data;
  GSGDialog *dialog = elem->dialog;
  int opt_num;

  opt_num = elem - dialog->element;
  set_option (dialog, opt_num, 0, SANE_ACTION_SET_VALUE);
}

static int
option_menu_lookup (GSGMenuItem menu_items[], const char *string)
{
  int i;

  for (i = 0; strcmp (menu_items[i].label, string) != 0; ++i);
  return i;
}

static void
option_menu_callback (GtkWidget * widget, gpointer data)
{
  GSGDialogElement *elem = data;
  // GSGMenuItem *menu_item;
  const SANE_Option_Descriptor *opt;
  GSGDialog *dialog = elem->dialog;
  int opt_num;
  double dval;
  SANE_Word val;
  void *valp = &val;

  GtkStringObject *item =
    gtk_drop_down_get_selected_item (GTK_DROP_DOWN (widget));
  const gchar *label = item ? gtk_string_object_get_string (item) : NULL;

  if (label == NULL)
    return;

  opt_num = elem - dialog->element;
  opt = sane_get_option_descriptor (dialog->dev, opt_num);
  switch (opt->type)
    {
    case SANE_TYPE_INT:
      sscanf (label, "%d", &val);
      break;

    case SANE_TYPE_FIXED:
      sscanf (label, "%lg", &dval);
      val = SANE_FIX (dval);
      break;

    case SANE_TYPE_STRING:
      valp = (void *) label;
      break;

    default:
      fprintf (stderr, "option_menu_callback: unexpected type %d\n",
	       opt->type);
      break;
    }
  set_option (dialog, opt_num, valp, SANE_ACTION_SET_VALUE);
}

static void
option_menu_new (GtkWidget * parent, const char *name, char *str_list[],
                 const char *val, GSGDialogElement * elem,
                 const char *desc, gint is_settable)
{
  GtkWidget *hbox, *label, *option_menu;
  GSGMenuItem *menu_items;
  int i, num_items, selected = 0;

  hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 2);
  gtk_box_set_homogeneous (GTK_BOX (hbox), FALSE);
  gsg_box_pack_start (parent, hbox, FALSE, FALSE, 0);

  label = gtk_label_new ((char *) name);
  gsg_box_pack_start (hbox, label, FALSE, FALSE, 2);

  for (num_items = 0; str_list[num_items]; ++num_items);
  menu_items = malloc (num_items * sizeof (menu_items[0]));

  {
    GtkStringList *list = gtk_string_list_new (NULL);

    for (i = 0; i < num_items; ++i)
      {
        gtk_string_list_append (list, str_list[i]);

        menu_items[i].label = str_list[i];
        menu_items[i].elem = elem;
        menu_items[i].index = i;
        if (val && !strcmp(str_list[i], val))
          selected = i;
      }

    /* gtk_drop_down_new() takes ownership of the model.  */
    option_menu = gtk_drop_down_new (G_LIST_MODEL (list), NULL);
  }
  gsg_box_pack_end (hbox, option_menu, FALSE, FALSE, 2);
  gtk_drop_down_set_selected (GTK_DROP_DOWN (option_menu), selected);
  set_tooltip (option_menu, desc);
  if (!is_settable)
        gtk_widget_set_sensitive (GTK_WIDGET (hbox), FALSE);

  g_signal_connect(option_menu, "notify::selected",
                   G_CALLBACK(option_menu_callback), elem);

  elem->widget = option_menu;
  elem->menu_size = num_items;
  elem->menu = menu_items;
}

static void
text_entry_callback (GtkWidget * w, gpointer data)
{
  GSGDialogElement *elem = data;
  const SANE_Option_Descriptor *opt;
  GSGDialog *dialog = elem->dialog;
  const gchar *text;
  int opt_num;
  char *buf;

  opt_num = elem - dialog->element;
  opt = sane_get_option_descriptor (dialog->dev, opt_num);

  buf = alloca (opt->size);
  buf[0] = '\0';

  text = gtk_editable_get_text (GTK_EDITABLE (elem->widget));
  if (text)
    strncpy (buf, text, opt->size);
  buf[opt->size - 1] = '\0';

  set_option (dialog, opt_num, buf, SANE_ACTION_SET_VALUE);

  if (strcmp (buf, text) != 0)
    /* the backend modified the option value; update widget: */
    gtk_editable_set_text (GTK_EDITABLE (elem->widget), buf);
}

static void
text_entry_new (GtkWidget * parent, const char *name, const char *val,
		GSGDialogElement * elem,
		const char *desc, gint is_settable)
{
  GtkWidget *hbox, *text, *label;

  hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 2);
  gtk_box_set_homogeneous (GTK_BOX (hbox), FALSE);
  gsg_box_pack_start (parent, hbox, FALSE, FALSE, 0);

  label = gtk_label_new ((char *) name);
  gsg_box_pack_start (hbox, label, FALSE, FALSE, 2);

  text = gtk_entry_new ();
  gtk_editable_set_text (GTK_EDITABLE (text), (char *) val);
  gsg_box_pack_start (hbox, text, FALSE, TRUE, 0);
  g_signal_connect (G_OBJECT (text), "changed",
		                        G_CALLBACK (text_entry_callback), elem);
  set_tooltip (text, desc);

  if (!is_settable)
    gtk_widget_set_sensitive (GTK_WIDGET (hbox), FALSE);

  elem->widget = text;
}

static GtkWidget *
group_new (GtkWidget * parent, const char *title)
{
  GtkWidget *frame, *vbox;

  frame = gtk_frame_new ((char *) title);
  gtk_widget_set_margin_top (frame, 4);
  gtk_widget_set_margin_bottom (frame, 4);
  gtk_widget_set_margin_start (frame, 4);
  gtk_widget_set_margin_end (frame, 4);

  gsg_box_pack_start (parent, frame, FALSE, FALSE, 0);

  vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 4);
  gtk_box_set_homogeneous (GTK_BOX (vbox), FALSE);
  
  gtk_frame_set_child (GTK_FRAME (frame), vbox);
  return vbox;
}

static GtkWidget *
curve_new (GSGDialog * dialog, int optnum)
{
  const SANE_Option_Descriptor *opt;
  gfloat fmin, fmax, val, *vector;
  SANE_Word *optval, min, max;
  GtkWidget *curve, *gamma;
  SANE_Status status;
  SANE_Handle dev;
  int i, optlen;

  gamma = gtk_sane_gamma_curve_new ();
  curve = GTK_SANE_GAMMA_CURVE (gamma)->curve;
  gtk_sane_curve_set_color_background_rgba (curve, 0.8, 0.8, 0.8, 0.5);
  gtk_sane_curve_set_color_grid_rgba (curve, 0.0, 0.0, 0.0, 0.5);
  gtk_sane_curve_set_color_curve_rgba (curve, 1.0, 1.0, 1.0, 1.0);
  gtk_sane_curve_set_color_cpoint_rgba (curve, 0.8, 0.3, 0.3, 1.0);

  gtk_sane_curve_set_grid_size (curve, GTK_SANE_CURVE_GRID_SMALL);
  // gtk_sane_curve_set_range (da, 0, WINDOW_WIDTH, 0, WINDOW_HEIGHT);
  dev = dialog->dev;

  opt = sane_get_option_descriptor (dev, optnum);
  optlen = opt->size / sizeof (SANE_Word);
  vector = alloca (optlen * (sizeof (vector[0]) + sizeof (optval[0])));
  optval = (SANE_Word *) (vector + optlen);

  min = max = 0;
  switch (opt->constraint_type)
    {
    case SANE_CONSTRAINT_RANGE:
      min = opt->constraint.range->min;
      max = opt->constraint.range->max;
      break;

    case SANE_CONSTRAINT_WORD_LIST:
      if (opt->constraint.word_list[0] > 1)
	{
	  min = max = opt->constraint.word_list[1];
	  for (i = 2; i < opt->constraint.word_list[0]; ++i)
	    {
	      if (opt->constraint.word_list[i] < min)
		min = opt->constraint.word_list[i];
	      if (opt->constraint.word_list[i] > max)
		max = opt->constraint.word_list[i];
	    }
	}
      break;

    default:
      break;
    }
  if (min == max)
    {
      fprintf (stderr,
	       "curve_new: warning: option `%s' has no value constraint\n",
	       opt->name);
      fmin = 0;
      fmax = 255;
    }
  else if (opt->type == SANE_TYPE_FIXED)
    {
      fmin = SANE_UNFIX (min);
      fmax = SANE_UNFIX (max);
    }
  else
    {
      fmin = min;
      fmax = max;
    }
  // gtk_widget_set_size_request (curve, optlen-1, fmax);
  gtk_widget_set_size_request (curve, 200, 200);
  gtk_sane_curve_set_range (GTK_WIDGET (curve), 0, optlen - 1, fmin, fmax);
  // gtk_sane_curve_set_range (da, 0, WINDOW_WIDTH, 0, WINDOW_HEIGHT);

  status = sane_control_option (dev, optnum, SANE_ACTION_GET_VALUE,
				optval, 0);
  if (status == SANE_STATUS_GOOD)
    {
      for (i = 0; i < optlen; ++i)
	{
	  if (opt->type == SANE_TYPE_FIXED)
	    val = SANE_UNFIX (optval[i]);
	  else
	    val = optval[i];
	  vector[i] = val;
	}
      gtk_sane_curve_set_vector (GTK_WIDGET (curve), optlen, vector);
    }
  else
    gtk_widget_set_sensitive (gamma, FALSE);

  return gamma;
}

static void
vector_new (GSGDialog * dialog, GtkWidget * vbox, int num_vopts, int *vopts)
{
  GtkWidget *notebook, *label, *curve = NULL;
  const SANE_Option_Descriptor *opt;
  int i;

  notebook = gtk_notebook_new ();
  gsg_box_pack_start (vbox, notebook, TRUE, TRUE, 0);

  for (i = 0; i < num_vopts; ++i)
    {
      opt = sane_get_option_descriptor (dialog->dev, vopts[i]);

      label = gtk_label_new ((char *) opt->title);
      vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
      gtk_box_set_homogeneous (GTK_BOX (vbox), FALSE);
      gtk_notebook_append_page (GTK_NOTEBOOK (notebook), vbox, label);

      curve = curve_new (dialog, vopts[i]);
      if (curve)
          gsg_box_pack_start (vbox, curve, TRUE, TRUE, 0);

      dialog->element[vopts[i]].widget = curve;
    }
}

static void
panel_destroy (GSGDialog * dialog)
{
  const SANE_Option_Descriptor *opt;
  GSGDialogElement *elem;
  int i, j;

  gtk_widget_unparent (dialog->main_hbox);
  dialog->main_hbox = NULL;

  /* free the menu labels of integer/fix-point word-lists: */
  for (i = 0; i < dialog->num_elements; ++i)
    {
      if (dialog->element[i].menu)
	{
	  opt = sane_get_option_descriptor (dialog->dev, i);
	  elem = dialog->element + i;
	  if (opt->type != SANE_TYPE_STRING)
	    for (j = 0; j < elem->menu_size; ++j)
	      if (elem->menu[j].label)
		{
		  free (elem->menu[j].label);
		  elem->menu[j].label = 0;
		}
	  free (elem->menu);
	  elem->menu = 0;
	}
    }
  memset (dialog->element, 0,
	  dialog->num_elements * sizeof (dialog->element[0]));
}

static void
panel_build (GSGDialog * dialog)
{
  GtkWidget *main_hbox, *standard_vbox, *advanced_vbox, *option_vbox;
  GtkWidget *parent, *vbox, *button, *label;
  const SANE_Option_Descriptor *opt;
  SANE_Handle dev = dialog->dev;
  double dval, dmin, dmax, dquant;
  char *buf, str[16], title[256] = { 0 };
  GSGDialogElement *elem;
  SANE_Word quant, val;
  SANE_Status status;
  SANE_Int num_words;
  char **str_list;
  int i, j;
  int num_vector_opts = 0, *vector_opts;
  SANE_Bool val_in_list;

  main_hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 2);
  gtk_box_set_homogeneous (GTK_BOX (main_hbox), FALSE);

  if (dialog->twocolumn)
    {
      option_vbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 2); /* two column display */
    }
  else
    {
      option_vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2); /* one column display */
    }
  gtk_box_set_homogeneous (GTK_BOX (option_vbox), FALSE);

  gsg_box_pack_start (main_hbox, option_vbox, FALSE, FALSE, 0);

  /* standard options vbox */

  standard_vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2); /* one column display */
  gtk_box_set_homogeneous (GTK_BOX (standard_vbox), FALSE);
  gsg_box_pack_start (option_vbox, standard_vbox, FALSE, FALSE, 0);

  /* advanced options page */

  advanced_vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  gtk_box_set_homogeneous (GTK_BOX (advanced_vbox), FALSE);
  gsg_box_pack_start (option_vbox, advanced_vbox, TRUE, TRUE, 0);

  gsg_set_tooltips (preferences.tooltips_enabled);

  gtk_box_append (GTK_BOX (dialog->window), main_hbox);
  dialog->main_hbox = main_hbox;
  dialog->advanced_vbox = advanced_vbox;

  /* reset well-known options: */
  dialog->well_known.preview = -1;
  dialog->well_known.dpi = -1;
  dialog->well_known.coord[GSG_TL_X] = -1;
  dialog->well_known.coord[GSG_TL_Y] = -1;
  dialog->well_known.coord[GSG_BR_X] = -1;
  dialog->well_known.coord[GSG_BR_Y] = -1;

  vector_opts = alloca (dialog->num_elements * sizeof (int));

  parent = standard_vbox;
  for (i = 1; i < dialog->num_elements; ++i)
    {
      opt = sane_get_option_descriptor (dev, i);
      if (!SANE_OPTION_IS_ACTIVE (opt->cap))
	continue;
      /* pick up well-known options as we go: */
      if (opt->name)
	{
	  if (strcmp (opt->name, SANE_NAME_PREVIEW) == 0
	      && opt->type == SANE_TYPE_BOOL)
	    {
	      dialog->well_known.preview = i;
	      continue;
	    }
	  else if (strcmp (opt->name, SANE_NAME_SCAN_RESOLUTION) == 0
		   && opt->unit == SANE_UNIT_DPI
		   && (opt->type == SANE_TYPE_INT
		       || opt->type == SANE_TYPE_FIXED))
	    dialog->well_known.dpi = i;
	  else if (strcmp (opt->name, SANE_NAME_SCAN_TL_X) == 0)
	    dialog->well_known.coord[GSG_TL_X] = i;
	  else if (strcmp (opt->name, SANE_NAME_SCAN_TL_Y) == 0)
	    dialog->well_known.coord[GSG_TL_Y] = i;
	  else if (strcmp (opt->name, SANE_NAME_SCAN_BR_X) == 0)
	    dialog->well_known.coord[GSG_BR_X] = i;
	  else if (strcmp (opt->name, SANE_NAME_SCAN_BR_Y) == 0)
	    dialog->well_known.coord[GSG_BR_Y] = i;
	}

      elem = dialog->element + i;
      elem->dialog = dialog;

      if (opt->unit == SANE_UNIT_NONE)
	snprintf (title, sizeof (title), "%s", S_(opt->title));
      else
	snprintf (title, sizeof (title),
		  "%s [%s]", S_(opt->title), unit_string (opt->unit));

      switch (opt->type)
	{
	case SANE_TYPE_GROUP:
	  /* group a set of options */
	  vbox = standard_vbox;
	  if (opt->cap & SANE_CAP_ADVANCED)
	    vbox = advanced_vbox;
	  parent = group_new (vbox, title);
	  elem->widget = parent;
	  break;

	case SANE_TYPE_BOOL:
	  if ((opt->cap & SANE_CAP_ADVANCED) && !dialog->advanced)
	    break;
	  if (!(opt->cap & SANE_CAP_SOFT_DETECT))
	    break;
	  assert (opt->size == sizeof (SANE_Word));
	  status = sane_control_option (dialog->dev, i, SANE_ACTION_GET_VALUE,
					&val, 0);
	  if (status != SANE_STATUS_GOOD)
	    goto get_value_failed;

	  button_new (parent, title, val, elem, S_(opt->desc),
		      SANE_OPTION_IS_SETTABLE (opt->cap));
	  break;

	case SANE_TYPE_INT:
	  if ((opt->cap & SANE_CAP_ADVANCED) && !dialog->advanced)
	    break;
	  if (!(opt->cap & SANE_CAP_SOFT_DETECT))
	    break;
	  if (opt->size != sizeof (SANE_Word))
	    {
	      vector_opts[num_vector_opts++] = i;
	      break;
	    }
	  status = sane_control_option (dialog->dev, i, SANE_ACTION_GET_VALUE,
					&val, 0);
	  if (status != SANE_STATUS_GOOD)
	    goto get_value_failed;

	  switch (opt->constraint_type)
	    {
	    case SANE_CONSTRAINT_RANGE:
	      /* use a scale */
	      quant = opt->constraint.range->quant;
	      if (quant == 0)
		quant = 1;
	      scale_new (parent, title, val,
			 opt->constraint.range->min,
			 opt->constraint.range->max, quant,
			 (opt->cap & SANE_CAP_AUTOMATIC), elem,
			 S_(opt->desc),
			 SANE_OPTION_IS_SETTABLE (opt->cap));
	      break;

	    case SANE_CONSTRAINT_WORD_LIST:
	      /* use a "list-selection" widget */
	      num_words = opt->constraint.word_list[0];
	      if (num_words == 0)
		{
		  fprintf (stderr, "panel_build: empty word list!\n");
		  break;
		}
	      val_in_list = SANE_FALSE;
	      str_list = malloc ((num_words + 1) * sizeof (str_list[0]));
	      for (j = 0; j < num_words; ++j)
		{
		  if (opt->constraint.word_list[j + 1] == val)
		    val_in_list = SANE_TRUE;
		  sprintf (str, "%d", opt->constraint.word_list[j + 1]);
		  str_list[j] = strdup (str);
		}
	      str_list[j] = 0;
	      if (!val_in_list)
		val = opt->constraint.word_list[1];
	      sprintf (str, "%d", val);
	      option_menu_new (parent, title, str_list, str, elem,
			       S_(opt->desc),
			       SANE_OPTION_IS_SETTABLE (opt->cap));
	      free (str_list);
	      break;

	    case SANE_CONSTRAINT_NONE:
	      /* having no constraint for an int is strange but allowed
	         by the SANE standard so we just ignore such options here */
	      break;

	    default:
	      fprintf (stderr, "panel_build: unknown constraint %d!\n",
		       opt->constraint_type);
	      break;
	    }
	  break;

	case SANE_TYPE_FIXED:
	  if ((opt->cap & SANE_CAP_ADVANCED) && !dialog->advanced)
	    break;
	  if (!(opt->cap & SANE_CAP_SOFT_DETECT))
	    break;
	  if (opt->size != sizeof (SANE_Word))
	    {
	      vector_opts[num_vector_opts++] = i;
	      break;
	    }
	  status = sane_control_option (dialog->dev, i, SANE_ACTION_GET_VALUE,
					&val, 0);
	  if (status != SANE_STATUS_GOOD)
	    goto get_value_failed;

	  switch (opt->constraint_type)
	    {
	    case SANE_CONSTRAINT_RANGE:
	      /* use a scale */
	      quant = opt->constraint.range->quant;
	      if (quant == 0)
		quant = 1;
	      dval = SANE_UNFIX (val);
	      dmin = SANE_UNFIX (opt->constraint.range->min);
	      dmax = SANE_UNFIX (opt->constraint.range->max);
	      dquant = SANE_UNFIX (quant);
	      if (opt->unit == SANE_UNIT_MM)
		{
		  dval /= preferences.length_unit;
		  dmin /= preferences.length_unit;
		  dmax /= preferences.length_unit;
		  dquant /= preferences.length_unit;
		}
	      scale_new (parent, title, dval, dmin, dmax, dquant,
			 (opt->cap & SANE_CAP_AUTOMATIC), elem,
			 S_(opt->desc),
			 SANE_OPTION_IS_SETTABLE (opt->cap));
	      break;

	    case SANE_CONSTRAINT_WORD_LIST:
	      /* use a "list-selection" widget */
	      num_words = opt->constraint.word_list[0];
	      str_list = malloc ((num_words + 1) * sizeof (str_list[0]));
	      for (j = 0; j < num_words; ++j)
		{
		  sprintf (str, "%g",
			   SANE_UNFIX (opt->constraint.word_list[j + 1]));
		  str_list[j] = strdup (str);
		}
	      str_list[j] = 0;
	      sprintf (str, "%g", SANE_UNFIX (val));
	      option_menu_new (parent, title, str_list, str, elem,
			       S_(opt->desc),
			       SANE_OPTION_IS_SETTABLE (opt->cap));
	      free (str_list);
	      break;

	    case SANE_CONSTRAINT_NONE:
	      /* having no constraint for a fixed is strange but allowed
	         by the SANE standard so we just ignore such options here */
	      break;

	    default:
	      fprintf (stderr, "panel_build: unknown constraint %d!\n",
		       opt->constraint_type);
	      break;
	    }
	  break;

	case SANE_TYPE_STRING:
	  if ((opt->cap & SANE_CAP_ADVANCED) && !dialog->advanced)
	    break;
	  if (!(opt->cap & SANE_CAP_SOFT_DETECT))
	    break;
	  buf = malloc (opt->size);
	  status = sane_control_option (dialog->dev, i, SANE_ACTION_GET_VALUE,
					buf, 0);
	  if (status != SANE_STATUS_GOOD)
	    {
	      free (buf);
	      goto get_value_failed;
	    }

	  switch (opt->constraint_type)
	    {
	    case SANE_CONSTRAINT_STRING_LIST:
	      /* use a "list-selection" widget */
	      option_menu_new (parent, title,
			       (char **) opt->constraint.string_list, buf,
			       elem, S_(opt->desc),
			       SANE_OPTION_IS_SETTABLE (opt->cap));
	      break;

	    case SANE_CONSTRAINT_NONE:
	      text_entry_new (parent, title, buf, elem,
			      S_(opt->desc),
			      SANE_OPTION_IS_SETTABLE (opt->cap));
	      break;

	    default:
	      fprintf (stderr, "panel_build: unknown constraint %d!\n",
		       opt->constraint_type);
	      break;
	    }
	  free (buf);
	  break;

	case SANE_TYPE_BUTTON:
	  if ((opt->cap & SANE_CAP_ADVANCED) && !dialog->advanced)
	    break;
	  button = gtk_button_new ();
	  g_signal_connect (G_OBJECT (button),
                            "clicked",
			    G_CALLBACK (push_button_callback),
                             elem);
	  set_tooltip (button, S_(opt->desc));

	  label = gtk_label_new (title);
	  gtk_button_set_child (GTK_BUTTON (button), label);

	  gsg_box_pack_start (parent, button, FALSE, TRUE, 0);


	  elem->widget = button;
	  break;

	default:
	  fprintf (stderr, "panel_build: Unknown type %d\n", opt->type);
	  break;
	}
      continue;

    get_value_failed:
      {
	char msg[256];

	sprintf (msg, "Failed to obtain value of option %s: %s.",
		 opt->name, sane_strstatus (status));
	gsg_error (msg);
      }
    }

  /* now add in vector editor, if necessary: */

  if (num_vector_opts)
    vector_new (dialog, main_hbox, num_vector_opts, vector_opts);

  gtk_widget_set_visible (dialog->advanced_vbox, dialog->advanced);
}

/* When an setting an option changes the dialog, everything may
   change: the option titles, the activity-status of the option, its
   constraints or what not.  Thus, rather than trying to be clever in
   detecting what exactly changed, we use a brute-force method of
   rebuilding the entire dialog.  */
static void
panel_rebuild (GSGDialog * dialog)
{
  panel_destroy (dialog);
  panel_build (dialog);
}

GSGDialog *
gsg_create_dialog (GtkWidget * window, const char *device_name,
		   GSGCallback option_reload_callback,
		   void *option_reload_arg, GSGCallback param_change_callback,
		   void *param_change_arg)
{
  SANE_Int num_elements;
  GSGDialog *dialog;
  SANE_Status status;
  SANE_Handle dev;
  char buf[256];

  status = sane_open (device_name, &dev);
  if (status != SANE_STATUS_GOOD)
    {
      sprintf (buf, _("Failed to open device `%s': %s."),
	       device_name, sane_strstatus (status));
      gsg_error (buf);
      return 0;
    }

  if (sane_control_option (dev, 0, SANE_ACTION_GET_VALUE, &num_elements, 0)
      != SANE_STATUS_GOOD)
    {
      gsg_error (_("Error obtaining option count."));
      sane_close (dev);
      return 0;
    }

  dialog = malloc (sizeof (*dialog));
  memset (dialog, 0, sizeof (*dialog));

  dialog->window = window;
  dialog->dev = dev;
  dialog->dev_name = g_strdup (device_name);
  dialog->num_elements = num_elements;
  dialog->option_reload_callback = option_reload_callback;
  dialog->option_reload_arg = option_reload_arg;
  dialog->param_change_callback = param_change_callback;
  dialog->param_change_arg = param_change_arg;
  dialog->advanced = preferences.advanced;
  dialog->twocolumn = preferences.twocolumn_enabled;

  dialog->element = malloc (num_elements * sizeof (dialog->element[0]));
  memset (dialog->element, 0, num_elements * sizeof (dialog->element[0]));

  panel_build (dialog);
  return dialog;
}

void
gsg_refresh_dialog (GSGDialog * dialog)
{
  if (!dialog)
    return;

  panel_rebuild (dialog);
  if (dialog->param_change_callback)
    (*dialog->param_change_callback) (dialog, dialog->param_change_arg);
}

void
gsg_update_scan_window (GSGDialog * dialog)
{
  const SANE_Option_Descriptor *opt;
  double old_val, new_val;
  GSGDialogElement *elem;
  SANE_Status status;
  SANE_Word word;
  int i, optnum;
  char str[64];

  for (i = 0; i < 4; ++i)
    if (dialog->well_known.coord[i] > 0)
      {
	optnum = dialog->well_known.coord[i];
	elem = dialog->element + optnum;
	opt = sane_get_option_descriptor (dialog->dev, optnum);

	status = sane_control_option (dialog->dev, optnum,
				      SANE_ACTION_GET_VALUE, &word, 0);
	if (status != SANE_STATUS_GOOD)
	  continue;		/* sliently ignore errors */

	switch (opt->constraint_type)
	  {
	  case SANE_CONSTRAINT_RANGE:
	    if (opt->type == SANE_TYPE_INT)
	      {
		old_val = gtk_adjustment_get_value (elem->data);
		new_val = word;
		gtk_adjustment_set_value (elem->data, new_val);
	      }
	    else
	      {
		old_val = gtk_adjustment_get_value (elem->data);
		new_val = word;
		new_val = SANE_UNFIX (word);
		if (opt->unit == SANE_UNIT_MM)
		  new_val /= preferences.length_unit;
		gtk_adjustment_set_value (elem->data, new_val);
	      }
	    if (old_val != new_val)
	      g_signal_emit_by_name (G_OBJECT (elem->data),
				       "value-changed");
	    break;

	  case SANE_CONSTRAINT_WORD_LIST:
	    if (opt->type == SANE_TYPE_INT)
	      sprintf (str, "%d", word);
	    else
	      sprintf (str, "%g", SANE_UNFIX (word));
	    /* XXX maybe we should call this only when the value changes... */
            gtk_drop_down_set_selected (GTK_DROP_DOWN (elem->widget),
                                        option_menu_lookup (elem->menu,
	     						    str));
	    break;

	  default:
	    break;
	  }
      }
}

/* Ensure sure the device has up-to-date option values.  Except for
   vectors, all option values are kept current.  Vectors are
   downloaded into the device during this call.  */
void
gsg_sync (GSGDialog * dialog)
{
  const SANE_Option_Descriptor *opt;
  gfloat val, *vector;
  SANE_Word *optval;
  int i, j, optlen;
  GtkWidget *curve;

  if (!dialog)
    return;

  for (i = 1; i < dialog->num_elements; ++i)
    {
      opt = sane_get_option_descriptor (dialog->dev, i);
      if (!SANE_OPTION_IS_ACTIVE (opt->cap))
	continue;

      if (opt->type != SANE_TYPE_INT && opt->type != SANE_TYPE_FIXED)
	continue;

      if (opt->size == sizeof (SANE_Word))
	continue;


      // If curves is hidden (advanced option perhaps) then nothing to do.
      if (!dialog->element[i].widget)
	continue;

      // ok, we're dealing with an active vector

      optlen = opt->size / sizeof (SANE_Word);
      optval = alloca (optlen * sizeof (optval[0]));
      vector = alloca (optlen * sizeof (vector[0]));

      curve = GTK_SANE_GAMMA_CURVE (dialog->element[i].widget)->curve;
      gtk_sane_curve_get_vector (GTK_WIDGET (curve), optlen, vector);
      for (j = 0; j < optlen; ++j)
	{
	  val = vector[j];
	  if (opt->type == SANE_TYPE_FIXED)
	    optval[j] = SANE_FIX (val);
	  else
	    optval[j] = val + 0.5;
	}

      set_option (dialog, i, optval, SANE_ACTION_SET_VALUE);
    }
}

void
gsg_set_advanced (GSGDialog * dialog, int advanced)
{
  /* xcam offers its Preferences menu before a device (and therefore the
     option panel) exists; remember the preference and wait for the panel.  */
  if (!dialog)
    return;

  dialog->advanced = advanced;
  panel_rebuild (dialog);
}


static GtkCssProvider *css_prov = NULL;

void
gsg_set_tooltips (int enable)
{
  const gchar *style = enable ? "tooltip {opacity:1;}" : "tooltip {opacity:0;}";
  GdkDisplay *display = gdk_display_get_default ();

  if (display == NULL)
    return;

  if (css_prov)
    {
      gtk_style_context_remove_provider_for_display (display,
                                                     GTK_STYLE_PROVIDER (css_prov));
      g_object_unref (css_prov);
      css_prov = NULL;
    }

  css_prov = gtk_css_provider_new ();
  gtk_css_provider_load_from_string (css_prov, style);
  gtk_style_context_add_provider_for_display (display,
                                              GTK_STYLE_PROVIDER (css_prov),
                                              GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
}

void
gsg_set_twocolumn (GSGDialog * dialog, int twocolumn)
{
  if (!dialog)
    return;

  dialog->twocolumn = twocolumn;
  panel_rebuild (dialog);
}

void
gsg_set_sensitivity (GSGDialog * dialog, int sensitive)
{
  const SANE_Option_Descriptor *opt;
  int i;

  /* xcam exposes its action row before a device is selected.  */
  if (!dialog)
    return;

  for (i = 0; i < dialog->num_elements; ++i)
    {
      opt = sane_get_option_descriptor (dialog->dev, i);

      if (!SANE_OPTION_IS_ACTIVE (opt->cap)
	  || opt->type == SANE_TYPE_GROUP || !dialog->element[i].widget)
	continue;
      gtk_widget_set_sensitive (dialog->element[i].widget, sensitive);
    }
}

void
gsg_destroy_dialog (GSGDialog * dialog)
{
  SANE_Handle dev = dialog->dev;

  panel_destroy (dialog);
  free ((void *) dialog->dev_name);
  free (dialog->element);
  free (dialog);

  sane_close (dev);
}
