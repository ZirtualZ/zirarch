#define _POSIX_C_SOURCE 200809L

#include <gtk/gtk.h>
#include <gdk-pixbuf/gdk-pixbuf.h>

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct {
    GtkWidget *window;
    GtkWidget *grid;
    GtkWidget *viewer;
    GPtrArray *photos;
    guint view_index;
} PhotosState;

static gint photo_compare(gconstpointer a, gconstpointer b)
{
    const char *name_a = *(char **)a;
    const char *name_b = *(char **)b;
    struct stat stat_a, stat_b;
    stat(name_a, &stat_a);
    stat(name_b, &stat_b);
    return stat_a.st_mtime >= stat_b.st_mtime ? -1 : 1;
}

static char *thumbnail_path(const char *photo)
{
    char *cache = g_strdup("/root/.cache/fieldm-photos");
    mkdir(cache, 0755);
    const char *name = strrchr(photo, '/');
    name = name != NULL ? name + 1 : photo;
    char *path = g_strdup_printf("%s/%s.thumb.jpg", cache, name);
    g_free(cache);
    return path;
}

static GdkPixbuf *load_thumbnail(const char *photo)
{
    char *cache = thumbnail_path(photo);
    struct stat photo_stat, cache_stat;
    GdkPixbuf *thumbnail = NULL;
    if (stat(cache, &cache_stat) == 0 &&
        stat(photo, &photo_stat) == 0 &&
        cache_stat.st_mtime >= photo_stat.st_mtime) {
        thumbnail = gdk_pixbuf_new_from_file(cache, NULL);
    }
    if (thumbnail == NULL) {
        GdkPixbuf *full = gdk_pixbuf_new_from_file(photo, NULL);
        if (full != NULL) {
            thumbnail = gdk_pixbuf_scale_simple(
                full, 180, 240, GDK_INTERP_BILINEAR);
            if (thumbnail != NULL)
                gdk_pixbuf_save(thumbnail, cache, "jpeg", NULL,
                                "quality", "82", NULL);
            g_object_unref(full);
        }
    }
    g_free(cache);
    return thumbnail;
}

static gboolean show_viewer(PhotosState *state, guint index);

static void viewer_close(GtkButton *button, gpointer data)
{
    (void)button;
    PhotosState *state = data;
    gtk_widget_set_visible(state->viewer, FALSE);
}

static void delete_current(GtkButton *button, gpointer data)
{
    (void)button;
    PhotosState *state = data;
    if (state->photos->len == 0 ||
        state->view_index >= state->photos->len)
        return;
    char *path = g_ptr_array_index(state->photos, state->view_index);
    unlink(path);
    char *cache = thumbnail_path(path);
    unlink(cache);
    g_free(cache);
    g_ptr_array_remove_index(state->photos, state->view_index);
    gtk_widget_set_visible(state->viewer, FALSE);
    if (state->photos->len > 0)
        show_viewer(state,
                    state->view_index < state->photos->len
                        ? state->view_index : state->photos->len - 1);
}

static gboolean swipe_viewer(GtkGestureSwipe *gesture,
                             gdouble velocity_x, gdouble velocity_y,
                             gpointer data)
{
    (void)gesture;
    (void)velocity_y;
    PhotosState *state = data;
    if (velocity_x < -300 && state->view_index + 1 < state->photos->len)
        show_viewer(state, state->view_index + 1);
    else if (velocity_x > 300 && state->view_index > 0)
        show_viewer(state, state->view_index - 1);
    return TRUE;
}

static gboolean show_viewer(PhotosState *state, guint index)
{
    if (index >= state->photos->len) return TRUE;
    state->view_index = index;
    char *path = g_ptr_array_index(state->photos, index);
    GError *error = NULL;
    GdkPixbuf *full = gdk_pixbuf_new_from_file(path, &error);
    if (full == NULL) {
        g_clear_error(&error);
        return TRUE;
    }
    GtkWidget *image = g_object_get_data(
        G_OBJECT(state->viewer), "view-image");
    gtk_image_set_from_pixbuf(GTK_IMAGE(image), full);
    g_object_unref(full);
    gtk_widget_set_visible(state->viewer, TRUE);
    return TRUE;
}

static void photo_clicked(GtkButton *button, gpointer data)
{
    guint index = GPOINTER_TO_UINT(
        g_object_get_data(G_OBJECT(button), "photo-index"));
    PhotosState *state = data;
    show_viewer(state, index);
}

