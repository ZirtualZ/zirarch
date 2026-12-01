#define _POSIX_C_SOURCE 200809L

#include <gtk/gtk.h>
#include <gdk/x11/gdkx.h>
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static GtkWidget *clock_label;
static GtkWidget *date_label;
static GtkWidget *battery_label;
static GtkWidget *lock_root;
static int lock_slide_top = -1280;
static GtkApplication *lock_application;

static gboolean lock_slide(gpointer data)
{
    (void)data;
    lock_slide_top += 64;
    if (lock_slide_top >= 0) {
        gtk_widget_set_margin_top(lock_root, 0);
        return G_SOURCE_REMOVE;
    }
    gtk_widget_set_margin_top(lock_root, lock_slide_top);
    return G_SOURCE_CONTINUE;
}

static void lock_raise(GtkWidget *window)
{
    GdkSurface *surface = gtk_native_get_surface(GTK_NATIVE(window));
    if (surface == NULL || !GDK_IS_X11_SURFACE(surface)) return;
    GdkDisplay *gdk_display = gdk_surface_get_display(surface);
    Display *display = gdk_x11_display_get_xdisplay(gdk_display);
    Window xid = gdk_x11_surface_get_xid(surface);
    Atom above = XInternAtom(display, "_NET_WM_STATE_ABOVE", False);
    Atom state = XInternAtom(display, "_NET_WM_STATE", False);
    unsigned long value = (unsigned long)above;
    XChangeProperty(display, xid, state, XA_ATOM, 32,
                    PropModeReplace, (unsigned char *)&value, 1);
    XRaiseWindow(display, xid);
    XSetInputFocus(display, xid, RevertToPointerRoot, CurrentTime);
    XFlush(display);
}

static void lock_mapped(GtkWidget *window, gpointer data)
{
    (void)data;
    lock_raise(window);
}

static void lock_focus_changed(GObject *object, GParamSpec *spec, gpointer data)
{
    (void)spec;
    GtkWidget *window = GTK_WIDGET(object);
    gboolean has_focus =
        gtk_widget_has_focus(window);
    if (!has_focus) lock_raise(window);
    (void)data;
}

static void unlock_home(void)
{
    Display *display = XOpenDisplay(NULL);
    if (display == NULL) return;
    Atom owner = XInternAtom(display,
                             "_FIELD_DESKTOP_COMMAND_OWNER", False);
    Atom command = XInternAtom(display,
                               "_FIELD_DESKTOP_COMMAND", False);
    Window window = XGetSelectionOwner(display, owner);
    if (window != None) {
        XClientMessageEvent message;
        memset(&message, 0, sizeof(message));
        message.type = ClientMessage;
        message.window = window;
        message.message_type = command;
        message.format = 32;
        message.data.l[0] = 3;
        XSendEvent(display, window, False, NoEventMask, (XEvent *)&message);
        XFlush(display);
    }
    XCloseDisplay(display);
}

static void lock_swiped(GtkGestureSwipe *gesture, gdouble velocity_x,
                        gdouble velocity_y, gpointer data)
{
    (void)gesture;
    (void)velocity_x;
    (void)data;
    if (velocity_y < -300.0) unlock_home();
}

static gboolean update_lock(gpointer data)
{
    if (access("/run/fieldm-screen-blanked", F_OK) == 0) {
        return G_SOURCE_REMOVE;
    }
    time_t now = time(NULL);
    struct tm local;
    char clock_text[16], date_text[64], battery_text[64];
    FILE *file;
    int capacity = -1;
    char status[32] = "unknown";
    localtime_r(&now, &local);
    strftime(clock_text, sizeof(clock_text), "%H:%M", &local);
    strftime(date_text, sizeof(date_text), "%A, %B %e", &local);
    gtk_label_set_text(GTK_LABEL(clock_label), clock_text);
    gtk_label_set_text(GTK_LABEL(date_label), date_text);
    file = fopen("/sys/class/power_supply/battery/capacity", "r");
    if (file != NULL) {
        fscanf(file, "%d", &capacity);
        fclose(file);
    }
    file = fopen("/sys/class/power_supply/battery/status", "r");
    if (file != NULL) {
        if (fgets(status, sizeof(status), file)) {
            status[strcspn(status, "\r\n")] = '\0';
        }
        fclose(file);
    }
    snprintf(battery_text, sizeof(battery_text), "Battery %d%% %s",
             capacity >= 0 ? capacity : 0, status);
    gtk_label_set_text(GTK_LABEL(battery_label), battery_text);
    return G_SOURCE_CONTINUE;
}

int main(int argc, char **argv)
{
    GtkApplication *application =
        gtk_application_new("org.zirarch.Lock",
                            G_APPLICATION_DEFAULT_FLAGS);
    lock_application = application;
    GApplication *app = G_APPLICATION(application);
    GtkWidget *window = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(window), "Zirarch Lock");
    gtk_window_set_decorated(GTK_WINDOW(window), FALSE);
    gtk_window_fullscreen(GTK_WINDOW(window));
    gtk_window_set_modal(GTK_WINDOW(window), TRUE);

    GtkCssProvider *css = gtk_css_provider_new();
    char *css_text = NULL;
    g_file_get_contents("/usr/share/fieldm/fieldm.css",
                        &css_text, NULL, NULL);
    if (css_text != NULL) {
        gtk_css_provider_load_from_string(css, css_text);
        g_free(css_text);
    } else {
        gtk_css_provider_load_from_string(css,
            "* { background: #161513; color: #EAE6DD; } "
            "button { border: 2px solid #EAE6DD; min-height: 96px; }");
    }
    gtk_style_context_add_provider_for_display(
        gdk_display_get_default(), GTK_STYLE_PROVIDER(css),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 18);
    lock_root = root;
    gtk_widget_set_margin_top(root, lock_slide_top);
    gtk_widget_set_halign(root, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(root, GTK_ALIGN_CENTER);
    clock_label = gtk_label_new("--:--");
    gtk_widget_add_css_class(clock_label, "lock-clock");
    date_label = gtk_label_new("");
    battery_label = gtk_label_new("");
    GtkWidget *unlock = gtk_label_new(
        "Swipe up / press Home to unlock");
    gtk_label_set_xalign(GTK_LABEL(unlock), 0.5f);
    gtk_box_append(GTK_BOX(root), clock_label);
    gtk_box_append(GTK_BOX(root), date_label);
    gtk_box_append(GTK_BOX(root), battery_label);
    gtk_box_append(GTK_BOX(root), unlock);

    GtkGestureSwipe *swipe =
        GTK_GESTURE_SWIPE(gtk_gesture_swipe_new());
    gtk_widget_add_controller(root, GTK_EVENT_CONTROLLER(swipe));
    g_signal_connect(swipe, "swipe",
                     G_CALLBACK(lock_swiped), NULL);

    gtk_window_set_child(GTK_WINDOW(window), root);
    g_signal_connect(window, "destroy",
                     G_CALLBACK(g_application_quit), lock_application);
    g_signal_connect(window, "map", G_CALLBACK(lock_mapped), NULL);
    g_signal_connect(window, "notify::has-focus",
                     G_CALLBACK(lock_focus_changed), NULL);
    update_lock(NULL);
    g_timeout_add_seconds(30, update_lock, NULL);
    gtk_widget_set_visible(window, TRUE);
    g_timeout_add(16, lock_slide, NULL);

    g_signal_connect_swapped(application, "activate",
                             G_CALLBACK(gtk_window_present), window);
    int status = g_application_run(app, argc, argv);
    g_object_unref(application);
    return status;
}
