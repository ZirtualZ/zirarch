#define _POSIX_C_SOURCE 200809L

#include <gtk/gtk.h>
#include <gdk-pixbuf/gdk-pixbuf.h>

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <glib-unix.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>

typedef struct {
    GtkWidget *window;
    GtkWidget *preview;
    GtkWidget *front_button;
    GtkWidget *rear_button;
    GtkWidget *shutter;
    GtkWidget *thumbnail;
    GtkWidget *toast;
    GdkPixbuf *frame;
    GPid child_pid;
    GIOChannel *channel;
    guint source_id;
    char *pending_header;
    GByteArray *pending_data;
    guint width;
    guint height;
    guint frame_size;
    guint skip;
    gboolean rear;
    gboolean rear_fallback_done;
    guint64 rear_nonzero_frames;
    guint64 rear_checked_frames;
} CameraState;

static void start_camd(CameraState *state);

static void log_camera(const char *message)
{
    mkdir("/var/log/fieldm", 0755);
    FILE *file = fopen("/var/log/fieldm/camera.log", "a");
    if (file != NULL) {
        time_t now = time(NULL);
        struct tm tm;
        char stamp[32];
        localtime_r(&now, &tm);
        strftime(stamp, sizeof(stamp), "%Y-%m-%dT%H:%M:%S", &tm);
        fprintf(file, "%s %s\n", stamp, message);
        fclose(file);
    }
}

static void stop_camd(CameraState *state)
{
    if (state->source_id != 0) {
        g_source_remove(state->source_id);
        state->source_id = 0;
    }
    if (state->channel != NULL) {
        g_io_channel_shutdown(state->channel, FALSE, NULL);
        g_io_channel_unref(state->channel);
        state->channel = NULL;
    }
    if (state->child_pid != 0) {
        kill(state->child_pid, SIGTERM);
        g_spawn_close_pid(state->child_pid);
        state->child_pid = 0;
    }
}

static gboolean frame_source_ready(GIOChannel *channel, GIOCondition condition,
                                   gpointer data)
{
    CameraState *state = data;
    (void)condition;
    gchar *line = NULL;
    gsize line_length = 0;
    GError *error = NULL;
    GIOStatus status = g_io_channel_read_line(
        channel, &line, &line_length, NULL, &error);
    if (status != G_IO_STATUS_NORMAL || line == NULL) {
        g_clear_error(&error);
        g_free(line);
        return G_SOURCE_REMOVE;
    }
    guint width = 0, height = 0, frame_size = 0;
    if (sscanf(line, "%u %u %u", &width, &height, &frame_size) != 3 ||
        frame_size != width * height * 3) {
        g_free(line);
        g_clear_error(&error);
        log_camera("camd invalid frame header");
        return G_SOURCE_CONTINUE;
    }
    g_free(line);
    g_clear_error(&error);
    guchar *rgb = g_malloc(frame_size);
    gsize received = 0;
    while (received < frame_size) {
        gsize got = 0;
        status = g_io_channel_read_chars(
            channel, (gchar *)rgb + received, frame_size - received,
            &got, &error);
        if (status != G_IO_STATUS_NORMAL || got == 0) {
            g_clear_error(&error);
            g_free(rgb);
            return G_SOURCE_REMOVE;
        }
        received += got;
    }
    GdkPixbuf *next = gdk_pixbuf_new_from_data(
        rgb, GDK_COLORSPACE_RGB, FALSE, 8,
        width, height, width * 3,
        (GdkPixbufDestroyNotify)g_free, NULL);
    if (next != NULL) {
        g_clear_object(&state->frame);
        state->frame = g_object_ref(next);
        g_object_unref(next);
        gtk_widget_queue_draw(state->preview);
        if (state->rear && !state->rear_fallback_done) {
            ++state->rear_checked_frames;
            guint nonzero = 0;
            guint total = state->width * state->height;
            guchar *pixels = gdk_pixbuf_get_pixels(next);
            int channels = gdk_pixbuf_get_n_channels(next);
            int stride = gdk_pixbuf_get_rowstride(next);
            for (int y = 0; y < (int)state->height; ++y) {
                guchar *row = pixels + y * stride;
                for (int x = 0; x < (int)state->width; ++x) {
                    guchar *pixel = row + x * channels;
                    if (pixel[0] > 8 || pixel[1] > 8 || pixel[2] > 8)
                        ++nonzero;
                }
            }
            state->rear_nonzero_frames +=
                total > 0 && (double)nonzero / total >= 0.10 ? 1 : 0;
            if (state->rear_checked_frames >= 3 &&
                state->rear_nonzero_frames == 0) {
                state->rear_fallback_done = TRUE;
                if (state->skip < 30)
                    state->skip = 30;
                else if (state->width < 1280) {
                    state->width = 1280;
                    state->height = 720;
                } else {
                    gtk_label_set_text(GTK_LABEL(state->toast),
                                       "Rear camera not ready");
                    gtk_widget_set_visible(state->toast, TRUE);
                    stop_camd(state);
                    return G_SOURCE_REMOVE;
                }
                log_camera("rear low-detail retry");
                start_camd(state);
                return G_SOURCE_REMOVE;
            }
        }
    } else {
        g_free(rgb);
    }
    state->width = width;
    state->height = height;
    state->frame_size = frame_size;
    return G_SOURCE_CONTINUE;
}

