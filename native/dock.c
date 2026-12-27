/*
 * X11 ARGB bottom docks for the Blood bar.
 *
 * One managed dock window per configured output, a _NET_WM_STRUT_PARTIAL
 * entry spanning that output's x range, Pango/PangoCairo text through a
 * cairo-xlib ARGB surface, and a GIO watch on the X connection fd. Drawing is
 * clipped to the union of rectangles that actually changed since the last
 * frame. There are no timers, subprocesses or unbounded layout caches here.
 */
#include "bar.h"

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/Xresource.h>
#include <X11/extensions/Xrender.h>
#include <cairo/cairo.h>
#include <cairo/cairo-xlib.h>
#include <cairo/cairo-xlib-xrender.h>
#include <pango/pango.h>
#include <pango/pangocairo.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define DOCK_SCREEN_COUNT 3
#define DOCK_CACHE_MAX 64
#define DOCK_BASE_ALPHA 0xcc

static const char *const DOCK_OUTPUT_NAMES[DOCK_SCREEN_COUNT] = {
    "HDMI-0", "DVI-D-0", "DP-2"
};
/* Point sizes at the live Xft.dpi, from the managed i3 configuration. */
static const double DOCK_FONT_POINTS[DOCK_SCREEN_COUNT] = {
    35.6, 30.0, 46.2667
};
static const char DOCK_FONT_FAMILY[] = "Hack Nerd Font Mono";

typedef struct {
    int x;
    int y;
    int width;
    int height;
} DockRect;

typedef struct {
    int x;
    int y;
    int width;
    int height;
    int id;
    char *markup;
    char *fg;
    char *bg;
} DockItem;

typedef struct {
    int configured;
    int x;
    int y;
    int w;
    int h;
    Window win;
    Visual *visual;
    int depth;
    Colormap colormap;
    XRenderPictFormat *xrender_format;
    cairo_surface_t *surface;
    cairo_t *cr;
    GPtrArray *frames;
    GPtrArray *painted;
    guint paint_batches;
    guint damage_rects;
    guint damage_area;
    DockRect last_damage;
} DockScreen;

typedef struct {
    int screen;
    char *markup;
    PangoLayout *layout;
    guint64 use;
} DockCacheEntry;

typedef struct {
    Display *dpy;
    int ready;
    double dpi;
    PangoContext *pango;
    PangoFontDescription *fonts[DOCK_SCREEN_COUNT];
    GIOChannel *channel;
    guint source_id;
    int root_w;
    int root_h;
    unsigned long red_mask;
    unsigned long green_mask;
    unsigned long blue_mask;
    unsigned long alpha_mask;
    Atom atom_strut;
    Atom atom_strut_partial;
    Atom atom_net_wm_name;
    Atom atom_utf8_string;
    Atom atom_window_type;
    Atom atom_window_type_dock;
    DockScreen screens[DOCK_SCREEN_COUNT];
    DockCacheEntry cache[DOCK_CACHE_MAX];
    guint cache_count;
    guint64 cache_tick;
} DockState;

static DockState dock_state;

static void dock_cache_clear(void);
static void dock_paint_rect(DockScreen *screen, const DockRect *rect,
                            const GPtrArray *items);
static void dock_surface_recreate(DockScreen *screen);
static double dock_parse_dpi(const char *resources);

static void dock_item_free(gpointer data)
{
    DockItem *item = (DockItem *)data;
    if (!item)
        return;
    g_free(item->markup);
    g_free(item->fg);
    g_free(item->bg);
    g_free(item);
}

static GPtrArray *dock_frames_new(void)
{
    return g_ptr_array_new_with_free_func(dock_item_free);
}

static void dock_frames_copy(GPtrArray *destination, const GPtrArray *source)
{
    guint i;
    g_ptr_array_set_size(destination, 0);
    for (i = 0; i < source->len; i++) {
        const DockItem *item = (const DockItem *)g_ptr_array_index(source, i);
        DockItem *copy = g_new0(DockItem, 1);
        copy->x = item->x;
        copy->y = item->y;
        copy->width = item->width;
        copy->height = item->height;
        copy->id = item->id;
        copy->markup = g_strdup(item->markup ? item->markup : "");
        copy->fg = g_strdup(item->fg);
        copy->bg = g_strdup(item->bg);
        g_ptr_array_add(destination, copy);
    }
}

