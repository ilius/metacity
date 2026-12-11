/* -*- mode: C; c-file-style: "gnu"; indent-tabs-mode: nil; -*- */

/* Metacity popup window thing showing windows you can tab to */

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

#include "util.h"
#include "core.h"
#include "tabpopup.h"
#include "select-image.h"
#include "select-workspace.h"
#include <gtk/gtk.h>
#include <gio/gdesktopappinfo.h>
#ifdef HAVE_RANDR
#include <gdk/gdkx.h>
#include <X11/extensions/Xrandr.h>
#endif
#include <string.h>
#include <stdlib.h>

typedef struct _TabEntry TabEntry;
typedef struct _TabPopupWindow TabPopupWindow;

struct _TabEntry
{
  MetaTabEntryKey  key;
  char            *title;
  char            *app_name;
  char            *monitor_name;
  GdkPixbuf       *icon, *dimmed_icon;
  GList           *widgets;
  GdkRectangle     rect;
  GdkRectangle     window_rect;
  GdkRectangle     inner_rect;
  int              monitor_index;
  guint blank : 1;
};

struct _TabPopupWindow
{
  GtkWidget *window;
  GtkWidget *label;
  int        monitor;
};

struct _MetaTabPopup
{
  GPtrArray *windows;
  GList *current;
  GList *entries;
  TabEntry *current_selected_entry;
  GtkWidget *outline_window;
  gboolean outline;
  gboolean multiple_monitors;
};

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

static gboolean
outline_window_draw (GtkWidget *widget,
                     cairo_t   *cr,
                     gpointer   data)
{
  GdkRGBA black = { 0.0, 0.0, 0.0, 1.0 };
  MetaTabPopup *popup;
  TabEntry *te;
  double line_width;
  double radius;

  popup = data;

  if (!popup->outline || popup->current_selected_entry == NULL)
    return FALSE;

  te = popup->current_selected_entry;
  line_width = 1.5;
  radius = 8.0;

  gdk_cairo_set_source_rgba (cr, &black);
  rounded_rectangle (cr, 0, 0,
                     te->rect.width,
                     te->rect.height,
                     radius);
  cairo_fill (cr);

  cairo_set_line_width (cr, line_width);
  cairo_set_source_rgb (cr, 1.0, 1.0, 1.0);

  rounded_rectangle (cr,
                     line_width / 2.0, line_width / 2.0,
                     te->rect.width - line_width,
                     te->rect.height - line_width,
                     radius);
  cairo_stroke (cr);

  cairo_rectangle (cr,
                   te->inner_rect.x - line_width / 2.0,
                   te->inner_rect.y - line_width / 2.0,
                   te->inner_rect.width + line_width,
                   te->inner_rect.height + line_width);
  cairo_stroke (cr);

  return FALSE;
}

static GdkPixbuf*
dimm_icon (GdkPixbuf *pixbuf)
{
  int x, y, pixel_stride, row_stride;
  guchar *row, *pixels;
  int w, h;
  GdkPixbuf *dimmed_pixbuf;

  if (gdk_pixbuf_get_has_alpha (pixbuf))
    {
      dimmed_pixbuf = gdk_pixbuf_copy (pixbuf);
    }
  else
    {
      dimmed_pixbuf = gdk_pixbuf_add_alpha (pixbuf, FALSE, 0, 0, 0);
    }

  w = gdk_pixbuf_get_width (dimmed_pixbuf);
  h = gdk_pixbuf_get_height (dimmed_pixbuf);

  pixel_stride = 4;

  row = gdk_pixbuf_get_pixels (dimmed_pixbuf);
  row_stride = gdk_pixbuf_get_rowstride (dimmed_pixbuf);

  for (y = 0; y < h; y++)
    {
      pixels = row;
      for (x = 0; x < w; x++)
        {
          pixels[3] /= 2;
          pixels += pixel_stride;
        }
      row += row_stride;
    }
  return dimmed_pixbuf;
}

static gchar *
get_monitor_name_for_rect (GdkScreen          *screen,
                           const GdkRectangle *rect,
                           int                *monitor_index)
{
  GdkDisplay *display;
  GdkMonitor *monitor;
  int n_monitors;
  int i;
  int x;
  int y;

  *monitor_index = -1;

  display = gdk_screen_get_display (screen);

  x = rect->x + rect->width / 2;
  y = rect->y + rect->height / 2;

  monitor = gdk_display_get_monitor_at_point (display, x, y);
  if (monitor == NULL)
    return NULL;

  n_monitors = gdk_display_get_n_monitors (display);
  for (i = 0; i < n_monitors; ++i)
    {
      if (gdk_display_get_monitor (display, i) == monitor)
        {
          *monitor_index = i;
          break;
        }
    }

#ifdef HAVE_RANDR
  {
    Display *xdisplay;
    XRRScreenResources *resources;
    XRROutputInfo *output_info;
    XID output;
    gchar *name;
    int event_base;
    int error_base;

    xdisplay = GDK_SCREEN_XDISPLAY (screen);

    if (!XRRQueryExtension (xdisplay, &event_base, &error_base))
      return NULL;

    output = gdk_x11_monitor_get_output (monitor);
    if (output == None)
      return NULL;

    resources = XRRGetScreenResourcesCurrent (xdisplay,
                                              DefaultRootWindow (xdisplay));
    if (resources == NULL)
      return NULL;

    name = NULL;
    output_info = XRRGetOutputInfo (xdisplay, resources, output);
    if (output_info != NULL)
      {
        if (output_info->name != NULL)
          name = g_strdup (output_info->name);

        XRRFreeOutputInfo (output_info);
      }

    XRRFreeScreenResources (resources);

    return name;
  }
#else
  return NULL;
#endif
}

