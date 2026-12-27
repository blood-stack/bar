/* Standalone harness for native/dock.c. Runs only against a private Xvfb. */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/extensions/Xrender.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <glib.h>

#include "bar.h"

/* Static dock internals are intentionally visible to this single-TU harness. */
#include "dock.c"

/* Stubs for the rest of the barnative interface. */
void bar_dirty(void) {}
void bar_spawn(const char *const argv[]) { (void)argv; }
void bar_audio_init(void) {}
void bar_audio_tick(void) {}
int bar_gain(void) { return -1; }
int bar_muted(void) { return 0; }
int bar_jack(void) { return 0; }
void bar_set_gain(int percent) { (void)percent; }
void bar_set_mute(int muted) { (void)muted; }
void bar_media_init(void) {}
void bar_media_tick(void) {}
const char *bar_track(void) { return ""; }
int bar_playing(void) { return 0; }
void bar_media_displayed(void) {}
void bar_media_click(int button) { (void)button; }

static Display *dpy;

static int passes;
static int failures;

static void check(int ok, const char *name)
{
    if (ok) {
        passes++;
        printf("PASS %s\n", name);
    } else {
        failures++;
        printf("FAIL %s\n", name);
    }
}

static int near(double a, double b, double eps)
{
    return fabs(a - b) <= eps;
}

/* Button callback contract under test. */
static int click_count;
static int click_screen;
static int click_id;
static int click_button;
static int click_root_x;
static int click_root_y;

void bar_click(int screen, int id, int button, int root_x, int root_y)
{
    click_count++;
    click_screen = screen;
    click_id = id;
    click_button = button;
    click_root_x = root_x;
    click_root_y = root_y;
}

/* Private Xvfb. */
static pid_t xvfb_pid;
static char xvfb_display[32];

static int start_xvfb(void)
{
    char socket_path[64];
    char lock_path[64];
    int number;
    int i;

    for (number = 90; number < 200; number++) {
        snprintf(socket_path, sizeof(socket_path), "/tmp/.X11-unix/X%d", number);
        snprintf(lock_path, sizeof(lock_path), "/tmp/.X%d-lock", number);
        if (access(socket_path, F_OK) != 0 && access(lock_path, F_OK) != 0)
            break;
    }
    if (number >= 200)
        return 0;

    snprintf(xvfb_display, sizeof(xvfb_display), ":%d", number);
    xvfb_pid = fork();
    if (xvfb_pid < 0)
        return 0;
    if (xvfb_pid == 0) {
        int null_fd = open("/dev/null", O_WRONLY);
        if (null_fd >= 0) {
            dup2(null_fd, 1);
            dup2(null_fd, 2);
        }
        execlp("Xvfb", "Xvfb", xvfb_display, "-screen", "0",
               "7808x1080x24", "+extension", "RENDER", "-nolisten", "tcp",
               (char *)NULL);
        _exit(127);
    }

    for (i = 0; i < 500; i++) {
        if (access(socket_path, F_OK) == 0) {
            setenv("DISPLAY", xvfb_display, 1);
            return 1;
        }
        g_usleep(10000);
    }
    kill(xvfb_pid, SIGTERM);
    waitpid(xvfb_pid, NULL, 0);
    xvfb_pid = 0;
    return 0;
}

static void stop_xvfb(void)
{
    if (xvfb_pid > 0) {
        kill(xvfb_pid, SIGTERM);
        waitpid(xvfb_pid, NULL, 0);
        xvfb_pid = 0;
    }
}

static void pump(int milliseconds)
{
    int i;
    for (i = 0; i < milliseconds / 10; i++) {
        while (g_main_context_iteration(NULL, FALSE))
            ;
        if (dock_state.dpy)
            XFlush(dock_state.dpy);
        g_usleep(10000);
    }
}

static unsigned long *window_property(Window window, Atom property, int *count)
{
    Atom type = None;
    int format = 0;
    unsigned long items = 0;
    unsigned long after = 0;
    unsigned char *data = NULL;
    unsigned long *result;

    *count = 0;
    if (XGetWindowProperty(dpy, window, property, 0, 32, False,
                           AnyPropertyType, &type, &format, &items, &after,
                           &data) != Success)
        return NULL;
    if (format != 32 || !data) {
        if (data)
            XFree(data);
        return NULL;
    }
    result = (unsigned long *)calloc(items ? items : 1, sizeof(unsigned long));
    if (result)
        memcpy(result, data, items * sizeof(unsigned long));
    XFree(data);
    *count = (int)items;
    return result;
}

