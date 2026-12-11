/* korin-software : la Logithèque de Korin Linux. Le catalogue des logiciels (en ligne,
 * sinon la copie de l'image) par catégories, ce qui est installé, les mises à jour.
 * Installer, retirer et mettre à jour passent par /usr/lib/korin/software-helper, en root
 * par pkexec (action org.korin.software.manage) ; le reste se lit sans droits (dpkg-query,
 * apt list). */
#include <stdlib.h>
#include <string.h>

#include "korin-catalog.h"
#include "korin-theme.h"

#define HELPER "/usr/lib/korin/software-helper"
#define LOCAL_CATALOG KORIN_DATADIR "/setup/packages.ini"

static struct {
    GtkWidget *window;
    GtkWidget *catalog_list, *installed_list, *updates_list;
    GtkWidget *source;       /* d'où vient le catalogue */
    GtkWidget *updates_info; /* « 3 mises à jour » */
    GtkWidget *upgrade_all;
    GtkWidget *busy_bar;     /* le bas de la fenêtre pendant une opération */
    GtkWidget *progress, *progress_label;
    GtkWidget *log;          /* GtkTextView du détail */
    KorinCatalog *catalog;
    GHashTable *installed;   /* paquet -> version */
    GPtrArray *upgradable;   /* « paquet version » */
    GHashTable *expanded;    /* catégories dépliées (id) */
    gboolean busy;
} S;

/* ---- ce qui est installé ------------------------------------------------- */

static void
load_installed (void)
{
    g_autofree char *out = NULL;
    const char *argv[] = { "dpkg-query", "-W", "-f=${Package}\t${db:Status-Abbrev}\t${Version}\n", NULL };

    g_clear_pointer (&S.installed, g_hash_table_unref);
    S.installed = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
    if (!g_spawn_sync (NULL, (char **) argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, &out,
                       NULL, NULL, NULL))
        return;
    g_auto (GStrv) lines = g_strsplit (out, "\n", -1);
    for (int i = 0; lines[i]; i++) {
        g_auto (GStrv) f = g_strsplit (lines[i], "\t", 3);
        if (g_strv_length (f) == 3 && g_str_has_prefix (f[1], "ii"))
            g_hash_table_insert (S.installed, g_strdup (f[0]), g_strdup (f[2]));
    }
}

static gboolean
item_installed (KorinCatalogItem *it)
{
    for (int i = 0; it->packages[i]; i++)
        if (!g_hash_table_contains (S.installed, it->packages[i]))
            return FALSE;
    return TRUE;
}

/* ---- le helper root ------------------------------------------------------ */

static void refresh_all (void);

static void
log_append (const char *line)
{
    GtkTextBuffer *b = gtk_text_view_get_buffer (GTK_TEXT_VIEW (S.log));
    GtkTextIter end;
    gtk_text_buffer_get_end_iter (b, &end);
    gtk_text_buffer_insert (b, &end, line, -1);
    gtk_text_buffer_insert (b, &end, "\n", 1);
}

static void
set_busy (gboolean busy, const char *text)
{
    S.busy = busy;
    gtk_widget_set_visible (S.busy_bar, busy);
    gtk_widget_set_sensitive (S.catalog_list, !busy);
    gtk_widget_set_sensitive (S.installed_list, !busy);
    gtk_widget_set_sensitive (S.updates_list, !busy);
    gtk_widget_set_sensitive (S.upgrade_all, !busy && S.upgradable && S.upgradable->len);
    if (busy) {
        gtk_progress_bar_set_fraction (GTK_PROGRESS_BAR (S.progress), 0);
        gtk_label_set_text (GTK_LABEL (S.progress_label), text);
        gtk_text_buffer_set_text (gtk_text_view_get_buffer (GTK_TEXT_VIEW (S.log)), "", 0);
    }
}

typedef void (*DoneFunc) (gboolean ok);

typedef struct {
    GDataInputStream *out;
    DoneFunc done;
    char *what;
} Job;

static void on_line (GObject *src, GAsyncResult *res, gpointer data);