typedef struct
{
  gsize start;
  gsize end;
} TitleRange;

static gboolean
title_char_is_strong_separator (gunichar c)
{
  return c == '-' ||
         c == 0x2010 || c == 0x2011 || c == 0x2012 ||
         c == 0x2013 || c == 0x2014 || c == 0x2015 ||
         c == '|' || c == ':' || c == ';' || c == ',' ||
         c == 0x00B7 || c == 0x2022 ||
         c == '(' || c == ')' || c == '[' || c == ']' ||
         c == '{' || c == '}';
}

static gboolean
title_is_separator_at (const gchar *title,
                       const gchar *p)
{
  gunichar c;

  c = g_utf8_get_char (p);

  if (c == '-')
    {
      const gchar *prev;
      const gchar *next;

      prev = p > title ? g_utf8_prev_char (p) : NULL;
      next = g_utf8_next_char (p);

      return (prev != NULL && g_unichar_isspace (g_utf8_get_char (prev))) ||
             (*next != '\0' && g_unichar_isspace (g_utf8_get_char (next)));
    }

  return title_char_is_strong_separator (c);
}

static gboolean
title_char_is_bracket (gunichar c)
{
  return c == '(' || c == ')' || c == '[' || c == ']' ||
         c == '{' || c == '}';
}

static gboolean
title_brackets_match (gunichar open,
                      gunichar close)
{
  return (open == '(' && close == ')') ||
         (open == '[' && close == ']') ||
         (open == '{' && close == '}');
}

static gboolean
title_char_is_trim_separator (gunichar c)
{
  return g_unichar_isspace (c) ||
         (title_char_is_strong_separator (c) &&
          !title_char_is_bracket (c));
}

static gboolean
title_ends_with_separator (const GString *str)
{
  const gchar *last;
  gunichar c;

  if (str->len == 0)
    return FALSE;

  last = g_utf8_prev_char (str->str + str->len);
  c = g_utf8_get_char (last);

  return title_char_is_trim_separator (c);
}

static gboolean
title_starts_with_separator (const gchar *str)
{
  gunichar c;

  if (*str == '\0')
    return FALSE;

  c = g_utf8_get_char (str);

  return title_char_is_trim_separator (c);
}

static gboolean
title_has_content (const gchar *str,
                   gsize        len)
{
  const gchar *p;
  const gchar *end;

  end = str + len;

  for (p = str; p < end; p = g_utf8_next_char (p))
    {
      gunichar c;

      c = g_utf8_get_char (p);

      if (!g_unichar_isspace (c) &&
          !title_char_is_strong_separator (c))
        return TRUE;
    }

  return FALSE;
}

static int
title_word_count (const gchar *start,
                  const gchar *end)
{
  const gchar *p;
  int count;
  gboolean in_word;

  count = 0;
  in_word = FALSE;

  for (p = start; p < end; p = g_utf8_next_char (p))
    {
      gunichar c;

      c = g_utf8_get_char (p);

      if (g_unichar_isspace (c))
        in_word = FALSE;
      else if (!in_word)
        {
          in_word = TRUE;
          ++count;
        }
    }

  return count;
}

static gchar *
get_desktop_app_name (const gchar *name)
{
  GDesktopAppInfo *info;
  gchar *id;
  gchar *lower;
  gchar *result;

  if (name == NULL || *name == '\0')
    return NULL;

  result = NULL;

  id = g_strdup_printf ("%s.desktop", name);
  info = g_desktop_app_info_new (id);
  g_free (id);

  if (info == NULL)
    {
      lower = g_ascii_strdown (name, -1);
      id = g_strdup_printf ("%s.desktop", lower);
      info = g_desktop_app_info_new (id);
      g_free (id);
      g_free (lower);
    }

  if (info != NULL)
    {
      const gchar *display_name;

      display_name = g_app_info_get_name (G_APP_INFO (info));
      if (display_name != NULL && *display_name != '\0')
        result = g_strdup (display_name);

      g_object_unref (info);
    }

  return result;
}

