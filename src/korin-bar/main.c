/* korin-bar : la barre de menus de Korin Linux.
 * À gauche le bouton « ◆ Korin » et le nom de l'application active ; à droite la
 * date et l'heure. Étape 1 : le bouton ouvre un menu (terminal, fin de session) ; il
 * basculera la vue d'ensemble à l'étape 2, et les menus des applications viendront
 * à l'étape 3 (docs/CONCEPTION.md). */
#include <gio/gdesktopappinfo.h>
#include <gtk/gtk.h>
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

    GtkWidget *button = gtk_menu_button_new ();
    gtk_menu_button_set_child (GTK_MENU_BUTTON (button), content);
    gtk_menu_button_set_menu_model (GTK_MENU_BUTTON (button), G_MENU_MODEL (menu));
    gtk_menu_button_set_always_show_arrow (GTK_MENU_BUTTON (button), FALSE);
    GtkPopover *pop = gtk_menu_button_get_popover (GTK_MENU_BUTTON (button));
    gtk_widget_add_css_class (GTK_WIDGET (pop), "korin-menu");
    gtk_popover_set_has_arrow (pop, FALSE);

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

    GtkWidget *left = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_box_append (GTK_BOX (left), os_button (app));
    bar->app_name = gtk_label_new ("");
    gtk_widget_add_css_class (bar->app_name, "korin-app-name");
    gtk_label_set_ellipsize (GTK_LABEL (bar->app_name), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars (GTK_LABEL (bar->app_name), 28);
    gtk_widget_set_margin_start (bar->app_name, 6);
    gtk_box_append (GTK_BOX (left), bar->app_name);
    gtk_center_box_set_start_widget (GTK_CENTER_BOX (box), left);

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