static void
on_helper_exit (GObject *proc, GAsyncResult *res, gpointer data)
{
    Job *job = data;
    gboolean ok = g_subprocess_wait_check_finish (G_SUBPROCESS (proc), res, NULL);
    int status = g_subprocess_get_if_exited (G_SUBPROCESS (proc)) ? g_subprocess_get_exit_status (G_SUBPROCESS (proc)) : -1;

    g_object_unref (proc);
    set_busy (FALSE, NULL);
    if (!ok && status != 126 && status != 127) {
        /* (126/127 : mot de passe refusé ou fenêtre fermée : rien à signaler) */
        g_autofree char *msg = g_strdup_printf ("%s : échec. Le détail est dans le journal.", job->what);
        GtkAlertDialog *d = gtk_alert_dialog_new ("%s", msg);
        gtk_alert_dialog_show (d, GTK_WINDOW (S.window));
        g_object_unref (d);
        gtk_widget_set_visible (S.busy_bar, TRUE);
        gtk_label_set_text (GTK_LABEL (S.progress_label), msg);
    }
    load_installed ();
    if (job->done)
        job->done (ok);
    else
        refresh_all ();
    g_object_unref (job->out);
    g_free (job->what);
    g_free (job);
}

static void
on_line (GObject *src, GAsyncResult *res, gpointer data)
{
    Job *job = data;
    g_autofree char *line = g_data_input_stream_read_line_finish_utf8 (G_DATA_INPUT_STREAM (src), res, NULL, NULL);

    if (!line)
        return;
    if (g_str_has_prefix (line, "@@ ")) {
        char *end = NULL;
        long pct = strtol (line + 3, &end, 10);
        gtk_progress_bar_set_fraction (GTK_PROGRESS_BAR (S.progress), CLAMP (pct, 0, 100) / 100.0);
        if (end && *end == ' ')
            gtk_label_set_text (GTK_LABEL (S.progress_label), end + 1);
    } else {
        log_append (line);
    }
    g_data_input_stream_read_line_async (job->out, G_PRIORITY_DEFAULT, NULL, on_line, job);
}

/* pkexec software-helper ACTION [PAQUETS…] ; DONE à la fin (sinon : tout se recharge). */
static void
run_helper (const char *what, const char *action, char **packages, DoneFunc done)
{
    g_autoptr (GPtrArray) argv = g_ptr_array_new ();
    g_autoptr (GError) err = NULL;

    if (S.busy)
        return;
    g_ptr_array_add (argv, "pkexec");
    g_ptr_array_add (argv, HELPER);
    g_ptr_array_add (argv, (char *) action);
    for (int i = 0; packages && packages[i]; i++)
        g_ptr_array_add (argv, packages[i]);
    g_ptr_array_add (argv, NULL);

    GSubprocess *proc = g_subprocess_newv ((const char *const *) argv->pdata,
                                           G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_MERGE, &err);
    if (!proc) {
        GtkAlertDialog *d = gtk_alert_dialog_new ("Impossible de lancer pkexec : %s", err->message);
        gtk_alert_dialog_show (d, GTK_WINDOW (S.window));
        g_object_unref (d);
        return;
    }
    set_busy (TRUE, what);
    Job *job = g_new0 (Job, 1);
    job->out = g_data_input_stream_new (g_subprocess_get_stdout_pipe (proc));
    job->done = done;
    job->what = g_strdup (what);
    g_data_input_stream_read_line_async (job->out, G_PRIORITY_DEFAULT, NULL, on_line, job);
    g_subprocess_wait_async (proc, NULL, on_helper_exit, job);
}

/* ---- les lignes des listes ----------------------------------------------- */

static GtkWidget *
texts_new (const char *name, const char *desc)
{
    GtkWidget *texts = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2);
    GtkWidget *l1 = gtk_label_new (name);
    GtkWidget *l2 = gtk_label_new (desc);
    gtk_widget_add_css_class (l1, "setup-row-title");
    gtk_widget_add_css_class (l2, "setup-row-sub");
    gtk_label_set_xalign (GTK_LABEL (l1), 0);
    gtk_label_set_xalign (GTK_LABEL (l2), 0);
    gtk_label_set_wrap (GTK_LABEL (l2), TRUE);
    gtk_box_append (GTK_BOX (texts), l1);
    if (desc && *desc)
        gtk_box_append (GTK_BOX (texts), l2);
    gtk_widget_set_hexpand (texts, TRUE);
    return texts;
}