static gchar *
prettify_app_name (const gchar *name)
{
  GString *result;
  const gchar *p;
  gboolean word_start;
  gboolean last_was_space;

  result = g_string_new (NULL);
  word_start = TRUE;
  last_was_space = TRUE;

  for (p = name; *p != '\0'; ++p)
    {
      gchar c;

      c = *p;

      if (c == '-' || c == '_' || g_ascii_isspace (c))
        {
          if (result->len > 0 && !last_was_space)
            g_string_append_c (result, ' ');
          word_start = TRUE;
          last_was_space = TRUE;
          continue;
        }

      if (!last_was_space &&
          g_ascii_islower (p[-1]) &&
          g_ascii_isupper (c))
        {
          g_string_append_c (result, ' ');
          word_start = TRUE;
        }

      if (word_start && g_ascii_islower (c))
        c = g_ascii_toupper (c);

      g_string_append_c (result, c);
      word_start = FALSE;
      last_was_space = FALSE;
    }

  if (result->len > 0 && result->str[result->len - 1] == ' ')
    g_string_truncate (result, result->len - 1);

  return g_string_free (result, FALSE);
}

static gchar *
get_app_name (const char *name)
{
  const gchar *last_dot;
  gchar *desktop_name;

  if (name == NULL || *name == '\0')
    return g_strdup ("");

  desktop_name = get_desktop_app_name (name);
  if (desktop_name != NULL)
    return desktop_name;

  last_dot = strrchr (name, '.');
  if (last_dot != NULL && last_dot[1] != '\0')
    name = last_dot + 1;

  return prettify_app_name (name);
}

static gboolean
app_word_is_generic (const gchar *word)
{
  static const gchar *generic_words[] =
    {
      "app", "application", "browser", "client", "code", "desktop",
      "document", "editor", "file", "files", "internet", "manager",
      "oss", "player", "service", "settings", "studio", "system",
      "terminal", "text", "viewer", "web", "window", "windows", NULL
    };
  guint i;

  for (i = 0; generic_words[i] != NULL; ++i)
    {
      if (strcmp (word, generic_words[i]) == 0)
        return TRUE;
    }

  return FALSE;
}

static void
add_app_name_word_variant (GPtrArray   *variants,
                           gchar      **words)
{
  const gchar *first;
  const gchar *last;
  guint i;

  first = NULL;
  last = NULL;

  for (i = 0; words[i] != NULL; ++i)
    {
      if (*words[i] == '\0')
        continue;

      if (first == NULL)
        first = words[i];
      last = words[i];
    }

  if (first != NULL &&
      strlen (first) >= 4 &&
      !app_word_is_generic (first))
    g_ptr_array_add (variants, g_strdup (first));

  if (last != NULL &&
      last != first &&
      strlen (last) >= 4 &&
      !app_word_is_generic (last))
    g_ptr_array_add (variants, g_strdup (last));
}

static void
add_app_name_variant (GPtrArray  *variants,
                      const gchar *name)
{
  gchar *lower;
  gchar *spaced;
  gchar *p;
  gchar **words;

  if (name == NULL || *name == '\0')
    return;

  lower = g_ascii_strdown (name, -1);
  g_ptr_array_add (variants, lower);

  spaced = g_ascii_strdown (name, -1);
  for (p = spaced; *p != '\0'; ++p)
    {
      if (*p == '-' || *p == '_')
        *p = ' ';
    }
  g_ptr_array_add (variants, spaced);

  words = g_strsplit_set (spaced, " ", -1);
  add_app_name_word_variant (variants, words);
  g_strfreev (words);
}

static gboolean
title_component_matches_app (const gchar *start,
                             const gchar *end,
                             GPtrArray   *variants)
{
  gchar *component;
  gchar *lower;
  gsize lower_len;
  gboolean matched;
  guint i;

  if (title_word_count (start, end) > 4)
    return FALSE;

  component = g_strndup (start, end - start);
  lower = g_ascii_strdown (component, -1);
  lower_len = strlen (lower);
  matched = FALSE;

  for (i = 0; i < variants->len && !matched; ++i)
    {
      const gchar *variant;
      gsize variant_len;
      const gchar *cursor;

      variant = g_ptr_array_index (variants, i);
      variant_len = strlen (variant);
      cursor = lower;

      while (*cursor != '\0')
        {
          const gchar *found;
          gsize pos;
          gsize found_end;
          gunichar prev_c;
          gunichar next_c;

          found = strstr (cursor, variant);
          if (found == NULL)
            break;

          pos = found - lower;
          found_end = pos + variant_len;

          prev_c = 0;
          if (pos > 0)
            prev_c = g_utf8_get_char (g_utf8_prev_char (found));

          next_c = 0;
          if (found_end < lower_len)
            next_c = g_utf8_get_char (lower + found_end);

          if ((pos == 0 || !g_unichar_isalnum (prev_c)) &&
              (found_end == lower_len || !g_unichar_isalnum (next_c)) &&
              (pos == 0 || found_end == lower_len))
            {
              matched = TRUE;
              break;
            }

          cursor = g_utf8_next_char (found);
        }
    }

  g_free (lower);
  g_free (component);

  return matched;
}

