/* Réglages › Panel (comme le volet Panel de Korin OS, src/apps/control/applets/panel.cpp). Sous Korin
 * Linux, le panel est le dash de la vue d'ensemble :
 *   * les RACCOURCIS du dash : ajouter une application de la liste de toutes, en retirer une, la
 *     déplacer ([dash] pinned de ~/.config/korin/dash.ini, que la vue d'ensemble suit) ;
 *   * les BUREAUX : combien (1 à 6, [core] vwidth de wayfire.ini, que Wayfire relit) et leurs noms
 *     ([desks] names de dash.ini : les pastilles de la vue d'ensemble).
 * Appliquer écrit les deux fichiers. (La taille et la corbeille du panel de Korin OS n'ont pas
 * d'équivalent dans le dash.) */
#include <gio/gdesktopappinfo.h>
#include <stdlib.h>
#include <string.h>

#include "korin-applet.h"
#include "korin-wfini.h"

#define DESKS_MAX 6

static struct {
    KorinAppletHost *host;
    GPtrArray *pinned;        /* ids .desktop, dans l'ordre */
    GPtrArray *all;           /* GAppInfo * montrables, par nom */
    GtkWidget *pin_list, *all_list, *count, *names_box;
    GtkWidget *names[DESKS_MAX];
} P;

static char *
dash_path (void)
{
    return g_build_filename (g_get_user_config_dir (), "korin", "dash.ini", NULL);
}

static GKeyFile *
dash_load (void)
{
    GKeyFile *kf = g_key_file_new ();
    g_autofree char *user = dash_path ();

    if (!g_key_file_load_from_file (kf, user, G_KEY_FILE_KEEP_COMMENTS, NULL))
        g_key_file_load_from_file (kf, "/etc/korin/dash.ini", G_KEY_FILE_KEEP_COMMENTS, NULL);
    return kf;
}

static const char *
app_name (const char *id)
{
    g_autoptr (GDesktopAppInfo) info = g_desktop_app_info_new (id);
    static char buf[128];

    g_strlcpy (buf, info ? g_app_info_get_display_name (G_APP_INFO (info)) : id, sizeof buf);
    return buf;
}

static void
fill_pinned (int select)
{
    GtkWidget *c;

    while ((c = gtk_widget_get_first_child (P.pin_list)))
        gtk_list_box_remove (GTK_LIST_BOX (P.pin_list), c);
    for (guint i = 0; i < P.pinned->len; i++) {
        GtkWidget *l = gtk_label_new (app_name (P.pinned->pdata[i]));
        gtk_label_set_xalign (GTK_LABEL (l), 0);
        gtk_list_box_append (GTK_LIST_BOX (P.pin_list), l);
    }
    if (select >= 0 && select < (int) P.pinned->len)
        gtk_list_box_select_row (GTK_LIST_BOX (P.pin_list), gtk_list_box_get_row_at_index (GTK_LIST_BOX (P.pin_list), select));
}

static int
name_cmp (gconstpointer a, gconstpointer b)
{
    return g_utf8_collate (g_app_info_get_display_name (*(GAppInfo *const *) a),
                           g_app_info_get_display_name (*(GAppInfo *const *) b));
}

static void
fill_all (void)
{
    if (!P.all) {
        GList *apps = g_app_info_get_all ();
        P.all = g_ptr_array_new_with_free_func (g_object_unref);
        for (GList *l = apps; l; l = l->next)
            if (g_app_info_should_show (l->data) && g_app_info_get_id (l->data))
                g_ptr_array_add (P.all, g_object_ref (l->data));
        g_list_free_full (apps, g_object_unref);
        g_ptr_array_sort (P.all, name_cmp);
    }
    for (guint i = 0; i < P.all->len; i++) {
        GtkWidget *l = gtk_label_new (g_app_info_get_display_name (P.all->pdata[i]));
        gtk_label_set_xalign (GTK_LABEL (l), 0);
        gtk_list_box_append (GTK_LIST_BOX (P.all_list), l);
    }
}

static void
dirty (void)
{
    korin_applet_set_dirty (P.host, TRUE);
}

static int
pin_selected (void)
{
    GtkListBoxRow *r = gtk_list_box_get_selected_row (GTK_LIST_BOX (P.pin_list));
    return r ? gtk_list_box_row_get_index (r) : -1;
}

static void
on_remove (GtkButton *b, gpointer data)
{
    int i = pin_selected ();
    if (i < 0)
        return;
    g_ptr_array_remove_index (P.pinned, i);
    fill_pinned (MIN (i, (int) P.pinned->len - 1));
    dirty ();
}

