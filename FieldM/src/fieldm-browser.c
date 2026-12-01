#define _POSIX_C_SOURCE 200809L

#include <gtk/gtk.h>
#include <webkit2/webkit2.h>
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <sys/file.h>
#include <time.h>
#include <unistd.h>

typedef struct {
    GtkWidget *window;
    GtkWidget *url;
    GtkWidget *progress;
    GtkWidget *reload_stop;
    WebKitWebView *web;
    char *zoom_text;
    int desktop;
} BrowserState;

static int dark_theme(void)
{
    FILE *file = fopen("/root/.config/simple-desktop/features", "r");
    char line[128];
    int dark = 0;
    if (file == NULL) return 0;
    while (fgets(line, sizeof(line), file)) {
        if (strncmp(line, "theme=dark", 10) == 0) dark = 1;
    }
    fclose(file);
    return dark;
}

static int browser_activate_existing(void)
{
    Display *display = XOpenDisplay(NULL);
    if (display == NULL) return 0;
    Window root = DefaultRootWindow(display);
    Atom client_list = XInternAtom(display, "_NET_CLIENT_LIST", False);
    Atom active_window = XInternAtom(display, "_NET_ACTIVE_WINDOW", False);
    Atom actual_type;
    int actual_format;
    unsigned long count, bytes_after;
    unsigned char *value = NULL;
    int found = 0;
    if (XGetWindowProperty(display, root, client_list, 0, 1024, False,
                           XA_WINDOW, &actual_type, &actual_format,
                           &count, &bytes_after, &value) == Success &&
        value != NULL && actual_type == XA_WINDOW && actual_format == 32) {
        Window *clients = (Window *)value;
        for (unsigned long i = 0; i < count && !found; ++i) {
            XClassHint hint = {0};
            if (XGetClassHint(display, clients[i], &hint)) {
                if ((hint.res_name != NULL &&
                     strstr(hint.res_name, "fieldm-browser") != NULL) ||
                    (hint.res_class != NULL &&
                     strstr(hint.res_class, "fieldm-browser") != NULL)) {
                    XEvent event;
                    memset(&event, 0, sizeof(event));
                    event.xclient.type = ClientMessage;
                    event.xclient.window = clients[i];
                    event.xclient.message_type = active_window;
                    event.xclient.format = 32;
                    event.xclient.data.l[0] = 1;
                    event.xclient.data.l[1] = CurrentTime;
                    XSendEvent(display, root, False,
                               SubstructureRedirectMask |
                               SubstructureNotifyMask, &event);
                    XRaiseWindow(display, clients[i]);
                    XSetInputFocus(display, clients[i],
                                   RevertToPointerRoot, CurrentTime);
                    XFlush(display);
                    found = 1;
                }
                if (hint.res_name != NULL) XFree(hint.res_name);
                if (hint.res_class != NULL) XFree(hint.res_class);
            }
        }
    }
    if (value != NULL) XFree(value);
    XCloseDisplay(display);
    return found;
}

static void load_uri(BrowserState *state, const char *text)
{
    char uri[2048];
    const char *cursor = text;
    while (isspace((unsigned char)*cursor)) cursor++;
    if (cursor[0] == '\0') return;
    if (strstr(cursor, "://") != NULL ||
        strncmp(cursor, "about:", 6) == 0 ||
        strncmp(cursor, "file:", 5) == 0) {
        snprintf(uri, sizeof(uri), "%s", cursor);
    } else if (strchr(cursor, '.') != NULL && strchr(cursor, ' ') == NULL) {
        snprintf(uri, sizeof(uri), "https://%s", cursor);
    } else {
        char encoded[1024];
        char *p = encoded;
        for (; *cursor && (size_t)(p - encoded) < sizeof(encoded) - 4; cursor++) {
            if (isalnum((unsigned char)*cursor) || strchr("-._~", *cursor)) {
                *p++ = *cursor;
            } else {
                p += snprintf(p, 4, "%%%02X", (unsigned char)*cursor);
            }
        }
        *p = '\0';
        snprintf(uri, sizeof(uri),
                 "https://lite.duckduckgo.com/lite/?q=%s", encoded);
    }
    webkit_web_view_load_uri(state->web, uri);
}

