#define _POSIX_C_SOURCE 200809L

#include <gtk/gtk.h>
#include <glib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct {
    GtkWidget *window;
    GtkWidget *status;
    GtkWidget *start_stop;
    GtkWidget *ssid_entry;
    GtkWidget *password_entry;
    GtkWidget *hotspot_entry;
    GtkWidget *hotspot_password;
    GtkWidget *duration;
    GtkWidget *networks;
    gboolean gate_running;
} GateState;

static const char *const duration_values[] = {
    "15", "30", "60", "forever", NULL
};

static void set_default_config(GateState *state);

static char *run_output(const char * const *argv)
{
    gchar *stdout_text = NULL;
    gchar *stderr_text = NULL;
    gint status = 0;
    GError *error = NULL;
    if (!g_spawn_sync(NULL, (char **)argv, NULL,
                      G_SPAWN_SEARCH_PATH,
                      NULL, NULL, &stdout_text, &stderr_text, &status, &error)) {
        char *message = g_strdup(error ? error->message : "Could not run Gate.");
        g_clear_error(&error);
        g_free(stdout_text);
        g_free(stderr_text);
        return message;
    }

    g_free(stderr_text);
    if (status != 0) {
        char *message = g_strdup(stdout_text != NULL && stdout_text[0] ? stdout_text : "Gate command failed.");
        g_free(stdout_text);
        return message;
    }
    return stdout_text != NULL ? stdout_text : g_strdup("");
}

static char *gate_status_text(void)
{
    const char *const argv[] = {"/usr/bin/zirarch-gate-root", "status", NULL};
    char *status = run_output(argv);
    gchar *log = NULL;
    g_file_get_contents("/run/zirarch-gate/hostapd.log", &log, NULL, NULL);
    if (log != NULL && strstr(status, "hotspot=off") != NULL) {
        gchar *combined = g_strdup_printf("%s\nHostapd: %s",
                                          status, log);
        g_free(status);
        status = combined;
    }
    g_free(log);
    return status;
}

static void plain_status(GateState *state)
{
    char *text = gate_status_text();
    gtk_label_set_text(GTK_LABEL(state->status), text);
    state->gate_running = strstr(text, "hotspot=on") != NULL;
    gtk_button_set_label(GTK_BUTTON(state->start_stop),
                         state->gate_running ? "Stop" : "Start");
    g_free(text);
}

static void load_config(GateState *state)
{
    gchar *contents = NULL;
    if (!g_file_get_contents("/etc/zirarch-gate/gate.conf",
                              &contents, NULL, NULL)) {
        set_default_config(state);
        return;
    }
    int found_hotspot_name = 0;
    int found_hotspot_password = 0;
    gchar **lines = g_strsplit(contents, "\n", -1);
    for (int i = 0; lines[i] != NULL; ++i) {
        char *equals = strchr(lines[i], '=');
        if (equals == NULL) {
            continue;
        }
        *equals = '\0';
        const char *key = lines[i];
        const char *value = equals + 1;
        if (strcmp(key, "upstream_ssid") == 0) {
            gtk_editable_set_text(GTK_EDITABLE(state->ssid_entry), value);
        } else if (strcmp(key, "upstream_password") == 0) {
            gtk_editable_set_text(GTK_EDITABLE(state->password_entry), value);
        } else if (strcmp(key, "hotspot_ssid") == 0) {
            gtk_editable_set_text(GTK_EDITABLE(state->hotspot_entry), value);
            found_hotspot_name = 1;
        } else if (strcmp(key, "hotspot_password") == 0) {
            gtk_editable_set_text(GTK_EDITABLE(state->hotspot_password), value);
            found_hotspot_password = 1;
        } else if (strcmp(key, "unlock_duration") == 0) {
            guint count = g_strv_length((char **)duration_values);
            for (guint j = 0; j < count; ++j) {
                if (strcmp(value, duration_values[j]) == 0) {
                    gtk_drop_down_set_selected(GTK_DROP_DOWN(state->duration), j);
                    break;
                }
            }
        }
    }
    g_strfreev(lines);
    g_free(contents);
    if (!found_hotspot_name) {
        gtk_editable_set_text(GTK_EDITABLE(state->hotspot_entry),
                              "Zirtualz-ON5");
    }
    if (!found_hotspot_password) {
        gtk_editable_set_text(GTK_EDITABLE(state->hotspot_password), "");
    }
}

