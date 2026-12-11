/* korin-bar : la barre de menus de Korin Linux.
 * À gauche le bouton « ◆ Korin » et le nom de l'application active ; à droite la
 * date et l'heure. Étape 1 : le bouton ouvre un menu (terminal, fin de session) ; il
 * basculera la vue d'ensemble à l'étape 2, et les menus des applications viendront
 * à l'étape 3 (docs/CONCEPTION.md). */
#include <gio/gdesktopappinfo.h>
#include <gtk/gtk.h>
#include <string.h>
#include <gtk4-layer-shell.h>

#include "korin-theme.h"
#include "toplevels.h"

/* Le nom court du bouton de la barre (la distribution s'appelle Korin Linux). */
#define OS_NAME "Korin"

typedef struct {
    GtkWidget *app_name;
    GtkWidget *date;
    GtkWidget *time;
} Bar;

/* Le nom lisible d'une application : le Name de son fichier .desktop, sinon le titre. */
static char *
app_label (const KorinActive *a)
{
    if (a->app_id && *a->app_id) {
        g_autofree char *id = g_strconcat (a->app_id, ".desktop", NULL);
        g_autoptr (GDesktopAppInfo) info = g_desktop_app_info_new (id);

        if (!info) {
            /* Certains app_id sont en minuscules alors que le fichier ne l'est pas. */
            g_autofree char *lower = g_ascii_strdown (id, -1);
            info = g_desktop_app_info_new (lower);
        }
        if (info)
            return g_strdup (g_app_info_get_name (G_APP_INFO (info)));
    }
    if (a->title && *a->title)
        return g_strdup (a->title);
    return g_strdup (a->app_id ? a->app_id : "");
}

static void
on_active_changed (const KorinActive *active, gpointer data)
{
    Bar *bar = data;

    if (!active) {
        gtk_label_set_text (GTK_LABEL (bar->app_name), "");
        return;
    }
    g_autofree char *label = app_label (active);
    gtk_label_set_text (GTK_LABEL (bar->app_name), label);
}

static gboolean
tick (gpointer data)
{
    Bar *bar = data;
    g_autoptr (GDateTime) now = g_date_time_new_now_local ();
    g_autofree char *date = g_date_time_format (now, "%a %e %b");
    g_autofree char *time = g_date_time_format (now, "%H:%M");

    gtk_label_set_text (GTK_LABEL (bar->date), g_strstrip (date));
    gtk_label_set_text (GTK_LABEL (bar->time), time);
    /* Prochain passage au début de la minute suivante. */
    g_timeout_add_seconds (60 - g_date_time_get_second (now), tick, bar);
    return G_SOURCE_REMOVE;
}

static void
spawn (const char *cmd)
{
    g_autoptr (GError) err = NULL;

    if (!g_spawn_command_line_async (cmd, &err))
        g_warning ("%s : %s", cmd, err->message);
}

static void
act_terminal (GSimpleAction *a, GVariant *p, gpointer data)
{
    spawn ("kgx");
}

static void
act_software (GSimpleAction *a, GVariant *p, gpointer data)
{
    spawn ("korin-software");
}

static void
act_logout (GSimpleAction *a, GVariant *p, gpointer data)
{
    const char *id = g_getenv ("XDG_SESSION_ID");
    g_autofree char *cmd = id ? g_strdup_printf ("loginctl terminate-session %s", id)
                              : g_strdup ("pkill -x wayfire");
    spawn (cmd);
}

static void
act_reboot (GSimpleAction *a, GVariant *p, gpointer data)
{
    spawn ("systemctl reboot");
}

static void
act_poweroff (GSimpleAction *a, GVariant *p, gpointer data)
{
    spawn ("systemctl poweroff");
}

/* La vue d'ensemble ouverte : la barre devient foncée et le bouton Korin reste allumé,
 * comme dans Korin OS. L'état vient de korin-overview (action « open » de
 * org.korin.Overview sur le bus de session), suivi même s'il démarre après la barre. */
static GtkWidget *os_btn, *bar_box;
static GDBusActionGroup *overview_actions;