static gchar *
strip_app_name_from_title (const char *title,
                           const char *raw_app_name,
                           const char *display_app_name)
{
  GPtrArray *variants;
  GArray *removals;
  GString *result;
  const gchar *p;
  gsize title_len;
  gsize pos;
  guint i;

  if (title == NULL)
    return NULL;

  variants = g_ptr_array_new_with_free_func (g_free);
  add_app_name_variant (variants, raw_app_name);
  add_app_name_variant (variants, display_app_name);

  if (variants->len == 0)
    {
      g_ptr_array_free (variants, TRUE);
      return g_strdup (title);
    }

  removals = g_array_new (FALSE, FALSE, sizeof (TitleRange));
  title_len = strlen (title);
  p = title;

  while (*p != '\0')
    {
      const gchar *component_start;
      const gchar *component_end;
      const gchar *q;

      while (*p != '\0' && title_is_separator_at (title, p))
        p = g_utf8_next_char (p);

      component_start = p;

      while (*p != '\0' && !title_is_separator_at (title, p))
        p = g_utf8_next_char (p);

      component_end = p;

      while (component_start < component_end &&
             g_unichar_isspace (g_utf8_get_char (component_start)))
        component_start = g_utf8_next_char (component_start);

      q = component_end;
      while (q > component_start)
        {
          const gchar *prev;

          prev = g_utf8_prev_char (q);
          if (!g_unichar_isspace (g_utf8_get_char (prev)))
            break;
          q = prev;
        }
      component_end = q;

      if (component_start < component_end &&
          title_component_matches_app (component_start, component_end,
                                       variants))
        {
          TitleRange range;

          range.start = component_start - title;
          range.end = component_end - title;
          g_array_append_val (removals, range);
        }
    }

  g_ptr_array_free (variants, TRUE);

  if (removals->len == 0)
    {
      g_array_free (removals, TRUE);
      return g_strdup (title);
    }

  for (i = 0; i < removals->len; ++i)
    {
      TitleRange *range;
      const gchar *left;
      const gchar *right;
      gunichar left_c;
      gunichar right_c;

      range = &g_array_index (removals, TitleRange, i);

      left = NULL;
      right = NULL;
      left_c = 0;
      right_c = 0;

      left = title + range->start;
      while (left > title)
        {
          const gchar *prev;

          prev = g_utf8_prev_char (left);
          left_c = g_utf8_get_char (prev);
          if (!g_unichar_isspace (left_c))
            {
              left = prev;
              break;
            }
          left = prev;
        }

      right = title + range->end;
      while (*right != '\0')
        {
          right_c = g_utf8_get_char (right);
          if (!g_unichar_isspace (right_c))
            break;
          right = g_utf8_next_char (right);
        }

      if (left_c != 0 && right_c != 0 &&
          title_brackets_match (left_c, right_c))
        {
          range->start = left - title;
          range->end = g_utf8_next_char (right) - title;
          continue;
        }

      while (range->start > 0)
        {
          const gchar *prev;
          gunichar c;

          prev = g_utf8_prev_char (title + range->start);
          c = g_utf8_get_char (prev);
          if (!g_unichar_isspace (c))
            break;
          range->start = prev - title;
        }

      if (range->start > 0)
        {
          const gchar *prev;
          gunichar c;

          prev = g_utf8_prev_char (title + range->start);
          c = g_utf8_get_char (prev);

          if (!title_char_is_bracket (c) &&
              title_is_separator_at (title, prev))
            {
              range->start = prev - title;

              while (range->start > 0)
                {
                  prev = g_utf8_prev_char (title + range->start);
                  c = g_utf8_get_char (prev);
                  if (!g_unichar_isspace (c))
                    break;
                  range->start = prev - title;
                }
            }
        }

      while (range->end < title_len)
        {
          gunichar c;

          c = g_utf8_get_char (title + range->end);
          if (!g_unichar_isspace (c))
            break;
          range->end = g_utf8_next_char (title + range->end) - title;
        }

      if (range->end < title_len)
        {
          const gchar *next;
          gunichar c;

          next = title + range->end;
          c = g_utf8_get_char (next);

          if (!title_char_is_bracket (c) &&
              title_is_separator_at (title, next))
            {
              range->end = g_utf8_next_char (next) - title;

              while (range->end < title_len)
                {
                  next = title + range->end;
                  c = g_utf8_get_char (next);
                  if (!g_unichar_isspace (c))
                    break;
                  range->end = g_utf8_next_char (next) - title;
                }
            }
        }
    }

  /* Merge overlapping ranges */
  {
    guint write;

    write = 0;

    for (i = 0; i < removals->len; ++i)
      {
        TitleRange range;

        range = g_array_index (removals, TitleRange, i);

        if (write == 0)
          {
            g_array_index (removals, TitleRange, write) = range;
            ++write;
          }
        else
          {
            TitleRange *last;

            last = &g_array_index (removals, TitleRange, write - 1);
            if (range.start <= last->end)
              {
                if (range.end > last->end)
                  last->end = range.end;
              }
            else
              {
                g_array_index (removals, TitleRange, write) = range;
                ++write;
              }
          }
      }

    g_array_set_size (removals, write);
  }

  result = g_string_new (NULL);
  pos = 0;

  for (i = 0; i < removals->len; ++i)
    {
      TitleRange range;

      range = g_array_index (removals, TitleRange, i);

      if (range.start < pos)
        range.start = pos;

      g_string_append_len (result, title + pos, range.start - pos);

      if (title_has_content (result->str, result->len) &&
          title_has_content (title + range.end, title_len - range.end) &&
          !title_ends_with_separator (result) &&
          !title_starts_with_separator (title + range.end))
        g_string_append (result, " - ");

      pos = range.end;
    }

  g_string_append (result, title + pos);
  g_array_free (removals, TRUE);

  {
    GString *normalized;
    const gchar *q;
    gboolean in_space;

    normalized = g_string_new (NULL);
    in_space = FALSE;

    for (q = result->str; *q != '\0'; q = g_utf8_next_char (q))
      {
        gunichar c;

        c = g_utf8_get_char (q);

        if (g_unichar_isspace (c))
          {
            if (!in_space && normalized->len > 0)
              g_string_append_c (normalized, ' ');
            in_space = TRUE;
          }
        else
          {
            g_string_append_unichar (normalized, c);
            in_space = FALSE;
          }
      }

    g_string_free (result, TRUE);
    result = normalized;
  }

  /* Trim whitespace and leftover punctuation from the ends */
  while (result->len > 0)
    {
      const gchar *last;
      gunichar c;

      last = g_utf8_prev_char (result->str + result->len);
      c = g_utf8_get_char (last);
      if (!title_char_is_trim_separator (c))
        break;
      result->len = last - result->str;
      result->str[result->len] = '\0';
    }

  p = result->str;
  while (*p != '\0')
    {
      gunichar c;

      c = g_utf8_get_char (p);
      if (!title_char_is_trim_separator (c))
        break;
      p = g_utf8_next_char (p);
    }

  if (p != result->str)
    g_string_erase (result, 0, p - result->str);

  g_strstrip (result->str);

  return g_string_free (result, FALSE);
}

