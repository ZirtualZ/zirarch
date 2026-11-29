#include <gtk/gtk.h>
#include <glib/gstdio.h>

#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

typedef struct {
    GtkWidget *list;
    GtkWidget *title;
    GtkWidget *artist;
    GtkWidget *progress;
    GtkWidget *play;
    char *ipc;
    pid_t mpv;
} MusicState;

static void mpv_command(MusicState *state, const char *command)
{
    char path[1024];
    snprintf(path, sizeof(path),
             "printf '%s\\n' | socat - %s 2>/dev/null",
             command, state->ipc);
    g_spawn_command_line_async(path, NULL);
}

static void play_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    MusicState *state = data;
    GtkListBoxRow *selected =
        gtk_list_box_get_selected_row(GTK_LIST_BOX(state->list));
    GtkWidget *row = GTK_WIDGET(selected);
    if (row == NULL) return;
    const char *path = g_object_get_data(G_OBJECT(row), "music-path");
    if (path == NULL) return;
    gtk_label_set_text(GTK_LABEL(state->title), path);
    char command[4096];
    snprintf(command, sizeof(command),
             "/usr/bin/mpv --no-video --really-quiet --input-ipc-server=%s "
             "--idle=yes --force-window=no %s",
             state->ipc, path);
    g_spawn_command_line_async(command, NULL);
}

static void pause_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    mpv_command(data, "{ \"command\": [\"cycle\", \"pause\"] }");
}

static void next_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    mpv_command(data, "{ \"command\": [\"playlist-next\"] }");
}

static void prev_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    mpv_command(data, "{ \"command\": [\"playlist-prev\"] }");
}

static void add_music_file(MusicState *state, const char *path)
{
    const char *name = strrchr(path, '/');
    name = name != NULL ? name + 1 : path;
    GtkWidget *row = gtk_list_box_row_new();
    GtkWidget *label = gtk_label_new(name);
    gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
    gtk_widget_set_margin_start(label, 12);
    gtk_widget_set_margin_top(label, 12);
    gtk_widget_set_margin_bottom(label, 12);
    gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), label);
    g_object_set_data_full(G_OBJECT(row), "music-path",
                           g_strdup(path), g_free);
    gtk_list_box_append(GTK_LIST_BOX(state->list), row);
}

static void scan_music_directory(MusicState *state, const char *directory)
{
    DIR *dir = opendir(directory);
    if (dir == NULL) return;
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (entry->d_name[0] == '.') continue;
        char path[4096];
        snprintf(path, sizeof(path), "%s/%s", directory, entry->d_name);
        const char *dot = strrchr(entry->d_name, '.');
        if (dot && (!strcmp(dot, ".mp3") || !strcmp(dot, ".ogg") ||
                    !strcmp(dot, ".flac") || !strcmp(dot, ".m4a") ||
                    !strcmp(dot, ".wav"))) {
            add_music_file(state, path);
        }
    }
    closedir(dir);
}

static void music_activate(GtkApplication *application, gpointer data)
{
    (void)data;
    MusicState *state = g_new0(MusicState, 1);
    state->ipc = g_strdup("/tmp/fieldm-mpv.sock");
    GtkWidget *window = gtk_application_window_new(application);
    gtk_window_set_title(GTK_WINDOW(window), "Music");
    gtk_window_set_decorated(GTK_WINDOW(window), FALSE);
    gtk_window_set_default_size(GTK_WINDOW(window), 720, 1280);
    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start(root, 12);
    gtk_widget_set_margin_end(root, 12);
    gtk_widget_set_margin_top(root, 12);
    state->title = gtk_label_new("No track selected");
    state->artist = gtk_label_new("Music library");
    gtk_label_set_xalign(GTK_LABEL(state->title), 0.0f);
    gtk_label_set_xalign(GTK_LABEL(state->artist), 0.0f);
    gtk_box_append(GTK_BOX(root), state->title);
    gtk_box_append(GTK_BOX(root), state->artist);
    state->progress = gtk_progress_bar_new();
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(state->progress), 0.0);
    gtk_box_append(GTK_BOX(root), state->progress);
    GtkWidget *controls = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *prev = gtk_button_new_with_label("Prev");
    GtkWidget *pause = gtk_button_new_with_label("Pause");
    GtkWidget *play = gtk_button_new_with_label("Play");
    GtkWidget *next = gtk_button_new_with_label("Next");
    g_signal_connect(prev, "clicked", G_CALLBACK(prev_clicked), state);
    g_signal_connect(pause, "clicked", G_CALLBACK(pause_clicked), state);
    g_signal_connect(play, "clicked", G_CALLBACK(play_clicked), state);
    g_signal_connect(next, "clicked", G_CALLBACK(next_clicked), state);
    gtk_widget_set_hexpand(prev, TRUE);
    gtk_widget_set_hexpand(pause, TRUE);
    gtk_widget_set_hexpand(play, TRUE);
    gtk_widget_set_hexpand(next, TRUE);
    gtk_box_append(GTK_BOX(controls), prev);
    gtk_box_append(GTK_BOX(controls), pause);
    gtk_box_append(GTK_BOX(controls), play);
    gtk_box_append(GTK_BOX(controls), next);
    gtk_box_append(GTK_BOX(root), controls);
    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(scroll, TRUE);
    state->list = gtk_list_box_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), state->list);
    gtk_box_append(GTK_BOX(root), scroll);
    scan_music_directory(state, "/root/Music");
    scan_music_directory(state, "/mnt/zirarch-sd/Music");
    gtk_window_set_child(GTK_WINDOW(window), root);
    gtk_window_present(GTK_WINDOW(window));
    g_object_set_data_full(G_OBJECT(window), "music-state",
                           state, g_free);
}

int main(int argc, char **argv)
{
    GtkApplication *application =
        gtk_application_new("org.zirarch.Music",
                             G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(application, "activate",
                     G_CALLBACK(music_activate), NULL);
    int status = g_application_run(G_APPLICATION(application), argc, argv);
    g_object_unref(application);
    return status;
}
