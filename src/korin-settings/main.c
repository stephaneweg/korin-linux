/* korin-settings : les Réglages de Korin Linux, comme ceux de Korin OS (src/apps/control) :
 * une fenêtre, la liste des volets à gauche (icône, nom), le volet choisi à droite, son titre
 * en haut (les boutons de la fenêtre à côté), en bas un message et « Appliquer ».
 *
 * Chaque volet est un module (korin-applet.h) : /usr/lib/korin/applets/<nom>.so, ou le dossier
 * de $KORIN_APPLET_DIR (essais). « korin-settings <nom> » ouvre ce volet. */
#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "korin-applet.h"
#include "korin-theme.h"

#ifndef KORIN_APPLET_DIR
#define KORIN_APPLET_DIR "/usr/lib/korin/applets"
#endif
#define HELPER "/usr/lib/korin/settings-helper"

struct KorinAppletHost {
    GtkWidget *window;
    GtkWidget *side;         /* GtkListBox des volets */
    GtkWidget *title, *subtitle;
    GtkWidget *scroll;       /* le contenu du volet */
    GtkWidget *bottom;       /* la barre du bas */
    GtkWidget *message;
    GtkWidget *apply;
    GPtrArray *applets;      /* const KorinApplet * */
    const KorinApplet *current;
    char *start;             /* le volet demandé en argument */
};

static KorinAppletHost H;

/* ---- ce que les volets appellent ------------------------------------------------- */

void
korin_applet_set_message (KorinAppletHost *host, const char *text, gboolean error)
{
    gtk_label_set_text (GTK_LABEL (host->message), text ? text : "");
    if (error)
        gtk_widget_add_css_class (host->message, "error");
    else
        gtk_widget_remove_css_class (host->message, "error");
}

/* (« Appliquer » reste actif, comme sous Korin OS : appliquer sans changement ne fait rien de mal) */
void
korin_applet_set_dirty (KorinAppletHost *host, gboolean dirty)
{
    if (dirty)
        korin_applet_set_message (host, NULL, FALSE);
}

void
korin_applet_set_button (KorinAppletHost *host, const char *label)
{
    gtk_button_set_label (GTK_BUTTON (host->apply), label ? label : "Appliquer");
}

GtkWindow *
korin_applet_window (KorinAppletHost *host)
{
    return GTK_WINDOW (host->window);
}

static char *
run_argv (const char *const *argv, GError **error)
{
    g_autofree char *out = NULL, *err = NULL;
    int status = 0;

    if (!g_spawn_sync (NULL, (char **) argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, &out, &err, &status, error))
        return NULL;
    if (!g_spawn_check_wait_status (status, NULL)) {
        g_strstrip (err);
        g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED, "%s", *err ? err : "la commande a échoué");
        return NULL;
    }
    return g_steal_pointer (&out);
}

char *
korin_applet_run (const char *const *argv, GError **error)
{
    return run_argv (argv, error);
}

char *
korin_applet_run_root (const char *const *argv, GError **error)
{
    g_autoptr (GPtrArray) a = g_ptr_array_new ();

    if (geteuid () != 0)
        g_ptr_array_add (a, "pkexec");
    g_ptr_array_add (a, HELPER);
    for (int i = 0; argv[i]; i++)
        g_ptr_array_add (a, (char *) argv[i]);
    g_ptr_array_add (a, NULL);
    return run_argv ((const char *const *) a->pdata, error);
}