static void render_photos(PhotosState *state)
{
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(state->grid)) != NULL)
        gtk_grid_remove(GTK_GRID(state->grid), child);
    guint column = 0, row = 0;
    for (guint i = 0; i < state->photos->len && i < 24; ++i) {
        char *path = g_ptr_array_index(state->photos, i);
        GdkPixbuf *thumbnail = load_thumbnail(path);
        GtkWidget *button = gtk_button_new();
        gtk_widget_set_size_request(button, 210, 270);
        if (thumbnail != NULL) {
            GtkWidget *image = gtk_image_new_from_pixbuf(thumbnail);
            gtk_button_set_child(GTK_BUTTON(button), image);
            g_object_unref(thumbnail);
        } else {
            gtk_button_set_label(GTK_BUTTON(button), "Unavailable");
        }
        g_object_set_data(G_OBJECT(button), "photo-index",
                          GUINT_TO_POINTER(i));
        g_signal_connect(button, "clicked",
                         G_CALLBACK(photo_clicked), state);
        gtk_grid_attach(GTK_GRID(state->grid), button, column, row, 1, 1);
        if (++column >= 3) {
            column = 0;
            ++row;
        }
    }
}

static void photos_activate(GtkApplication *application, gpointer data)
{
    (void)data;
    PhotosState *state = g_new0(PhotosState, 1);
    state->photos = g_ptr_array_new_with_free_func(g_free);
    state->window = gtk_application_window_new(application);
    gtk_window_set_title(GTK_WINDOW(state->window), "Photos");
    gtk_window_set_decorated(GTK_WINDOW(state->window), FALSE);
    gtk_window_set_default_size(GTK_WINDOW(state->window), 720, 1280);
    GtkWidget *root = gtk_overlay_new();
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    GtkWidget *title = gtk_label_new("Photos");
    gtk_widget_add_css_class(title, "title-1");
    gtk_widget_set_halign(title, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(page), title);
    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(scroll, TRUE);
    state->grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(state->grid), 12);
    gtk_grid_set_column_spacing(GTK_GRID(state->grid), 12);
    gtk_widget_set_margin_start(state->grid, 12);
    gtk_widget_set_margin_end(state->grid, 12);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll),
                                  state->grid);
    gtk_box_append(GTK_BOX(page), scroll);
    gtk_overlay_set_child(GTK_OVERLAY(root), page);

    DIR *dir = opendir("/root/Pictures");
    if (dir != NULL) {
        struct dirent *entry;
        while ((entry = readdir(dir)) != NULL) {
            if (!g_str_has_suffix(entry->d_name, ".jpg")) continue;
            char *path = g_strdup_printf("/root/Pictures/%s",
                                         entry->d_name);
            g_ptr_array_add(state->photos, path);
        }
        closedir(dir);
        g_ptr_array_sort(state->photos, photo_compare);
    }
    render_photos(state);

    state->viewer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_visible(state->viewer, FALSE);
    gtk_overlay_add_overlay(GTK_OVERLAY(root), state->viewer);
    GtkWidget *image = gtk_image_new();
    gtk_widget_set_vexpand(image, TRUE);
    gtk_widget_set_hexpand(image, TRUE);
    g_object_set_data(G_OBJECT(state->viewer), "view-image", image);
    gtk_box_append(GTK_BOX(state->viewer), image);
    GtkWidget *controls = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    GtkWidget *close = gtk_button_new_with_label("Close");
    GtkWidget *delete = gtk_button_new_with_label("Delete");
    gtk_widget_set_size_request(close, 120, 64);
    gtk_widget_set_size_request(delete, 120, 64);
    gtk_box_append(GTK_BOX(controls), close);
    gtk_box_append(GTK_BOX(controls), delete);
    gtk_widget_set_halign(controls, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(state->viewer), controls);
    g_signal_connect(close, "clicked",
                     G_CALLBACK(viewer_close), state);
    g_signal_connect(delete, "clicked",
                     G_CALLBACK(delete_current), state);
    GtkGestureSwipe *swipe =
        GTK_GESTURE_SWIPE(gtk_gesture_swipe_new());
    gtk_widget_add_controller(state->viewer,
                              GTK_EVENT_CONTROLLER(swipe));
    g_signal_connect(swipe, "swipe",
                     G_CALLBACK(swipe_viewer), state);

    gtk_window_set_child(GTK_WINDOW(state->window), root);
    g_object_set_data_full(G_OBJECT(state->window), "photos-state",
                           state, g_free);
    gtk_window_present(GTK_WINDOW(state->window));
}

int main(int argc, char **argv)
{
    g_setenv("GSK_RENDERER", "cairo", TRUE);
    g_setenv("GDK_GL", "0", TRUE);
    GtkApplication *application =
        gtk_application_new("org.zirarch.Photos",
                            G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(application, "activate",
                     G_CALLBACK(photos_activate), NULL);
    int status = g_application_run(G_APPLICATION(application),
                                   argc, argv);
    g_object_unref(application);
    return status;
}