static TabEntry*
tab_entry_new (const MetaTabEntry *entry,
               gboolean            outline)
{
  TabEntry *te;

  te = g_new0 (TabEntry, 1);
  te->key = entry->key;
  te->title = NULL;
  te->app_name = get_app_name (entry->app_name);

  if (entry->title)
    {
      gchar *str;
      gchar *tmp;

      str = meta_g_utf8_strndup (entry->title, 4096);

      tmp = strip_app_name_from_title (str, entry->app_name, te->app_name);
      g_free (str);
      str = tmp;

      tmp = g_markup_printf_escaped (entry->hidden ? "[%s]" : "%s", str);
      g_free (str);
      str = tmp;

      if (entry->demands_attention)
        {
          tmp = g_strdup_printf ("<b>%s</b>", str);
          g_free (str);
          str = tmp;
        }

      te->title = str;
    }

  te->icon = entry->icon;
  te->blank = entry->blank;
  te->dimmed_icon = NULL;
  if (te->icon)
    {
      g_object_ref (G_OBJECT (te->icon));
      if (entry->hidden)
        te->dimmed_icon = dimm_icon (entry->icon);
    }

  if (outline)
    {
      te->rect.x = entry->rect.x;
      te->rect.y = entry->rect.y;
      te->rect.width = entry->rect.width;
      te->rect.height = entry->rect.height;

      te->window_rect.x = entry->window_rect.x;
      te->window_rect.y = entry->window_rect.y;
      te->window_rect.width = entry->window_rect.width;
      te->window_rect.height = entry->window_rect.height;

      te->inner_rect.x = entry->inner_rect.x;
      te->inner_rect.y = entry->inner_rect.y;
      te->inner_rect.width = entry->inner_rect.width;
      te->inner_rect.height = entry->inner_rect.height;
    }
  return te;
}

static GtkWidget *
tab_popup_entry_widget_new (MetaTabPopup *popup,
                            TabEntry     *te)
{
  GtkWidget *widget;

  if (te->blank)
    {
      /* just stick a widget here to avoid special cases */
      widget = gtk_label_new ("");
    }
  else if (popup->outline)
    {
      GdkPixbuf *icon;

      icon = te->dimmed_icon != NULL ? te->dimmed_icon : te->icon;
      widget = meta_select_image_new (icon);
      meta_select_image_set_label (META_SELECT_IMAGE (widget), te->app_name);

      gtk_widget_set_halign (widget, GTK_ALIGN_CENTER);
      gtk_widget_set_valign (widget, GTK_ALIGN_CENTER);
    }
  else
    {
      widget = meta_select_workspace_new ((MetaWorkspace *) te->key);
    }

  return widget;
}