static gboolean url_activate(GtkWidget *entry, BrowserState *state)
{
    load_uri(state, gtk_entry_get_text(GTK_ENTRY(entry)));
    gtk_editable_select_region(GTK_EDITABLE(entry), 0, -1);
    return TRUE;
}

static void url_focus(GtkWidget *entry, gpointer data)
{
    gtk_editable_select_region(GTK_EDITABLE(entry), 0, -1);
    (void)data;
}

static void back_clicked(GtkButton *button, BrowserState *state)
{
    (void)button;
    if (webkit_web_view_can_go_back(state->web))
        webkit_web_view_go_back(state->web);
    else
        gtk_window_close(GTK_WINDOW(state->window));
}

static gboolean browser_delete_event(GtkWidget *window, GdkEvent *event,
                                     BrowserState *state)
{
    (void)window;
    (void)event;
    (void)state;
    gtk_main_quit();
    return FALSE;
}

static gboolean browser_key_press(GtkWidget *window, GdkEventKey *event,
                                  BrowserState *state)
{
    (void)window;
    if ((event->state & GDK_MOD1_MASK) &&
        event->keyval == GDK_KEY_Left) {
        if (webkit_web_view_can_go_back(state->web))
            webkit_web_view_go_back(state->web);
        else
            gtk_window_close(GTK_WINDOW(state->window));
        return TRUE;
    }
    return FALSE;
}

static void browser_close_clicked(GtkMenuItem *item, BrowserState *state)
{
    (void)item;
    gtk_window_close(GTK_WINDOW(state->window));
}

static void forward_clicked(GtkButton *button, BrowserState *state)
{
    (void)button;
    if (webkit_web_view_can_go_forward(state->web))
        webkit_web_view_go_forward(state->web);
}

static void reload_stop_clicked(GtkButton *button, BrowserState *state)
{
    (void)button;
    if (webkit_web_view_is_loading(state->web))
        webkit_web_view_stop_loading(state->web);
    else
        webkit_web_view_reload(state->web);
}

static void title_changed(WebKitWebView *web, GParamSpec *spec,
                          BrowserState *state)
{
    (void)spec;
    const char *title = webkit_web_view_get_title(web);
    gtk_window_set_title(GTK_WINDOW(state->window),
                         title != NULL && title[0] != '\0'
                             ? title : "Browser");
}

static void uri_changed(WebKitWebView *web, GParamSpec *spec,
                        BrowserState *state)
{
    (void)spec;
    const char *uri = webkit_web_view_get_uri(web);
    if (uri != NULL) gtk_entry_set_text(GTK_ENTRY(state->url), uri);
}

static void progress_changed(WebKitWebView *web, GParamSpec *spec,
                             BrowserState *state)
{
    (void)spec;
    double progress = webkit_web_view_get_estimated_load_progress(web);
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(state->progress), progress);
}

static void loading_changed(WebKitWebView *web, GParamSpec *spec,
                            BrowserState *state)
{
    (void)spec;
    gtk_button_set_label(GTK_BUTTON(state->reload_stop),
                         webkit_web_view_is_loading(web) ? "Stop" : "Reload");
}

static char *download_name(WebKitDownload *download)
{
    const char *destination =
        webkit_download_get_destination(download);
    char *filename = NULL;
    if (destination != NULL) {
        char *path = g_filename_from_uri(destination, NULL, NULL);
        if (path != NULL) {
            filename = g_path_get_basename(path);
            g_free(path);
        }
    }
    if (filename == NULL || filename[0] == '\0') {
        WebKitURIResponse *response =
            webkit_download_get_response(download);
        const char *suggested =
            response != NULL
            ? webkit_uri_response_get_suggested_filename(response)
            : NULL;
        g_free(filename);
        filename = g_strdup(suggested != NULL ? suggested : "download");
    }
    return filename;
}

