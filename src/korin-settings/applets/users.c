/* Réglages › Utilisateurs (comme le volet de Korin OS, src/apps/control/applets/users.cpp) : les comptes
 * de la machine (nom affiché, identifiant, administrateur), Ajouter, Retirer, Mot de passe,
 * Administrateur, et la connexion automatique (greetd). Tout changement passe par settings-helper
 * (pkexec : le mot de passe d'un administrateur) ; les mots de passe vont sur son entrée standard.
 * Retirer un compte ne touche pas à son dossier. */
#include <grp.h>
#include <pwd.h>
#include <string.h>

#include "korin-applet.h"

#define GREETD "/etc/greetd/config.toml"

typedef struct {
    char *login, *name;
    gboolean admin;
} Account;

static struct {
    KorinAppletHost *host;
    GPtrArray *accounts;
    GtkWidget *list, *autologin;
    gboolean loading;
} U;

static void
account_free (gpointer p)
{
    Account *a = p;
    g_free (a->login);
    g_free (a->name);
    g_free (a);
}

static gboolean
in_sudo (const char *login)
{
    struct group *g = getgrnam ("sudo");
    for (int i = 0; g && g->gr_mem[i]; i++)
        if (!strcmp (g->gr_mem[i], login))
            return TRUE;
    return FALSE;
}

static void
read_accounts (void)
{
    struct passwd *pw;

    g_clear_pointer (&U.accounts, g_ptr_array_unref);
    U.accounts = g_ptr_array_new_with_free_func (account_free);
    setpwent ();
    while ((pw = getpwent ())) {
        if (pw->pw_uid < 1000 || pw->pw_uid >= 60000 || g_str_has_suffix (pw->pw_shell, "nologin") ||
            g_str_has_suffix (pw->pw_shell, "false"))
            continue;
        Account *a = g_new0 (Account, 1);
        a->login = g_strdup (pw->pw_name);
        g_auto (GStrv) gecos = g_strsplit (pw->pw_gecos ? pw->pw_gecos : "", ",", 2);
        a->name = g_strdup (gecos[0] && *gecos[0] ? gecos[0] : pw->pw_name);
        a->admin = in_sudo (pw->pw_name);
        g_ptr_array_add (U.accounts, a);
    }
    endpwent ();
}

/* L'utilisateur de [initial_session] de greetd, NULL sans connexion automatique. */
static char *
autologin_user (void)
{
    g_autofree char *data = NULL;
    if (!g_file_get_contents (GREETD, &data, NULL, NULL))
        return NULL;
    char *s = strstr (data, "[initial_session]");
    char *u = s ? strstr (s, "user = \"") : NULL;
    char *e = u ? strchr (u + 8, '"') : NULL;
    return e ? g_strndup (u + 8, e - u - 8) : NULL;
}

static Account *
selected (void)
{
    GtkListBoxRow *r = gtk_list_box_get_selected_row (GTK_LIST_BOX (U.list));
    return r ? U.accounts->pdata[gtk_list_box_row_get_index (r)] : NULL;
}

static void refresh (void);

static gboolean
root (const char *const *argv, const char *input, const char *ok)
{
    g_autoptr (GError) err = NULL;
    g_free (korin_applet_run_root_input (argv, input, &err));
    if (err) {
        korin_applet_set_message (U.host, err->message, TRUE);
        return FALSE;
    }
    korin_applet_set_message (U.host, ok, FALSE);
    refresh ();
    return TRUE;
}

/* ---- une petite fenêtre de saisie (Ajouter, Mot de passe) ---- */

typedef struct {
    GtkWidget *win, *name, *login, *pw1, *pw2, *admin, *msg;
    Account *who;   /* Mot de passe : le compte ; Ajouter : NULL */
} Form;

static GtkWidget *
form_entry (GtkWidget *grid, int row, const char *label, gboolean password)
{
    GtkWidget *l = gtk_label_new (label);
    GtkWidget *e = password ? gtk_password_entry_new () : gtk_entry_new ();
    gtk_label_set_xalign (GTK_LABEL (l), 0);
    gtk_widget_set_hexpand (e, TRUE);
    gtk_grid_attach (GTK_GRID (grid), l, 0, row, 1, 1);
    gtk_grid_attach (GTK_GRID (grid), e, 1, row, 1, 1);
    return e;
}

static void
form_ok (GtkButton *b, Form *f)
{
    const char *p1 = gtk_editable_get_text (GTK_EDITABLE (f->pw1)), *p2 = gtk_editable_get_text (GTK_EDITABLE (f->pw2));
    if (strcmp (p1, p2)) {
        gtk_label_set_text (GTK_LABEL (f->msg), "Les deux mots de passe sont différents.");
        return;
    }
    if (strchr (p1, '\n')) {
        gtk_label_set_text (GTK_LABEL (f->msg), "Le mot de passe ne peut pas contenir de retour à la ligne.");
        return;
    }
    g_autofree char *input = g_strconcat (p1, "\n", NULL);
    gboolean ok;
    if (f->who) {
        const char *argv[] = { "passwd", f->who->login, NULL };
        ok = root (argv, input, *p1 ? "Mot de passe changé." : "Le compte n'a plus de mot de passe.");
    } else {
        const char *login = gtk_editable_get_text (GTK_EDITABLE (f->login));
        const char *name = gtk_editable_get_text (GTK_EDITABLE (f->name));
        if (!*login) {
            gtk_label_set_text (GTK_LABEL (f->msg), "L'identifiant est vide.");
            return;
        }
        const char *argv[] = { "useradd", login, *name ? name : login,
                               gtk_check_button_get_active (GTK_CHECK_BUTTON (f->admin)) ? "1" : "0", NULL };
        ok = root (argv, input, "Compte ajouté.");
    }
    if (ok)
        gtk_window_destroy (GTK_WINDOW (f->win));
}

