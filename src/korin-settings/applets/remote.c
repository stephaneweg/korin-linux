/* Réglages › Accès à distance (comme le volet de Korin OS, src/apps/control/applets/remote.cpp), avec
 * pour l'instant le seul terminal à distance : le serveur SSH (openssh-server, éteint au départ).
 * La case l'allume et le lance au démarrage, ou l'éteint (systemctl, par settings-helper). On s'y
 * connecte avec le nom et le mot de passe de son compte. */
#include <string.h>

#include "korin-applet.h"

static struct {
    KorinAppletHost *host;
    GtkWidget *ssh, *how;
    gboolean on;
} A;

static gboolean
ssh_on (void)
{
    const char *argv[] = { "systemctl", "is-active", "ssh", NULL };
    g_autofree char *out = korin_applet_run (argv, NULL);
    return out && g_str_has_prefix (out, "active");
}

/* La première adresse IPv4 de la machine (hors 127.x), pour l'exemple « ssh nom@adresse ». */
static char *
address (void)
{
    const char *argv[] = { "hostname", "-I", NULL };
    g_autofree char *out = korin_applet_run (argv, NULL);
    g_auto (GStrv) f = out ? g_strsplit (g_strstrip (out), " ", -1) : NULL;

    for (int i = 0; f && f[i]; i++)
        if (strchr (f[i], '.') && !g_str_has_prefix (f[i], "127."))
            return g_strdup (f[i]);
    return g_strdup (g_get_host_name ());
}

static void
update_how (void)
{
    if (!A.on) {
        gtk_label_set_text (GTK_LABEL (A.how), "Éteint : personne ne peut se connecter à distance.");
        return;
    }
    g_autofree char *ip = address ();
    g_autofree char *t = g_strdup_printf ("En service. Depuis un autre ordinateur : ssh %s@%s", g_get_user_name (), ip);
    gtk_label_set_text (GTK_LABEL (A.how), t);
}

static void
on_toggle (GtkCheckButton *b, gpointer data)
{
    korin_applet_set_dirty (A.host, TRUE);
}

static GtkWidget *
build (KorinAppletHost *host)
{
    A.host = host;
    A.on = ssh_on ();
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);

    gtk_box_append (GTK_BOX (box), korin_applet_section ("Services"));
    A.ssh = gtk_check_button_new_with_label ("Terminal à distance (SSH)");
    gtk_check_button_set_active (GTK_CHECK_BUTTON (A.ssh), A.on);
    g_signal_connect (A.ssh, "toggled", G_CALLBACK (on_toggle), NULL);
    gtk_box_append (GTK_BOX (box), A.ssh);
    A.how = korin_applet_hint ("");
    gtk_label_set_selectable (GTK_LABEL (A.how), TRUE);
    gtk_box_append (GTK_BOX (box), A.how);
    update_how ();

    GtkWidget *pw = korin_applet_section ("Mot de passe");
    gtk_widget_set_margin_top (pw, 10);
    gtk_box_append (GTK_BOX (box), pw);
    gtk_box_append (GTK_BOX (box), korin_applet_hint ("On se connecte avec le nom et le mot de passe de son compte "
                                                      "(Réglages › Utilisateurs). Un compte sans mot de passe ne peut "
                                                      "pas se connecter à distance."));
    GtkWidget *eff = korin_applet_hint ("Effet immédiat, et à chaque démarrage.");
    gtk_widget_set_margin_top (eff, 10);
    gtk_box_append (GTK_BOX (box), eff);
    korin_applet_set_dirty (host, FALSE);
    return box;
}

static void
apply (KorinAppletHost *host)
{
    gboolean want = gtk_check_button_get_active (GTK_CHECK_BUTTON (A.ssh));
    g_autoptr (GError) err = NULL;

    if (want == A.on)
        return;
    const char *argv[] = { "ssh", want ? "on" : "off", NULL };
    g_free (korin_applet_run_root (argv, &err));
    if (err) {
        korin_applet_set_message (host, err->message, TRUE);
        return;
    }
    A.on = ssh_on ();
    update_how ();
}

const int korin_applet_abi = KORIN_APPLET_ABI;
const KorinApplet korin_applet = {
    .name = "remote", .label = "Accès distant", .title = "Accès à distance", .icon = "terminal", .order = 60,
    .needs = "/usr/sbin/sshd",
    .build = build, .apply = apply,
};
