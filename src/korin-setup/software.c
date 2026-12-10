/* Étape Logiciels : les choix de /usr/share/korin/setup/packages.ini, par catégories.
 * Chaque catégorie a une case qui coche ou décoche tout ce qu'elle contient (à moitié
 * cochée quand une partie seulement l'est) et se déplie pour choisir composant par
 * composant.
 *
 * La liste vient du catalogue en ligne (korin-linux-packages, pi4/catalog.ini) quand le
 * réseau répond, sinon de la copie de l'image (/usr/share/korin/setup/packages.ini) :
 * le même fichier, publié par tools/publish-repo.sh. */
#include <string.h>

#include "setup.h"

#ifndef KORIN_DATADIR
#define KORIN_DATADIR "/usr/share/korin"
#endif
#define CATALOG_URL "https://stephaneweg.github.io/korin-linux-packages/pi4/catalog.ini"

typedef struct Category Category;

typedef struct {
    GtkWidget *check;
    char **packages;
    Category *cat;
} Choice;

struct Category {
    char *id;
    GtkWidget *check;    /* tout ou rien */
    GtkWidget *count;    /* « 2 sur 3 » */
    GtkWidget *revealer; /* les composants */
    GtkWidget *arrow;
    GtkWidget *items;    /* GtkBox des composants */
    GPtrArray *choices;  /* de Choice (à la catégorie) */
    gboolean updating;
};

static GPtrArray *choices;    /* de Choice */
static GPtrArray *categories; /* de Category */
static GtkWidget *list;       /* les catégories */
static GtkWidget *source;     /* d'où vient la liste */
static gboolean online;       /* catalogue en ligne déjà lu */

/* La case de la catégorie suit ses composants : cochée, décochée ou à moitié. */
static void
category_sync (Category *k)
{
    guint on = 0;

    for (guint i = 0; i < k->choices->len; i++) {
        Choice *c = g_ptr_array_index (k->choices, i);
        on += gtk_check_button_get_active (GTK_CHECK_BUTTON (c->check));
    }
    k->updating = TRUE;
    gtk_check_button_set_inconsistent (GTK_CHECK_BUTTON (k->check), on > 0 && on < k->choices->len);
    gtk_check_button_set_active (GTK_CHECK_BUTTON (k->check), on > 0 && on == k->choices->len);
    k->updating = FALSE;
    g_autofree char *txt = g_strdup_printf ("%u sur %u", on, k->choices->len);
    gtk_label_set_text (GTK_LABEL (k->count), txt);
}

static void
on_choice_toggled (GtkCheckButton *b, gpointer data)
{
    Choice *c = data;
    if (!c->cat->updating)
        category_sync (c->cat);
}

/* La case d'une catégorie coche ou décoche tous ses composants. */
static void
on_category_toggled (GtkCheckButton *b, gpointer data)
{
    Category *k = data;
    if (k->updating)
        return;
    gboolean on = gtk_check_button_get_active (b);
    k->updating = TRUE;
    for (guint i = 0; i < k->choices->len; i++) {
        Choice *c = g_ptr_array_index (k->choices, i);
        gtk_check_button_set_active (GTK_CHECK_BUTTON (c->check), on);
    }
    k->updating = FALSE;
    category_sync (k);
}

static void
toggle_expand (Category *k)
{
    gboolean open = !gtk_revealer_get_reveal_child (GTK_REVEALER (k->revealer));
    gtk_revealer_set_reveal_child (GTK_REVEALER (k->revealer), open);
    gtk_button_set_icon_name (GTK_BUTTON (k->arrow), open ? "pan-down-symbolic" : "pan-end-symbolic");
}

static void
on_arrow (GtkButton *b, gpointer data)
{
    toggle_expand (data);
}

static void
on_text_click (GtkGestureClick *g, int n, double x, double y, gpointer data)
{
    toggle_expand (data);
}

/* Un libellé et sa description, l'un sous l'autre. */
static GtkWidget *
texts_new (const char *name, const char *desc)
{
    GtkWidget *texts = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2);
    GtkWidget *l1 = gtk_label_new (name);
    GtkWidget *l2 = gtk_label_new (desc ? desc : "");
    gtk_widget_add_css_class (l1, "setup-row-title");
    gtk_widget_add_css_class (l2, "setup-row-sub");
    gtk_label_set_xalign (GTK_LABEL (l1), 0);
    gtk_label_set_xalign (GTK_LABEL (l2), 0);
    gtk_label_set_wrap (GTK_LABEL (l2), TRUE);
    gtk_box_append (GTK_BOX (texts), l1);
    gtk_box_append (GTK_BOX (texts), l2);
    gtk_widget_set_hexpand (texts, TRUE);
    return texts;
}