static void
on_install (GtkButton *b, gpointer data)
{
    KorinCatalogItem *it = data;
    g_autofree char *what = g_strdup_printf ("Installation de %s…", it->name);
    run_helper (what, "install", it->packages, NULL);
}

static void
on_remove (GtkButton *b, gpointer data)
{
    KorinCatalogItem *it = data;
    g_autofree char *what = g_strdup_printf ("Retrait de %s…", it->name);
    /* (seulement les paquets propres à ce logiciel : pas ceux qu'un autre logiciel installé partage) */
    g_autoptr (GPtrArray) own = g_ptr_array_new ();
    for (int i = 0; it->packages[i]; i++) {
        gboolean shared = FALSE;
        for (guint j = 0; j < S.catalog->items->len && !shared; j++) {
            KorinCatalogItem *o = g_ptr_array_index (S.catalog->items, j);
            if (o != it && item_installed (o) && g_strv_contains ((const char *const *) o->packages, it->packages[i]))
                shared = TRUE;
        }
        if (!shared)
            g_ptr_array_add (own, it->packages[i]);
    }
    if (!own->len)
        g_ptr_array_add (own, it->packages[0]);
    g_ptr_array_add (own, NULL);
    run_helper (what, "remove", (char **) own->pdata, NULL);
}

static void
closure_free (gpointer data, GClosure *closure)
{
    g_free (data);
}

static void
on_remove_package (GtkButton *b, gpointer data)
{
    const char *pkg = data;
    char *pkgs[] = { (char *) pkg, NULL };
    g_autofree char *what = g_strdup_printf ("Retrait de %s…", pkg);
    run_helper (what, "remove", pkgs, NULL);
}

static GtkWidget *
row_new (GtkWidget *texts, GtkWidget *state, GtkWidget *button)
{
    GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_box_append (GTK_BOX (row), texts);
    if (state) {
        gtk_widget_add_css_class (state, "setup-row-sub");
        gtk_box_append (GTK_BOX (row), state);
    }
    if (button) {
        gtk_widget_set_valign (button, GTK_ALIGN_CENTER);
        gtk_widget_set_size_request (button, 96, -1);
        gtk_box_append (GTK_BOX (row), button);
    }
    gtk_widget_set_margin_top (row, 6);
    gtk_widget_set_margin_bottom (row, 6);
    gtk_widget_set_margin_start (row, 10);
    gtk_widget_set_margin_end (row, 10);
    return row;
}

static GtkWidget *
item_row (KorinCatalogItem *it)
{
    gboolean inst = item_installed (it);
    GtkWidget *button = gtk_button_new_with_label (inst ? "Retirer" : "Installer");
    if (!inst)
        gtk_widget_add_css_class (button, "suggested-action");
    g_signal_connect (button, "clicked", inst ? G_CALLBACK (on_remove) : G_CALLBACK (on_install), it);
    return row_new (texts_new (it->name, it->description), gtk_label_new (inst ? "Installé" : ""), button);
}

/* ---- les trois pages ----------------------------------------------------- */

/* Une catégorie du catalogue, repliée ou dépliée comme dans l'assistant. */
typedef struct {
    char *id;
    GtkWidget *revealer, *arrow;
} Fold;

static void
fold_free (gpointer data, GClosure *closure)
{
    Fold *f = data;
    g_free (f->id);
    g_free (f);
}

static void
fold_toggle (Fold *f)
{
    gboolean open = !gtk_revealer_get_reveal_child (GTK_REVEALER (f->revealer));
    gtk_revealer_set_reveal_child (GTK_REVEALER (f->revealer), open);
    gtk_button_set_icon_name (GTK_BUTTON (f->arrow), open ? "pan-down-symbolic" : "pan-end-symbolic");
    /* (gardé d'un rechargement à l'autre : après une installation, la catégorie reste ouverte) */
    if (open)
        g_hash_table_add (S.expanded, g_strdup (f->id));
    else
        g_hash_table_remove (S.expanded, f->id);
}