static void notify_download(WebKitDownload *download,
                            BrowserState *state, const char *phase)
{
    char *filename = download_name(download);
    char *message = g_strdup_printf("%s: %s",
                                    phase, filename);
    char *argv[] = {
        "/usr/bin/fieldm-notify",
        message,
        NULL
    };
    g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH,
                  NULL, NULL, NULL, NULL);
    g_free(message);
    g_free(filename);
    (void)state;
}

static void download_finished(WebKitDownload *download, BrowserState *state)
{
    notify_download(download, state, "Download finished");
    char path[128];
    g_snprintf(path, sizeof(path), "/run/fieldm-downloads/%lu",
               (unsigned long)GPOINTER_TO_SIZE(download));
    unlink(path);
}

static void download_failed(WebKitDownload *download,
                            GError *error, BrowserState *state)
{
    (void)error;
    notify_download(download, state, "Download failed");
    char path[128];
    g_snprintf(path, sizeof(path), "/run/fieldm-downloads/%lu",
               (unsigned long)GPOINTER_TO_SIZE(download));
    unlink(path);
}

static void download_started(WebKitWebContext *context, WebKitDownload *download,
                             BrowserState *state)
{
    (void)context;
    mkdir("/root/Downloads", 0700);
    mkdir("/run/fieldm-downloads", 0700);
    char path[2048];
    snprintf(path, sizeof(path),
             "file:///root/Downloads/download-%lu",
             (unsigned long)time(NULL));
    webkit_download_set_destination(download, path);
    char marker[128];
    g_snprintf(marker, sizeof(marker), "/run/fieldm-downloads/%lu",
               (unsigned long)GPOINTER_TO_SIZE(download));
    g_file_set_contents(marker, path, -1, NULL);
    g_signal_connect(download, "finished",
                     G_CALLBACK(download_finished), state);
    g_signal_connect(download, "failed",
                     G_CALLBACK(download_failed), state);
    notify_download(download, state, "Download started");
}

static void desktop_action(BrowserState *state);

static void menu_action(GtkMenuItem *item, BrowserState *state)
{
    const char *action = g_object_get_data(G_OBJECT(item), "action");
    if (!strcmp(action, "home"))
        webkit_web_view_load_uri(state->web,
                                 "https://lite.duckduckgo.com/lite/");
    else if (!strcmp(action, "zoom-in"))
        webkit_web_view_set_zoom_level(state->web,
                                       webkit_web_view_get_zoom_level(state->web) + 0.25);
    else if (!strcmp(action, "zoom-out"))
        webkit_web_view_set_zoom_level(state->web,
                                       webkit_web_view_get_zoom_level(state->web) - 0.25);
    else if (!strcmp(action, "desktop")) {
        state->desktop = !state->desktop;
        desktop_action(state);
    }
    else if (!strcmp(action, "clear")) {
        webkit_web_context_clear_cache(
            webkit_web_view_get_context(state->web));
    }
}

static GtkWidget *add_menu_item(GtkWidget *menu, const char *label,
                                const char *action, BrowserState *state)
{
    GtkWidget *item = gtk_menu_item_new_with_label(label);
    g_object_set_data_full(G_OBJECT(item), "action",
                           g_strdup(action), g_free);
    g_signal_connect(item, "activate", G_CALLBACK(menu_action), state);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
    return item;
}