static gboolean draw_preview(GtkDrawingArea *area, cairo_t *cr,
                             int width, int height, gpointer data)
{
    CameraState *state = data;
    cairo_set_source_rgb(cr, 0.05, 0.05, 0.05);
    cairo_paint(cr);
    if (state->frame == NULL) return TRUE;
    int frame_width = gdk_pixbuf_get_width(state->frame);
    int frame_height = gdk_pixbuf_get_height(state->frame);
    double scale = (double)width / frame_width;
    double y_scale = (double)height / frame_height;
    if (y_scale < scale) scale = y_scale;
    cairo_save(cr);
    cairo_translate(cr, (width - frame_width * scale) / 2.0,
                    (height - frame_height * scale) / 2.0);
    cairo_scale(cr, scale, scale);
    gdk_cairo_set_source_pixbuf(cr, state->frame, 0, 0);
    cairo_paint(cr);
    cairo_restore(cr);
    (void)area;
    return TRUE;
}

static void start_camd(CameraState *state);

static gboolean rear_frame_ready(CameraState *state)
{
    if (state->frame == NULL) return TRUE;
    guint nonzero = 0;
    guint total = gdk_pixbuf_get_width(state->frame)
        * gdk_pixbuf_get_height(state->frame);
    guchar *pixels = gdk_pixbuf_get_pixels(state->frame);
    int channels = gdk_pixbuf_get_n_channels(state->frame);
    int stride = gdk_pixbuf_get_rowstride(state->frame);
    for (int y = 0; y < gdk_pixbuf_get_height(state->frame); ++y) {
        guchar *row = pixels + y * stride;
        for (int x = 0; x < gdk_pixbuf_get_width(state->frame); ++x) {
            guchar *pixel = row + x * channels;
            if (pixel[0] > 8 || pixel[1] > 8 || pixel[2] > 8)
                ++nonzero;
        }
    }
    double ratio = total > 0 ? (double)nonzero / total : 0.0;
    log_camera(ratio < 0.10
               ? "rear preview nonzero under 10%"
               : "rear preview nonzero sufficient");
    return ratio >= 0.10;
}

static void start_camd(CameraState *state)
{
    stop_camd(state);
    int stdout_fd = -1;
    GPid child_pid = 0;
    GError *error = NULL;
    char *size = g_strdup_printf("%ux480",
                                 state->width == 1280 ? 1280 : 640);
    char *cam = state->rear ? "rear" : "front";
    char *skip_text = g_strdup_printf("%u", state->skip);
    char *arguments[] = {
        "/usr/bin/fieldm-camd",
        "--cam", cam,
        "--size", size,
        "--skip", skip_text,
        NULL
    };
    if (!g_spawn_async_with_pipes(NULL, arguments, NULL,
                                  G_SPAWN_SEARCH_PATH |
                                  G_SPAWN_DO_NOT_REAP_CHILD,
                                  NULL, NULL,
                                  &child_pid, NULL, &stdout_fd, NULL, &error)) {
        log_camera(error != NULL ? error->message : "fieldm-camd start failed");
        gtk_label_set_text(GTK_LABEL(state->toast),
                           state->rear
                               ? "Rear camera not ready"
                               : "Camera unavailable");
        gtk_widget_set_visible(state->toast, TRUE);
        g_clear_error(&error);
        g_free(size);
        g_free(skip_text);
        return;
    }
    g_free(size);
    g_free(skip_text);
    state->child_pid = child_pid;
    state->channel = g_io_channel_unix_new(stdout_fd);
    g_io_channel_set_encoding(state->channel, NULL, NULL);
    g_io_channel_set_buffered(state->channel, FALSE);
    g_io_channel_set_close_on_unref(state->channel, TRUE);
    state->source_id =
        g_io_add_watch(state->channel, G_IO_IN | G_IO_HUP | G_IO_ERR,
                       frame_source_ready, state);
    gtk_widget_set_visible(state->toast, FALSE);
}