static void dock_screen_clear(DockScreen *screen)
{
    if (screen->cr) {
        cairo_destroy(screen->cr);
        screen->cr = NULL;
    }
    if (screen->surface) {
        cairo_surface_destroy(screen->surface);
        screen->surface = NULL;
    }
    if (dock_state.dpy && screen->win != None)
        XDestroyWindow(dock_state.dpy, screen->win);
    if (screen->colormap) XFreeColormap(dock_state.dpy,screen->colormap);
    if (screen->frames)
        g_ptr_array_unref(screen->frames);
    if (screen->painted)
        g_ptr_array_unref(screen->painted);
    memset(screen, 0, sizeof(*screen));
}

static gboolean dock_parse_color(const char *value, double rgba[4])
{
    const char *text;
    size_t length;
    size_t i;
    int digits[8];
    int bytes = 0;

    if (!value || !*value || !g_ascii_strcasecmp(value, "none") ||
        !g_ascii_strcasecmp(value, "transparent"))
        return FALSE;

    text = value;
    if (*text == '#')
        text++;
    length = strlen(text);
    if (length == 3 || length == 4 || length == 6 || length == 8) {
        int short_form = (length == 3 || length == 4);
        for (i = 0; i < length; i++) {
            if (!g_ascii_isxdigit(text[i]))
                break;
        }
        if (i == length) {
            if (short_form) {
                bytes = (int)length;
                for (i = 0; i < length; i++)
                    digits[i] = g_ascii_xdigit_value(text[i]);
                for (i = 0; i < (size_t)bytes; i++) {
                    digits[i] = digits[i] * 16 + digits[i];
                }
            } else {
                bytes = (int)(length / 2);
                for (i = 0; i < (size_t)bytes; i++) {
                    digits[i] = g_ascii_xdigit_value(text[i * 2]) * 16 +
                                g_ascii_xdigit_value(text[i * 2 + 1]);
                }
            }
            rgba[0] = digits[0] / 255.0;
            rgba[1] = digits[1] / 255.0;
            rgba[2] = digits[2] / 255.0;
            rgba[3] = bytes >= 4 ? digits[3] / 255.0 : 1.0;
            return TRUE;
        }
    }

    if (dock_state.dpy) {
        XColor color;
        if (XParseColor(dock_state.dpy,
                        DefaultColormap(dock_state.dpy, DefaultScreen(dock_state.dpy)),
                        value, &color)) {
            rgba[0] = color.red / 65535.0;
            rgba[1] = color.green / 65535.0;
            rgba[2] = color.blue / 65535.0;
            rgba[3] = 1.0;
            return TRUE;
        }
    }
    return FALSE;
}

static double dock_parse_dpi(const char *resources)
{
    const char *line;

    if (!resources)
        return 135.0;
    line = resources;
    while (*line) {
        const char *end = strchr(line, '\n');
        const char *cursor = line;
        if (!end)
            end = line + strlen(line);
        while (cursor < end && (*cursor == ' ' || *cursor == '\t'))
            cursor++;
        if (cursor < end && *cursor != '!' && !strncmp(cursor, "Xft.dpi", 7)) {
            const char *value = cursor + 7;
            while (value < end && (*value == ' ' || *value == '\t' || *value == ':'))
                value++;
            if (value < end) {
                char *number_end = NULL;
                double dpi = g_ascii_strtod(value, &number_end);
                if (number_end != value && dpi > 0.0 && dpi < 1000.0)
                    return dpi;
            }
        }
        if (!*end)
            break;
        line = end + 1;
    }
    return 135.0;
}

static PangoLayout *dock_cache_get(int screen, const char *markup)
{
    guint i;
    guint oldest = 0;
    PangoLayout *layout;
    DockCacheEntry *entry;

    if (screen < 0 || screen >= DOCK_SCREEN_COUNT || !dock_state.pango ||
        !markup)
        return NULL;
    dock_state.cache_tick++;

    for (i = 0; i < dock_state.cache_count; i++) {
        if (dock_state.cache[i].screen == screen &&
            !strcmp(dock_state.cache[i].markup, markup)) {
            dock_state.cache[i].use = dock_state.cache_tick;
            return dock_state.cache[i].layout;
        }
    }

    if (dock_state.cache_count >= DOCK_CACHE_MAX) {
        for (i = 1; i < DOCK_CACHE_MAX; i++) {
            if (dock_state.cache[i].use < dock_state.cache[oldest].use)
                oldest = i;
        }
        g_object_unref(dock_state.cache[oldest].layout);
        g_free(dock_state.cache[oldest].markup);
        if (oldest + 1 < dock_state.cache_count)
            memmove(&dock_state.cache[oldest], &dock_state.cache[oldest + 1],
                    (dock_state.cache_count - oldest - 1) * sizeof(DockCacheEntry));
        memset(&dock_state.cache[dock_state.cache_count - 1], 0,
               sizeof(DockCacheEntry));
        dock_state.cache_count--;
    }

    layout = pango_layout_new(dock_state.pango);
    if (!layout)
        return NULL;
    pango_layout_set_font_description(layout, dock_state.fonts[screen]);
    pango_layout_set_markup(layout, markup, -1);

    entry = &dock_state.cache[dock_state.cache_count++];
    entry->screen = screen;
    entry->markup = g_strdup(markup);
    entry->layout = layout;
    entry->use = dock_state.cache_tick;
    return layout;
}