static unsigned long pixel_at(Window window, int x, int y)
{
    XImage *image;
    unsigned long pixel;

    image = XGetImage(dpy, window, x, y, 1, 1, AllPlanes, ZPixmap);
    if (!image)
        return 0;
    pixel = XGetPixel(image, 0, 0);
    XDestroyImage(image);
    return pixel;
}

static int channel(unsigned long pixel, unsigned long mask)
{
    unsigned long value;
    unsigned long maximum;
    int shift;

    if (!mask)
        return 0;
    shift = __builtin_ctzl(mask);
    value = (pixel & mask) >> shift;
    maximum = mask >> shift;
    return (int)((value * 255UL + maximum / 2) / maximum);
}

static void test_paint_alpha(void)
{
    cairo_surface_t *surface;
    cairo_t *cr;
    DockScreen probe;
    DockRect rect = {0, 0, 16, 16};
    unsigned int *data;
    unsigned int pixel;

    memset(&probe, 0, sizeof(probe));
    probe.w = 16;
    probe.h = 16;
    surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 16, 16);
    cr = cairo_create(surface);
    probe.cr = cr;
    dock_paint_rect(&probe, &rect, NULL);
    cairo_surface_flush(surface);
    data = (unsigned int *)cairo_image_surface_get_data(surface);
    pixel = data[0];
    if ((pixel >> 24) != 0xcc || (pixel & 0x00ffffffU) != 0)
        printf("DIAG argb=0x%08x\n", pixel);
    check((pixel >> 24) == 0xcc && (pixel & 0x00ffffffU) == 0,
          "dock paint uses alpha cc background");
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
}

static void test_dpi_parser(void)
{
    check(near(dock_parse_dpi(NULL), 135.0, 0.001), "dpi defaults to 135");
    check(near(dock_parse_dpi("Xft.dpi:\t192\n"), 192.0, 0.001),
          "dpi reads Xft.dpi resource");
    check(near(dock_parse_dpi("! comment\nXft.dpi: 144.5\n"), 144.5, 0.001),
          "dpi ignores comments");
}

static void test_windows(void)
{
    static const char *titles[3] = {
        "Blood bar HDMI-0", "Blood bar DVI-D-0", "Blood bar DP-2"
    };
    const int xs[3] = {0, 1920, 3968};
    const int ys[3] = {1080 - 88, 1080 - 77, 1080 - 112};
    const int ws[3] = {1920, 2048, 3840};
    const int hs[3] = {88, 77, 112};
    int i;

    for (i = 0; i < 3; i++)
        bar_dock_set(i, xs[i], ys[i], ws[i], hs[i]);
    pump(200);

    for (i = 0; i < 3; i++) {
        DockScreen *screen = &dock_state.screens[i];
        Window root = None;
        int x = 0, y = 0;
        unsigned int width = 0, height = 0, border = 0, depth = 0;
        XWindowAttributes attributes;
        XRenderPictFormat *format;
        char *name = NULL;
        XClassHint hint = {0};
        unsigned long *strut;
        int count = 0;
        char label[128];

        snprintf(label, sizeof(label), "screen %d configured", i);
        check(screen->configured && screen->win != None, label);
        snprintf(label, sizeof(label), "screen %d width", i);
        check(bar_dock_width(i) == ws[i], label);
        if (!screen->win)
            continue;

        snprintf(label, sizeof(label), "screen %d ARGB depth", i);
        check(XGetWindowAttributes(dpy, screen->win, &attributes) != 0 &&
              attributes.depth == 32, label);

        format = XRenderFindVisualFormat(dpy, attributes.visual);
        snprintf(label, sizeof(label), "screen %d ARGB visual", i);
        check(format != NULL && format->type == PictTypeDirect &&
              format->direct.alphaMask != 0, label);

        snprintf(label, sizeof(label), "screen %d geometry", i);
        check(XGetGeometry(dpy, screen->win, &root, &x, &y,
                           &width, &height, &border, &depth) != 0 &&
              x == xs[i] && y == ys[i] && (int)width == ws[i] &&
              (int)height == hs[i] && depth == 32, label);

        snprintf(label, sizeof(label), "screen %d title", i);
        check(XFetchName(dpy, screen->win, &name) != 0 && name &&
              strcmp(name, titles[i]) == 0, label);
        if (name)
            XFree(name);

        snprintf(label, sizeof(label), "screen %d WM_CLASS", i);
        check(XGetClassHint(dpy, screen->win, &hint) != 0 &&
              hint.res_name && strcmp(hint.res_name, "BloodBar") == 0 &&
              hint.res_class && strcmp(hint.res_class, "BloodBar") == 0,
              label);
        if (hint.res_name)
            XFree(hint.res_name);
        if (hint.res_class)
            XFree(hint.res_class);

        strut = window_property(screen->win,
                                XInternAtom(dpy, "_NET_WM_STRUT_PARTIAL", False),
                                &count);
        snprintf(label, sizeof(label), "screen %d offset bottom strut", i);
        check(strut && count == 12 && (int)strut[3] == hs[i] &&
              (int)strut[10] == xs[i] &&
              (int)strut[11] == xs[i] + ws[i] - 1, label);
        free(strut);
    }
}