static void
set_overview_open (gboolean open)
{
    if (open) {
        gtk_widget_add_css_class (os_btn, "overview-open");
        gtk_widget_add_css_class (bar_box, "overview-open");
    } else {
        gtk_widget_remove_css_class (os_btn, "overview-open");
        gtk_widget_remove_css_class (bar_box, "overview-open");
    }
}

static void
on_overview_state (GActionGroup *g, const char *name, GVariant *state, gpointer data)
{
    if (!strcmp (name, "open"))
        set_overview_open (g_variant_get_boolean (state));
}

static void
on_overview_added (GActionGroup *g, const char *name, gpointer data)
{
    g_autoptr (GVariant) st = NULL;
    if (!strcmp (name, "open") && (st = g_action_group_get_action_state (g, "open")))
        set_overview_open (g_variant_get_boolean (st));
}

static void
on_overview_name (GDBusConnection *c, const char *name, const char *owner, gpointer data)
{
    /* (nouvelle instance de la vue : on relit ses actions) */
    g_clear_object (&overview_actions);
    overview_actions = g_dbus_action_group_get (c, "org.korin.Overview", "/org/korin/Overview");
    g_signal_connect (overview_actions, "action-state-changed", G_CALLBACK (on_overview_state), NULL);
    g_signal_connect (overview_actions, "action-added", G_CALLBACK (on_overview_added), NULL);
    g_strfreev (g_action_group_list_actions (G_ACTION_GROUP (overview_actions)));
}

static void
on_overview_gone (GDBusConnection *c, const char *name, gpointer data)
{
    set_overview_open (FALSE);
}

static void
watch_overview (void)
{
    g_bus_watch_name (G_BUS_TYPE_SESSION, "org.korin.Overview", G_BUS_NAME_WATCHER_FLAGS_NONE,
                      on_overview_name, on_overview_gone, NULL, NULL);
}

static void
on_os_clicked (GtkButton *b, gpointer data)
{
    spawn ("korin-overview --toggle");
}

static void
on_os_secondary (GtkGestureClick *g, int n, double x, double y, gpointer data)
{
    gtk_popover_popup (GTK_POPOVER (data));
}

/* Le bouton « ◆ Korin » : un clic ouvre ou ferme la vue d'ensemble ; le clic droit, le
 * menu Korin (Terminal, Logithèque, fin de session). */
static GtkWidget *
os_button (GtkApplication *app)
{
    static const GActionEntry entries[] = {
        { "terminal", act_terminal },
        { "software", act_software },
        { "logout", act_logout },
        { "reboot", act_reboot },
        { "poweroff", act_poweroff },
    };
    g_action_map_add_action_entries (G_ACTION_MAP (app), entries, G_N_ELEMENTS (entries), app);

    GMenu *menu = g_menu_new ();
    GMenu *apps = g_menu_new ();
    GMenu *session = g_menu_new ();
    g_menu_append (apps, "Terminal", "app.terminal");
    g_menu_append (apps, "Logithèque", "app.software");
    g_menu_append (session, "Fermer la session", "app.logout");
    g_menu_append (session, "Redémarrer", "app.reboot");
    g_menu_append (session, "Éteindre", "app.poweroff");
    g_menu_append_section (menu, NULL, G_MENU_MODEL (apps));
    g_menu_append_section (menu, NULL, G_MENU_MODEL (session));

    GtkWidget *content = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
    GtkWidget *logo = gtk_label_new ("◆");
    GtkWidget *name = gtk_label_new (OS_NAME);
    gtk_widget_add_css_class (logo, "korin-logo");
    gtk_widget_add_css_class (name, "korin-os-name");
    gtk_box_append (GTK_BOX (content), logo);
    gtk_box_append (GTK_BOX (content), name);

    GtkWidget *button = gtk_button_new ();
    gtk_button_set_child (GTK_BUTTON (button), content);
    gtk_widget_set_tooltip_text (button, "Vue d'ensemble (Super) ; clic droit : menu Korin");
    g_signal_connect (button, "clicked", G_CALLBACK (on_os_clicked), NULL);

    GtkWidget *pop = gtk_popover_menu_new_from_model (G_MENU_MODEL (menu));
    gtk_widget_add_css_class (pop, "korin-menu");
    gtk_popover_set_has_arrow (GTK_POPOVER (pop), FALSE);
    gtk_popover_set_position (GTK_POPOVER (pop), GTK_POS_BOTTOM);
    gtk_widget_set_halign (pop, GTK_ALIGN_START);
    gtk_widget_set_parent (pop, button);
    GtkGesture *right = gtk_gesture_click_new ();
    gtk_gesture_single_set_button (GTK_GESTURE_SINGLE (right), GDK_BUTTON_SECONDARY);
    g_signal_connect (right, "pressed", G_CALLBACK (on_os_secondary), pop);
    gtk_widget_add_controller (button, GTK_EVENT_CONTROLLER (right));

    os_btn = button;

    g_object_unref (apps);
    g_object_unref (session);
    g_object_unref (menu);
    return button;
}