static void
on_fold_arrow (GtkButton *b, gpointer data)
{
    fold_toggle (data);
}

static void
on_fold_click (GtkGestureClick *g, int n, double x, double y, gpointer data)
{
    fold_toggle (data);
}

static GtkWidget *
category_box (KorinCatalogCategory *k)
{
    guint inst = 0;
    for (guint i = 0; i < k->items->len; i++)
        inst += item_installed (g_ptr_array_index (k->items, i));

    Fold *f = g_new0 (Fold, 1);
    f->id = g_strdup (k->id);
    f->arrow = gtk_button_new_from_icon_name ("pan-end-symbolic");
    gtk_widget_add_css_class (f->arrow, "flat");
    gtk_widget_set_valign (f->arrow, GTK_ALIGN_CENTER);
    gtk_widget_set_tooltip_text (f->arrow, "Voir les logiciels");
    g_signal_connect_data (f->arrow, "clicked", G_CALLBACK (on_fold_arrow), f, fold_free, 0);

    GtkWidget *texts = texts_new (k->name, k->description);
    GtkGesture *click = gtk_gesture_click_new ();
    g_signal_connect (click, "released", G_CALLBACK (on_fold_click), f);
    gtk_widget_add_controller (texts, GTK_EVENT_CONTROLLER (click));

    g_autofree char *count = g_strdup_printf ("%u installé%s sur %u", inst, inst > 1 ? "s" : "", k->items->len);
    GtkWidget *head = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
    GtkWidget *cl = gtk_label_new (count);
    gtk_widget_add_css_class (cl, "setup-row-sub");
    gtk_box_append (GTK_BOX (head), texts);
    gtk_box_append (GTK_BOX (head), cl);
    gtk_box_append (GTK_BOX (head), f->arrow);
    gtk_widget_set_margin_top (head, 6);
    gtk_widget_set_margin_bottom (head, 6);
    gtk_widget_set_margin_start (head, 10);
    gtk_widget_set_margin_end (head, 8);

    GtkWidget *items = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_margin_start (items, 24);
    gtk_widget_set_margin_bottom (items, 6);
    for (guint i = 0; i < k->items->len; i++)
        gtk_box_append (GTK_BOX (items), item_row (g_ptr_array_index (k->items, i)));
    f->revealer = gtk_revealer_new ();
    gtk_revealer_set_transition_duration (GTK_REVEALER (f->revealer), 150);
    gtk_revealer_set_child (GTK_REVEALER (f->revealer), items);
    if (g_hash_table_contains (S.expanded, k->id) || g_getenv ("KORIN_SOFTWARE_EXPAND")) {
        gtk_revealer_set_transition_duration (GTK_REVEALER (f->revealer), 0);
        gtk_revealer_set_reveal_child (GTK_REVEALER (f->revealer), TRUE);
        gtk_button_set_icon_name (GTK_BUTTON (f->arrow), "pan-down-symbolic");
        gtk_revealer_set_transition_duration (GTK_REVEALER (f->revealer), 150);
    }

    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append (GTK_BOX (box), head);
    gtk_box_append (GTK_BOX (box), f->revealer);
    return box;
}

static void
list_add (GtkWidget *list, GtkWidget *child)
{
    gtk_list_box_append (GTK_LIST_BOX (list), child);
    gtk_list_box_row_set_activatable (GTK_LIST_BOX_ROW (gtk_widget_get_parent (child)), FALSE);
}

static void
fill_catalog (void)
{
    gtk_list_box_remove_all (GTK_LIST_BOX (S.catalog_list));
    if (!S.catalog)
        return;
    for (guint c = 0; c < S.catalog->categories->len; c++) {
        KorinCatalogCategory *k = g_ptr_array_index (S.catalog->categories, c);
        if (k->items->len)
            list_add (S.catalog_list, category_box (k));
    }
}