static void test_expose_and_damage(void)
{
    DockScreen *screen = &dock_state.screens[0];
    unsigned long pixel;
    guint batches;
    guint red, green, blue;

    screen->paint_batches = 0;
    screen->damage_rects = 0;
    bar_begin(0);
    bar_draw(0, 100, 400, "<b>TEST</b>", "#ffffffff", "#ff0000ff", 7);
    bar_draw(0, 600, 200, "<i>hi</i>", "#ffffffff", NULL, 0);
    bar_end(0);
    XSync(dpy, False);

    check(screen->paint_batches == 1 && screen->damage_rects >= 1,
          "first frame paints changed regions");
    pixel = pixel_at(screen->win, 110, 5);
    red = dock_state.alpha_mask ? channel(pixel, dock_state.red_mask) : 0;
    green = dock_state.alpha_mask ? channel(pixel, dock_state.green_mask) : 0;
    blue = dock_state.alpha_mask ? channel(pixel, dock_state.blue_mask) : 0;
    check(red > 200 && green < 60 && blue < 60, "block background rendered");

    XClearArea(dpy, screen->win, 0, 0, 0, 0, True);
    pump(50);
    check(channel(pixel_at(screen->win, 110, 5), dock_state.red_mask) < 60,
          "clear removes painted block");
    {
        XEvent expose;
        memset(&expose, 0, sizeof(expose));
        expose.xexpose.type = Expose;
        expose.xexpose.display = dpy;
        expose.xexpose.window = screen->win;
        expose.xexpose.x = 0;
        expose.xexpose.y = 0;
        expose.xexpose.width = screen->w;
        expose.xexpose.height = screen->h;
        expose.xexpose.count = 0;
        XSendEvent(dpy, screen->win, True, ExposureMask, &expose);
        XFlush(dpy);
        pump(100);
    }
    pixel = pixel_at(screen->win, 110, 5);
    check(channel(pixel, dock_state.red_mask) > 200,
          "expose repaints displayed frames");

    batches = screen->paint_batches;
    bar_begin(0);
    bar_draw(0, 100, 400, "<b>TEST</b>", "#ffffffff", "#ff0000ff", 7);
    bar_draw(0, 600, 200, "<i>hi</i>", "#ffffffff", NULL, 0);
    bar_end(0);
    XSync(dpy, False);
    check(screen->damage_rects == 0,
          "unchanged frame produces no damage");
    check(screen->paint_batches == batches,
          "unchanged frame does not repaint");

    bar_begin(0);
    bar_draw(0, 100, 400, "<b>TEST</b>", "#ffffffff", "#ff0000ff", 7);
    bar_draw(0, 600, 200, "<i>bye</i>", "#ffffffff", NULL, 0);
    bar_end(0);
    XSync(dpy, False);
    check(screen->damage_rects == 1 &&
          screen->last_damage.x == 600 &&
          screen->last_damage.width == 200 &&
          screen->last_damage.height == screen->h,
          "only changed block is damaged");
    check(screen->paint_batches == batches + 1,
          "changed block repaints once");
}

static void test_click(void)
{
    DockScreen *screen = &dock_state.screens[0];
    XEvent event;
    int root_x;
    int root_y;

    click_count = 0;
    memset(&event, 0, sizeof(event));
    event.xbutton.type = ButtonPress;
    event.xbutton.display = dpy;
    event.xbutton.window = screen->win;
    event.xbutton.root = DefaultRootWindow(dpy);
    event.xbutton.subwindow = None;
    event.xbutton.time = CurrentTime;
    event.xbutton.x = 200;
    event.xbutton.y = screen->h / 2;
    event.xbutton.x_root = screen->x + 200;
    event.xbutton.y_root = screen->y + screen->h / 2;
    event.xbutton.state = 0;
    event.xbutton.button = 1;
    event.xbutton.same_screen = True;
    XSendEvent(dpy, screen->win, True, ButtonPressMask, &event);
    XFlush(dpy);
    pump(100);

    root_x = screen->x + 200;
    root_y = screen->y + screen->h / 2;
    check(click_count == 1 && click_screen == 0 && click_id == 7 &&
          click_button == 1 && click_root_x == root_x &&
          click_root_y == root_y, "button delivered with root coordinates");

    click_count = 0;
    event.xbutton.x = 700;
    event.xbutton.y = 5;
    event.xbutton.x_root = screen->x + 700;
    event.xbutton.y_root = screen->y + 5;
    XSendEvent(dpy, screen->win, True, ButtonPressMask, &event);
    XFlush(dpy);
    pump(100);
    check(click_count == 0, "inert block ignores button");
}

