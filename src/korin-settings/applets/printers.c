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
    GtkWidget *list, *queue, *address, *scan, *found;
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

/* Ajoute l'imprimante d'adresse uri sous un nom tiré de label (lettres, chiffres, _ et -). */
static gboolean
add_printer (const char *uri, const char *label)
{
    g_autoptr (GError) err = NULL;
    g_autofree char *ascii = g_str_to_ascii (label, NULL);
    GString *name = g_string_new (NULL);

    for (char *p = ascii; *p && name->len < 100; p++)
        g_string_append_c (name, g_ascii_isalnum (*p) || *p == '-' ? *p : '_');
    korin_applet_set_message (P.host, "Interrogation de l'imprimante…", FALSE);
    const char *argv[] = { "lpadmin", "-p", name->str, "-E", "-v", uri, "-m", "everywhere", NULL };
    g_free (cups (argv, &err));
    g_string_free (name, TRUE);
    if (err) {
        g_autofree char *m = g_strdup_printf ("L'imprimante ne répond pas en IPP Everywhere : %s", err->message);
        korin_applet_set_message (P.host, m, TRUE);
        return FALSE;
    }
    korin_applet_set_message (P.host, "Imprimante ajoutée.", FALSE);
    refresh ();
    return TRUE;
}

static void
on_add (GtkWidget *w, gpointer data)
{
    g_autofree char *addr = g_strstrip (g_strdup (gtk_editable_get_text (GTK_EDITABLE (P.address))));

    if (!*addr)
        return;
    /* une adresse seule : son IPP Everywhere habituel ; sinon l'URI donnée (ipp://…, ipps://…) */
    g_autofree char *uri = strstr (addr, "://") ? g_strdup (addr) : g_strdup_printf ("ipp://%s/ipp/print", addr);
    g_autofree char *label = g_strdup_printf ("Imprimante %s", addr);
    if (add_printer (uri, label))
        gtk_editable_set_text (GTK_EDITABLE (P.address), "");
}

/* ---- la recherche sur le réseau : les imprimantes IPP annoncées en DNS-SD (Bonjour), que CUPS
 * trouve par Avahi (lpinfo, schéma dnssd) ; quelques secondes, sans bloquer la fenêtre ---- */

static void
on_found_add (GtkButton *b, gpointer data)
{
    const char *uri = data;
    const char *label = g_object_get_data (G_OBJECT (b), "label");
    if (add_printer (uri, label))
        gtk_widget_set_sensitive (GTK_WIDGET (b), FALSE);
}

static void
free_uri (gpointer data, GClosure *c)
{
    g_free (data);
}

static void
on_scanned (GObject *src, GAsyncResult *res, gpointer data)
{
    g_autofree char *out = NULL;
    g_autoptr (GError) err = NULL;
    GtkWidget *c;

    if (!g_subprocess_communicate_utf8_finish (G_SUBPROCESS (src), res, &out, NULL, &err) || !P.found)
        return;   /* (le volet est fermé) */
    gtk_widget_set_sensitive (P.scan, TRUE);
    gtk_button_set_label (GTK_BUTTON (P.scan), "Rechercher");
    while ((c = gtk_widget_get_first_child (P.found)))
        gtk_list_box_remove (GTK_LIST_BOX (P.found), c);

    /* « network dnssd://Nom%20de%20l'imprimante._ipp._tcp.local/?uuid=… » */
    g_auto (GStrv) lines = g_strsplit (out ? out : "", "\n", -1);
    int n = 0;
    for (int i = 0; lines[i]; i++) {
        char *uri = strstr (lines[i], "dnssd://");
        if (!uri || (!strstr (uri, "._ipp._tcp") && !strstr (uri, "._ipps._tcp")))
            continue;
        g_strstrip (uri);
        char *end = strstr (uri, "._ipp");
        g_autofree char *raw = g_strndup (uri + 8, end - uri - 8);
        g_autofree char *label = g_uri_unescape_string (raw, NULL);
        gboolean known = FALSE;
        for (guint k = 0; P.names && k < P.names->len; k++) {
            g_autofree char *a = g_str_to_ascii (label, NULL);
            for (char *p = a; *p; p++)
                if (!g_ascii_isalnum (*p) && *p != '-')
                    *p = '_';
            known |= !strcmp (a, P.names->pdata[k]);
        }
        GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 10);
        GtkWidget *l = gtk_label_new (label ? label : raw);
        gtk_label_set_xalign (GTK_LABEL (l), 0);
        gtk_label_set_ellipsize (GTK_LABEL (l), PANGO_ELLIPSIZE_END);
        gtk_widget_set_hexpand (l, TRUE);
        GtkWidget *b = gtk_button_new_with_label (known ? "Déjà là" : "Ajouter");
        gtk_widget_set_sensitive (b, !known);
        g_object_set_data_full (G_OBJECT (b), "label", g_strdup (label ? label : raw), g_free);
        g_signal_connect_data (b, "clicked", G_CALLBACK (on_found_add), g_strdup (uri), free_uri, 0);
        gtk_box_append (GTK_BOX (row), l);
        gtk_box_append (GTK_BOX (row), b);
        gtk_list_box_append (GTK_LIST_BOX (P.found), row);
        n++;
    }
    if (!n)
        gtk_list_box_append (GTK_LIST_BOX (P.found),
                             korin_applet_hint (err ? "La recherche a échoué." : "Aucune imprimante IPP annoncée sur le réseau."));
    gtk_widget_set_visible (P.found, TRUE);
}

static void
on_scan (GtkButton *b, gpointer data)
{
    g_autoptr (GError) err = NULL;
    g_autoptr (GSubprocess) p = g_subprocess_new (G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE, &err,
                                                  "env", "LC_ALL=C", "lpinfo", "--timeout", "6",
                                                  "--include-schemes", "dnssd", "-v", NULL);
    if (!p) {
        korin_applet_set_message (P.host, err->message, TRUE);
        return;
    }
    gtk_widget_set_sensitive (P.scan, FALSE);
    gtk_button_set_label (GTK_BUTTON (P.scan), "Recherche…");
    g_subprocess_communicate_utf8_async (p, NULL, NULL, on_scanned, NULL);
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
        g_signal_connect_data (c, "clicked", G_CALLBACK (on_cancel), g_strdup (f[0]), free_uri, 0);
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
    GtkWidget *sr = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *sh = korin_applet_hint ("Ou chercher celles que le réseau annonce :");
    gtk_widget_set_hexpand (sh, TRUE);
    P.scan = button ("Rechercher", G_CALLBACK (on_scan));
    gtk_box_append (GTK_BOX (sr), sh);
    gtk_box_append (GTK_BOX (sr), P.scan);
    gtk_box_append (GTK_BOX (box), sr);
    P.found = gtk_list_box_new ();
    gtk_list_box_set_selection_mode (GTK_LIST_BOX (P.found), GTK_SELECTION_NONE);
    gtk_widget_add_css_class (P.found, "korin-pane-list");
    gtk_widget_set_visible (P.found, FALSE);
    gtk_box_append (GTK_BOX (box), P.found);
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

static void
close_pane (void)
{
    P.found = NULL;   /* (une recherche en cours ne remplit plus rien) */
}

const int korin_applet_abi = KORIN_APPLET_ABI;
const KorinApplet korin_applet = {
    .name = "printconf", .label = "Imprimantes", .title = "Imprimantes", .icon = "printconf", .order = 150,
    .needs = "/usr/sbin/lpadmin",
    .build = build, .apply = apply, .close = close_pane,
};
