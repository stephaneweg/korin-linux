/* korin-shutdown : le dialogue de fin de session, comme /sys/shutdown de Korin OS
 * (src/sys/shutdown/shutdown.c) : « Voulez-vous éteindre Korin Linux ? », Fermer la session,
 * Redémarrer, Éteindre (le bouton par défaut), Annuler (ou Échap, ou la case de fermeture).
 * Lancé par le bouton d'alimentation des réglages rapides et par le menu Korin de la barre.
 * Déjà ouvert : sa fenêtre revient devant (GtkApplication, une seule instance). */
#include <gtk/gtk.h>

#include "korin-theme.h"

#define OS_NAME "Korin Linux"

static struct {
    GtkWidget *win, *note, *buttons;
} D;

typedef struct {
    const char *cmd;
} Pending;

/* Le texte dit ce qui se passe, puis la commande part (le temps de le voir, comme Korin OS). */
static gboolean
run_later (gpointer data)
{
    Pending *p = data;
    g_autoptr (GError) err = NULL;

    if (!g_spawn_command_line_async (p->cmd, &err)) {
        gtk_label_set_text (GTK_LABEL (D.note), err->message);
        gtk_widget_set_sensitive (D.buttons, TRUE);
    }
    g_free (p);
    return G_SOURCE_REMOVE;
}

static void
finish (const char *text, const char *cmd)
{
    Pending *p = g_new0 (Pending, 1);

    p->cmd = cmd;
    gtk_label_set_text (GTK_LABEL (D.note), text);
    gtk_widget_set_sensitive (D.buttons, FALSE);
    g_timeout_add (400, run_later, p);
}

static void
on_logout (GtkButton *b, gpointer data)
{
    static char cmd[96];
    const char *id = g_getenv ("XDG_SESSION_ID");

    if (id)
        g_snprintf (cmd, sizeof cmd, "loginctl terminate-session %s", id);
    else
        g_strlcpy (cmd, "pkill -x wayfire", sizeof cmd);
    finish ("Fermeture de la session…", cmd);
}

static void
on_restart (GtkButton *b, gpointer data)
{
    finish ("Redémarrage…", "systemctl reboot");
}

static void
on_off (GtkButton *b, gpointer data)
{
    finish ("Extinction…", "systemctl poweroff");
}

static void
on_cancel (GtkButton *b, gpointer data)
{
    gtk_window_destroy (GTK_WINDOW (D.win));
}

static gboolean
on_key (GtkEventControllerKey *k, guint key, guint code, GdkModifierType mods, gpointer data)
{
    if (key != GDK_KEY_Escape)
        return FALSE;
    gtk_window_destroy (GTK_WINDOW (D.win));
    return TRUE;
}

static GtkWidget *
button (const char *label, GCallback cb)
{
    GtkWidget *b = gtk_button_new_with_label (label);

    gtk_widget_set_size_request (b, 104, -1);
    g_signal_connect (b, "clicked", cb, NULL);
    gtk_box_append (GTK_BOX (D.buttons), b);
    return b;
}

static void
activate (GtkApplication *app, gpointer data)
{
    if (D.win) {
        gtk_window_present (GTK_WINDOW (D.win));
        return;
    }
    korin_theme_apply_css (korin_theme_current ());

    D.win = gtk_application_window_new (app);
    gtk_widget_add_css_class (D.win, "korin-shutdown");
    gtk_window_set_title (GTK_WINDOW (D.win), "Éteindre");
    gtk_window_set_resizable (GTK_WINDOW (D.win), FALSE);
    gtk_window_set_default_size (GTK_WINDOW (D.win), 500, -1);

    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_start (box, 18);
    gtk_widget_set_margin_end (box, 12);
    gtk_widget_set_margin_top (box, 12);
    gtk_widget_set_margin_bottom (box, 14);

    GtkWidget *q = gtk_label_new ("Voulez-vous éteindre " OS_NAME " ?");
    gtk_widget_add_css_class (q, "korin-shutdown-question");
    gtk_label_set_xalign (GTK_LABEL (q), 0);
    gtk_box_append (GTK_BOX (box), q);

    D.note = gtk_label_new ("Les documents ouverts ne sont pas enregistrés automatiquement.");
    gtk_widget_add_css_class (D.note, "dim-label");
    gtk_label_set_xalign (GTK_LABEL (D.note), 0);
    gtk_label_set_wrap (GTK_LABEL (D.note), TRUE);
    gtk_box_append (GTK_BOX (box), D.note);

    GtkWidget *sep = gtk_separator_new (GTK_ORIENTATION_HORIZONTAL);
    gtk_widget_set_margin_top (sep, 14);
    gtk_widget_set_margin_bottom (sep, 8);
    gtk_widget_set_margin_end (sep, 6);
    gtk_box_append (GTK_BOX (box), sep);

    D.buttons = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *out = button ("Fermer la session", G_CALLBACK (on_logout));
    gtk_widget_set_hexpand (out, TRUE);
    gtk_widget_set_halign (out, GTK_ALIGN_START);
    button ("Redémarrer", G_CALLBACK (on_restart));
    GtkWidget *off = button ("Éteindre", G_CALLBACK (on_off));
    gtk_widget_add_css_class (off, "suggested-action");
    button ("Annuler", G_CALLBACK (on_cancel));
    gtk_box_append (GTK_BOX (box), D.buttons);

    gtk_window_set_child (GTK_WINDOW (D.win), box);
    gtk_window_set_default_widget (GTK_WINDOW (D.win), off);
    gtk_window_set_focus (GTK_WINDOW (D.win), off);

    GtkEventController *k = gtk_event_controller_key_new ();
    g_signal_connect (k, "key-pressed", G_CALLBACK (on_key), NULL);
    gtk_widget_add_controller (D.win, k);

    gtk_window_present (GTK_WINDOW (D.win));
}

int
main (int argc, char **argv)
{
    g_autoptr (GtkApplication) app = gtk_application_new ("org.korin.Shutdown", G_APPLICATION_DEFAULT_FLAGS);

    g_set_application_name ("Éteindre");
    g_signal_connect (app, "activate", G_CALLBACK (activate), NULL);
    return g_application_run (G_APPLICATION (app), argc, argv);
}