static void
fill_installed (void)
{
    gboolean any = FALSE;

    gtk_list_box_remove_all (GTK_LIST_BOX (S.installed_list));
    for (guint i = 0; S.catalog && i < S.catalog->items->len; i++) {
        KorinCatalogItem *it = g_ptr_array_index (S.catalog->items, i);
        if (item_installed (it)) {
            list_add (S.installed_list, item_row (it));
            any = TRUE;
        }
    }
    /* Les apps de Korin (korin-*) qui ne sont pas au catalogue : installées avec l'image. */
    g_autoptr (GList) keys = g_list_sort (g_hash_table_get_keys (S.installed), (GCompareFunc) strcmp);
    for (GList *l = keys; l; l = l->next) {
        const char *pkg = l->data;
        if (!g_str_has_prefix (pkg, "korin-") || !strcmp (pkg, "korin-ports-common"))
            continue;
        g_autofree char *sub = g_strdup_printf ("Version %s", (char *) g_hash_table_lookup (S.installed, pkg));
        GtkWidget *b = gtk_button_new_with_label ("Retirer");
        g_signal_connect_data (b, "clicked", G_CALLBACK (on_remove_package), g_strdup (pkg), closure_free, 0);
        list_add (S.installed_list, row_new (texts_new (pkg, sub), gtk_label_new ("App de Korin"), b));
        any = TRUE;
    }
    if (!any)
        list_add (S.installed_list, row_new (texts_new ("Aucun logiciel du catalogue", ""), NULL, NULL));
}

static void
fill_updates (void)
{
    gtk_list_box_remove_all (GTK_LIST_BOX (S.updates_list));
    guint n = S.upgradable ? S.upgradable->len : 0;
    for (guint i = 0; i < n; i++) {
        g_auto (GStrv) f = g_strsplit (g_ptr_array_index (S.upgradable, i), " ", 2);
        g_autofree char *sub = g_strdup_printf ("Nouvelle version %s", f[1] ? f[1] : "");
        list_add (S.updates_list, row_new (texts_new (f[0], sub), NULL, NULL));
    }
    g_autofree char *info = !S.upgradable ? g_strdup ("Cherchez les mises à jour pour relire les dépôts.")
                            : n ? g_strdup_printf (n > 1 ? "%u mises à jour disponibles." : "%u mise à jour disponible.", n)
                                : g_strdup ("Tout est à jour.");
    gtk_label_set_text (GTK_LABEL (S.updates_info), info);
    gtk_widget_set_sensitive (S.upgrade_all, n > 0 && !S.busy);
}

/* apt list --upgradable (sans droits), d'après les index déjà lus. */
static void
read_upgradable (void)
{
    g_autofree char *out = NULL;
    const char *argv[] = { "apt", "list", "--upgradable", NULL };

    g_clear_pointer (&S.upgradable, g_ptr_array_unref);
    S.upgradable = g_ptr_array_new_with_free_func (g_free);
    if (!g_spawn_sync (NULL, (char **) argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, &out,
                       NULL, NULL, NULL))
        return;
    g_auto (GStrv) lines = g_strsplit (out, "\n", -1);
    for (int i = 0; lines[i]; i++) {
        /* « nom/suite version arch [upgradable from: …] » */
        char *slash = strchr (lines[i], '/');
        if (!slash || !strstr (lines[i], "upgradable"))
            continue;
        g_auto (GStrv) f = g_strsplit (slash + 1, " ", 3);
        g_ptr_array_add (S.upgradable, g_strdup_printf ("%.*s %s", (int) (slash - lines[i]), lines[i], f[1] ? f[1] : ""));
    }
}

static void
refresh_all (void)
{
    fill_catalog ();
    fill_installed ();
    if (S.upgradable)
        read_upgradable ();
    fill_updates ();
}

static void
on_updated (gboolean ok)
{
    read_upgradable ();
    refresh_all ();
}

static void
on_check_updates (GtkButton *b, gpointer data)
{
    run_helper ("Lecture des dépôts…", "update", NULL, on_updated);
}

static void
on_upgrade_all (GtkButton *b, gpointer data)
{
    run_helper ("Mise à jour…", "upgrade", NULL, on_updated);
}

/* ---- le catalogue : en ligne, sinon celui de l'image ---------------------- */