static void dock_cache_clear(void)
{
    guint i;

    for (i = 0; i < dock_state.cache_count; i++) {
        if (dock_state.cache[i].layout)
            g_object_unref(dock_state.cache[i].layout);
        g_free(dock_state.cache[i].markup);
    }
    memset(dock_state.cache, 0, sizeof(dock_state.cache));
    dock_state.cache_count = 0;
    dock_state.cache_tick = 0;
}

static void dock_rect_clip(DockRect *rect, int width, int height)
{
    int right = rect->x + rect->width;
    int bottom = rect->y + rect->height;

    if (rect->x < 0) {
        rect->width += rect->x;
        rect->x = 0;
    }
    if (rect->y < 0) {
        rect->height += rect->y;
        rect->y = 0;
    }
    if (right > width)
        rect->width = width - rect->x;
    if (bottom > height)
        rect->height = height - rect->y;
    if (rect->width < 0)
        rect->width = 0;
    if (rect->height < 0)
        rect->height = 0;
}

static int dock_rect_touches(const DockRect *a, const DockRect *b)
{
    return a->x <= b->x + b->width && b->x <= a->x + a->width &&
           a->y <= b->y + b->height && b->y <= a->y + a->height;
}

static void dock_rect_union(DockRect *destination, const DockRect *other)
{
    int right = MAX(destination->x + destination->width,
                    other->x + other->width);
    int bottom = MAX(destination->y + destination->height,
                     other->y + other->height);
    destination->x = MIN(destination->x, other->x);
    destination->y = MIN(destination->y, other->y);
    destination->width = right - destination->x;
    destination->height = bottom - destination->y;
}

static void dock_damage_add(GArray *damage, DockRect rect)
{
    guint i = 0;

    if (rect.width <= 0 || rect.height <= 0)
        return;
    while (i < damage->len) {
        DockRect *existing = &g_array_index(damage, DockRect, i);
        if (dock_rect_touches(existing, &rect)) {
            dock_rect_union(existing, &rect);
            rect = *existing;
            g_array_remove_index(damage, i);
            i = 0;
            continue;
        }
        i++;
    }
    g_array_append_val(damage, rect);
}

static gboolean dock_item_same(const DockItem *a, const DockItem *b)
{
    return a->x == b->x && a->y == b->y && a->width == b->width &&
           a->height == b->height && a->id == b->id &&
           !g_strcmp0(a->markup, b->markup) &&
           !g_strcmp0(a->fg, b->fg) && !g_strcmp0(a->bg, b->bg);
}

static void dock_draw_text(cairo_t *cr, PangoLayout *layout, const DockItem *item,
                           int dock_height)
{
    int text_width = 0;
    int text_height = 0;
    double x;
    double y;

    if (!layout || !item->markup || !*item->markup)
        return;
    pango_layout_get_pixel_size(layout, &text_width, &text_height);
    x = item->x + (item->width - text_width) / 2.0;
    y = (dock_height - text_height) / 2.0;
    cairo_move_to(cr, x, y);
    pango_cairo_show_layout(cr, layout);
}

static void dock_paint_rect(DockScreen *screen, const DockRect *rect,
                            const GPtrArray *items)
{
    cairo_t *cr;
    guint i;

    if (!screen || !screen->cr || !rect || rect->width <= 0 ||
        rect->height <= 0)
        return;
    cr = screen->cr;

    cairo_save(cr);
    cairo_rectangle(cr, rect->x, rect->y, rect->width, rect->height);
    cairo_clip(cr);

    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, DOCK_BASE_ALPHA / 255.0);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);

    if (items) {
        for (i = 0; i < items->len; i++) {
            const DockItem *item = (const DockItem *)g_ptr_array_index(items, i);
            DockRect item_rect = {item->x, item->y, item->width, item->height};
            double color[4];
            PangoLayout *layout;

            if (!dock_rect_touches(&item_rect, rect))
                continue;

            if (item->bg && dock_parse_color(item->bg, color)) {
                cairo_set_source_rgb(cr, 68.0/255, 76.0/255, 82.0/255);
                cairo_rectangle(cr, item->x, item->y, item->width, item->height);
                cairo_fill(cr);
                cairo_set_source_rgba(cr, color[0], color[1], color[2], color[3]);
                cairo_rectangle(cr, item->x+1, item->y+1, item->width-2, item->height-2);
                cairo_fill(cr);
            }
            if (!item->markup || !*item->markup)
                continue;
            layout = dock_cache_get((int)(screen - dock_state.screens),
                                    item->markup);
            if (!layout)
                continue;
            if (!item->fg || !dock_parse_color(item->fg, color)) {
                color[0] = 1.0;
                color[1] = 1.0;
                color[2] = 1.0;
                color[3] = 1.0;
            }
            cairo_set_source_rgba(cr, color[0], color[1], color[2], color[3]);
            cairo_save(cr);
            cairo_rectangle(cr, item->x, item->y, item->width, item->height);
            cairo_clip(cr);
            dock_draw_text(cr, layout, item, screen->h);
            cairo_restore(cr);
        }
    }
    cairo_restore(cr);
    if (screen->surface)
        cairo_surface_flush(screen->surface);
}

