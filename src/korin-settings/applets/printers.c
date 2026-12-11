/* Réglages › Imprimantes (comme le volet Imprimantes de Korin OS, src/apps/control/applets/printers.cpp),
 * par CUPS : les imprimantes -- la PDF, toujours là (cups-pdf : les fichiers vont dans ~/PDF), et celles
 * du réseau ajoutées par leur adresse (IPP Everywhere / AirPrint : lpadmin -m everywhere demande à
 * l'imprimante ce qu'elle sait faire) --, celle par défaut, une page d'essai, l'état, et la file
 * d'impression. Les commandes de CUPS (lpstat, lpadmin, lpoptions, lp, cancel) ; un membre du groupe
 * lpadmin (le compte créé par l'assistant) les fait sans mot de passe. */
#include <string.h>

#include "korin-applet.h"

static struct {
    KorinAppletHost *host;
    GtkWidget *list, *queue, *address;
    GPtrArray *names;          /* les imprimantes de la liste */
} P;

static char *
cups (const char *const *args, GError **error)   /* (en anglais : la sortie se lit) */
{
    g_autoptr (GPtrArray) a = g_ptr_array_new ();

    g_ptr_array_add (a, "env");
    g_ptr_array_add (a, "LC_ALL=C");
    for (int i = 0; args[i]; i++)
        g_ptr_array_add (a, (char *) args[i]);
    g_ptr_array_add (a, NULL);
    return korin_applet_run ((const char *const *) a->pdata, error);
}

static char *
default_printer (void)
{
    const char *argv[] = { "lpstat", "-d", NULL };
    g_autofree char *out = cups (argv, NULL);
    char *p = out ? strstr (out, "destination: ") : NULL;

    return p ? g_strstrip (g_strdup (p + 13)) : NULL;
}

static void refresh (void);

static const char *
selected (void)
{
    GtkListBoxRow *r = gtk_list_box_get_selected_row (GTK_LIST_BOX (P.list));
    return r && P.names ? P.names->pdata[gtk_list_box_row_get_index (r)] : NULL;
}

static void
report (char *out, GError *err, const char *ok)
{
    if (err)
        korin_applet_set_message (P.host, err->message, TRUE);
    else if (ok)
        korin_applet_set_message (P.host, ok, FALSE);
    g_free (out);
}

/* ---- les boutons ---- */

static void
on_default (GtkButton *b, gpointer data)
{
    const char *n = selected ();
    g_autoptr (GError) err = NULL;
    if (!n)
        return;
    const char *argv[] = { "lpoptions", "-d", n, NULL };
    report (cups (argv, &err), err, "Imprimante par défaut changée.");
    refresh ();
}

static void
on_test (GtkButton *b, gpointer data)
{
    const char *n = selected ();
    g_autoptr (GError) err = NULL;
    if (!n)
        return;
    const char *argv[] = { "lp", "-d", n, "-t", "Page d'essai de Korin", "/usr/share/cups/data/testprint", NULL };
    report (cups (argv, &err), err, "Page d'essai envoyée.");
    refresh ();
}

static void
on_check (GtkButton *b, gpointer data)
{
    const char *n = selected ();
    g_autoptr (GError) err = NULL;
    if (!n)
        return;
    const char *argv[] = { "lpstat", "-l", "-p", n, NULL };
    g_autofree char *out = cups (argv, &err);
    if (err) {
        korin_applet_set_message (P.host, err->message, TRUE);
        return;
    }
    gboolean idle = out && strstr (out, " is idle");
    gboolean disabled = out && strstr (out, "disabled");
    korin_applet_set_message (P.host, disabled ? "L'imprimante est arrêtée (voir ses messages dans CUPS)."
                                     : idle ? "L'imprimante répond : prête."
                                            : "L'imprimante répond : elle imprime.",
                              disabled);
}

static void
on_remove (GtkButton *b, gpointer data)
{
    const char *n = selected ();
    g_autoptr (GError) err = NULL;
    if (!n)
        return;
    if (!g_ascii_strcasecmp (n, "PDF")) {
        korin_applet_set_message (P.host, "L'imprimante PDF reste toujours là.", TRUE);
        return;
    }
    const char *argv[] = { "lpadmin", "-x", n, NULL };
    report (cups (argv, &err), err, "Imprimante retirée.");
    refresh ();
}

