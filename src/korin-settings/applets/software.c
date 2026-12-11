/* Réglages › Logiciels (comme le volet Logiciels de Korin OS, src/apps/control/applets/pkgman.cpp) : les
 * paquets ont leur fenêtre, la Logithèque (korin-software) ; choisir le volet la lance, le bouton
 * « Ouvrir » la rouvre. */
#include "korin-applet.h"

static void
open_software (KorinAppletHost *host)
{
    g_autoptr (GError) err = NULL;

    if (!g_spawn_command_line_async ("korin-software", &err))
        korin_applet_set_message (host, err->message, TRUE);
}

static GtkWidget *
build (KorinAppletHost *host)
{
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);

    gtk_box_append (GTK_BOX (box),
                    korin_applet_hint ("Mises à jour, paquets installés, paquets disponibles : dans la fenêtre Logiciels."));
    korin_applet_set_button (host, "Ouvrir");
    open_software (host);
    return box;
}

const int korin_applet_abi = KORIN_APPLET_ABI;
const KorinApplet korin_applet = {
    .name = "pkgman", .label = "Logiciels", .title = "Logiciels", .icon = "pkgman", .order = 140,
    .build = build, .apply = open_software,
};