static void dock_paint_full(DockScreen *screen)
{
    DockRect rect;
    const GPtrArray *items;

    if (!screen || !screen->cr)
        return;
    rect.x = 0;
    rect.y = 0;
    rect.width = screen->w;
    rect.height = screen->h;
    items = screen->painted;
    dock_paint_rect(screen, &rect, items);
}

static void dock_surface_recreate(DockScreen *screen)
{
    cairo_surface_t *surface;
    cairo_t *cr;

    if (screen->cr) {
        cairo_destroy(screen->cr);
        screen->cr = NULL;
    }
    if (screen->surface) {
        cairo_surface_destroy(screen->surface);
        screen->surface = NULL;
    }
    if (!dock_state.dpy || screen->win == None || screen->w <= 0 ||
        screen->h <= 0)
        return;

    if (screen->xrender_format) {
        surface = cairo_xlib_surface_create_with_xrender_format(
            dock_state.dpy, screen->win, DefaultScreenOfDisplay(dock_state.dpy),
            screen->xrender_format, screen->w, screen->h);
    } else {
        surface = cairo_xlib_surface_create(dock_state.dpy, screen->win,
                                            screen->visual, screen->w,
                                            screen->h);
    }
    if (!surface || cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        if (surface)
            cairo_surface_destroy(surface);
        return;
    }
    cr = cairo_create(surface);
    if (!cr || cairo_status(cr) != CAIRO_STATUS_SUCCESS) {
        if (cr)
            cairo_destroy(cr);
        cairo_surface_destroy(surface);
        return;
    }
    screen->surface = surface;
    screen->cr = cr;
    dock_paint_full(screen);
}