static void
tab_popup_window_size_allocate (GtkWidget    *widget,
                                GdkRectangle *allocation,
                                gpointer      data)
{
  TabPopupWindow *tw;
  GdkDisplay *display;
  GdkMonitor *monitor;
  GdkRectangle geometry;
  int x, y;

  tw = data;

  display = gtk_widget_get_display (widget);
  monitor = gdk_display_get_monitor (display, tw->monitor);

  if (monitor == NULL)
    return;

  gdk_monitor_get_geometry (monitor, &geometry);

  x = geometry.x + (geometry.width - allocation->width) / 2;
  y = geometry.y + (geometry.height - allocation->height) / 2;

  gtk_window_move (GTK_WINDOW (widget), x, y);
}

static gchar *
apply_title_font_size (const gchar *markup)
{
  int size;

  if (get_env_font_size ("METACITY_TAB_POPUP_TITLE_FONT_SIZE", &size))
    return g_strdup_printf ("<span font=\"%d\">%s</span>", size, markup);

  return g_strdup (markup);
}

static TabPopupWindow *
tab_popup_window_new (MetaTabPopup *popup,
                      GdkScreen    *screen,
                      int           monitor,
                      int           width,
                      int           label_width)
{
  TabPopupWindow *tw;
  GtkWidget *grid;
  GtkWidget *vbox;
  GtkWidget *frame;
  AtkObject *obj;
  GList *tmp;
  int left;
  int top;

  tw = g_new0 (TabPopupWindow, 1);
  tw->monitor = monitor;
  tw->window = gtk_window_new (GTK_WINDOW_POPUP);

  gtk_window_set_screen (GTK_WINDOW (tw->window), screen);

  gtk_window_set_position (GTK_WINDOW (tw->window),
                           GTK_WIN_POS_NONE);
  /* enable resizing, to get never-shrink behavior */
  gtk_window_set_resizable (GTK_WINDOW (tw->window),
                            TRUE);
  gtk_window_set_default_size (GTK_WINDOW (tw->window),
                               label_width,
                               -1);

  grid = gtk_grid_new ();
  vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);

  frame = gtk_frame_new (NULL);
  gtk_frame_set_shadow_type (GTK_FRAME (frame), GTK_SHADOW_OUT);
  gtk_container_set_border_width (GTK_CONTAINER (grid), 1);
  gtk_container_add (GTK_CONTAINER (tw->window),
                     frame);
  gtk_container_add (GTK_CONTAINER (frame),
                     vbox);

  gtk_box_pack_start (GTK_BOX (vbox), grid, TRUE, TRUE, 0);

  tw->label = gtk_label_new ("");
  gtk_label_set_justify (GTK_LABEL (tw->label), GTK_JUSTIFY_CENTER);
  gtk_label_set_xalign (GTK_LABEL (tw->label), 0.5);

  /* Set the accessible role of the label to a status bar so it
   * will emit name changed events that can be used by screen
   * readers.
   */
  obj = gtk_widget_get_accessible (tw->label);
  atk_object_set_role (obj, ATK_ROLE_STATUSBAR);

  gtk_box_pack_end (GTK_BOX (vbox), tw->label, FALSE, FALSE, 3);

  left = 0;
  top = 0;
  tmp = popup->entries;

  while (tmp != NULL)
    {
      TabEntry *te;
      GtkWidget *widget;

      te = tmp->data;

      widget = tab_popup_entry_widget_new (popup, te);
      te->widgets = g_list_append (te->widgets, widget);

      gtk_grid_attach (GTK_GRID (grid), widget, left, top, 1, 1);

      ++left;
      if (left >= width)
        {
          left = 0;
          ++top;
        }

      tmp = tmp->next;
    }

  /* Make it so that we ellipsize if the text is too long */
  gtk_label_set_ellipsize (GTK_LABEL (tw->label), PANGO_ELLIPSIZE_END);

  g_signal_connect (G_OBJECT (tw->window), "size-allocate",
                    G_CALLBACK (tab_popup_window_size_allocate), tw);

  return tw;
}

static void
free_tab_popup_window (gpointer data)
{
  TabPopupWindow *tw;

  tw = data;

  gtk_widget_destroy (tw->window);

  g_free (tw);
}

static int
tab_popup_get_label_width (MetaTabPopup *popup,
                           GdkScreen    *screen)
{
  GtkWidget *label;
  GList *tmp;
  int max_label_width;
  GdkWindow *root;
  int screen_width;

  max_label_width = 0;

  label = gtk_label_new ("");
  tmp = popup->entries;
  while (tmp != NULL)
    {
      TabEntry *te;
      GtkRequisition req;

      te = tmp->data;

      if (te->title != NULL)
        {
          gchar *title;

          title = apply_title_font_size (te->title);
          gtk_label_set_markup (GTK_LABEL (label), title);
          g_free (title);

          gtk_widget_get_preferred_size (label, &req, NULL);
          max_label_width = MAX (max_label_width, req.width);
        }

      tmp = tmp->next;
    }
  gtk_widget_destroy (label);

  /* Limit the window size to no bigger than screen_width/4 */
  root = gdk_screen_get_root_window (screen);
  screen_width = gdk_window_get_width (root);
  if (screen_width > 0 &&
      max_label_width > screen_width / 4)
    {
      max_label_width = screen_width / 4;
    }

  max_label_width += 20; /* add random padding */

  return max_label_width;
}