static void
on_add (GtkWidget *w, gpointer data)
{
    g_autofree char *addr = g_strstrip (g_strdup (gtk_editable_get_text (GTK_EDITABLE (P.address))));
    g_autoptr (GError) err = NULL;

    if (!*addr)
        return;
    /* une adresse seule : son IPP Everywhere habituel ; sinon l'URI donnée (ipp://…, ipps://…) */
    g_autofree char *uri = strstr (addr, "://") ? g_strdup (addr) : g_strdup_printf ("ipp://%s/ipp/print", addr);
    g_autofree char *name = g_strdup_printf ("Imprimante_%s", addr);
    for (char *p = name; *p; p++)
        if (!g_ascii_isalnum (*p) && *p != '_' && *p != '-')
            *p = '_';
    korin_applet_set_message (P.host, "Interrogation de l'imprimante…", FALSE);
    const char *argv[] = { "lpadmin", "-p", name, "-E", "-v", uri, "-m", "everywhere", NULL };
    g_free (cups (argv, &err));
    if (err) {
        g_autofree char *m = g_strdup_printf ("L'imprimante ne répond pas en IPP Everywhere : %s", err->message);
        korin_applet_set_message (P.host, m, TRUE);
        return;
    }
    gtk_editable_set_text (GTK_EDITABLE (P.address), "");
    korin_applet_set_message (P.host, "Imprimante ajoutée.", FALSE);
    refresh ();
}

static void
on_cancel (GtkButton *b, gpointer data)
{
    g_autoptr (GError) err = NULL;
    const char *argv[] = { "cancel", data, NULL };
    report (cups (argv, &err), err, "Impression annulée.");
    refresh ();
}

/* ---- les listes ---- */

static void free_data (gpointer data, GClosure *c) { g_free (data); }

static void
clear (GtkWidget *list)
{
    GtkWidget *c;
    while ((c = gtk_widget_get_first_child (list)))
        gtk_list_box_remove (GTK_LIST_BOX (list), c);
}

static void
refresh (void)
{
    g_autofree char *def = default_printer ();
    const char *dests[] = { "lpstat", "-e", NULL };
    g_autofree char *out = cups (dests, NULL);
    g_auto (GStrv) lines = g_strsplit (out ? out : "", "\n", -1);

    clear (P.list);
    g_clear_pointer (&P.names, g_ptr_array_unref);
    P.names = g_ptr_array_new_with_free_func (g_free);
    for (int i = 0; lines[i]; i++) {
        char *n = g_strstrip (lines[i]);
        if (!*n)
            continue;
        GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 10);
        GtkWidget *img = gtk_image_new_from_icon_name ("korin-printconf");
        gtk_image_set_pixel_size (GTK_IMAGE (img), 24);
        GtkWidget *l = gtk_label_new (!g_ascii_strcasecmp (n, "PDF") ? "PDF (fichiers dans ~/PDF)" : n);
        gtk_label_set_xalign (GTK_LABEL (l), 0);
        gtk_widget_set_hexpand (l, TRUE);
        gtk_box_append (GTK_BOX (row), img);
        gtk_box_append (GTK_BOX (row), l);
        if (!g_strcmp0 (def, n)) {
            GtkWidget *d = gtk_label_new ("par défaut");
            gtk_widget_add_css_class (d, "korin-hint");
            gtk_box_append (GTK_BOX (row), d);
        }
        gtk_list_box_append (GTK_LIST_BOX (P.list), row);
        g_ptr_array_add (P.names, g_strdup (n));
    }
    if (!P.names->len)
        gtk_list_box_append (GTK_LIST_BOX (P.list), korin_applet_hint ("Aucune imprimante."));
    else
        gtk_list_box_select_row (GTK_LIST_BOX (P.list), gtk_list_box_get_row_at_index (GTK_LIST_BOX (P.list), 0));

    /* la file : « PDF-12  utilisateur  1024  date » */
    const char *jobs[] = { "lpstat", "-o", NULL };
    g_autofree char *jo = cups (jobs, NULL);
    g_auto (GStrv) jl = g_strsplit (jo ? jo : "", "\n", -1);
    int n = 0;
    clear (P.queue);
    for (int i = 0; jl[i]; i++) {
        g_auto (GStrv) f = g_strsplit_set (g_strstrip (jl[i]), " \t", 2);
        if (!f[0] || !*f[0])
            continue;
        GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 10);
        GtkWidget *l = gtk_label_new (f[0]);
        gtk_label_set_xalign (GTK_LABEL (l), 0);
        gtk_widget_set_hexpand (l, TRUE);
        GtkWidget *c = gtk_button_new_with_label ("Annuler");
        g_signal_connect_data (c, "clicked", G_CALLBACK (on_cancel), g_strdup (f[0]), free_data, 0);
        gtk_box_append (GTK_BOX (row), l);
        gtk_box_append (GTK_BOX (row), c);
        gtk_list_box_append (GTK_LIST_BOX (P.queue), row);
        n++;
    }
    if (!n)
        gtk_list_box_append (GTK_LIST_BOX (P.queue), korin_applet_hint ("Rien en attente."));
}

