/* -*- mode: C; c-file-style: "gnu"; indent-tabs-mode: nil; -*- */

/*
 * Copyright (C) 2001 Havoc Pennington
 * Copyright (C) 2002 Red Hat, Inc.
 * Copyright (C) 2005 Elijah Newren
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License as
 * published by the Free Software Foundation; either version 2 of the
 * License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, see <http://www.gnu.org/licenses/>.
 */

#include <config.h>
#include "select-image.h"
#include <gio/gio.h>
#include <stdlib.h>

#define PADDING 5
#define MIN_TILE_WIDTH 140
#define MAX_LABEL_CHARS 30
#define SELECTION_WIDTH 3.0
#define CORNER_RADIUS 7.0

struct _MetaSelectImagePrivate
{
  gboolean selected;
  GtkWidget *content;
  GtkWidget *image;
  GtkWidget *label;
};

G_DEFINE_TYPE_WITH_PRIVATE (MetaSelectImage, meta_select_image, GTK_TYPE_BOX);

static void
rounded_rectangle (cairo_t *cr,
                   double   x,
                   double   y,
                   double   width,
                   double   height,
                   double   radius)
{
  if (radius > width / 2.0)
    radius = width / 2.0;
  if (radius > height / 2.0)
    radius = height / 2.0;

  cairo_new_sub_path (cr);
  cairo_arc (cr, x + width - radius, y + radius, radius,
             -G_PI_2, 0);
  cairo_arc (cr, x + width - radius, y + height - radius, radius,
             0, G_PI_2);
  cairo_arc (cr, x + radius, y + height - radius, radius,
             G_PI_2, G_PI);
  cairo_arc (cr, x + radius, y + radius, radius,
             G_PI, 3 * G_PI_2);
  cairo_close_path (cr);
}

static gboolean
meta_select_image_draw (GtkWidget *widget,
                        cairo_t   *cr)
{
  MetaSelectImage *image;
  gboolean handled;

  image = META_SELECT_IMAGE (widget);

  handled = GTK_WIDGET_CLASS (meta_select_image_parent_class)->draw (widget, cr);

  if (image->priv->selected)
    {
      GtkAllocation allocation;
      GtkStyleContext *context;
      GdkRGBA color;
      double x, y, w, h;

      gtk_widget_get_allocation (widget, &allocation);

      x = SELECTION_WIDTH / 2.0;
      y = SELECTION_WIDTH / 2.0;
      w = allocation.width - SELECTION_WIDTH;
      h = allocation.height - SELECTION_WIDTH;

      if (w <= 0 || h <= 0)
        return handled;

      context = gtk_widget_get_style_context (widget);

      gtk_style_context_set_state (context, gtk_widget_get_state_flags (widget));
      gtk_style_context_lookup_color (context, "color", &color);

      cairo_set_line_width (cr, SELECTION_WIDTH);
      cairo_set_source_rgb (cr, color.red, color.green, color.blue);

      rounded_rectangle (cr, x, y, w, h, CORNER_RADIUS);
      cairo_stroke (cr);
    }

  return handled;
}

static int
get_tile_width (void)
{
  static int tile_width = 0;

  if (tile_width <= 0)
    {
      const char *env;

      env = g_getenv ("METACITY_TAB_POPUP_TILE_WIDTH");
      if (env != NULL && *env != '\0')
        {
          char *end;
          long value;

          value = strtol (env, &end, 10);
          if (*end == '\0' && value > 0 && value <= G_MAXINT)
            tile_width = (int) value;
        }

      if (tile_width <= 0)
        tile_width = MIN_TILE_WIDTH;
    }

  return tile_width;
}

static void
meta_select_image_get_preferred_width (GtkWidget *widget,
                                       gint      *minimum_width,
                                       gint      *natural_width)
{
  int tile_width;

  GTK_WIDGET_CLASS (meta_select_image_parent_class)->get_preferred_width (widget,
                                                                          minimum_width,
                                                                          natural_width);

  tile_width = get_tile_width ();

  *minimum_width = MAX (*minimum_width, tile_width);
  *natural_width = MAX (*natural_width, tile_width);
}

static gboolean
get_env_font_size (const char *name,
                   int        *size)
{
  const char *env;
  char *end;
  long value;

  env = g_getenv (name);
  if (env == NULL || *env == '\0')
    return FALSE;

  value = strtol (env, &end, 10);
  if (*end != '\0' || value <= 0 || value > G_MAXINT)
    return FALSE;

  *size = (int) value;
  return TRUE;
}