static void menu_clicked(GtkButton *button, BrowserState *state)
{
    GtkWidget *menu = gtk_menu_new();
    add_menu_item(menu, "Home page", "home", state);
    add_menu_item(menu, "Zoom +", "zoom-in", state);
    add_menu_item(menu, "Zoom -", "zoom-out", state);
    add_menu_item(menu, state->desktop ? "Mobile site" : "Desktop site",
                  "desktop", state);
    add_menu_item(menu, "Clear data", "clear", state);
    GtkWidget *close = gtk_menu_item_new_with_label("Close browser");
    g_signal_connect(close, "activate",
                     G_CALLBACK(browser_close_clicked), state);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), close);
    gtk_widget_show_all(menu);
    gtk_menu_popup_at_widget(GTK_MENU(menu), GTK_WIDGET(button),
                             GDK_GRAVITY_SOUTH_WEST,
                             GDK_GRAVITY_NORTH_WEST, NULL);
}

static void desktop_action(BrowserState *state)
{
    WebKitSettings *settings = webkit_web_view_get_settings(state->web);
    const char *ua = state->desktop ? NULL :
        "Mozilla/5.0 (Linux; Android 10; SM-G550T) "
        "AppleWebKit/537.36 (KHTML, like Gecko) "
        "Chrome/131.0.0.0 Mobile Safari/537.36";
    if (ua != NULL)
        webkit_settings_set_user_agent(settings, ua);
    else
        webkit_settings_set_user_agent(settings, NULL);
    webkit_web_view_set_settings(state->web, settings);
}

int main(int argc, char **argv)
{
    int lock_fd = open("/run/fieldm-browser.lock",
                       O_CREAT | O_RDWR, 0600);
    if (lock_fd >= 0 && flock(lock_fd, LOCK_EX | LOCK_NB) != 0) {
        browser_activate_existing();
        close(lock_fd);
        return 0;
    }
    gtk_init(&argc, &argv);
    BrowserState *state = g_new0(BrowserState, 1);

    state->window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(state->window), "Browser");
    gtk_window_set_default_size(GTK_WINDOW(state->window), 720, 1280);
    gtk_window_set_wmclass(GTK_WINDOW(state->window),
                           "fieldm-browser", "fieldm-browser");
    gtk_window_set_role(GTK_WINDOW(state->window), "fieldm-browser");

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_name(root, "fieldm-browser");
    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_widget_set_name(bar, "fieldm-browser-bar");
    gtk_widget_set_margin_start(bar, 4);
    gtk_widget_set_margin_end(bar, 4);
    gtk_widget_set_margin_top(bar, 4);
    gtk_widget_set_margin_bottom(bar, 4);
    GtkWidget *back = gtk_button_new_with_label("\u2039");
    GtkWidget *forward = gtk_button_new_with_label("\u203a");
    state->url = gtk_entry_new();
    gtk_widget_set_hexpand(state->url, TRUE);
    state->reload_stop = gtk_button_new_with_label("\u21bb");
    GtkWidget *menu = gtk_button_new_with_label("\u22ee");
    gtk_box_pack_start(GTK_BOX(bar), back, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bar), forward, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bar), state->url, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(bar), state->reload_stop, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bar), menu, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(root), bar, FALSE, FALSE, 0);

    state->progress = gtk_progress_bar_new();
    gtk_progress_bar_set_show_text(GTK_PROGRESS_BAR(state->progress), FALSE);
    gtk_box_pack_start(GTK_BOX(root), state->progress, FALSE, FALSE, 0);

    WebKitWebContext *context = webkit_web_context_get_default();
    webkit_web_context_set_process_model(
        context, WEBKIT_PROCESS_MODEL_SHARED_SECONDARY_PROCESS);
    webkit_web_context_set_cache_model(
        context, WEBKIT_CACHE_MODEL_DOCUMENT_VIEWER);
    WebKitMemoryPressureSettings *pressure =
        webkit_memory_pressure_settings_new();
    webkit_memory_pressure_settings_set_memory_limit(pressure, 450);
    webkit_memory_pressure_settings_set_conservative_threshold(pressure, 0.50);
    webkit_memory_pressure_settings_set_kill_threshold(pressure, 0.80);
    webkit_website_data_manager_set_memory_pressure_settings(pressure);
    webkit_memory_pressure_settings_free(pressure);
    state->web = WEBKIT_WEB_VIEW(webkit_web_view_new());
    gtk_box_pack_start(GTK_BOX(root), GTK_WIDGET(state->web), TRUE, TRUE, 0);
    gtk_container_add(GTK_CONTAINER(state->window), root);

    WebKitSettings *settings = webkit_web_view_get_settings(state->web);
    webkit_settings_set_enable_javascript(settings, TRUE);
    webkit_settings_set_enable_page_cache(settings, FALSE);
    webkit_settings_set_zoom_text_only(settings, FALSE);