static void
use_catalog (const char *path, const char *where)
{
    g_autoptr (GError) err = NULL;
    KorinCatalog *c = korin_catalog_load (path, &err);
    if (!c)
        return;
    korin_catalog_free (S.catalog);
    S.catalog = c;
    gtk_label_set_text (GTK_LABEL (S.source), where);
    refresh_all ();
}

static void
on_catalog_fetched (GObject *proc, GAsyncResult *res, gpointer data)
{
    g_autofree char *path = data;
    if (g_subprocess_wait_check_finish (G_SUBPROCESS (proc), res, NULL))
        use_catalog (path, "Catalogue en ligne de Korin Linux.");
    else if (S.catalog)
        gtk_label_set_text (GTK_LABEL (S.source), "Catalogue en ligne injoignable : celui de l'image.");
    g_object_unref (proc);
}

static void
fetch_catalog (void)
{
    g_autofree char *dir = g_build_filename (g_get_user_cache_dir (), "korin", NULL);
    char *path = g_build_filename (dir, "catalog.ini", NULL);
    g_autofree char *tmp = g_strconcat (path, ".new", NULL);
    const char *url = g_getenv ("KORIN_SOFTWARE_CATALOG");

    g_mkdir_with_parents (dir, 0700);
    /* (le dernier catalogue lu en ligne, en attendant ; puis celui de l'image s'il n'y en a pas) */
    if (g_file_test (path, G_FILE_TEST_EXISTS))
        use_catalog (path, "Catalogue en ligne (dernière lecture) ; mise à jour…");
    if (!S.catalog)
        use_catalog (LOCAL_CATALOG, "Catalogue de l'image ; lecture du catalogue en ligne…");
    g_autofree char *script = g_strdup_printf ("curl -fsSL --max-time 15 -o '%s' '%s' && mv '%s' '%s'", tmp,
                                               url ? url : KORIN_CATALOG_URL, tmp, path);
    GSubprocess *proc = g_subprocess_new (G_SUBPROCESS_FLAGS_STDOUT_SILENCE | G_SUBPROCESS_FLAGS_STDERR_SILENCE, NULL,
                                          "sh", "-c", script, NULL);
    if (proc)
        g_subprocess_wait_check_async (proc, NULL, on_catalog_fetched, path);
    else
        g_free (path);
}

/* ---- la fenêtre ----------------------------------------------------------- */

static GtkWidget *
scrolled_list (GtkWidget **list)
{
    *list = gtk_list_box_new ();
    gtk_list_box_set_selection_mode (GTK_LIST_BOX (*list), GTK_SELECTION_NONE);
    gtk_widget_add_css_class (*list, "setup-list");
    GtkWidget *scroll = gtk_scrolled_window_new ();
    gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scroll), *list);
    gtk_widget_set_vexpand (scroll, TRUE);
    return scroll;
}

static gboolean
screen_is_small (void)
{
    GListModel *mons = gdk_display_get_monitors (gdk_display_get_default ());
    g_autoptr (GdkMonitor) m = g_list_model_get_item (mons, 0);
    GdkRectangle r;
    if (!m)
        return FALSE;
    gdk_monitor_get_geometry (m, &r);
    return r.width < 960 || r.height < 680;
}