static Category *
category_new (GtkWidget *list, const char *id, const char *name, const char *desc)
{
    Category *k = g_new0 (Category, 1);
    k->id = g_strdup (id);
    k->choices = g_ptr_array_new ();
    k->check = gtk_check_button_new ();
    k->count = gtk_label_new ("");
    gtk_widget_add_css_class (k->count, "setup-row-sub");
    k->arrow = gtk_button_new_from_icon_name ("pan-end-symbolic");
    gtk_widget_add_css_class (k->arrow, "flat");
    gtk_widget_set_valign (k->arrow, GTK_ALIGN_CENTER);
    gtk_widget_set_tooltip_text (k->arrow, "Choisir les composants");
    g_signal_connect (k->check, "toggled", G_CALLBACK (on_category_toggled), k);
    g_signal_connect (k->arrow, "clicked", G_CALLBACK (on_arrow), k);

    /* (un clic sur le texte déplie aussi) */
    GtkWidget *texts = texts_new (name, desc);
    GtkGesture *click = gtk_gesture_click_new ();
    g_signal_connect (click, "released", G_CALLBACK (on_text_click), k);
    gtk_widget_add_controller (texts, GTK_EVENT_CONTROLLER (click));

    GtkWidget *head = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_box_append (GTK_BOX (head), k->check);
    gtk_box_append (GTK_BOX (head), texts);
    gtk_box_append (GTK_BOX (head), k->count);
    gtk_box_append (GTK_BOX (head), k->arrow);
    gtk_widget_set_margin_top (head, 6);
    gtk_widget_set_margin_bottom (head, 6);
    gtk_widget_set_margin_start (head, 8);
    gtk_widget_set_margin_end (head, 8);

    k->items = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_margin_start (k->items, 34);
    gtk_widget_set_margin_bottom (k->items, 6);
    k->revealer = gtk_revealer_new ();
    gtk_revealer_set_child (GTK_REVEALER (k->revealer), k->items);

    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append (GTK_BOX (box), head);
    gtk_box_append (GTK_BOX (box), k->revealer);
    gtk_list_box_append (GTK_LIST_BOX (list), box);
    g_ptr_array_add (categories, k);
    return k;
}

static Category *
category_find (const char *id)
{
    for (guint i = 0; id && i < categories->len; i++) {
        Category *k = g_ptr_array_index (categories, i);
        if (!strcmp (k->id, id))
            return k;
    }
    return NULL;
}

/* (Re)remplit la liste depuis un catalogue ; FALSE s'il est illisible (la liste reste). */
static gboolean
load_catalog (const char *path)
{
    g_autoptr (GKeyFile) kf = g_key_file_new ();

    if (!g_key_file_load_from_file (kf, path, G_KEY_FILE_NONE, NULL))
        return FALSE;
    g_auto (GStrv) groups = g_key_file_get_groups (kf, NULL);
    gboolean any = FALSE;
    for (int i = 0; groups[i] && !any; i++)
        any = g_key_file_has_key (kf, groups[i], "packages", NULL);
    if (!any)
        return FALSE;

    gtk_list_box_remove_all (GTK_LIST_BOX (list));
    g_ptr_array_set_size (choices, 0);
    g_ptr_array_set_size (categories, 0);

    /* Les catégories d'abord, dans l'ordre du fichier ; « Autres » pour un logiciel sans catégorie. */
    for (int i = 0; groups[i]; i++) {
        if (!g_str_has_prefix (groups[i], "category:"))
            continue;
        g_autofree char *name = g_key_file_get_string (kf, groups[i], "name", NULL);
        g_autofree char *desc = g_key_file_get_string (kf, groups[i], "description", NULL);
        category_new (list, groups[i] + 9, name ? name : groups[i] + 9, desc);
    }
    for (int i = 0; groups[i]; i++) {
        if (g_str_has_prefix (groups[i], "category:"))
            continue;
        g_autofree char *name = g_key_file_get_string (kf, groups[i], "name", NULL);
        g_autofree char *desc = g_key_file_get_string (kf, groups[i], "description", NULL);
        g_autofree char *pkgs = g_key_file_get_string (kf, groups[i], "packages", NULL);
        g_autofree char *cat = g_key_file_get_string (kf, groups[i], "category", NULL);
        gboolean def = g_key_file_get_boolean (kf, groups[i], "default", NULL);
        if (!name || !pkgs)
            continue;

        Category *k = category_find (cat);
        if (!k)
            k = category_find ("other");
        if (!k)
            k = category_new (list, "other", "Autres", NULL);
        Choice *c = g_new0 (Choice, 1);
        c->cat = k;
        c->packages = g_strsplit_set (g_strstrip (pkgs), " \t", -1);
        c->check = gtk_check_button_new ();
        gtk_check_button_set_active (GTK_CHECK_BUTTON (c->check), def);
        g_signal_connect (c->check, "toggled", G_CALLBACK (on_choice_toggled), c);
        g_ptr_array_add (choices, c);
        g_ptr_array_add (k->choices, c);

        GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
        gtk_box_append (GTK_BOX (row), c->check);
        gtk_box_append (GTK_BOX (row), texts_new (name, desc));
        gtk_widget_set_margin_top (row, 4);
        gtk_widget_set_margin_bottom (row, 4);
        gtk_widget_set_margin_end (row, 8);
        gtk_box_append (GTK_BOX (k->items), row);
    }
    for (guint i = 0; i < categories->len; i++) {
        category_sync (g_ptr_array_index (categories, i));
        /* KORIN_SETUP_EXPAND=1 : tout déplié (essais, captures) */
        if (g_getenv ("KORIN_SETUP_EXPAND"))
            toggle_expand (g_ptr_array_index (categories, i));
    }
    return TRUE;
}