#ifdef WEBKIT_HARDWARE_ACCELERATION_POLICY_NEVER
    webkit_settings_set_hardware_acceleration_policy(
        settings, WEBKIT_HARDWARE_ACCELERATION_POLICY_NEVER);
#endif
    webkit_settings_set_user_agent(
        settings,
        "Mozilla/5.0 (Linux; Android 10; SM-G550T) "
        "AppleWebKit/537.36 (KHTML, like Gecko) "
        "Chrome/131.0.0.0 Mobile Safari/537.36");
    webkit_web_view_set_settings(state->web, settings);
    webkit_web_view_set_zoom_level(state->web, 1.25);

    GtkCssProvider *css = gtk_css_provider_new();
    char *css_text = dark_theme()
        ? g_strdup("#fieldm-browser, #fieldm-browser-bar, window { background: #161513; color: #EAE6DD; } "
                   "entry { background: #161513; color: #EAE6DD; border: 1px solid #EAE6DD; } "
                   "button { background: #161513; color: #EAE6DD; border: 1px solid #EAE6DD; }")
        : g_strdup("#fieldm-browser, #fieldm-browser-bar, window { background: #F4F1EA; color: #111111; } "
                   "entry { background: #F4F1EA; color: #111111; border: 1px solid #111111; } "
                   "button { background: #F4F1EA; color: #111111; border: 1px solid #111111; }");
    gtk_css_provider_load_from_data(css, css_text, -1, NULL);
    gtk_style_context_add_provider_for_screen(
        gdk_screen_get_default(), GTK_STYLE_PROVIDER(css),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_free(css_text);
    g_object_unref(css);

    g_signal_connect(back, "clicked", G_CALLBACK(back_clicked), state);
    g_signal_connect(forward, "clicked", G_CALLBACK(forward_clicked), state);
    g_signal_connect(state->reload_stop, "clicked",
                     G_CALLBACK(reload_stop_clicked), state);
    g_signal_connect(menu, "clicked", G_CALLBACK(menu_clicked), state);
    g_signal_connect(state->url, "activate", G_CALLBACK(url_activate), state);
    g_signal_connect(state->url, "focus-in-event",
                     G_CALLBACK(url_focus), state);
    g_signal_connect(state->web, "notify::title",
                     G_CALLBACK(title_changed), state);
    g_signal_connect(state->web, "notify::uri",
                     G_CALLBACK(uri_changed), state);
    g_signal_connect(state->web, "notify::estimated-load-progress",
                     G_CALLBACK(progress_changed), state);
    g_signal_connect(state->web, "notify::is-loading",
                     G_CALLBACK(loading_changed), state);
    g_signal_connect(webkit_web_view_get_context(state->web),
                     "download-started", G_CALLBACK(download_started), state);

    g_signal_connect(state->window, "destroy", G_CALLBACK(gtk_main_quit), NULL);
    g_signal_connect(state->window, "delete-event",
                     G_CALLBACK(browser_delete_event), state);
    g_signal_connect(state->window, "key-press-event",
                     G_CALLBACK(browser_key_press), state);
    gtk_widget_show_all(state->window);

    if (argc > 1)
        load_uri(state, argv[1]);
    else
        webkit_web_view_load_uri(state->web,
                                 "https://lite.duckduckgo.com/lite/");
    gtk_main();
    g_free(state);
    return 0;
}