char *
korin_applet_run_root_input (const char *const *argv, const char *input, GError **error)
{
    g_autoptr (GPtrArray) a = g_ptr_array_new ();
    g_autofree char *out = NULL, *err = NULL;

    if (geteuid () != 0)
        g_ptr_array_add (a, "pkexec");
    g_ptr_array_add (a, HELPER);
    for (int i = 0; argv[i]; i++)
        g_ptr_array_add (a, (char *) argv[i]);
    g_ptr_array_add (a, NULL);
    g_autoptr (GSubprocess) p = g_subprocess_newv ((const char *const *) a->pdata,
                                                  G_SUBPROCESS_FLAGS_STDIN_PIPE | G_SUBPROCESS_FLAGS_STDOUT_PIPE |
                                                      G_SUBPROCESS_FLAGS_STDERR_PIPE, error);
    if (!p || !g_subprocess_communicate_utf8 (p, input ? input : "", NULL, &out, &err, error))
        return NULL;
    if (!g_subprocess_get_successful (p)) {
        g_strstrip (err);
        g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED, "%s", err && *err ? err : "la commande a échoué");
        return NULL;
    }
    return g_steal_pointer (&out);
}

/* ---- les pièces des volets ---- */

GtkWidget *
korin_applet_section (const char *text)
{
    GtkWidget *l = gtk_label_new (text);

    gtk_label_set_xalign (GTK_LABEL (l), 0);
    gtk_widget_add_css_class (l, "korin-section");
    return l;
}

GtkWidget *
korin_applet_hint (const char *text)
{
    GtkWidget *l = gtk_label_new (text);

    gtk_label_set_xalign (GTK_LABEL (l), 0);
    gtk_label_set_wrap (GTK_LABEL (l), TRUE);
    gtk_widget_add_css_class (l, "korin-hint");
    return l;
}

GtkWidget *
korin_applet_card (void)
{
    GtkWidget *card = gtk_list_box_new ();

    gtk_list_box_set_selection_mode (GTK_LIST_BOX (card), GTK_SELECTION_NONE);
    gtk_widget_add_css_class (card, "korin-card");
    return card;
}

GtkWidget *
korin_applet_card_add (GtkWidget *card, const char *label, GtkWidget *control)
{
    GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
    GtkWidget *l = gtk_label_new (label);

    gtk_label_set_xalign (GTK_LABEL (l), 0);
    gtk_widget_set_hexpand (l, TRUE);
    gtk_box_append (GTK_BOX (row), l);
    if (control) {
        gtk_widget_set_valign (control, GTK_ALIGN_CENTER);
        gtk_box_append (GTK_BOX (row), control);
    }
    gtk_list_box_append (GTK_LIST_BOX (card), row);
    return row;
}

/* ---- les volets ----------------------------------------------------------------- */

static int
applet_cmp (gconstpointer a, gconstpointer b)
{
    const KorinApplet *x = *(const KorinApplet *const *) a, *y = *(const KorinApplet *const *) b;

    return x->order != y->order ? x->order - y->order : strcmp (x->name, y->name);
}

static void
load_applets (void)
{
    const char *dir = g_getenv ("KORIN_APPLET_DIR");
    g_autoptr (GDir) d = g_dir_open (dir ? dir : KORIN_APPLET_DIR, 0, NULL);
    const char *f;

    H.applets = g_ptr_array_new ();
    while (d && (f = g_dir_read_name (d))) {
        if (!g_str_has_suffix (f, ".so"))
            continue;
        g_autofree char *path = g_build_filename (dir ? dir : KORIN_APPLET_DIR, f, NULL);
        void *h = dlopen (path, RTLD_NOW | RTLD_LOCAL);
        if (!h) {
            g_printerr ("korin-settings: %s\n", dlerror ());
            continue;
        }
        const int *abi = dlsym (h, "korin_applet_abi");
        const KorinApplet *a = dlsym (h, "korin_applet");
        if (!abi || !a || *abi != KORIN_APPLET_ABI || !a->name || !a->label || !a->build) {
            g_printerr ("korin-settings: %s : pas un volet d'ABI %d\n", path, KORIN_APPLET_ABI);
            dlclose (h);
            continue;
        }
        if (a->needs && access (a->needs, F_OK) != 0) {
            dlclose (h);
            continue;
        }
        g_ptr_array_add (H.applets, (gpointer) a);   /* (le module reste chargé) */
    }
    g_ptr_array_sort (H.applets, applet_cmp);
}