static GtkWidget *
button (const char *label, GCallback cb)
{
    GtkWidget *b = gtk_button_new_with_label (label);
    g_signal_connect (b, "clicked", cb, NULL);
    return b;
}

static GtkWidget *
build (KorinAppletHost *host)
{
    P.host = host;
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);

    gtk_box_append (GTK_BOX (box), korin_applet_section ("Imprimantes"));
    P.list = gtk_list_box_new ();
    gtk_widget_add_css_class (P.list, "korin-pane-list");
    gtk_box_append (GTK_BOX (box), P.list);
    GtkWidget *bar = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_append (GTK_BOX (bar), button ("Défaut", G_CALLBACK (on_default)));
    gtk_box_append (GTK_BOX (bar), button ("Essai", G_CALLBACK (on_test)));
    gtk_box_append (GTK_BOX (bar), button ("Vérifier", G_CALLBACK (on_check)));
    gtk_box_append (GTK_BOX (bar), button ("Retirer", G_CALLBACK (on_remove)));
    gtk_box_append (GTK_BOX (box), bar);

    GtkWidget *add = korin_applet_section ("Ajouter une imprimante du réseau");
    gtk_widget_set_margin_top (add, 10);
    gtk_box_append (GTK_BOX (box), add);
    GtkWidget *ar = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
    P.address = gtk_entry_new ();
    g_object_set (P.address, "placeholder-text", "Adresse : 192.168.0.20, ou ipp://…", NULL);
    gtk_widget_set_hexpand (P.address, TRUE);
    g_signal_connect (P.address, "activate", G_CALLBACK (on_add), NULL);
    gtk_box_append (GTK_BOX (ar), P.address);
    gtk_box_append (GTK_BOX (ar), button ("Ajouter", G_CALLBACK (on_add)));
    gtk_box_append (GTK_BOX (box), ar);
    gtk_box_append (GTK_BOX (box), korin_applet_hint ("Imprimantes IPP Everywhere ou AirPrint (la plupart depuis 2013)."));

    GtkWidget *q = korin_applet_section ("File d'impression");
    gtk_widget_set_margin_top (q, 10);
    gtk_box_append (GTK_BOX (box), q);
    P.queue = gtk_list_box_new ();
    gtk_list_box_set_selection_mode (GTK_LIST_BOX (P.queue), GTK_SELECTION_NONE);
    gtk_widget_add_css_class (P.queue, "korin-pane-list");
    gtk_box_append (GTK_BOX (box), P.queue);
    korin_applet_set_button (host, "Actualiser");
    refresh ();
    return box;
}

static void
apply (KorinAppletHost *host)   /* « Actualiser » */
{
    refresh ();
    korin_applet_set_message (host, NULL, FALSE);
}

const int korin_applet_abi = KORIN_APPLET_ABI;
const KorinApplet korin_applet = {
    .name = "printconf", .label = "Imprimantes", .title = "Imprimantes", .icon = "printconf", .order = 150,
    .needs = "/usr/sbin/lpadmin",
    .build = build, .apply = apply,
};