/* L'identifiant proposé d'après le nom : minuscules, sans accents ni espaces. */
static void
on_form_name (GtkEditable *e, Form *f)
{
    g_autofree char *ascii = g_str_to_ascii (gtk_editable_get_text (e), NULL);
    GString *s = g_string_new (NULL);
    for (char *p = ascii; *p && s->len < 32; p++)
        if (g_ascii_isalnum (*p))
            g_string_append_c (s, g_ascii_tolower (*p));
    gtk_editable_set_text (GTK_EDITABLE (f->login), s->str);
    g_string_free (s, TRUE);
}

static void
open_form (Account *who)
{
    Form *f = g_new0 (Form, 1);
    f->who = who;
    f->win = gtk_window_new ();
    gtk_window_set_title (GTK_WINDOW (f->win), who ? "Mot de passe" : "Ajouter un compte");
    gtk_window_set_transient_for (GTK_WINDOW (f->win), korin_applet_window (U.host));
    gtk_window_set_modal (GTK_WINDOW (f->win), TRUE);
    gtk_window_set_default_size (GTK_WINDOW (f->win), 380, -1);
    g_object_set_data_full (G_OBJECT (f->win), "form", f, g_free);

    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_add_css_class (box, "korin-pane");
    g_autofree char *t = who ? g_strdup_printf ("Mot de passe de %s", who->name) : g_strdup ("Ajouter un compte");
    gtk_box_append (GTK_BOX (box), korin_applet_section (t));
    GtkWidget *grid = gtk_grid_new ();
    gtk_grid_set_row_spacing (GTK_GRID (grid), 6);
    gtk_grid_set_column_spacing (GTK_GRID (grid), 10);
    int r = 0;
    if (!who) {
        f->name = form_entry (grid, r++, "Nom", FALSE);
        f->login = form_entry (grid, r++, "Identifiant", FALSE);
        g_signal_connect (f->name, "changed", G_CALLBACK (on_form_name), f);
    }
    f->pw1 = form_entry (grid, r++, "Mot de passe", TRUE);
    f->pw2 = form_entry (grid, r++, "Confirmer", TRUE);
    gtk_box_append (GTK_BOX (box), grid);
    if (!who) {
        f->admin = gtk_check_button_new_with_label ("Administrateur (peut changer les réglages du système)");
        gtk_box_append (GTK_BOX (box), f->admin);
    }
    gtk_box_append (GTK_BOX (box), korin_applet_hint ("Sans mot de passe, le compte ne peut pas se connecter à distance."));
    f->msg = gtk_label_new ("");
    gtk_widget_add_css_class (f->msg, "korin-pane-message");
    gtk_widget_add_css_class (f->msg, "error");
    gtk_label_set_xalign (GTK_LABEL (f->msg), 0);
    gtk_box_append (GTK_BOX (box), f->msg);
    GtkWidget *bar = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign (bar, GTK_ALIGN_END);
    GtkWidget *cancel = gtk_button_new_with_label ("Annuler");
    GtkWidget *ok = gtk_button_new_with_label (who ? "Changer" : "Ajouter");
    gtk_widget_add_css_class (ok, "suggested-action");
    g_signal_connect_swapped (cancel, "clicked", G_CALLBACK (gtk_window_destroy), f->win);
    g_signal_connect (ok, "clicked", G_CALLBACK (form_ok), f);
    gtk_box_append (GTK_BOX (bar), cancel);
    gtk_box_append (GTK_BOX (bar), ok);
    gtk_box_append (GTK_BOX (box), bar);
    gtk_window_set_child (GTK_WINDOW (f->win), box);
    gtk_window_present (GTK_WINDOW (f->win));
}

/* ---- les boutons ---- */

static void on_add (GtkButton *b, gpointer d) { open_form (NULL); }

static void
on_password (GtkButton *b, gpointer d)
{
    if (selected ())
        open_form (selected ());
}

static void
on_remove (GtkButton *b, gpointer d)
{
    Account *a = selected ();
    if (!a)
        return;
    if (!strcmp (a->login, g_get_user_name ())) {
        korin_applet_set_message (U.host, "On ne retire pas son propre compte.", TRUE);
        return;
    }
    g_autofree char *ok = g_strdup_printf ("Compte %s retiré (son dossier /home/%s reste).", a->login, a->login);
    const char *argv[] = { "userdel", a->login, NULL };
    root (argv, NULL, ok);
}