static void set_default_config(GateState *state)
{
    gtk_editable_set_text(GTK_EDITABLE(state->hotspot_entry),
                          "Zirtualz-ON5");
    gtk_editable_set_text(GTK_EDITABLE(state->hotspot_password), "");
}

static gboolean refresh_status(gpointer data)
{
    GateState *state = data;
    if (GTK_IS_WIDGET(state->window) && gtk_widget_get_visible(state->window)) {
        plain_status(state);
    }
    return G_SOURCE_CONTINUE;
}

static void save_config(GateState *state)
{
    const char *ssid = gtk_editable_get_text(GTK_EDITABLE(state->ssid_entry));
    const char *password = gtk_editable_get_text(GTK_EDITABLE(state->password_entry));
    const char *hotspot = gtk_editable_get_text(GTK_EDITABLE(state->hotspot_entry));
    const char *hotspot_password =
        gtk_editable_get_text(GTK_EDITABLE(state->hotspot_password));
    const char *duration =
        gtk_string_object_get_string(
            GTK_STRING_OBJECT(gtk_drop_down_get_selected_item(
                GTK_DROP_DOWN(state->duration))));

    g_mkdir_with_parents("/etc/zirarch-gate", 0700);
    GString *config = g_string_new(NULL);
    g_string_append_printf(config,
        "upstream_ssid=%s\nupstream_password=%s\n"
        "hotspot_ssid=%s\nhotspot_password=%s\nunlock_duration=%s\n",
        ssid, password, hotspot, hotspot_password, duration);
    g_file_set_contents("/etc/zirarch-gate/gate.conf",
                        config->str, config->len, NULL);
    chmod("/etc/zirarch-gate/gate.conf", 0600);
    g_string_free(config, TRUE);
}

static void start_stop_clicked(GtkButton *button, gpointer data)
{
    GateState *state = data;
    (void)button;
    const char *hotspot_password =
        gtk_editable_get_text(GTK_EDITABLE(state->hotspot_password));
    if (hotspot_password[0] != '\0' &&
        g_utf8_strlen(hotspot_password, -1) < 8) {
        gtk_label_set_text(GTK_LABEL(state->status),
                           "Hotspot password must be at least 8 characters.");
        return;
    }
    save_config(state);
    const char *action = state->gate_running ? "stop" : "start";
    const char *const argv[] = {"/usr/bin/zirarch-gate-root", action, NULL};
    char *text = run_output(argv);
    gtk_label_set_text(GTK_LABEL(state->status), text);
    g_free(text);
    load_config(state);
    plain_status(state);
}

static void add_network(GateState *state, const char *ssid)
{
    GtkWidget *row = gtk_button_new_with_label(ssid);
    g_object_set_data_full(G_OBJECT(row), "ssid", g_strdup(ssid), g_free);
    gtk_widget_set_size_request(row, -1, 48);
    gtk_box_append(GTK_BOX(state->networks), row);
}

static void network_clicked(GtkButton *button, gpointer data)
{
    GateState *state = data;
    const char *ssid = g_object_get_data(G_OBJECT(button), "ssid");
    if (ssid != NULL) {
        gtk_editable_set_text(GTK_EDITABLE(state->ssid_entry), ssid);
    }
}

static void scan_clicked(GtkButton *button, gpointer data)
{
    GateState *state = data;
    (void)button;
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(state->networks)) != NULL) {
        gtk_box_remove(GTK_BOX(state->networks), child);
    }
    const char *const argv[] = {"/usr/bin/wifi", "scan", NULL};
    char *text = run_output(argv);
    if (text == NULL || text[0] == '\0') {
        add_network(state, "No networks found");
        g_free(text);
        return;
    }
    char **lines = g_strsplit(text, "\n", -1);
    for (int i = 2; lines[i] != NULL; ++i) {
        char **fields = g_strsplit(lines[i], "  ", 3);
        if (g_strv_length(fields) >= 3) {
            char *ssid = g_strstrip(fields[2]);
            if (ssid[0] != '\0') {
                add_network(state, ssid);
                GtkWidget *last = gtk_widget_get_last_child(state->networks);
                g_signal_connect(last, "clicked", G_CALLBACK(network_clicked), state);
            }
        }
        g_strfreev(fields);
    }
    g_strfreev(lines);
    g_free(text);
}