static void
on_move (GtkButton *b, gpointer data)
{
    int i = pin_selected (), j = i + GPOINTER_TO_INT (data);
    if (i < 0 || j < 0 || j >= (int) P.pinned->len)
        return;
    gpointer t = P.pinned->pdata[i];
    P.pinned->pdata[i] = P.pinned->pdata[j];
    P.pinned->pdata[j] = t;
    fill_pinned (j);
    dirty ();
}

static void
on_add (GtkButton *b, gpointer data)
{
    GtkListBoxRow *r = gtk_list_box_get_selected_row (GTK_LIST_BOX (P.all_list));
    if (!r)
        return;
    const char *id = g_app_info_get_id (P.all->pdata[gtk_list_box_row_get_index (r)]);
    for (guint i = 0; i < P.pinned->len; i++)
        if (!strcmp (P.pinned->pdata[i], id)) {
            fill_pinned (i);
            return;
        }
    g_ptr_array_add (P.pinned, g_strdup (id));
    fill_pinned (P.pinned->len - 1);
    dirty ();
}

static void
show_names (void)
{
    int n = gtk_spin_button_get_value_as_int (GTK_SPIN_BUTTON (P.count));
    for (int i = 0; i < DESKS_MAX; i++)
        gtk_widget_set_visible (gtk_widget_get_parent (P.names[i]), i < n);
}

static void
on_count (GtkSpinButton *s, gpointer data)
{
    show_names ();
    dirty ();
}

/* Ce qui est enregistré. */
static void
load (void)
{
    g_autoptr (GKeyFile) kf = dash_load ();
    g_auto (GStrv) pinned = g_key_file_get_string_list (kf, "dash", "pinned", NULL, NULL);
    g_auto (GStrv) names = g_key_file_get_string_list (kf, "desks", "names", NULL, NULL);

    g_clear_pointer (&P.pinned, g_ptr_array_unref);
    P.pinned = g_ptr_array_new_with_free_func (g_free);
    for (int i = 0; pinned && pinned[i]; i++) {
        g_autoptr (GDesktopAppInfo) info = g_desktop_app_info_new (pinned[i]);
        if (info)   /* (celles qui ne sont pas installées : laissées de côté, comme le dash) */
            g_ptr_array_add (P.pinned, g_strdup (pinned[i]));
    }
    fill_pinned (0);

    g_autofree char *vw = korin_wfini_get ("core", "vwidth");
    int n = vw ? CLAMP (atoi (vw), 1, DESKS_MAX) : 4;
    gtk_spin_button_set_value (GTK_SPIN_BUTTON (P.count), n);
    for (int i = 0; i < DESKS_MAX; i++) {
        g_autofree char *def = g_strdup_printf ("%d", i + 1);
        const char *v = names && (int) g_strv_length (names) > i ? g_strstrip (names[i]) : "";
        gtk_editable_set_text (GTK_EDITABLE (P.names[i]), *v ? v : def);
    }
    show_names ();
}

static GtkWidget *
framed_list (GtkWidget **list, int width)
{
    *list = gtk_list_box_new ();
    gtk_widget_add_css_class (*list, "korin-pane-list");
    GtkWidget *scroll = gtk_scrolled_window_new ();
    gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scroll), *list);
    gtk_widget_set_size_request (scroll, width, 260);
    gtk_widget_set_vexpand (scroll, TRUE);
    gtk_widget_set_hexpand (scroll, TRUE);
    return scroll;
}

static void on_name_changed (GtkEditable *e, gpointer data) { dirty (); }