static void update_thumbnail(CameraState *state)
{
    GDir *dir = g_dir_open("/root/Pictures", 0, NULL);
    if (dir == NULL) return;
    char *latest = NULL;
    time_t latest_time = 0;
    const char *name;
    while ((name = g_dir_read_name(dir)) != NULL) {
        if (!g_str_has_suffix(name, ".jpg")) continue;
        char *path = g_strdup_printf("/root/Pictures/%s", name);
        GStatBuf statbuf;
        if (g_stat(path, &statbuf) == 0 &&
            statbuf.st_mtime >= latest_time) {
            latest_time = statbuf.st_mtime;
            g_free(latest);
            latest = path;
            continue;
        }
        g_free(path);
    }
    g_dir_close(dir);
    if (latest != NULL) {
        GdkPixbuf *thumbnail = gdk_pixbuf_new_from_file_at_scale(
            latest, 104, 104, TRUE, NULL);
        if (thumbnail != NULL) {
            GtkWidget *image = gtk_image_new_from_pixbuf(thumbnail);
            gtk_button_set_child(GTK_BUTTON(state->thumbnail), image);
            g_object_unref(thumbnail);
        }
        g_free(latest);
    }
}

static void open_photos(CameraState *state)
{
    GError *error = NULL;
    char *arguments[] = {"/usr/bin/fieldm-photos", NULL};
    g_spawn_async(NULL, arguments, NULL, G_SPAWN_SEARCH_PATH,
                  NULL, NULL, NULL, &error);
    g_clear_error(&error);
    (void)state;
}

static void take_photo(GtkButton *button, gpointer data)
{
    (void)button;
    CameraState *state = data;
    if (state->frame == NULL) {
        gtk_label_set_text(GTK_LABEL(state->toast),
                           "No frame to save");
        gtk_widget_set_visible(state->toast, TRUE);
        return;
    }
    mkdir("/root/Pictures", 0755);
    time_t now = time(NULL);
    struct tm tm;
    char stamp[32];
    localtime_r(&now, &tm);
    strftime(stamp, sizeof(stamp), "%Y%m%d_%H%M%S", &tm);
    char *path = g_strdup_printf("/root/Pictures/IMG_%s.jpg", stamp);
    GError *error = NULL;
    if (!gdk_pixbuf_save(state->frame, path, "jpeg", &error,
                         "quality", "90", NULL)) {
        gtk_label_set_text(GTK_LABEL(state->toast),
                           "Could not save photo");
        gtk_widget_set_visible(state->toast, TRUE);
        g_clear_error(&error);
        g_free(path);
        return;
    }
    g_clear_error(&error);
    g_free(path);
    log_camera("photo saved");
    update_thumbnail(state);
    gtk_widget_set_visible(state->toast, TRUE);
    gtk_label_set_text(GTK_LABEL(state->toast), "Photo saved");
    g_timeout_add(1200, (GSourceFunc)gtk_widget_hide, state->toast);
}

static void switch_camera(GtkButton *button, gpointer data)
{
    CameraState *state = data;
    state->rear = GTK_WIDGET(button) == state->rear_button;
    state->rear_fallback_done = FALSE;
    state->rear_checked_frames = 0;
    state->rear_nonzero_frames = 0;
    state->skip = state->rear ? 15 : 2;
    gtk_widget_set_visible(state->toast, state->rear);
    if (state->rear)
        gtk_label_set_text(GTK_LABEL(state->toast),
                           "Rear camera is experimental");
    else
        gtk_widget_set_visible(state->toast, FALSE);
    start_camd(state);
}