static void
activate (GtkApplication *app, gpointer data)
{
    korin_theme_apply_css (korin_theme_current ());
    S.window = gtk_application_window_new (app);
    gtk_window_set_title (GTK_WINDOW (S.window), "Logithèque");
    gtk_window_set_default_size (GTK_WINDOW (S.window), 900, 640);
    if (screen_is_small ())
        gtk_window_maximize (GTK_WINDOW (S.window));
    gtk_widget_add_css_class (S.window, "korin-setup");

    GtkWidget *stack = gtk_stack_new ();
    gtk_stack_set_transition_type (GTK_STACK (stack), GTK_STACK_TRANSITION_TYPE_CROSSFADE);

    /* Catalogue */
    GtkWidget *page = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
    gtk_box_append (GTK_BOX (page), scrolled_list (&S.catalog_list));
    S.source = gtk_label_new ("");
    gtk_widget_add_css_class (S.source, "setup-row-sub");
    gtk_label_set_xalign (GTK_LABEL (S.source), 0);
    gtk_box_append (GTK_BOX (page), S.source);
    gtk_stack_add_titled (GTK_STACK (stack), page, "catalog", "Catalogue");

    /* Installés */
    gtk_stack_add_titled (GTK_STACK (stack), scrolled_list (&S.installed_list), "installed", "Installés");

    /* Mises à jour */
    page = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
    GtkWidget *top = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
    S.updates_info = gtk_label_new ("");
    gtk_label_set_xalign (GTK_LABEL (S.updates_info), 0);
    gtk_widget_set_hexpand (S.updates_info, TRUE);
    GtkWidget *check = gtk_button_new_with_label ("Chercher");
    S.upgrade_all = gtk_button_new_with_label ("Tout mettre à jour");
    gtk_widget_add_css_class (S.upgrade_all, "suggested-action");
    g_signal_connect (check, "clicked", G_CALLBACK (on_check_updates), NULL);
    g_signal_connect (S.upgrade_all, "clicked", G_CALLBACK (on_upgrade_all), NULL);
    gtk_box_append (GTK_BOX (top), S.updates_info);
    gtk_box_append (GTK_BOX (top), check);
    gtk_box_append (GTK_BOX (top), S.upgrade_all);
    gtk_box_append (GTK_BOX (page), top);
    gtk_box_append (GTK_BOX (page), scrolled_list (&S.updates_list));
    gtk_stack_add_titled (GTK_STACK (stack), page, "updates", "Mises à jour");

    GtkWidget *hb = gtk_header_bar_new ();
    GtkWidget *switcher = gtk_stack_switcher_new ();
    gtk_stack_switcher_set_stack (GTK_STACK_SWITCHER (switcher), GTK_STACK (stack));
    gtk_header_bar_set_title_widget (GTK_HEADER_BAR (hb), switcher);
    gtk_window_set_titlebar (GTK_WINDOW (S.window), hb);

    /* En bas, pendant une opération : l'avancement et le détail. */
    S.busy_bar = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
    S.progress_label = gtk_label_new ("");
    gtk_label_set_xalign (GTK_LABEL (S.progress_label), 0);
    gtk_label_set_ellipsize (GTK_LABEL (S.progress_label), PANGO_ELLIPSIZE_END);
    S.progress = gtk_progress_bar_new ();
    S.log = gtk_text_view_new ();
    gtk_text_view_set_editable (GTK_TEXT_VIEW (S.log), FALSE);
    gtk_text_view_set_monospace (GTK_TEXT_VIEW (S.log), TRUE);
    GtkWidget *logscroll = gtk_scrolled_window_new ();
    gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (logscroll), S.log);
    gtk_widget_set_size_request (logscroll, -1, 90);
    GtkWidget *exp = gtk_expander_new ("Détail");
    gtk_expander_set_child (GTK_EXPANDER (exp), logscroll);
    gtk_box_append (GTK_BOX (S.busy_bar), S.progress_label);
    gtk_box_append (GTK_BOX (S.busy_bar), S.progress);
    gtk_box_append (GTK_BOX (S.busy_bar), exp);
    gtk_widget_set_visible (S.busy_bar, FALSE);

    GtkWidget *root = gtk_box_new (GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_add_css_class (root, "setup-main");
    gtk_box_append (GTK_BOX (root), stack);
    gtk_widget_set_vexpand (stack, TRUE);
    gtk_box_append (GTK_BOX (root), S.busy_bar);
    gtk_window_set_child (GTK_WINDOW (S.window), root);

    S.expanded = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
    load_installed ();
    fetch_catalog ();
    fill_updates ();
    gtk_window_present (GTK_WINDOW (S.window));
}

int
main (int argc, char **argv)
{
    g_autoptr (GtkApplication) app = gtk_application_new ("org.korin.Software", G_APPLICATION_DEFAULT_FLAGS);
    g_set_application_name ("Logithèque");
    g_signal_connect (app, "activate", G_CALLBACK (activate), NULL);
    return g_application_run (G_APPLICATION (app), argc, argv);
}