static GtkWidget *
build (KorinAppletHost *host)
{
    P.host = host;
    GtkWidget *root = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 14);

    /* Raccourcis */
    GtkWidget *sc = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_hexpand (sc, TRUE);
    gtk_box_append (GTK_BOX (sc), korin_applet_section ("Raccourcis"));
    GtkWidget *cols = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_box_set_homogeneous (GTK_BOX (cols), TRUE);

    GtkWidget *left = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
    gtk_box_append (GTK_BOX (left), korin_applet_hint ("Dans le dash"));
    gtk_box_append (GTK_BOX (left), framed_list (&P.pin_list, 150));
    GtkWidget *lb = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *rm = gtk_button_new_with_label ("Retirer");
    gtk_widget_set_hexpand (rm, TRUE);
    GtkWidget *up = gtk_button_new_from_icon_name ("go-up-symbolic");
    GtkWidget *down = gtk_button_new_from_icon_name ("go-down-symbolic");
    g_signal_connect (rm, "clicked", G_CALLBACK (on_remove), NULL);
    g_signal_connect (up, "clicked", G_CALLBACK (on_move), GINT_TO_POINTER (-1));
    g_signal_connect (down, "clicked", G_CALLBACK (on_move), GINT_TO_POINTER (1));
    gtk_box_append (GTK_BOX (lb), rm);
    gtk_box_append (GTK_BOX (lb), up);
    gtk_box_append (GTK_BOX (lb), down);
    gtk_box_append (GTK_BOX (left), lb);

    GtkWidget *right = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
    gtk_box_append (GTK_BOX (right), korin_applet_hint ("Toutes les applications"));
    gtk_box_append (GTK_BOX (right), framed_list (&P.all_list, 150));
    GtkWidget *add = gtk_button_new_with_label ("< Ajouter");
    g_signal_connect (add, "clicked", G_CALLBACK (on_add), NULL);
    gtk_box_append (GTK_BOX (right), add);
    g_signal_connect_swapped (P.all_list, "row-activated", G_CALLBACK (on_add), NULL);

    gtk_box_append (GTK_BOX (cols), left);
    gtk_box_append (GTK_BOX (cols), right);
    gtk_box_append (GTK_BOX (sc), cols);

    /* Bureaux */
    GtkWidget *desks = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_size_request (desks, 170, -1);
    gtk_box_append (GTK_BOX (desks), korin_applet_section ("Bureaux"));
    GtkWidget *nb = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *nl = gtk_label_new ("Nombre");
    gtk_widget_set_hexpand (nl, TRUE);
    gtk_label_set_xalign (GTK_LABEL (nl), 0);
    P.count = gtk_spin_button_new_with_range (1, DESKS_MAX, 1);
    g_signal_connect (P.count, "value-changed", G_CALLBACK (on_count), NULL);
    gtk_box_append (GTK_BOX (nb), nl);
    gtk_box_append (GTK_BOX (nb), P.count);
    gtk_box_append (GTK_BOX (desks), nb);
    for (int i = 0; i < DESKS_MAX; i++) {
        GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
        g_autofree char *n = g_strdup_printf ("%d", i + 1);
        GtkWidget *l = gtk_label_new (n);
        gtk_widget_set_size_request (l, 14, -1);
        P.names[i] = gtk_entry_new ();
        gtk_widget_set_hexpand (P.names[i], TRUE);
        g_signal_connect (P.names[i], "changed", G_CALLBACK (on_name_changed), NULL);
        gtk_box_append (GTK_BOX (row), l);
        gtk_box_append (GTK_BOX (row), P.names[i]);
        gtk_box_append (GTK_BOX (desks), row);
    }

    gtk_box_append (GTK_BOX (root), sc);
    gtk_box_append (GTK_BOX (root), desks);
    fill_all ();
    load ();
    korin_applet_set_dirty (host, FALSE);
    return root;
}

static void
apply (KorinAppletHost *host)
{
    g_autoptr (GError) err = NULL;
    g_autoptr (GKeyFile) kf = dash_load ();
    int n = gtk_spin_button_get_value_as_int (GTK_SPIN_BUTTON (P.count));
    const char *names[DESKS_MAX];

    for (int i = 0; i < DESKS_MAX; i++)
        names[i] = gtk_editable_get_text (GTK_EDITABLE (P.names[i]));
    g_key_file_set_string_list (kf, "dash", "pinned", (const char *const *) P.pinned->pdata, P.pinned->len);
    g_key_file_set_string_list (kf, "desks", "names", names, n);
    g_autofree char *path = dash_path ();
    g_autofree char *dir = g_path_get_dirname (path);
    g_mkdir_with_parents (dir, 0755);
    if (!g_key_file_save_to_file (kf, path, &err)) {
        korin_applet_set_message (host, err->message, TRUE);
        return;
    }
    g_autofree char *vw = g_strdup_printf ("%d", n);
    g_autofree char *old = korin_wfini_get ("core", "vwidth");
    if (g_strcmp0 (old, vw) && (!korin_wfini_set ("core", "vwidth", vw, &err) ||
                                !korin_wfini_set ("core", "vheight", "1", &err))) {
        korin_applet_set_message (host, err->message, TRUE);
        return;
    }
    korin_applet_set_message (host, NULL, FALSE);
}

const int korin_applet_abi = KORIN_APPLET_ABI;
const KorinApplet korin_applet = {
    .name = "panelconf", .label = "Panel", .title = "Panel", .icon = "panelconf", .order = 40,
    .build = build, .apply = apply,
};