static void
on_admin (GtkButton *b, gpointer d)
{
    Account *a = selected ();
    if (!a)
        return;
    const char *argv[] = { "admin", a->login, a->admin ? "off" : "on", NULL };
    root (argv, NULL, a->admin ? "Ce compte n'est plus administrateur." : "Ce compte est administrateur.");
}

static void
on_autologin (GObject *dd, GParamSpec *p, gpointer d)
{
    if (U.loading)
        return;
    guint i = gtk_drop_down_get_selected (GTK_DROP_DOWN (U.autologin));
    const char *who = i == 0 || i > U.accounts->len ? "off" : ((Account *) U.accounts->pdata[i - 1])->login;
    const char *argv[] = { "autologin", who, NULL };
    root (argv, NULL, i ? "Ce compte s'ouvrira au démarrage, sans mot de passe." : "Connexion automatique arrêtée.");
}

/* ---- l'affichage ---- */

static void
refresh (void)
{
    GtkWidget *c;
    g_autofree char *auto_user = autologin_user ();

    U.loading = TRUE;
    read_accounts ();
    while ((c = gtk_widget_get_first_child (U.list)))
        gtk_list_box_remove (GTK_LIST_BOX (U.list), c);
    GtkStringList *names = gtk_string_list_new (NULL);
    gtk_string_list_append (names, "Aucune");
    guint asel = 0;
    for (guint i = 0; i < U.accounts->len; i++) {
        Account *a = U.accounts->pdata[i];
        GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 10);
        GtkWidget *img = gtk_image_new_from_icon_name ("avatar-default-symbolic");
        gtk_image_set_pixel_size (GTK_IMAGE (img), 24);
        GtkWidget *txt = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
        GtkWidget *n = gtk_label_new (a->name);
        g_autofree char *sub = g_strdup_printf ("%s%s%s", a->login, a->admin ? " · administrateur" : "",
                                                !strcmp (a->login, g_get_user_name ()) ? " · vous" : "");
        GtkWidget *s = gtk_label_new (sub);
        gtk_label_set_xalign (GTK_LABEL (n), 0);
        gtk_label_set_xalign (GTK_LABEL (s), 0);
        gtk_widget_add_css_class (s, "korin-hint");
        gtk_box_append (GTK_BOX (txt), n);
        gtk_box_append (GTK_BOX (txt), s);
        gtk_box_append (GTK_BOX (row), img);
        gtk_box_append (GTK_BOX (row), txt);
        gtk_widget_set_margin_top (row, 4);
        gtk_widget_set_margin_bottom (row, 4);
        gtk_list_box_append (GTK_LIST_BOX (U.list), row);
        gtk_string_list_append (names, a->name);
        if (!g_strcmp0 (auto_user, a->login))
            asel = i + 1;
    }
    gtk_list_box_select_row (GTK_LIST_BOX (U.list), gtk_list_box_get_row_at_index (GTK_LIST_BOX (U.list), 0));
    gtk_drop_down_set_model (GTK_DROP_DOWN (U.autologin), G_LIST_MODEL (names));
    g_object_unref (names);
    gtk_drop_down_set_selected (GTK_DROP_DOWN (U.autologin), asel);
    U.loading = FALSE;
}

static GtkWidget *
button (GtkWidget *bar, const char *label, GCallback cb)
{
    GtkWidget *b = gtk_button_new_with_label (label);
    g_signal_connect (b, "clicked", cb, NULL);
    gtk_box_append (GTK_BOX (bar), b);
    return b;
}

static GtkWidget *
build (KorinAppletHost *host)
{
    U.host = host;
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);

    gtk_box_append (GTK_BOX (box), korin_applet_section ("Comptes"));
    U.list = gtk_list_box_new ();
    gtk_widget_add_css_class (U.list, "korin-pane-list");
    gtk_box_append (GTK_BOX (box), U.list);
    GtkWidget *bar = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
    button (bar, "Ajouter", G_CALLBACK (on_add));
    button (bar, "Retirer", G_CALLBACK (on_remove));
    button (bar, "Mot de passe", G_CALLBACK (on_password));
    button (bar, "Administrateur", G_CALLBACK (on_admin));
    gtk_box_append (GTK_BOX (box), bar);

    GtkWidget *card = korin_applet_card ();
    gtk_widget_set_margin_top (card, 10);
    U.autologin = gtk_drop_down_new (NULL, NULL);
    g_signal_connect (U.autologin, "notify::selected", G_CALLBACK (on_autologin), NULL);
    korin_applet_card_add (card, "Connexion automatique", U.autologin);
    gtk_box_append (GTK_BOX (box), card);
    gtk_box_append (GTK_BOX (box), korin_applet_hint ("Chaque changement demande le mot de passe d'un administrateur."));
    refresh ();
    return box;
}

const int korin_applet_abi = KORIN_APPLET_ABI;
const KorinApplet korin_applet = {
    .name = "users", .label = "Utilisateurs", .title = "Utilisateurs", .icon = "control", .order = 160,
    .build = build, .apply = NULL,
};