static void camera_close(GtkWidget *window, gpointer data)
{
    CameraState *state = data;
    stop_camd(state);
    g_clear_object(&state->frame);
    g_application_quit(g_application_get_default());
    (void)window;
}

static void camera_activate(GtkApplication *application, gpointer data)
{
    (void)data;
    CameraState *state = g_new0(CameraState, 1);
    state->rear = FALSE;
    state->skip = 2;
    state->width = 640;
    state->height = 480;
    state->window = gtk_application_window_new(application);
    gtk_window_set_title(GTK_WINDOW(state->window), "Camera");
    gtk_window_set_decorated(GTK_WINDOW(state->window), FALSE);
    gtk_window_set_default_size(GTK_WINDOW(state->window), 720, 1280);
    gtk_window_fullscreen(GTK_WINDOW(state->window));
    g_object_set_data_full(G_OBJECT(state->window), "camera-state",
                           state, g_free);
    g_signal_connect(state->window, "destroy",
                     G_CALLBACK(camera_close), state);

    GtkWidget *root = gtk_overlay_new();
    state->preview = gtk_drawing_area_new();
    gtk_widget_set_hexpand(state->preview, TRUE);
    gtk_widget_set_vexpand(state->preview, TRUE);
    gtk_drawing_area_set_draw_func(
        GTK_DRAWING_AREA(state->preview),
        (GtkDrawingAreaDrawFunc)draw_preview, state, NULL);
    gtk_overlay_set_child(GTK_OVERLAY(root), state->preview);

    GtkWidget *toast = gtk_label_new("");
    state->toast = toast;
    gtk_widget_set_halign(toast, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(toast, GTK_ALIGN_START);
    gtk_widget_set_margin_top(toast, 24);
    gtk_overlay_add_overlay(GTK_OVERLAY(root), toast);

    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_set_halign(bar, GTK_ALIGN_FILL);
    gtk_widget_set_valign(bar, GTK_ALIGN_END);
    gtk_widget_set_margin_start(bar, 16);
    gtk_widget_set_margin_end(bar, 16);
    gtk_widget_set_margin_bottom(bar, 16);
    state->rear_button = gtk_button_new_with_label("Rear");
    state->front_button = gtk_button_new_with_label("Front");
    state->shutter = gtk_button_new_with_label("Shutter");
    state->thumbnail = gtk_button_new();
    gtk_widget_set_size_request(state->rear_button, 104, 64);
    gtk_widget_set_size_request(state->front_button, 104, 64);
    gtk_widget_set_size_request(state->shutter, 160, 64);
    gtk_widget_set_size_request(state->thumbnail, 104, 104);
    g_signal_connect(state->rear_button, "clicked",
                     G_CALLBACK(switch_camera), state);
    g_signal_connect(state->front_button, "clicked",
                     G_CALLBACK(switch_camera), state);
    g_signal_connect(state->shutter, "clicked",
                     G_CALLBACK(take_photo), state);
    g_signal_connect(state->thumbnail, "clicked",
                     G_CALLBACK(open_photos), state);
    gtk_box_append(GTK_BOX(bar), state->rear_button);
    gtk_box_append(GTK_BOX(bar), state->shutter);
    gtk_box_append(GTK_BOX(bar), state->front_button);
    gtk_box_append(GTK_BOX(bar), state->thumbnail);
    gtk_overlay_add_overlay(GTK_OVERLAY(root), bar);

    gtk_window_set_child(GTK_WINDOW(state->window), root);
    update_thumbnail(state);
    start_camd(state);
    gtk_window_present(GTK_WINDOW(state->window));
}

int main(int argc, char **argv)
{
    g_setenv("GSK_RENDERER", "cairo", TRUE);
    g_setenv("GDK_GL", "0", TRUE);
    GtkApplication *application =
        gtk_application_new("org.zirarch.Camera",
                            G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(application, "activate",
                     G_CALLBACK(camera_activate), NULL);
    int status = g_application_run(G_APPLICATION(application),
                                   argc, argv);
    g_object_unref(application);
    return status;
}