static void
open_applet (const KorinApplet *a)
{
    if (H.current && H.current->close)
        H.current->close ();
    H.current = a;
    gtk_label_set_text (GTK_LABEL (H.title), a->title ? a->title : a->label);
    gtk_label_set_text (GTK_LABEL (H.subtitle), a->subtitle ? a->subtitle : "");
    gtk_widget_set_visible (H.subtitle, a->subtitle != NULL);
    korin_applet_set_message (&H, NULL, FALSE);
    korin_applet_set_button (&H, NULL);
    gtk_widget_set_visible (H.apply, a->apply != NULL);

    GtkWidget *page = a->build (&H);
    gtk_widget_add_css_class (page, "korin-pane");
    gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (H.scroll), page);
    gtk_adjustment_set_value (gtk_scrolled_window_get_vadjustment (GTK_SCROLLED_WINDOW (H.scroll)), 0);
}

static void
on_row (GtkListBox *box, GtkListBoxRow *row, gpointer data)
{
    if (row)
        open_applet (H.applets->pdata[gtk_list_box_row_get_index (row)]);
}

static void
on_apply (GtkButton *b, gpointer data)
{
    if (H.current && H.current->apply)
        H.current->apply (&H);
}

static GtkWidget *
side_row (const KorinApplet *a)
{
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 10);
    g_autofree char *icon = g_strconcat ("korin-", a->icon ? a->icon : a->name, NULL);
    GtkWidget *img = gtk_image_new_from_icon_name (icon);
    GtkWidget *label = gtk_label_new (a->label);

    gtk_image_set_pixel_size (GTK_IMAGE (img), 24);
    gtk_label_set_xalign (GTK_LABEL (label), 0);
    gtk_box_append (GTK_BOX (box), img);
    gtk_box_append (GTK_BOX (box), label);
    return box;
}

/* ---- la fenêtre ----------------------------------------------------------------- */