GtkWidget *
software_page_new (void)
{
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 12);
    GtkWidget *title = gtk_label_new ("Logiciels");
    GtkWidget *intro = gtk_label_new ("Cochez les logiciels à installer depuis Internet : une catégorie entière, ou "
                                      "dépliez-la pour choisir. Vous pourrez en ajouter ou en retirer plus tard.");
    g_autofree char *path = g_build_filename (KORIN_DATADIR, "setup", "packages.ini", NULL);

    gtk_widget_add_css_class (title, "setup-title");
    gtk_label_set_xalign (GTK_LABEL (title), 0);
    gtk_label_set_xalign (GTK_LABEL (intro), 0);
    gtk_label_set_wrap (GTK_LABEL (intro), TRUE);
    gtk_box_append (GTK_BOX (box), title);
    gtk_box_append (GTK_BOX (box), intro);

    list = gtk_list_box_new ();
    gtk_list_box_set_selection_mode (GTK_LIST_BOX (list), GTK_SELECTION_NONE);
    gtk_widget_add_css_class (list, "setup-list");
    choices = g_ptr_array_new ();
    categories = g_ptr_array_new ();

    source = gtk_label_new ("");
    gtk_widget_add_css_class (source, "setup-row-sub");
    gtk_label_set_xalign (GTK_LABEL (source), 0);
    gtk_label_set_text (GTK_LABEL (source), load_catalog (path) ? "Liste de l'image (sans réseau)."
                                                                : "Liste des logiciels illisible.");

    /* (la page entière défile : main.c) */
    gtk_box_append (GTK_BOX (box), list);
    gtk_box_append (GTK_BOX (box), source);
    return box;
}

static void
on_catalog_fetched (GObject *proc, GAsyncResult *res, gpointer data)
{
    g_autofree char *path = data;

    if (g_subprocess_wait_check_finish (G_SUBPROCESS (proc), res, NULL) && load_catalog (path)) {
        online = TRUE;
        gtk_label_set_text (GTK_LABEL (source), "Catalogue en ligne de Korin Linux.");
    } else {
        gtk_label_set_text (GTK_LABEL (source), "Catalogue en ligne injoignable : liste de l'image.");
    }
    g_object_unref (proc);
}

void
software_refresh (void)
{
    const char *dir = setup_dry_run () ? g_get_user_runtime_dir () : "/run/korin-setup";
    const char *url = g_getenv ("KORIN_SETUP_CATALOG");

    if (online)
        return;
    char *path = g_build_filename (dir, "catalog.ini", NULL);
    gtk_label_set_text (GTK_LABEL (source), "Lecture du catalogue en ligne…");
    /* (curl : le réseau vient d'être réglé à l'étape précédente ; 10 s au plus) */
    GSubprocess *proc = g_subprocess_new (G_SUBPROCESS_FLAGS_STDOUT_SILENCE | G_SUBPROCESS_FLAGS_STDERR_SILENCE, NULL,
                                          "curl", "-fsSL", "--max-time", "10", "-o", path,
                                          url ? url : CATALOG_URL, NULL);
    if (!proc) {
        gtk_label_set_text (GTK_LABEL (source), "Liste de l'image (curl absent).");
        g_free (path);
        return;
    }
    g_subprocess_wait_check_async (proc, NULL, on_catalog_fetched, path);
}

void
software_collect (Answers *answers)
{
    g_autoptr (GHashTable) seen = g_hash_table_new (g_str_hash, g_str_equal);

    g_ptr_array_set_size (answers->packages, 0);
    for (guint i = 0; choices && i < choices->len; i++) {
        Choice *c = g_ptr_array_index (choices, i);
        if (!gtk_check_button_get_active (GTK_CHECK_BUTTON (c->check)))
            continue;
        for (int j = 0; c->packages[j]; j++)
            if (*c->packages[j] && g_hash_table_add (seen, c->packages[j]))
                g_ptr_array_add (answers->packages, g_strdup (c->packages[j]));
    }
}