static void test_resize_and_remove(void)
{
    DockScreen *screen = &dock_state.screens[0];
    Window root = None;
    int x = 0, y = 0;
    unsigned int width = 0, height = 0, border = 0, depth = 0;
    unsigned long *strut;
    int count = 0;

    bar_dock_set(0, 10, 1080 - 95, 1880, 95);
    pump(100);

    check(dock_state.screens[0].w == 1880 && dock_state.screens[0].h == 95 &&
          dock_state.screens[0].x == 10 && dock_state.screens[0].y == 1080 - 95,
          "resize updates dock rectangle");
    check(XGetGeometry(dpy, screen->win, &root, &x, &y,
                       &width, &height, &border, &depth) != 0 &&
          x == 10 && y == 1080 - 95 && (int)width == 1880 &&
          (int)height == 95, "resize updates X window");
    strut = window_property(screen->win,
                            XInternAtom(dpy, "_NET_WM_STRUT_PARTIAL", False),
                            &count);
    check(strut && count == 12 && (int)strut[3] == 95 &&
          (int)strut[10] == 10 && (int)strut[11] == 1889,
          "resize updates offset bottom strut");
    free(strut);

    bar_dock_set(1, 0, 0, 0, 0);
    pump(50);
    check(bar_dock_width(1) == 0 && dock_state.screens[1].win == None &&
          !dock_state.screens[1].configured, "width zero removes dock");
}

static void test_cache_and_measure(void)
{
    int i;
    int measured;

    measured = bar_measure(0, "<b>measure</b>");
    check(measured > 0, "Pango measurement is positive");

    for (i = 0; i < 200; i++) {
        char markup[128];
        snprintf(markup, sizeof(markup),
                 "<span foreground=\"#%06x\">unique-%d</span>", i * 7919 % 0xffffff, i);
        bar_measure(0, markup);
    }
    check(dock_state.cache_count <= DOCK_CACHE_MAX && dock_state.cache_count > 0,
          "layout cache stays bounded");
}

static void test_dpi_resource_and_stop(void)
{
    Display *resource_display;
    Atom resource_atom;
    const char *resources = "Xft.dpi:\t144\n";

    bar_dock_stop();
    check(!dock_state.ready && dock_state.dpy == NULL, "stop releases display");
    bar_dock_stop();
    check(!dock_state.ready, "second stop is harmless");

    resource_display = XOpenDisplay(NULL);
    if (!resource_display) {
        check(0, "resource display available");
        return;
    }
    resource_atom = XInternAtom(resource_display, "RESOURCE_MANAGER", False);
    XChangeProperty(resource_display, DefaultRootWindow(resource_display),
                    resource_atom, XA_STRING, 8, PropModeReplace,
                    (const unsigned char *)resources, (int)strlen(resources));
    XSync(resource_display, False);
    XCloseDisplay(resource_display);

    check(bar_dock_init() != 0 && near(dock_state.dpi, 144.0, 0.001),
          "init reads live Xft.dpi");
    bar_dock_stop();
    check(!dock_state.ready && dock_state.dpy == NULL,
          "stop after live dpi release");
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);

    test_dpi_parser();
    if (!start_xvfb()) {
        printf("FAIL could not start private Xvfb\n");
        return 2;
    }
    dpy = XOpenDisplay(NULL);
    if (!dpy) {
        printf("FAIL could not open private Xvfb display\n");
        stop_xvfb();
        return 2;
    }
    check(DisplayWidth(dpy, DefaultScreen(dpy)) == 7808 &&
          DisplayHeight(dpy, DefaultScreen(dpy)) == 1080,
          "Xvfb root has synthetic output size");
    test_paint_alpha();
    check(bar_dock_init() != 0, "dock init connects");
    check(near(dock_state.dpi, 135.0, 0.001), "dock init defaults to 135 dpi");
    check(dock_state.source_id != 0, "dock registers main-loop fd source");
    check(dock_state.screens[0].win == None, "init does not discover outputs");

    test_windows();
    test_expose_and_damage();
    test_click();
    test_resize_and_remove();
    test_cache_and_measure();

    test_dpi_resource_and_stop();
    if (dpy) {
        XCloseDisplay(dpy);
        dpy = NULL;
    }
    stop_xvfb();

    printf("\n%d passed, %d failed\n", passes, failures);
    return failures ? 1 : 0;
}