MetaTabPopup*
meta_ui_tab_popup_new (const MetaTabEntry *entries,
                       int                 entry_count,
                       int                 width,
                       gboolean            outline)
{
  MetaTabPopup *popup;
  int i;
  int max_label_width;
  GdkScreen *screen;
  GdkVisual *visual;
  GdkDisplay *display;
  int n_monitors;
  int monitor;
  GList *tmp;

  popup = g_new0 (MetaTabPopup, 1);

  screen = gdk_screen_get_default ();
  visual = gdk_screen_get_rgba_visual (screen);

  popup->outline = outline;
  popup->windows = g_ptr_array_new_with_free_func (free_tab_popup_window);

  if (outline && g_getenv ("METACITY_DISABLE_TAB_OUTLINE") == NULL)
    {
      popup->outline_window = gtk_window_new (GTK_WINDOW_POPUP);

      if (visual)
        gtk_widget_set_visual (popup->outline_window, visual);

      gtk_window_set_screen (GTK_WINDOW (popup->outline_window),
                             screen);

      gtk_widget_set_app_paintable (popup->outline_window, TRUE);
      gtk_widget_realize (popup->outline_window);

      g_signal_connect (G_OBJECT (popup->outline_window), "draw",
                        G_CALLBACK (outline_window_draw), popup);

      gtk_widget_show (popup->outline_window);
    }
  else
    popup->outline_window = NULL;

  popup->current = NULL;
  popup->entries = NULL;
  popup->current_selected_entry = NULL;

  for (i = 0; i < entry_count; ++i)
    {
      TabEntry* new_entry = tab_entry_new (&entries[i], outline);
      popup->entries = g_list_prepend (popup->entries, new_entry);
    }

  popup->entries = g_list_reverse (popup->entries);

  g_assert (width > 0);

  max_label_width = tab_popup_get_label_width (popup, screen);

  display = gdk_screen_get_display (screen);
  n_monitors = gdk_display_get_n_monitors (display);
  if (n_monitors < 1)
    n_monitors = 1;

  popup->multiple_monitors = n_monitors > 1;

  if (outline && popup->multiple_monitors)
    {
      tmp = popup->entries;
      while (tmp != NULL)
        {
          TabEntry *te;

          te = tmp->data;
          te->monitor_name = get_monitor_name_for_rect (screen, &te->window_rect,
                                                       &te->monitor_index);

          tmp = tmp->next;
        }
    }

  for (monitor = 0; monitor < n_monitors; ++monitor)
    {
      TabPopupWindow *tw;

      tw = tab_popup_window_new (popup, screen, monitor,
                                 width, max_label_width);
      g_ptr_array_add (popup->windows, tw);
    }

  return popup;
}

static void
free_tab_entry (gpointer data, gpointer user_data)
{
  TabEntry *te;

  te = data;

  g_free (te->title);
  g_free (te->app_name);
  g_free (te->monitor_name);
  if (te->icon)
    g_object_unref (G_OBJECT (te->icon));
  if (te->dimmed_icon)
    g_object_unref (G_OBJECT (te->dimmed_icon));

  g_list_free (te->widgets);

  g_free (te);
}

void
meta_ui_tab_popup_free (MetaTabPopup *popup)
{
  meta_verbose ("Destroying tab popup window\n");

  if (popup->outline_window != NULL)
    gtk_widget_destroy (popup->outline_window);
  g_ptr_array_free (popup->windows, TRUE);

  g_list_foreach (popup->entries, free_tab_entry, NULL);

  g_list_free (popup->entries);

  g_free (popup);
}

void
meta_ui_tab_popup_set_showing (MetaTabPopup *popup,
                               gboolean      showing)
{
  guint i;

  if (showing)
    {
      for (i = 0; i < popup->windows->len; i++)
        {
          TabPopupWindow *tw;

          tw = g_ptr_array_index (popup->windows, i);
          gtk_widget_show_all (tw->window);
        }
    }
  else
    {
      gboolean was_visible = FALSE;

      for (i = 0; i < popup->windows->len; i++)
        {
          TabPopupWindow *tw;

          tw = g_ptr_array_index (popup->windows, i);

          if (gtk_widget_get_visible (tw->window))
            {
              gtk_widget_hide (tw->window);
              was_visible = TRUE;
            }
        }

      if (was_visible)
        {
          meta_verbose ("Hiding tab popup window\n");
          meta_core_increment_event_serial (GDK_DISPLAY_XDISPLAY (gdk_display_get_default ()));
        }
    }
}