static void dock_update_strut(DockScreen *screen)
{
    long full[4] = {0, 0, 0, 0};
    long partial[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    int bottom;
    int start_x;
    int end_x;

    if (!dock_state.dpy || screen->win == None || screen->w <= 0)
        return;
    bottom = screen->h;
    if (bottom < 0)
        bottom = 0;
    if (bottom > dock_state.root_h)
        bottom = dock_state.root_h;
    start_x = MAX(0, MIN(screen->x, dock_state.root_w - 1));
    end_x = MAX(0, MIN(screen->x + screen->w - 1, dock_state.root_w - 1));

    full[3] = bottom;
    partial[3] = bottom;
    partial[10] = start_x;
    partial[11] = end_x;
    XChangeProperty(dock_state.dpy, screen->win, dock_state.atom_strut,
                    XA_CARDINAL, 32, PropModeReplace,
                    (unsigned char *)full, 4);
    XChangeProperty(dock_state.dpy, screen->win, dock_state.atom_strut_partial,
                    XA_CARDINAL, 32, PropModeReplace,
                    (unsigned char *)partial, 12);
}

static Visual *dock_argb_visual(XRenderPictFormat **format)
{
    XVisualInfo template;
    XVisualInfo *infos;
    Visual *visual = NULL;
    int count = 0;
    int i;

    *format = NULL;
    template.screen = DefaultScreen(dock_state.dpy);
    template.depth = 32;
    infos = XGetVisualInfo(dock_state.dpy,
                           VisualScreenMask | VisualDepthMask, &template,
                           &count);
    if (!infos)
        return NULL;
    for (i = 0; i < count; i++) {
        XRenderPictFormat *candidate;
        if (infos[i].class != TrueColor)
            continue;
        candidate = XRenderFindVisualFormat(dock_state.dpy, infos[i].visual);
        if (candidate && candidate->type == PictTypeDirect &&
            candidate->direct.alphaMask != 0) {
            visual = infos[i].visual;
            *format = candidate;
            break;
        }
    }
    XFree(infos);
    return visual;
}

static void dock_set_window_properties(DockScreen *screen, int index)
{
    char title[64];
    Atom dock_type;
    long pid = (long)getpid();

    snprintf(title, sizeof(title), "Blood bar %s", DOCK_OUTPUT_NAMES[index]);
    XStoreName(dock_state.dpy, screen->win, title);
    XChangeProperty(dock_state.dpy, screen->win, dock_state.atom_net_wm_name,
                    dock_state.atom_utf8_string, 8, PropModeReplace,
                    (unsigned char *)title, (int)strlen(title));

    dock_type = dock_state.atom_window_type_dock;
    XChangeProperty(dock_state.dpy, screen->win, dock_state.atom_window_type,
                    XA_ATOM, 32, PropModeReplace, (unsigned char *)&dock_type, 1);
    XChangeProperty(dock_state.dpy, screen->win,
                    XInternAtom(dock_state.dpy, "_NET_WM_PID", False),
                    XA_CARDINAL, 32, PropModeReplace, (unsigned char *)&pid, 1);

    {
        XClassHint hint;
        hint.res_name = (char *)"BloodBar";
        hint.res_class = (char *)"BloodBar";
        XSetClassHint(dock_state.dpy, screen->win, &hint);
    }
}

static int dock_create_window(DockScreen *screen, int index)
{
    Visual *default_visual = DefaultVisual(dock_state.dpy,
                                           DefaultScreen(dock_state.dpy));
    Visual *visual = NULL;
    XRenderPictFormat *format = NULL;
    Colormap cmap = None;
    XSetWindowAttributes attributes;
    unsigned long mask;
    int depth;
    cairo_surface_t *surface;
    cairo_t *cr;

    visual = dock_argb_visual(&format);
    if (!visual) {
        visual = default_visual;
        depth = DefaultDepth(dock_state.dpy, DefaultScreen(dock_state.dpy));
    } else {
        depth = 32;
        cmap = XCreateColormap(dock_state.dpy,
                               RootWindow(dock_state.dpy, DefaultScreen(dock_state.dpy)),
                               visual, AllocNone);
    }

    memset(&attributes, 0, sizeof(attributes));
    attributes.override_redirect = False;
    attributes.event_mask = ExposureMask | ButtonPressMask | StructureNotifyMask;
    attributes.background_pixel = 0;
    attributes.border_pixel = 0;
    attributes.colormap = cmap;
    mask = CWOverrideRedirect | CWEventMask | CWBackPixel | CWBorderPixel;
    if (cmap != None)
        mask |= CWColormap;

    screen->win = XCreateWindow(dock_state.dpy,
                                RootWindow(dock_state.dpy, DefaultScreen(dock_state.dpy)),
                                screen->x, screen->y, (unsigned)screen->w,
                                (unsigned)screen->h, 0, depth, InputOutput,
                                visual, mask, &attributes);
    if (screen->win == None)
        return 0;
    screen->visual = visual;
    screen->depth = depth;
    screen->colormap = cmap;
    screen->xrender_format = format;

    if (format) {
        surface = cairo_xlib_surface_create_with_xrender_format(
            dock_state.dpy, screen->win, DefaultScreenOfDisplay(dock_state.dpy),
            format, screen->w, screen->h);
    } else {
        surface = cairo_xlib_surface_create(dock_state.dpy, screen->win, visual,
                                            screen->w, screen->h);
    }
    if (!surface || cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        if (surface)
            cairo_surface_destroy(surface);
        XDestroyWindow(dock_state.dpy, screen->win);
        screen->win = None;
        return 0;
    }
    cr = cairo_create(surface);
    if (!cr || cairo_status(cr) != CAIRO_STATUS_SUCCESS) {
        if (cr)
            cairo_destroy(cr);
        cairo_surface_destroy(surface);
        XDestroyWindow(dock_state.dpy, screen->win);
        screen->win = None;
        return 0;
    }
    screen->surface = surface;
    screen->cr = cr;

    dock_set_window_properties(screen, index);
    dock_update_strut(screen);
    dock_paint_full(screen);
    XMapRaised(dock_state.dpy, screen->win);
    XFlush(dock_state.dpy);
    screen->configured = 1;
    return 1;
}

static int dock_screen_for_window(Window window)
{
    int i;
    for (i = 0; i < DOCK_SCREEN_COUNT; i++) {
        if (dock_state.screens[i].configured &&
            dock_state.screens[i].win == window)
            return i;
    }
    return -1;
}

static void dock_handle_event(XEvent *event)
{
    int index;
    DockScreen *screen;

    switch (event->type) {
    case Expose:
        index = dock_screen_for_window(event->xexpose.window);
        if (index < 0)
            return;
        screen = &dock_state.screens[index];
        {
            DockRect rect;
            rect.x = event->xexpose.x;
            rect.y = event->xexpose.y;
            rect.width = event->xexpose.width;
            rect.height = event->xexpose.height;
            dock_rect_clip(&rect, screen->w, screen->h);
            dock_paint_rect(screen, &rect, screen->painted);
            XFlush(dock_state.dpy);
        }
        break;
    case ConfigureNotify:
        index = dock_screen_for_window(event->xconfigure.window);
        if (index < 0)
            return;
        screen = &dock_state.screens[index];
        {
            int resized = screen->w != event->xconfigure.width ||
                          screen->h != event->xconfigure.height;
            // Reparented i3 ConfigureNotify coordinates are relative to the frame.
            screen->w = event->xconfigure.width;
            screen->h = event->xconfigure.height;
            if (resized)
                dock_surface_recreate(screen);
            if (resized) dock_update_strut(screen);
            dock_paint_full(screen);
            XFlush(dock_state.dpy);
        }
        break;
    case ButtonPress:
        index = dock_screen_for_window(event->xbutton.window);
        if (index < 0)
            return;
        screen = &dock_state.screens[index];
        {
            const GPtrArray *items =
                screen->painted->len ? screen->painted : screen->frames;
            guint i = items->len;
            while (i > 0) {
                const DockItem *item =
                    (const DockItem *)g_ptr_array_index(items, --i);
                if (item->id != 0 && event->xbutton.x >= item->x &&
                    event->xbutton.x < item->x + item->width &&
                    event->xbutton.y >= item->y &&
                    event->xbutton.y < item->y + item->height) {
                    bar_click(index, item->id, event->xbutton.button,
                              event->xbutton.x_root, event->xbutton.y_root);
                    break;
                }
            }
        }
        break;
    default:
        break;
    }
}

static gboolean dock_io_event(GIOChannel *source, GIOCondition condition,
                              gpointer data)
{
    (void)source;
    (void)data;

    if (!dock_state.dpy || (condition & (G_IO_HUP | G_IO_ERR | G_IO_NVAL)))
        return G_SOURCE_REMOVE;
    while (XPending(dock_state.dpy)) {
        XEvent event;
        XNextEvent(dock_state.dpy, &event);
        dock_handle_event(&event);
    }
    return G_SOURCE_CONTINUE;
}

int bar_dock_init(void)
{
    Display *dpy;
    char *resources;
    double dpi;
    PangoFontMap *font_map;
    XRenderPictFormat *argb_format = NULL;
    Visual *argb_visual;
    int i;

    if (dock_state.ready)
        return 1;

    XrmInitialize();
    dpy = XOpenDisplay(NULL);
    if (!dpy)
        return 0;
    dock_state.dpy = dpy;
    dock_state.root_w = DisplayWidth(dpy, DefaultScreen(dpy));
    dock_state.root_h = DisplayHeight(dpy, DefaultScreen(dpy));

    {
        Atom resource_atom = XInternAtom(dpy, "RESOURCE_MANAGER", False);
        Atom actual_type = None;
        int actual_format = 0;
        unsigned long items = 0;
        unsigned long after = 0;
        unsigned char *data = NULL;

        resources = NULL;
        if (XGetWindowProperty(dpy, RootWindow(dpy, DefaultScreen(dpy)),
                               resource_atom, 0, 65536, False, XA_STRING,
                               &actual_type, &actual_format, &items, &after,
                               &data) == Success &&
            data && actual_format == 8) {
            resources = (char *)data;
        }
        dpi = dock_parse_dpi(resources);
        if (data)
            XFree(data);
        dock_state.dpi = dpi;
    }

    argb_visual = dock_argb_visual(&argb_format);
    {
        Visual *visual = argb_visual ? argb_visual
                                     : DefaultVisual(dpy, DefaultScreen(dpy));
        dock_state.red_mask = visual->red_mask;
        dock_state.green_mask = visual->green_mask;
        dock_state.blue_mask = visual->blue_mask;
        dock_state.alpha_mask = argb_visual ? 0xff000000UL : 0;
    }

    font_map = pango_cairo_font_map_get_default();
    if (!font_map) {
        XCloseDisplay(dpy);
        dock_state.dpy = NULL;
        return 0;
    }
    dock_state.pango = pango_font_map_create_context(font_map);
    if (!dock_state.pango) {
        XCloseDisplay(dpy);
        dock_state.dpy = NULL;
        return 0;
    }
    pango_cairo_context_set_resolution(dock_state.pango, dpi);

    for (i = 0; i < DOCK_SCREEN_COUNT; i++) {
        dock_state.fonts[i] = pango_font_description_new();
        pango_font_description_set_family(dock_state.fonts[i], DOCK_FONT_FAMILY);
        pango_font_description_set_weight(dock_state.fonts[i], PANGO_WEIGHT_BOLD);
        pango_font_description_set_size(
            dock_state.fonts[i],
            (int)(DOCK_FONT_POINTS[i] * PANGO_SCALE + 0.5));
        dock_state.screens[i].frames = dock_frames_new();
        dock_state.screens[i].painted = dock_frames_new();
    }

    dock_state.atom_strut = XInternAtom(dpy, "_NET_WM_STRUT", False);
    dock_state.atom_strut_partial = XInternAtom(dpy, "_NET_WM_STRUT_PARTIAL", False);
    dock_state.atom_net_wm_name = XInternAtom(dpy, "_NET_WM_NAME", False);
    dock_state.atom_utf8_string = XInternAtom(dpy, "UTF8_STRING", False);
    dock_state.atom_window_type = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE", False);
    dock_state.atom_window_type_dock = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE_DOCK", False);

    dock_state.channel = g_io_channel_unix_new(ConnectionNumber(dpy));
    if (!dock_state.channel) {
        bar_dock_stop();
        return 0;
    }
    g_io_channel_set_encoding(dock_state.channel, NULL, NULL);
    g_io_channel_set_buffered(dock_state.channel, FALSE);
    dock_state.source_id = g_io_add_watch(
        dock_state.channel, G_IO_IN | G_IO_HUP | G_IO_ERR, dock_io_event, NULL);
    if (!dock_state.source_id) {
        bar_dock_stop();
        return 0;
    }

    dock_state.ready = 1;
    XFlush(dpy);
    return 1;
}

void bar_dock_set(int screen, int x, int y, int width, int height)
{
    DockScreen *dock;

    if (!dock_state.ready || screen < 0 || screen >= DOCK_SCREEN_COUNT)
        return;
    dock = &dock_state.screens[screen];

    if (width <= 0 || height <= 0) {
        if (dock->win != None) {
            dock_screen_clear(dock);
            if (dock_state.dpy)
                XFlush(dock_state.dpy);
        }
        return;
    }

    if (dock->win == None) {
        if (!dock->frames) dock->frames = dock_frames_new();
        if (!dock->painted) dock->painted = dock_frames_new();
        dock->x = x;
        dock->y = y;
        dock->w = width;
        dock->h = height;
        dock_create_window(dock, screen);
        return;
    }

    if (dock->x == x && dock->y == y && dock->w == width &&
        dock->h == height)
        return;

    {
        int resized = dock->w != width || dock->h != height;
        dock->x = x;
        dock->y = y;
        dock->w = width;
        dock->h = height;
        XMoveResizeWindow(dock_state.dpy, dock->win, x, y, (unsigned)width,
                          (unsigned)height);
        if (resized)
            dock_surface_recreate(dock);
        dock_update_strut(dock);
        XFlush(dock_state.dpy);
    }
}

int bar_dock_width(int screen)
{
    if (!dock_state.ready || screen < 0 || screen >= DOCK_SCREEN_COUNT)
        return 0;
    if (!dock_state.screens[screen].configured)
        return 0;
    return dock_state.screens[screen].w;
}

int bar_measure(int screen, const char *markup)
{
    PangoLayout *layout;
    int width = 0;
    int height = 0;

    if (screen < 0 || screen >= DOCK_SCREEN_COUNT || !markup)
        return 0;
    layout = dock_cache_get(screen, markup);
    if (!layout)
        return 0;
    pango_layout_get_pixel_size(layout, &width, &height);
    (void)height;
    return width;
}

void bar_begin(int screen)
{
    if (screen < 0 || screen >= DOCK_SCREEN_COUNT)
        return;
    if (dock_state.screens[screen].frames)
        g_ptr_array_set_size(dock_state.screens[screen].frames, 0);
}

void bar_draw(int screen, int x, int width, const char *markup, const char *fg,
              const char *bg, int id)
{
    DockScreen *dock;
    DockItem *item;

    if (!dock_state.ready || screen < 0 || screen >= DOCK_SCREEN_COUNT)
        return;
    dock = &dock_state.screens[screen];
    if (!dock->configured || !dock->frames || width <= 0)
        return;

    item = g_new0(DockItem, 1);
    item->x = x;
    item->y = 0;
    item->width = width;
    item->height = dock->h;
    item->id = id;
    item->markup = g_strdup(markup ? markup : "");
    item->fg = g_strdup(fg);
    item->bg = g_strdup(bg);
    g_ptr_array_add(dock->frames, item);
}

static void dock_end_paint(DockScreen *dock, GArray *damage)
{
    guint i;

    for (i = 0; i < damage->len; i++) {
        const DockRect *rect = &g_array_index(damage, DockRect, i);
        dock_paint_rect(dock, rect, dock->frames);
    }
}

void bar_end(int screen)
{
    DockScreen *dock;
    GArray *damage;
    guint old_count;
    guint new_count;
    guint count;
    guint i;
    guint area = 0;

    if (!dock_state.ready || screen < 0 || screen >= DOCK_SCREEN_COUNT)
        return;
    dock = &dock_state.screens[screen];
    if (!dock->configured || !dock->win || !dock->frames || !dock->painted)
        return;

    damage = g_array_new(FALSE, FALSE, sizeof(DockRect));
    old_count = dock->painted->len;
    new_count = dock->frames->len;
    count = MAX(old_count, new_count);

    for (i = 0; i < count; i++) {
        if (i >= old_count) {
            const DockItem *item = (const DockItem *)g_ptr_array_index(dock->frames, i);
            DockRect rect = {item->x, item->y, item->width, item->height};
            dock_rect_clip(&rect, dock->w, dock->h);
            dock_damage_add(damage, rect);
        } else if (i >= new_count) {
            const DockItem *item = (const DockItem *)g_ptr_array_index(dock->painted, i);
            DockRect rect = {item->x, item->y, item->width, item->height};
            dock_rect_clip(&rect, dock->w, dock->h);
            dock_damage_add(damage, rect);
        } else {
            const DockItem *old_item =
                (const DockItem *)g_ptr_array_index(dock->painted, i);
            const DockItem *new_item =
                (const DockItem *)g_ptr_array_index(dock->frames, i);
            if (!dock_item_same(old_item, new_item)) {
                DockRect old_rect = {old_item->x, old_item->y, old_item->width,
                                     old_item->height};
                DockRect new_rect = {new_item->x, new_item->y, new_item->width,
                                     new_item->height};
                dock_rect_clip(&old_rect, dock->w, dock->h);
                dock_rect_clip(&new_rect, dock->w, dock->h);
                dock_damage_add(damage, old_rect);
                dock_damage_add(damage, new_rect);
            }
        }
    }

    dock->damage_rects = damage->len;
    dock->last_damage.x = 0;
    dock->last_damage.y = 0;
    dock->last_damage.width = 0;
    dock->last_damage.height = 0;
    for (i = 0; i < damage->len; i++) {
        const DockRect *rect = &g_array_index(damage, DockRect, i);
        area += (guint)rect->width * (guint)rect->height;
        if (i == 0)
            dock->last_damage = *rect;
    }
    dock->damage_area = area;

    if (damage->len) {
        dock_end_paint(dock, damage);
        dock->paint_batches++;
        dock_frames_copy(dock->painted, dock->frames);
        if (dock_state.dpy)
            XFlush(dock_state.dpy);
    } else {
        GPtrArray *swap = dock->frames;
        dock->frames = dock->painted;
        dock->painted = swap;
        g_ptr_array_set_size(dock->frames, 0);
    }
    g_array_free(damage, TRUE);
}

void bar_dock_stop(void)
{
    int i;

    if (dock_state.source_id) {
        g_source_remove(dock_state.source_id);
        dock_state.source_id = 0;
    }
    if (dock_state.channel) {
        g_io_channel_unref(dock_state.channel);
        dock_state.channel = NULL;
    }

    for (i = 0; i < DOCK_SCREEN_COUNT; i++)
        dock_screen_clear(&dock_state.screens[i]);
    if (dock_state.dpy) {
        XSync(dock_state.dpy, False);
        XCloseDisplay(dock_state.dpy);
        dock_state.dpy = NULL;
    }

    dock_cache_clear();
    for (i = 0; i < DOCK_SCREEN_COUNT; i++) {
        if (dock_state.fonts[i]) {
            pango_font_description_free(dock_state.fonts[i]);
            dock_state.fonts[i] = NULL;
        }
    }
    if (dock_state.pango) {
        g_object_unref(dock_state.pango);
        dock_state.pango = NULL;
    }
    dock_state.ready = 0;
    dock_state.root_w = 0;
    dock_state.root_h = 0;
    dock_state.alpha_mask = 0;
    dock_state.red_mask = 0;
    dock_state.green_mask = 0;
    dock_state.blue_mask = 0;
}