static void
activate (GtkApplication *app, gpointer data)
{
    Bar *bar = g_new0 (Bar, 1);
    const KorinTheme *theme = korin_theme_current ();

    korin_theme_apply_css (theme);

    GtkWidget *win = gtk_application_window_new (app);
    gtk_widget_add_css_class (win, "korin-bar");

    gtk_layer_init_for_window (GTK_WINDOW (win));
    gtk_layer_set_namespace (GTK_WINDOW (win), "korin-bar");
    gtk_layer_set_layer (GTK_WINDOW (win), GTK_LAYER_SHELL_LAYER_TOP);
    gtk_layer_set_anchor (GTK_WINDOW (win), GTK_LAYER_SHELL_EDGE_TOP, TRUE);
    gtk_layer_set_anchor (GTK_WINDOW (win), GTK_LAYER_SHELL_EDGE_LEFT, TRUE);
    gtk_layer_set_anchor (GTK_WINDOW (win), GTK_LAYER_SHELL_EDGE_RIGHT, TRUE);
    gtk_layer_auto_exclusive_zone_enable (GTK_WINDOW (win));
    gtk_layer_set_keyboard_mode (GTK_WINDOW (win), GTK_LAYER_SHELL_KEYBOARD_MODE_ON_DEMAND);

    GtkWidget *box = gtk_center_box_new ();
    gtk_widget_add_css_class (box, "korin-bar-box");
    bar_box = box;

    GtkWidget *left = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_box_append (GTK_BOX (left), os_button (app));
    bar->app_name = gtk_label_new ("");
    gtk_widget_add_css_class (bar->app_name, "korin-app-name");
    gtk_label_set_ellipsize (GTK_LABEL (bar->app_name), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars (GTK_LABEL (bar->app_name), 28);
    gtk_widget_set_margin_start (bar->app_name, 6);
    gtk_box_append (GTK_BOX (left), bar->app_name);
    gtk_center_box_set_start_widget (GTK_CENTER_BOX (box), left);
    watch_overview ();

    GtkWidget *right = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_margin_end (right, 6);
    bar->date = gtk_label_new ("");
    bar->time = gtk_label_new ("");
    gtk_widget_add_css_class (bar->date, "korin-date");
    gtk_widget_add_css_class (bar->time, "korin-time");
    gtk_box_append (GTK_BOX (right), bar->date);
    gtk_box_append (GTK_BOX (right), bar->time);
    gtk_center_box_set_end_widget (GTK_CENTER_BOX (box), right);

    gtk_window_set_child (GTK_WINDOW (win), box);
    gtk_window_present (GTK_WINDOW (win));

    tick (bar);
    if (!korin_toplevels_start (on_active_changed, bar))
        g_message ("le compositeur n'offre pas wlr-foreign-toplevel : pas de nom d'application");
}

int
main (int argc, char **argv)
{
    g_autoptr (GtkApplication) app = gtk_application_new ("org.korin.Bar", G_APPLICATION_DEFAULT_FLAGS);

    g_signal_connect (app, "activate", G_CALLBACK (activate), NULL);
    return g_application_run (G_APPLICATION (app), argc, argv);
}