static void
tab_popup_window_set_title (MetaTabPopup   *popup,
                            TabPopupWindow *tw,
                            TabEntry       *te)
{
  if (popup->multiple_monitors && te->monitor_name != NULL)
    {
      gchar *escaped_name;
      gchar *monitor_name;
      gchar *monitor_span;
      gchar *markup;
      int monitor_font_size;

      escaped_name = g_markup_escape_text (te->monitor_name, -1);

      if (te->monitor_index >= 0 && tw->monitor != te->monitor_index)
        monitor_name = g_strdup_printf ("[%s]", escaped_name);
      else
        monitor_name = g_strdup (escaped_name);

      if (get_env_font_size ("METACITY_TAB_POPUP_MONITOR_NAME_FONT_SIZE",
                             &monitor_font_size))
        monitor_span = g_strdup_printf ("<span font=\"%d\">%s</span>",
                                        monitor_font_size,
                                        monitor_name);
      else
        monitor_span = g_strdup_printf ("<span size=\"125%%\">%s</span>",
                                        monitor_name);

      if (te->title != NULL && *te->title != '\0')
        {
          gchar *title;

          title = apply_title_font_size (te->title);
          markup = g_strdup_printf ("%s\n%s", title, monitor_span);
          g_free (title);
        }
      else
        markup = g_strdup (monitor_span);

      gtk_label_set_markup (GTK_LABEL (tw->label), markup);

      g_free (markup);
      g_free (monitor_span);
      g_free (monitor_name);
      g_free (escaped_name);
    }
  else
    {
      gchar *title;

      title = apply_title_font_size (te->title != NULL ? te->title : "");
      gtk_label_set_markup (GTK_LABEL (tw->label), title);
      g_free (title);
    }
}

static void
display_entry (MetaTabPopup *popup,
               TabEntry     *te)
{
  guint i;
  GList *tmp;

  if (popup->current_selected_entry)
  {
    for (tmp = popup->current_selected_entry->widgets;
         tmp != NULL;
         tmp = tmp->next)
      {
        GtkWidget *widget = tmp->data;

        if (popup->outline)
          meta_select_image_unselect (META_SELECT_IMAGE (widget));
        else
          meta_select_workspace_unselect (META_SELECT_WORKSPACE (widget));
      }
  }

  for (i = 0; i < popup->windows->len; i++)
    {
      TabPopupWindow *tw;

      tw = g_ptr_array_index (popup->windows, i);
      tab_popup_window_set_title (popup, tw, te);
    }

  for (tmp = te->widgets; tmp != NULL; tmp = tmp->next)
    {
      GtkWidget *widget = tmp->data;

      if (popup->outline)
        meta_select_image_select (META_SELECT_IMAGE (widget));
      else
        meta_select_workspace_select (META_SELECT_WORKSPACE (widget));
    }

  if (popup->outline && popup->outline_window != NULL)
    {
      GdkRectangle rect;
      GdkWindow *window;
      cairo_region_t *region;

      window = gtk_widget_get_window (popup->outline_window);

      /* Do stuff behind gtk's back */
      gdk_window_hide (window);
      meta_core_increment_event_serial (GDK_DISPLAY_XDISPLAY (gdk_display_get_default ()));

      rect = te->rect;
      rect.x = 0;
      rect.y = 0;

      gtk_window_move (GTK_WINDOW (popup->outline_window), te->rect.x, te->rect.y);
      gtk_window_resize (GTK_WINDOW (popup->outline_window), te->rect.width, te->rect.height);

      region = cairo_region_create_rectangle (&rect);
      cairo_region_subtract_rectangle (region, &te->inner_rect);

      gdk_window_shape_combine_region (gtk_widget_get_window (popup->outline_window),
                                       region,
                                       0, 0);

      cairo_region_destroy (region);

      /* Must be before we handle an expose for the outline window */
      popup->current_selected_entry = te;

      gdk_window_show_unraised (window);
    }
  else
    {
      popup->current_selected_entry = te;
    }
}

void
meta_ui_tab_popup_forward (MetaTabPopup *popup)
{
  if (popup->current != NULL)
    popup->current = popup->current->next;

  if (popup->current == NULL)
    popup->current = popup->entries;

  if (popup->current != NULL)
    {
      TabEntry *te;

      te = popup->current->data;

      display_entry (popup, te);
    }
}

void
meta_ui_tab_popup_backward (MetaTabPopup *popup)
{
  if (popup->current != NULL)
    popup->current = popup->current->prev;

  if (popup->current == NULL)
    popup->current = g_list_last (popup->entries);

  if (popup->current != NULL)
    {
      TabEntry *te;

      te = popup->current->data;

      display_entry (popup, te);
    }
}

MetaTabEntryKey
meta_ui_tab_popup_get_selected (MetaTabPopup *popup)
{
  if (popup->current)
    {
      TabEntry *te;

      te = popup->current->data;

      return te->key;
    }
  else
    return (MetaTabEntryKey)None;
}

void
meta_ui_tab_popup_select (MetaTabPopup *popup,
                          MetaTabEntryKey key)
{
  GList *tmp;

  /* Note, "key" may not be in the list of entries; other code assumes
   * it's OK to pass in a key that isn't.
   */

  tmp = popup->entries;
  while (tmp != NULL)
    {
      TabEntry *te;

      te = tmp->data;

      if (te->key == key)
        {
          popup->current = tmp;

          display_entry (popup, te);

          return;
        }

      tmp = tmp->next;
    }
}