static void
activate (GtkApplication *app, gpointer data)
{
    if (H.window) {
        gtk_window_present (GTK_WINDOW (H.window));
        return;
    }
    korin_theme_apply_css (korin_theme_current ());
    load_applets ();

    H.window = gtk_application_window_new (app);
    gtk_window_set_title (GTK_WINDOW (H.window), "Réglages");
    gtk_window_set_icon_name (GTK_WINDOW (H.window), "korin-control");
    gtk_window_set_default_size (GTK_WINDOW (H.window), 860, 520);
    gtk_widget_add_css_class (H.window, "korin-settings");
    /* Pas de barre de titre : la liste va jusqu'en haut, les boutons sont dans l'en-tête du volet. */
    GtkWidget *nobar = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class (nobar, "korin-no-titlebar");
    gtk_window_set_titlebar (GTK_WINDOW (H.window), nobar);

    /* à gauche : la liste */
    H.side = gtk_list_box_new ();
    gtk_list_box_set_selection_mode (GTK_LIST_BOX (H.side), GTK_SELECTION_BROWSE);
    gtk_widget_add_css_class (H.side, "korin-side");
    for (guint i = 0; i < H.applets->len; i++)
        gtk_list_box_append (GTK_LIST_BOX (H.side), side_row (H.applets->pdata[i]));
    g_signal_connect (H.side, "row-selected", G_CALLBACK (on_row), NULL);
    GtkWidget *side_scroll = gtk_scrolled_window_new ();
    gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (side_scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (side_scroll), H.side);
    GtkWidget *side_handle = gtk_window_handle_new ();
    gtk_window_handle_set_child (GTK_WINDOW_HANDLE (side_handle), side_scroll);
    gtk_widget_add_css_class (side_handle, "korin-side-pane");
    gtk_widget_set_size_request (side_handle, 184, -1);   /* (même largeur pour tous les volets) */

    /* à droite : l'en-tête (titre, boutons de la fenêtre), le volet, le bas */
    GtkWidget *header = gtk_header_bar_new ();
    gtk_header_bar_set_decoration_layout (GTK_HEADER_BAR (header), ":minimize,maximize,close");
    H.title = gtk_label_new ("");
    gtk_widget_add_css_class (H.title, "korin-pane-title");
    gtk_label_set_xalign (GTK_LABEL (H.title), 0);
    H.subtitle = gtk_label_new ("");
    gtk_widget_add_css_class (H.subtitle, "korin-pane-subtitle");
    gtk_label_set_xalign (GTK_LABEL (H.subtitle), 0);
    GtkWidget *titles = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_valign (titles, GTK_ALIGN_CENTER);
    gtk_box_append (GTK_BOX (titles), H.title);
    gtk_box_append (GTK_BOX (titles), H.subtitle);
    gtk_header_bar_pack_start (GTK_HEADER_BAR (header), titles);
    gtk_header_bar_set_title_widget (GTK_HEADER_BAR (header), gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0));
    gtk_widget_add_css_class (header, "korin-pane-header");

    H.scroll = gtk_scrolled_window_new ();
    gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (H.scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand (H.scroll, TRUE);

    H.bottom = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class (H.bottom, "korin-pane-bottom");
    H.message = gtk_label_new ("");
    gtk_label_set_xalign (GTK_LABEL (H.message), 0);
    gtk_label_set_wrap (GTK_LABEL (H.message), TRUE);
    gtk_widget_set_hexpand (H.message, TRUE);
    gtk_widget_add_css_class (H.message, "korin-pane-message");
    H.apply = gtk_button_new_with_label ("Appliquer");
    gtk_widget_add_css_class (H.apply, "suggested-action");
    g_signal_connect (H.apply, "clicked", G_CALLBACK (on_apply), NULL);
    gtk_box_append (GTK_BOX (H.bottom), H.message);
    gtk_box_append (GTK_BOX (H.bottom), H.apply);

    GtkWidget *main = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class (main, "korin-pane-main");
    gtk_widget_set_hexpand (main, TRUE);
    gtk_box_append (GTK_BOX (main), header);
    gtk_box_append (GTK_BOX (main), H.scroll);
    gtk_box_append (GTK_BOX (main), H.bottom);

    GtkWidget *root = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_box_append (GTK_BOX (root), side_handle);
    gtk_box_append (GTK_BOX (root), main);
    gtk_window_set_child (GTK_WINDOW (H.window), root);

    if (!H.applets->len) {
        gtk_label_set_text (GTK_LABEL (H.title), "Réglages");
        korin_applet_set_message (&H, "Aucun volet installé (" KORIN_APPLET_DIR ").", TRUE);
        gtk_widget_set_visible (H.apply, FALSE);
    } else {
        guint first = 0;
        for (guint i = 0; H.start && i < H.applets->len; i++)
            if (!strcmp (((const KorinApplet *) H.applets->pdata[i])->name, H.start))
                first = i;
        gtk_list_box_select_row (GTK_LIST_BOX (H.side), gtk_list_box_get_row_at_index (GTK_LIST_BOX (H.side), first));
    }
    gtk_window_present (GTK_WINDOW (H.window));
}

int
main (int argc, char **argv)
{
    /* « korin-settings <volet> » : le volet, retiré avant GApplication */
    if (argc > 1 && argv[1][0] != '-') {
        H.start = g_strdup (argv[1]);
        argv[1] = argv[0];
        argv++;
        argc--;
    }
    g_autoptr (GtkApplication) app = gtk_application_new ("org.korin.Settings", G_APPLICATION_NON_UNIQUE);
    g_set_application_name ("Réglages");
    g_signal_connect (app, "activate", G_CALLBACK (activate), NULL);
    return g_application_run (G_APPLICATION (app), argc, argv);
}