static GtkWidget *labeled_entry(const char *label, gboolean password)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    GtkWidget *heading = gtk_label_new(label);
    gtk_label_set_xalign(GTK_LABEL(heading), 0.0f);
    GtkWidget *entry = password ? gtk_password_entry_new() : gtk_entry_new();
    if (password) {
        gtk_password_entry_set_show_peek_icon(GTK_PASSWORD_ENTRY(entry), TRUE);
    }
    gtk_widget_set_size_request(entry, -1, 48);
    gtk_box_append(GTK_BOX(box), heading);
    gtk_box_append(GTK_BOX(box), entry);
    return box;
}

int main(int argc, char **argv)
{
    gtk_init();
    (void)argc;
    (void)argv;
    GateState *state = g_new0(GateState, 1);
    state->window = gtk_window_new();
    GMainLoop *loop = g_main_loop_new(NULL, FALSE);
    g_signal_connect(state->window, "destroy",
                     G_CALLBACK(g_main_loop_quit), loop);
    gtk_window_set_title(GTK_WINDOW(state->window), "Gate");
    gtk_window_set_default_size(GTK_WINDOW(state->window), 720, 1280);

    GtkWidget *scroll = gtk_scrolled_window_new();
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(page, 20);
    gtk_widget_set_margin_end(page, 20);
    gtk_widget_set_margin_top(page, 18);
    gtk_widget_set_margin_bottom(page, 18);

    GtkWidget *heading = gtk_label_new("Gate");
    gtk_widget_add_css_class(heading, "title-2");
    gtk_label_set_xalign(GTK_LABEL(heading), 0.0f);

    GtkWidget *ssid_box = labeled_entry("Upstream network", FALSE);
    state->ssid_entry = gtk_widget_get_last_child(ssid_box);
    GtkWidget *password_box = labeled_entry("Upstream password", TRUE);
    state->password_entry = gtk_widget_get_last_child(password_box);
    GtkWidget *scan = gtk_button_new_with_label("Scan");
    gtk_widget_set_size_request(scan, -1, 48);
    g_signal_connect(scan, "clicked", G_CALLBACK(scan_clicked), state);
    state->networks = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);

    GtkWidget *hotspot_box = labeled_entry("Hotspot name", FALSE);
    state->hotspot_entry = gtk_widget_get_last_child(hotspot_box);
    GtkWidget *hotspot_password_box = labeled_entry("Hotspot password", TRUE);
    state->hotspot_password = gtk_widget_get_last_child(hotspot_password_box);

    GtkWidget *duration_heading = gtk_label_new("Default unlock duration");
    gtk_label_set_xalign(GTK_LABEL(duration_heading), 0.0f);
    state->duration =
        gtk_drop_down_new_from_strings((const char *const *)duration_values);

    state->status = gtk_label_new("Checking Gate...");
    gtk_label_set_xalign(GTK_LABEL(state->status), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(state->status), TRUE);
    state->start_stop = gtk_button_new_with_label("Start");
    gtk_widget_add_css_class(state->start_stop, "primary-action");
    gtk_widget_set_size_request(state->start_stop, -1, 48);
    g_signal_connect(state->start_stop, "clicked",
                     G_CALLBACK(start_stop_clicked), state);

    gtk_box_append(GTK_BOX(page), heading);
    gtk_box_append(GTK_BOX(page), ssid_box);
    gtk_box_append(GTK_BOX(page), password_box);
    gtk_box_append(GTK_BOX(page), scan);
    gtk_box_append(GTK_BOX(page), state->networks);
    gtk_box_append(GTK_BOX(page), hotspot_box);
    gtk_box_append(GTK_BOX(page), hotspot_password_box);
    gtk_box_append(GTK_BOX(page), duration_heading);
    gtk_box_append(GTK_BOX(page), state->duration);
    gtk_box_append(GTK_BOX(page), state->status);
    gtk_box_append(GTK_BOX(page), state->start_stop);

    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), page);
    gtk_window_set_child(GTK_WINDOW(state->window), scroll);
    load_config(state);
    plain_status(state);
    g_timeout_add_seconds(5, refresh_status, state);
    gtk_window_present(GTK_WINDOW(state->window));
    g_main_loop_run(loop);

    g_main_loop_unref(loop);
    g_free(state);
    return 0;
}