static PangoAttrList *
get_app_name_attributes (void)
{
  static PangoAttrList *attributes = NULL;

  if (attributes == NULL)
    {
      GSettings *settings;
      gchar *font_name;
      PangoFontDescription *font_description;
      int font_size;

      attributes = pango_attr_list_new ();

      settings = g_settings_new ("org.gnome.desktop.interface");
      font_name = g_settings_get_string (settings, "font-name");

      font_description = NULL;
      if (font_name != NULL && *font_name != '\0')
        font_description = pango_font_description_from_string (font_name);

      if (get_env_font_size ("METACITY_TAB_POPUP_APP_NAME_FONT_SIZE",
                             &font_size))
        {
          const char *family;
          gchar *desc;

          family = font_description != NULL
            ? pango_font_description_get_family (font_description)
            : NULL;

          desc = g_strdup_printf ("%s %d", family != NULL ? family : "Sans",
                                  font_size);

          pango_font_description_free (font_description);
          font_description = pango_font_description_from_string (desc);
          g_free (desc);
        }

      if (font_description != NULL)
        {
          pango_attr_list_insert (attributes,
                                  pango_attr_font_desc_new (font_description));
          pango_font_description_free (font_description);
        }

      g_free (font_name);
      g_object_unref (settings);
    }

  return attributes;
}

static void
meta_select_image_init (MetaSelectImage *image)
{
  image->priv = meta_select_image_get_instance_private (image);

  gtk_orientable_set_orientation (GTK_ORIENTABLE (image),
                                  GTK_ORIENTATION_VERTICAL);
  gtk_box_set_spacing (GTK_BOX (image), 2);

  image->priv->content = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2);
  gtk_widget_set_margin_start (image->priv->content, PADDING);
  gtk_widget_set_margin_end (image->priv->content, PADDING);
  gtk_widget_set_margin_top (image->priv->content, PADDING);
  gtk_widget_set_margin_bottom (image->priv->content, PADDING);
  gtk_box_pack_start (GTK_BOX (image), image->priv->content, TRUE, TRUE, 0);

  image->priv->image = gtk_image_new ();
  gtk_widget_set_halign (image->priv->image, GTK_ALIGN_CENTER);
  gtk_box_pack_start (GTK_BOX (image->priv->content),
                      image->priv->image, TRUE, TRUE, 0);

  image->priv->label = gtk_label_new (NULL);
  gtk_label_set_attributes (GTK_LABEL (image->priv->label),
                            get_app_name_attributes ());
  gtk_label_set_ellipsize (GTK_LABEL (image->priv->label), PANGO_ELLIPSIZE_END);
  gtk_label_set_max_width_chars (GTK_LABEL (image->priv->label), MAX_LABEL_CHARS);
  gtk_label_set_lines (GTK_LABEL (image->priv->label), 1);
  gtk_label_set_xalign (GTK_LABEL (image->priv->label), 0.5);
  gtk_widget_set_halign (image->priv->label, GTK_ALIGN_CENTER);
  gtk_widget_set_no_show_all (image->priv->label, TRUE);
  gtk_widget_hide (image->priv->label);
  gtk_box_pack_end (GTK_BOX (image->priv->content),
                    image->priv->label, FALSE, FALSE, 0);
}

static void
meta_select_image_class_init (MetaSelectImageClass *class)
{
  GtkWidgetClass *widget_class;

  widget_class = GTK_WIDGET_CLASS (class);

  widget_class->draw = meta_select_image_draw;
  widget_class->get_preferred_width = meta_select_image_get_preferred_width;
}

GtkWidget *
meta_select_image_new (GdkPixbuf *pixbuf)
{
  GtkWidget *widget;

  widget = g_object_new (META_TYPE_SELECT_IMAGE, NULL);
  gtk_image_set_from_pixbuf (GTK_IMAGE (META_SELECT_IMAGE (widget)->priv->image),
                             pixbuf);

  return widget;
}

void
meta_select_image_set_label (MetaSelectImage *image,
                             const char      *label)
{
  gboolean has_label;

  has_label = label != NULL && *label != '\0';

  gtk_label_set_text (GTK_LABEL (image->priv->label),
                      has_label ? label : "");
  gtk_widget_set_no_show_all (image->priv->label, !has_label);

  if (has_label)
    gtk_widget_show (image->priv->label);
  else
    gtk_widget_hide (image->priv->label);
}

void
meta_select_image_select (MetaSelectImage *image)
{
  image->priv->selected = TRUE;
  gtk_widget_queue_draw (GTK_WIDGET (image));
}

void
meta_select_image_unselect (MetaSelectImage *image)
{
  image->priv->selected = FALSE;
  gtk_widget_queue_draw (GTK_WIDGET (image));
}
