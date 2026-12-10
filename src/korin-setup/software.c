/* Étape Logiciels : les choix de /usr/share/korin/setup/packages.ini, à cocher. */
#include "setup.h"

#ifndef KORIN_DATADIR
#define KORIN_DATADIR "/usr/share/korin"
#endif

typedef struct {
    GtkWidget *check;
    char **packages;
} Choice;

static GPtrArray *choices;  /* de Choice */

GtkWidget *
software_page_new (void)
{
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 12);
    GtkWidget *title = gtk_label_new ("Logiciels");
    GtkWidget *intro = gtk_label_new ("Cochez les logiciels à installer depuis Internet. Vous pourrez en ajouter "
                                      "ou en retirer plus tard.");
    GtkWidget *list = gtk_list_box_new ();
    GtkWidget *scroll = gtk_scrolled_window_new ();
    g_autoptr (GKeyFile) kf = g_key_file_new ();
    g_autofree char *path = g_build_filename (KORIN_DATADIR, "setup", "packages.ini", NULL);
    g_autoptr (GError) err = NULL;

    gtk_widget_add_css_class (title, "setup-title");
    gtk_label_set_xalign (GTK_LABEL (title), 0);
    gtk_label_set_xalign (GTK_LABEL (intro), 0);
    gtk_label_set_wrap (GTK_LABEL (intro), TRUE);
    gtk_box_append (GTK_BOX (box), title);
    gtk_box_append (GTK_BOX (box), intro);

    gtk_list_box_set_selection_mode (GTK_LIST_BOX (list), GTK_SELECTION_NONE);
    gtk_widget_add_css_class (list, "setup-list");
    choices = g_ptr_array_new ();

    if (!g_key_file_load_from_file (kf, path, G_KEY_FILE_NONE, &err)) {
        g_autofree char *msg = g_strdup_printf ("Liste des logiciels illisible : %s", err->message);
        gtk_box_append (GTK_BOX (box), gtk_label_new (msg));
        return box;
    }

    g_auto (GStrv) groups = g_key_file_get_groups (kf, NULL);
    for (int i = 0; groups[i]; i++) {
        g_autofree char *name = g_key_file_get_string (kf, groups[i], "name", NULL);
        g_autofree char *desc = g_key_file_get_string (kf, groups[i], "description", NULL);
        g_autofree char *pkgs = g_key_file_get_string (kf, groups[i], "packages", NULL);
        gboolean def = g_key_file_get_boolean (kf, groups[i], "default", NULL);
        if (!name || !pkgs)
            continue;

        Choice *c = g_new0 (Choice, 1);
        c->packages = g_strsplit_set (g_strstrip (pkgs), " \t", -1);
        c->check = gtk_check_button_new ();
        gtk_check_button_set_active (GTK_CHECK_BUTTON (c->check), def);
        g_ptr_array_add (choices, c);

        GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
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
        gtk_box_append (GTK_BOX (row), c->check);
        gtk_box_append (GTK_BOX (row), texts);
        gtk_widget_set_margin_top (row, 6);
        gtk_widget_set_margin_bottom (row, 6);
        gtk_widget_set_margin_start (row, 8);
        gtk_widget_set_margin_end (row, 8);
        gtk_list_box_append (GTK_LIST_BOX (list), row);
    }

    gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scroll), list);
    gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand (scroll, TRUE);
    gtk_box_append (GTK_BOX (box), scroll);
    return box;
}

void
software_collect (Answers *answers)
{
    g_ptr_array_set_size (answers->packages, 0);
    for (guint i = 0; choices && i < choices->len; i++) {
        Choice *c = g_ptr_array_index (choices, i);
        if (!gtk_check_button_get_active (GTK_CHECK_BUTTON (c->check)))
            continue;
        for (int j = 0; c->packages[j]; j++)
            if (*c->packages[j])
                g_ptr_array_add (answers->packages, g_strdup (c->packages[j]));
    }
}
