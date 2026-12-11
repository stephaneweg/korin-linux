/* korin-overview : la vue d'ensemble de Korin Linux (docs/DESIGN-ELEGANT.md de Korin OS, § 19).
 *
 * Un démon de la session (autostart de Wayfire) ; « korin-overview --toggle » (Super, le
 * bouton Korin de la barre) l'ouvre ou la ferme, « --apps » l'ouvre sur la grille.
 *
 *  - les fenêtres en exposé, vivantes, de tous les bureaux : le plugin scale de Wayfire
 *    (scale/toggle_all par l'IPC) ;
 *  - en haut, les bureaux (un clic y va) ; en bas, le dash : les apps épinglées, celles qui
 *    tournent (un point dessous), « Applications » ;
 *  - la grille des applications : recherche, catégories en pilules, pages (points, flèches,
 *    molette, Pg.Préc/Pg.Suiv), comme Korin.
 *
 * Tout passe par des surfaces layer-shell de la couche « overlay » ; la vue se ferme sur
 * Échap, quand scale se termine (un clic sur une fenêtre), à l'ouverture d'une app. */
#include <gio/gdesktopappinfo.h>
#include <math.h>
#include <gtk4-layer-shell.h>
#include <string.h>

#include "korin-theme.h"
#include "korin-wfipc.h"

#define CELL_W 136
#define CELL_H 120
#define ICON_GRID 64
#define ICON_DASH 44

typedef struct {
    GAppInfo *info;
    char *category; /* id de catégorie Korin, « other » sinon */
} App;

static struct {
    GtkApplication *app;
    KorinWfIpc *ipc;
    KorinWfIpc *events;
    gboolean open, grid_open, scale_active;
    gboolean carousel; /* le greffon korin-overview de Wayfire est là */

    GtkWidget *veil; /* le fond assombri, entre le fond d'écran et les fenêtres */
    GtkWidget *dash, *dash_box;
    GtkWidget *desks, *desks_box;

    GtkWidget *grid_win, *grid_body, *search, *pills, *stack, *dots, *prev, *next, *empty;
    GPtrArray *apps; /* d'App */
    char *category;  /* "" : toutes */
    int page, pages;
    gint64 last_wheel;
} O;

/* ---- catégories (Categories= des .desktop) -------------------------------- */

static const struct {
    const char *id, *label, *xdg;
} CATS[] = {
    { "internet", "Internet", "Network;WebBrowser;Email;Chat" },
    { "office", "Bureautique", "Office;WordProcessor;Spreadsheet;Presentation" },
    { "graphics", "Graphisme", "Graphics;Photography" },
    { "media", "Son et vidéo", "AudioVideo;Audio;Video;Music" },
    { "dev", "Développement", "Development;IDE" },
    { "games", "Jeux", "Game" },
    { "education", "Éducation", "Education;Science" },
    { "utility", "Accessoires", "Utility;TextEditor;FileManager" },
    { "system", "Système", "System;Settings;PackageManager;Monitor;TerminalEmulator" },
};

static const char *
category_of (GAppInfo *info)
{
    const char *cats = G_IS_DESKTOP_APP_INFO (info) ? g_desktop_app_info_get_categories (G_DESKTOP_APP_INFO (info)) : NULL;
    if (!cats)
        return "other";
    g_auto (GStrv) mine = g_strsplit (cats, ";", -1);
    /* (la première catégorie Korin qui correspond, dans l'ordre de la table : « System »
     * ne l'emporte pas sur « Development » pour un terminal de développeur, etc.) */
    for (guint c = 0; c < G_N_ELEMENTS (CATS); c++) {
        g_auto (GStrv) xdg = g_strsplit (CATS[c].xdg, ";", -1);
        for (int i = 0; mine[i]; i++)
            if (*mine[i] && g_strv_contains ((const char *const *) xdg, mine[i]))
                return CATS[c].id;
    }
    return "other";
}

static void
app_free (gpointer p)
{
    App *a = p;
    g_object_unref (a->info);
    g_free (a->category);
    g_free (a);
}

static int
app_cmp (gconstpointer a, gconstpointer b)
{
    const App *x = *(App **) a, *y = *(App **) b;
    return g_utf8_collate (g_app_info_get_display_name (x->info), g_app_info_get_display_name (y->info));
}

static void
load_apps (void)
{
    g_clear_pointer (&O.apps, g_ptr_array_unref);
    O.apps = g_ptr_array_new_with_free_func (app_free);
    GList *all = g_app_info_get_all ();
    for (GList *l = all; l; l = l->next) {
        GAppInfo *info = l->data;
        if (!g_app_info_should_show (info))
            continue;
        App *a = g_new0 (App, 1);
        a->info = g_object_ref (info);
        a->category = g_strdup (category_of (info));
        g_ptr_array_add (O.apps, a);
    }
    g_list_free_full (all, g_object_unref);
    g_ptr_array_sort (O.apps, app_cmp);
}

/* ---- l'IPC de Wayfire ------------------------------------------------------- */

static KorinWfIpc *
ipc (void)
{
    if (!O.ipc) {
        g_autoptr (GError) err = NULL;
        O.ipc = korin_wfipc_connect (&err);
        if (!O.ipc)
            g_warning ("IPC de Wayfire : %s", err->message);
    }
    return O.ipc;
}

static JsonNode *
call (const char *method, const char *data_json)
{
    g_autoptr (GError) err = NULL;
    g_autoptr (JsonNode) data = data_json ? json_from_string (data_json, NULL) : NULL;
    if (!ipc ())
        return NULL;
    JsonNode *res = korin_wfipc_call (O.ipc, method, data, &err);
    if (!res) {
        g_warning ("%s", err ? err->message : method);
        /* (connexion perdue : on la refera au prochain appel) */
        if (err && err->domain == G_IO_ERROR && err->code != G_IO_ERROR_FAILED)
            g_clear_pointer (&O.ipc, korin_wfipc_close);
    }
    return res;
}

/* ---- ouvrir, fermer ---------------------------------------------------------- */

static void close_overview (void);
static void show_grid (gboolean show);
static void refresh_dash (void);
static void refresh_desks (void);

static void
set_scale (gboolean on)
{
    if (on == O.scale_active)
        return;
    g_autoptr (JsonNode) r = call ("scale/toggle_all", NULL);
    /* (l'état réel arrive par l'évènement plugin-activation-state-changed) */
    O.scale_active = on;
}

/* Le carrousel des bureaux (greffon korin-overview de Wayfire) quand il est chargé ;
 * sinon l'exposé de scale, avec le voile et les pilules des bureaux. */
static gboolean
carousel_call_full (const char *method, const char *data, int *row_bottom)
{
    /* (sans message : le greffon absent répond « No such method ») */
    g_autoptr (GError) err = NULL;
    g_autofree char *m = g_strconcat ("korin-overview/", method, NULL);
    g_autoptr (JsonNode) d = data ? json_from_string (data, NULL) : NULL;
    if (!ipc ())
        return FALSE;
    g_autoptr (JsonNode) r = korin_wfipc_call (O.ipc, m, d, &err);
    if (r && row_bottom && JSON_NODE_HOLDS_OBJECT (r))
        *row_bottom = json_object_get_int_member_with_default (json_node_get_object (r), "row_bottom", 0);
    return r != NULL;
}

static gboolean
carousel_call (const char *method, const char *data)
{
    return carousel_call_full (method, data, NULL);
}

/* L'état de la vue est publié sur le bus de session (action « open » de
 * org.korin.Overview) : la barre de menus devient foncée tant qu'elle est ouverte. */
static void
publish_open (gboolean open)
{
    GAction *a = g_action_map_lookup_action (G_ACTION_MAP (O.app), "open");
    if (a)
        g_simple_action_set_state (G_SIMPLE_ACTION (a), g_variant_new_boolean (open));
}

static void
open_overview (gboolean apps)
{
    if (!O.open) {
        O.open = TRUE;
        publish_open (TRUE);
        refresh_desks ();
        refresh_dash ();
        load_apps ();
        O.carousel = carousel_call ("open", NULL);
        if (!O.carousel) {
            gtk_window_present (GTK_WINDOW (O.veil));
            gtk_window_present (GTK_WINDOW (O.desks));
        }
        gtk_window_present (GTK_WINDOW (O.dash));
        if (!apps && !O.carousel)
            set_scale (TRUE);
    }
    if (apps)
        show_grid (TRUE);
}

static void
close_overview (void)
{
    if (!O.open)
        return;
    O.open = FALSE;
    publish_open (FALSE);
    show_grid (FALSE);
    gtk_widget_set_visible (O.dash, FALSE);
    gtk_widget_set_visible (O.desks, FALSE);
    gtk_widget_set_visible (O.veil, FALSE);
    if (O.carousel)
        carousel_call ("close", NULL);
    else
        set_scale (FALSE);
}

/* Lance l'app (une nouvelle instance si elle tourne déjà) et referme la vue. */
static void
launch (GAppInfo *info)
{
    g_autoptr (GError) err = NULL;
    g_autoptr (GdkAppLaunchContext) ctx = gdk_display_get_app_launch_context (gdk_display_get_default ());
    if (!g_app_info_launch (info, NULL, G_APP_LAUNCH_CONTEXT (ctx), &err))
        g_warning ("%s : %s", g_app_info_get_display_name (info), err->message);
    close_overview ();
}

/* Le nom du bureau n (1…) : [desks] names de dash.ini (Réglages › Panel), sinon « Bureau n ». */
static char *
desk_name (int n)
{
    g_autoptr (GKeyFile) kf = g_key_file_new ();
    g_autofree char *user = g_build_filename (g_get_user_config_dir (), "korin", "dash.ini", NULL);
    if (!g_key_file_load_from_file (kf, user, G_KEY_FILE_NONE, NULL))
        g_key_file_load_from_file (kf, "/etc/korin/dash.ini", G_KEY_FILE_NONE, NULL);
    g_auto (GStrv) names = g_key_file_get_string_list (kf, "desks", "names", NULL, NULL);
    if (names && (int) g_strv_length (names) >= n && *g_strstrip (names[n - 1]))
        return g_strdup (names[n - 1]);
    return g_strdup_printf ("Bureau %d", n);
}

/* ---- les apps épinglées (dash.ini : celui du compte, sinon /etc/korin) ---------- */

static char **
pinned_apps (void)
{
    g_autoptr (GKeyFile) kf = g_key_file_new ();
    g_autofree char *user = g_build_filename (g_get_user_config_dir (), "korin", "dash.ini", NULL);
    if (!g_key_file_load_from_file (kf, user, G_KEY_FILE_NONE, NULL))
        g_key_file_load_from_file (kf, "/etc/korin/dash.ini", G_KEY_FILE_NONE, NULL);
    char **p = g_key_file_get_string_list (kf, "dash", "pinned", NULL, NULL);
    return p ? p : g_new0 (char *, 1);
}

static gboolean
is_pinned (GAppInfo *info)
{
    g_auto (GStrv) p = pinned_apps ();
    return info && g_app_info_get_id (info) && g_strv_contains ((const char *const *) p, g_app_info_get_id (info));
}

/* Épingle ou détache : la liste va dans le dash.ini du compte. */
static void
set_pinned (GAppInfo *info, gboolean pin)
{
    const char *id = g_app_info_get_id (info);
    if (!id)
        return;
    g_auto (GStrv) old = pinned_apps ();
    g_autoptr (GPtrArray) list = g_ptr_array_new ();
    for (int i = 0; old[i]; i++)
        if (strcmp (old[i], id))
            g_ptr_array_add (list, old[i]);
    if (pin)
        g_ptr_array_add (list, (char *) id);
    g_autofree char *dir = g_build_filename (g_get_user_config_dir (), "korin", NULL);
    g_autofree char *path = g_build_filename (dir, "dash.ini", NULL);
    g_autoptr (GKeyFile) kf = g_key_file_new ();
    g_key_file_load_from_file (kf, path, G_KEY_FILE_KEEP_COMMENTS, NULL);
    g_key_file_set_string_list (kf, "dash", "pinned", (const char *const *) list->pdata, list->len);
    g_mkdir_with_parents (dir, 0700);
    g_autoptr (GError) err = NULL;
    if (!g_key_file_save_to_file (kf, path, &err))
        g_warning ("%s : %s", path, err->message);
    refresh_dash ();
}

/* ---- les fenêtres ouvertes (window-rules/list-views) ------------------------- */

typedef struct {
    int id;
    char *app_id;
    char *title;
    int ws_x, ws_y;
    gboolean focused;
} View;

static void
view_free (gpointer p)
{
    View *v = p;
    g_free (v->app_id);
    g_free (v->title);
    g_free (v);
}

static GPtrArray *
list_views (void)
{
    GPtrArray *views = g_ptr_array_new_with_free_func (view_free);
    g_autoptr (JsonNode) r = call ("window-rules/list-views", NULL);
    if (!r || !JSON_NODE_HOLDS_ARRAY (r))
        return views;
    JsonArray *a = json_node_get_array (r);
    for (guint i = 0; i < json_array_get_length (a); i++) {
        JsonObject *o = json_array_get_object_element (a, i);
        if (!o || g_strcmp0 (json_object_get_string_member_with_default (o, "role", ""), "toplevel") ||
            !json_object_get_boolean_member_with_default (o, "mapped", TRUE))
            continue;
        View *v = g_new0 (View, 1);
        v->id = json_object_get_int_member_with_default (o, "id", -1);
        v->app_id = g_strdup (json_object_get_string_member_with_default (o, "app-id", ""));
        v->title = g_strdup (json_object_get_string_member_with_default (o, "title", ""));
        v->focused = json_object_get_boolean_member_with_default (o, "activated", FALSE);
        /* (le bureau de la fenêtre, d'après sa place : 0.9 ne le donne pas directement) */
        v->ws_x = v->ws_y = -1;
        if (json_object_has_member (o, "geometry") && json_object_has_member (o, "output-id")) {
            JsonObject *g = json_object_get_object_member (o, "geometry");
            int cx = json_object_get_int_member_with_default (g, "x", 0) + json_object_get_int_member_with_default (g, "width", 0) / 2;
            int cy = json_object_get_int_member_with_default (g, "y", 0) + json_object_get_int_member_with_default (g, "height", 0) / 2;
            v->ws_x = cx; /* (convertis dans refresh_desks, qui connaît la taille de l'écran) */
            v->ws_y = cy;
        }
        g_ptr_array_add (views, v);
    }
    return views;
}

/* L'app (.desktop) d'une fenêtre : app-id.desktop, sinon StartupWMClass, sinon le nom. */
static GAppInfo *
app_for_view (const char *app_id)
{
    if (!app_id || !*app_id)
        return NULL;
    g_autofree char *id = g_strconcat (app_id, ".desktop", NULL);
    GDesktopAppInfo *d = g_desktop_app_info_new (id);
    if (d)
        return G_APP_INFO (d);
    for (guint i = 0; O.apps && i < O.apps->len; i++) {
        App *a = g_ptr_array_index (O.apps, i);
        if (!G_IS_DESKTOP_APP_INFO (a->info))
            continue;
        const char *wm = g_desktop_app_info_get_startup_wm_class (G_DESKTOP_APP_INFO (a->info));
        g_autofree char *base = g_strdup (g_app_info_get_id (a->info));
        if (base && g_str_has_suffix (base, ".desktop"))
            base[strlen (base) - 8] = 0;
        if ((wm && !g_ascii_strcasecmp (wm, app_id)) || (base && !g_ascii_strcasecmp (base, app_id)))
            return g_object_ref (a->info);
    }
    return NULL;
}

/* ---- les boutons de la vue : actifs à l'appui ------------------------------- */

/* Pendant l'exposé, scale tient le pointeur : selon la version de Wayfire, le relâché
 * n'arrive pas aux surfaces de la vue (0.10), et un bouton GTK ne « clique » jamais.
 * Les boutons de la vue agissent donc à l'appui (comme le menu du clic droit) ; le
 * signal « clicked » reste pour le clavier (Entrée, Espace). L'appui est réclamé :
 * le bouton ne cliquera pas une seconde fois au relâché. */
typedef void (*PressFunc) (GtkButton *b, gpointer data);

typedef struct {
    PressFunc f;
    GtkWidget *b;
    gpointer data;
} Deferred;

static gboolean
run_deferred (gpointer p)
{
    Deferred *d = p;
    d->f (GTK_BUTTON (d->b), d->data);
    g_object_unref (d->b);
    g_free (d);
    return G_SOURCE_REMOVE;
}

static void
on_press (GtkGestureClick *g, int n, double x, double y, gpointer data)
{
    PressFunc f = (PressFunc) g_object_get_data (G_OBJECT (g), "func");
    /* (au doigt : le bouton agit au relâché, pour laisser l'appui long ouvrir le menu) */
    GdkDevice *dev = gtk_gesture_get_device (GTK_GESTURE (g));
    if (dev && gdk_device_get_source (dev) == GDK_SOURCE_TOUCHSCREEN)
        return;
    gtk_gesture_set_state (GTK_GESTURE (g), GTK_EVENT_SEQUENCE_CLAIMED);
    GtkWidget *b = gtk_event_controller_get_widget (GTK_EVENT_CONTROLLER (g));
    /* (le « clicked » qui suit ce même appui, quand le relâché arrive, est ignoré) */
    g_object_set_data (G_OBJECT (b), "pressed-at", GINT_TO_POINTER ((int) (g_get_monotonic_time () / 1000)));
    /* (l'action attend le relâché : ouvrir une autre surface pendant l'appui le ferait
     * arriver ailleurs, et GTK croirait le bouton toujours enfoncé sur le dash) */
    Deferred *d = g_new (Deferred, 1);
    d->f = f;
    d->b = g_object_ref (b);
    d->data = data;
    g_timeout_add (120, run_deferred, d);
}

static void
on_clicked (GtkButton *b, gpointer data)
{
    PressFunc f = (PressFunc) g_object_get_data (G_OBJECT (b), "func");
    int at = GPOINTER_TO_INT (g_object_get_data (G_OBJECT (b), "pressed-at"));
    int now = (int) (g_get_monotonic_time () / 1000);
    g_object_set_data (G_OBJECT (b), "pressed-at", NULL);
    if (at && now - at < 1500)
        return;
    f (b, data);
}

static void
on_activate (GtkWidget *button, PressFunc f, gpointer data, GClosureNotify notify)
{
    GtkGesture *g = gtk_gesture_click_new ();
    gtk_gesture_single_set_button (GTK_GESTURE_SINGLE (g), GDK_BUTTON_PRIMARY);
    gtk_event_controller_set_propagation_phase (GTK_EVENT_CONTROLLER (g), GTK_PHASE_CAPTURE);
    g_object_set_data (G_OBJECT (g), "func", f);
    g_object_set_data (G_OBJECT (button), "func", f);
    g_signal_connect_data (g, "pressed", G_CALLBACK (on_press), data, notify, 0);
    gtk_widget_add_controller (button, GTK_EVENT_CONTROLLER (g));
    g_signal_connect (button, "clicked", G_CALLBACK (on_clicked), data);
}

/* ---- le dash ----------------------------------------------------------------- */

typedef struct {
    GAppInfo *info; /* peut être NULL (fenêtre sans .desktop) */
    int view;       /* -1 : pas ouverte */
} DashItem;

static void
dash_item_free (gpointer p, GClosure *c)
{
    DashItem *d = p;
    g_clear_object (&d->info);
    g_free (d);
}

static void
on_dash_item (GtkButton *b, gpointer data)
{
    DashItem *d = data;
    if (d->view >= 0) {
        g_autofree char *j = g_strdup_printf ("{\"id\": %d}", d->view);
        /* (le carrousel se ferme d'abord : il ramènerait son bureau du centre) */
        if (O.carousel)
            close_overview ();
        g_autoptr (JsonNode) r = call ("window-rules/focus-view", j);
        close_overview ();
    } else if (d->info) {
        launch (d->info);
    }
}

static void
on_dash_apps (GtkButton *b, gpointer data)
{
    show_grid (!O.grid_open);
}

static GtkWidget *
dash_button (GIcon *icon, const char *tip, gboolean running)
{
    GtkWidget *b = gtk_button_new ();
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 3);
    GtkWidget *img = icon ? gtk_image_new_from_gicon (icon) : gtk_image_new_from_icon_name ("application-x-executable");
    gtk_image_set_pixel_size (GTK_IMAGE (img), ICON_DASH);
    gtk_box_append (GTK_BOX (box), img);
    GtkWidget *dot = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class (dot, "korin-dash-dot");
    gtk_widget_set_halign (dot, GTK_ALIGN_CENTER);
    gtk_widget_set_opacity (dot, running ? 1 : 0);
    gtk_box_append (GTK_BOX (box), dot);
    gtk_button_set_child (GTK_BUTTON (b), box);
    gtk_widget_set_tooltip_text (b, tip);
    return b;
}

/* ---- le menu d'une app (clic droit dans le dash ou la grille) ----------------- */

/* Ce que le menu sait de l'app : gardé sur le popover le temps qu'il vit. */
typedef struct {
    GAppInfo *info; /* peut être NULL */
    int view;       /* sa fenêtre, -1 sinon */
    GtkWidget *popover;
} MenuTarget;

static void
menu_target_free (gpointer p)
{
    MenuTarget *t = p;
    g_clear_object (&t->info);
    g_free (t);
}

static void
menu_done (MenuTarget *t)
{
    gtk_popover_popdown (GTK_POPOVER (t->popover));
}

static void
on_menu_launch (GtkButton *b, gpointer data)
{
    MenuTarget *t = data;
    g_autoptr (GAppInfo) info = g_object_ref (t->info);
    menu_done (t);
    launch (info);
}

static void
on_menu_pin (GtkButton *b, gpointer data)
{
    MenuTarget *t = data;
    g_autoptr (GAppInfo) info = g_object_ref (t->info);
    gboolean pin = !is_pinned (info);
    menu_done (t);
    set_pinned (info, pin);
}

static void
on_menu_close (GtkButton *b, gpointer data)
{
    MenuTarget *t = data;
    g_autofree char *j = g_strdup_printf ("{\"id\": %d}", t->view);
    menu_done (t);
    g_autoptr (JsonNode) r = call ("window-rules/close-view", j);
}

static void
on_popover_closed (GtkPopover *p, gpointer data)
{
    /* (après le clic : le popover est détaché de son bouton hors du signal) */
    g_idle_add_once ((GSourceOnceFunc) gtk_widget_unparent, p);
}

static void
menu_item (GtkWidget *box, const char *label, GCallback cb, MenuTarget *t)
{
    GtkWidget *b = gtk_button_new_with_label (label);
    gtk_widget_add_css_class (b, "flat");
    gtk_widget_add_css_class (b, "korin-menu-item");
    gtk_label_set_xalign (GTK_LABEL (gtk_button_get_child (GTK_BUTTON (b))), 0);
    g_signal_connect (b, "clicked", cb, t);
    gtk_box_append (GTK_BOX (box), b);
}

/* Le menu : « Nouvelle fenêtre » (ou « Ouvrir »), épingler ou détacher du dash,
 * fermer la fenêtre. */
static void
app_menu (GtkWidget *anchor, GAppInfo *info, int view)
{
    MenuTarget *t = g_new0 (MenuTarget, 1);
    t->info = info ? g_object_ref (info) : NULL;
    t->view = view;
    t->popover = gtk_popover_new ();
    g_object_set_data_full (G_OBJECT (t->popover), "target", t, menu_target_free);
    gtk_widget_add_css_class (t->popover, "korin-app-menu");
    gtk_popover_set_has_arrow (GTK_POPOVER (t->popover), FALSE);
    gtk_popover_set_position (GTK_POPOVER (t->popover), GTK_POS_TOP);

    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
    if (info) {
        GtkWidget *title = gtk_label_new (g_app_info_get_display_name (info));
        gtk_widget_add_css_class (title, "korin-menu-title");
        gtk_label_set_xalign (GTK_LABEL (title), 0);
        gtk_box_append (GTK_BOX (box), title);
        menu_item (box, view >= 0 ? "Nouvelle fenêtre" : "Ouvrir", G_CALLBACK (on_menu_launch), t);
        menu_item (box, is_pinned (info) ? "Détacher du dash" : "Épingler au dash", G_CALLBACK (on_menu_pin), t);
    }
    if (view >= 0)
        menu_item (box, "Fermer la fenêtre", G_CALLBACK (on_menu_close), t);
    gtk_popover_set_child (GTK_POPOVER (t->popover), box);
    gtk_widget_set_parent (t->popover, anchor);
    g_signal_connect (t->popover, "closed", G_CALLBACK (on_popover_closed), NULL);
    gtk_popover_popup (GTK_POPOVER (t->popover));
}

typedef struct {
    GAppInfo *info;
    int view;
} MenuSource;

static void
menu_source_free (gpointer p, GClosure *c)
{
    MenuSource *s = p;
    g_clear_object (&s->info);
    g_free (s);
}

static void
on_secondary_click (GtkGestureClick *g, int n, double x, double y, gpointer data)
{
    MenuSource *s = data;
    app_menu (gtk_event_controller_get_widget (GTK_EVENT_CONTROLLER (g)), s->info, s->view);
}

static void
on_long_press (GtkGestureLongPress *g, double x, double y, gpointer data)
{
    MenuSource *s = data;
    /* (le doigt levé ne doit pas aussi « cliquer » le bouton) */
    gtk_gesture_set_state (GTK_GESTURE (g), GTK_EVENT_SEQUENCE_CLAIMED);
    app_menu (gtk_event_controller_get_widget (GTK_EVENT_CONTROLLER (g)), s->info, s->view);
}

static MenuSource *
menu_source_new (GAppInfo *info, int view)
{
    MenuSource *s = g_new0 (MenuSource, 1);
    s->info = info ? g_object_ref (info) : NULL;
    s->view = view;
    return s;
}

/* Clic droit, ou appui long au doigt (l'écran tactile du PocketTerm), sur un bouton
 * d'app : son menu. */
static void
add_app_menu (GtkWidget *button, GAppInfo *info, int view)
{
    GtkGesture *click = gtk_gesture_click_new ();
    gtk_gesture_single_set_button (GTK_GESTURE_SINGLE (click), GDK_BUTTON_SECONDARY);
    g_signal_connect_data (click, "pressed", G_CALLBACK (on_secondary_click), menu_source_new (info, view),
                           menu_source_free, 0);
    gtk_widget_add_controller (button, GTK_EVENT_CONTROLLER (click));

    GtkGesture *hold = gtk_gesture_long_press_new ();
    gtk_gesture_single_set_touch_only (GTK_GESTURE_SINGLE (hold), TRUE);
    gtk_event_controller_set_propagation_phase (GTK_EVENT_CONTROLLER (hold), GTK_PHASE_CAPTURE);
    g_signal_connect_data (hold, "pressed", G_CALLBACK (on_long_press), menu_source_new (info, view),
                           menu_source_free, 0);
    gtk_widget_add_controller (button, GTK_EVENT_CONTROLLER (hold));
}

static void
refresh_dash (void)
{
    static char *last_sig;
    g_autoptr (GPtrArray) views = list_views ();
    g_auto (GStrv) pinned = pinned_apps ();

    /* Reconstruit seulement si le contenu change : des boutons refaits pendant la vue
     * peuvent rester sans taille (pas de nouvelle image de la surface) et ne plus
     * recevoir les clics. */
    g_autoptr (GString) sig = g_string_new (NULL);
    for (guint i = 0; pinned[i]; i++)
        g_string_append_printf (sig, "%s;", pinned[i]);
    for (guint i = 0; i < views->len; i++) {
        View *v = g_ptr_array_index (views, i);
        g_string_append_printf (sig, "|%s#%d#%d", v->app_id ? v->app_id : "", v->id, v->focused);
    }
    if (last_sig && !strcmp (last_sig, sig->str) && gtk_widget_get_first_child (O.dash_box))
        return;
    g_free (last_sig);
    last_sig = g_strdup (sig->str);

    GtkWidget *c;
    while ((c = gtk_widget_get_first_child (O.dash_box)))
        gtk_box_remove (GTK_BOX (O.dash_box), c);
    g_autoptr (GHashTable) shown = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);

    /* les épinglées, puis les apps ouvertes qui ne le sont pas */
    for (int pass = 0; pass < 2; pass++) {
        guint n = pass == 0 ? g_strv_length (pinned) : views->len;
        for (guint i = 0; i < n; i++) {
            GAppInfo *info = NULL;
            const char *app_id = NULL;
            if (pass == 0) {
                GDesktopAppInfo *d = g_desktop_app_info_new (pinned[i]);
                if (!d)
                    continue;
                info = G_APP_INFO (d);
            } else {
                View *v = g_ptr_array_index (views, i);
                app_id = v->app_id;
                info = app_for_view (app_id);
            }
            const char *key = info ? g_app_info_get_id (info) : app_id;
            if (!key || g_hash_table_contains (shown, key)) {
                g_clear_object (&info);
                continue;
            }
            g_hash_table_add (shown, g_strdup (key));

            /* la fenêtre de cette app : l'active d'abord, sinon la première */
            DashItem *d = g_new0 (DashItem, 1);
            d->info = info;
            d->view = -1;
            for (guint j = 0; j < views->len; j++) {
                View *v = g_ptr_array_index (views, j);
                g_autoptr (GAppInfo) vi = app_for_view (v->app_id);
                gboolean same = info ? (vi && g_app_info_equal (vi, info)) : !g_strcmp0 (v->app_id, app_id);
                if (same && (d->view < 0 || v->focused))
                    d->view = v->id;
            }
            const char *tip = info ? g_app_info_get_display_name (info) : app_id;
            GIcon *icon = info ? g_app_info_get_icon (info) : NULL;
            g_autoptr (GIcon) fallback = !icon && app_id ? g_themed_icon_new (app_id) : NULL;
            GtkWidget *b = dash_button (icon ? icon : fallback, tip, d->view >= 0);
            add_app_menu (b, info, d->view);
            on_activate (b, on_dash_item, d, dash_item_free);
            gtk_box_append (GTK_BOX (O.dash_box), b);
        }
    }

    GtkWidget *sep = gtk_separator_new (GTK_ORIENTATION_VERTICAL);
    gtk_widget_add_css_class (sep, "korin-dash-sep");
    gtk_box_append (GTK_BOX (O.dash_box), sep);
    g_autoptr (GIcon) grid = g_themed_icon_new ("view-app-grid-symbolic");
    GtkWidget *apps = dash_button (grid, "Applications", FALSE);
    gtk_widget_add_css_class (apps, "korin-dash-apps");
    on_activate (apps, on_dash_apps, NULL, NULL);
    gtk_box_append (GTK_BOX (O.dash_box), apps);
}

/* ---- les bureaux ------------------------------------------------------------- */

typedef struct {
    int x, y, output;
} Desk;

static void
on_desk (GtkButton *b, gpointer data)
{
    Desk *d = data;
    g_autofree char *j = g_strdup_printf ("{\"x\": %d, \"y\": %d, \"output-id\": %d}", d->x, d->y, d->output);
    g_autoptr (JsonNode) r = call ("vswitch/set-workspace", j);
    close_overview ();
}

static void
desk_free (gpointer p, GClosure *c)
{
    g_free (p);
}

static void
refresh_desks (void)
{
    GtkWidget *c;
    while ((c = gtk_widget_get_first_child (O.desks_box)))
        gtk_box_remove (GTK_BOX (O.desks_box), c);

    g_autoptr (JsonNode) r = call ("window-rules/get-focused-output", NULL);
    JsonObject *out = r && JSON_NODE_HOLDS_OBJECT (r) ? json_node_get_object (r) : NULL;
    if (out && json_object_has_member (out, "info"))
        out = json_object_get_object_member (out, "info");
    if (!out || !json_object_has_member (out, "workspace"))
        return;
    JsonObject *ws = json_object_get_object_member (out, "workspace");
    JsonObject *geo = json_object_has_member (out, "geometry") ? json_object_get_object_member (out, "geometry") : NULL;
    int gw = json_object_get_int_member_with_default (ws, "grid_width", 1);
    int gh = json_object_get_int_member_with_default (ws, "grid_height", 1);
    int cx = json_object_get_int_member_with_default (ws, "x", 0);
    int cy = json_object_get_int_member_with_default (ws, "y", 0);
    int oid = json_object_get_int_member_with_default (out, "id", 0);
    int sw = geo ? json_object_get_int_member_with_default (geo, "width", 1) : 1;
    int sh = geo ? json_object_get_int_member_with_default (geo, "height", 1) : 1;

    /* combien de fenêtres sur chaque bureau (par leur centre, relatif au bureau courant) */
    g_autoptr (GPtrArray) views = list_views ();
    int ox = geo ? json_object_get_int_member_with_default (geo, "x", 0) : 0;
    int oy = geo ? json_object_get_int_member_with_default (geo, "y", 0) : 0;

    for (int y = 0; y < gh; y++)
        for (int x = 0; x < gw; x++) {
            int count = 0;
            for (guint i = 0; i < views->len; i++) {
                View *v = g_ptr_array_index (views, i);
                if (v->ws_x == -1 && v->ws_y == -1)
                    continue;
                int vx = cx + (int) floor ((double) (v->ws_x - ox) / sw);
                int vy = cy + (int) floor ((double) (v->ws_y - oy) / sh);
                count += vx == x && vy == y;
            }
            int n = y * gw + x + 1;
            g_autofree char *dname = desk_name (n);
            g_autofree char *label = count ? g_strdup_printf ("%s · %d", dname, count) : g_strdup (dname);
            GtkWidget *b = gtk_button_new_with_label (label);
            gtk_widget_add_css_class (b, "korin-pill");
            if (x == cx && y == cy)
                gtk_widget_add_css_class (b, "current");
            Desk *d = g_new (Desk, 1);
            d->x = x;
            d->y = y;
            d->output = oid;
            on_activate (b, on_desk, d, desk_free);
            gtk_box_append (GTK_BOX (O.desks_box), b);
        }
}

/* ---- la grille des applications --------------------------------------------- */

static void fill_grid (void);

static void
grid_geometry (int *cols, int *rows)
{
    GListModel *mons = gdk_display_get_monitors (gdk_display_get_default ());
    g_autoptr (GdkMonitor) m = g_list_model_get_item (mons, 0);
    GdkRectangle r = { 0, 0, 1280, 720 };
    if (m)
        gdk_monitor_get_geometry (m, &r);
    /* (en haut : barre, recherche, pilules ; en bas : points, dash) */
    int h = r.height - 34 - 64 - 52 - 40 - 120;
    *cols = CLAMP ((r.width - 2 * 64) / CELL_W, 1, 8);
    *rows = MAX (1, h / CELL_H);
}

static void
on_grid_app (GtkButton *b, gpointer data)
{
    launch (data);
}

static gboolean
matches (App *a, const char *q)
{
    if (!q || !*q)
        return !*O.category || !strcmp (a->category, O.category);
    if (g_str_match_string (q, g_app_info_get_display_name (a->info), TRUE))
        return TRUE;
    const char *desc = g_app_info_get_description (a->info);
    if (desc && g_str_match_string (q, desc, TRUE))
        return TRUE;
    if (G_IS_DESKTOP_APP_INFO (a->info)) {
        const char *const *kw = g_desktop_app_info_get_keywords (G_DESKTOP_APP_INFO (a->info));
        for (int i = 0; kw && kw[i]; i++)
            if (g_str_match_string (q, kw[i], TRUE))
                return TRUE;
    }
    return FALSE;
}

static void
go_page (int page)
{
    if (O.pages <= 0)
        return;
    page = CLAMP (page, 0, O.pages - 1);
    gtk_stack_set_transition_type (GTK_STACK (O.stack), page > O.page ? GTK_STACK_TRANSITION_TYPE_SLIDE_LEFT
                                                                        : GTK_STACK_TRANSITION_TYPE_SLIDE_RIGHT);
    O.page = page;
    g_autofree char *name = g_strdup_printf ("%d", page);
    gtk_stack_set_visible_child_name (GTK_STACK (O.stack), name);
    int i = 0;
    for (GtkWidget *d = gtk_widget_get_first_child (O.dots); d; d = gtk_widget_get_next_sibling (d), i++) {
        if (i == page)
            gtk_widget_add_css_class (d, "current");
        else
            gtk_widget_remove_css_class (d, "current");
    }
    gtk_widget_set_opacity (O.prev, page > 0 ? 1 : 0);
    gtk_widget_set_opacity (O.next, page < O.pages - 1 ? 1 : 0);
    gtk_widget_set_can_target (O.prev, page > 0);
    gtk_widget_set_can_target (O.next, page < O.pages - 1);
}

static void
on_dot (GtkButton *b, gpointer data)
{
    go_page (GPOINTER_TO_INT (data));
}

static void
on_prev (GtkButton *b, gpointer data)
{
    go_page (O.page - 1);
}

static void
on_next (GtkButton *b, gpointer data)
{
    go_page (O.page + 1);
}

static GtkWidget *
grid_cell (GAppInfo *info)
{
    GtkWidget *b = gtk_button_new ();
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
    GIcon *icon = g_app_info_get_icon (info);
    GtkWidget *img = icon ? gtk_image_new_from_gicon (icon) : gtk_image_new_from_icon_name ("application-x-executable");
    gtk_image_set_pixel_size (GTK_IMAGE (img), ICON_GRID);
    GtkWidget *l = gtk_label_new (g_app_info_get_display_name (info));
    gtk_label_set_ellipsize (GTK_LABEL (l), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars (GTK_LABEL (l), 14);
    gtk_label_set_justify (GTK_LABEL (l), GTK_JUSTIFY_CENTER);
    gtk_box_append (GTK_BOX (box), img);
    gtk_box_append (GTK_BOX (box), l);
    gtk_button_set_child (GTK_BUTTON (b), box);
    gtk_widget_set_size_request (b, CELL_W - 8, CELL_H - 8);
    gtk_widget_add_css_class (b, "korin-grid-app");
    const char *desc = g_app_info_get_description (info);
    if (desc)
        gtk_widget_set_tooltip_text (b, desc);
    on_activate (b, on_grid_app, info, NULL);
    add_app_menu (b, info, -1);
    return b;
}

static void
fill_grid (void)
{
    GtkWidget *c;
    int cols, rows;
    const char *q = gtk_editable_get_text (GTK_EDITABLE (O.search));

    while ((c = gtk_widget_get_first_child (O.stack)))
        gtk_stack_remove (GTK_STACK (O.stack), c);
    while ((c = gtk_widget_get_first_child (O.dots)))
        gtk_box_remove (GTK_BOX (O.dots), c);

    grid_geometry (&cols, &rows);
    int per = cols * rows, n = 0;
    GtkWidget *grid = NULL;
    for (guint i = 0; i < O.apps->len; i++) {
        App *a = g_ptr_array_index (O.apps, i);
        if (!matches (a, q))
            continue;
        if (n % per == 0) {
            grid = gtk_grid_new ();
            gtk_widget_set_halign (grid, GTK_ALIGN_CENTER);
            gtk_widget_set_valign (grid, GTK_ALIGN_START);
            gtk_grid_set_column_spacing (GTK_GRID (grid), 8);
            gtk_grid_set_row_spacing (GTK_GRID (grid), 8);
            g_autofree char *name = g_strdup_printf ("%d", n / per);
            gtk_stack_add_named (GTK_STACK (O.stack), grid, name);
            GtkWidget *dot = gtk_button_new ();
            gtk_widget_add_css_class (dot, "korin-grid-dot");
            g_signal_connect (dot, "clicked", G_CALLBACK (on_dot), GINT_TO_POINTER (n / per));
            gtk_box_append (GTK_BOX (O.dots), dot);
        }
        int k = n % per;
        gtk_grid_attach (GTK_GRID (grid), grid_cell (a->info), k % cols, k / cols, 1, 1);
        n++;
    }
    O.pages = (n + per - 1) / per;
    gtk_widget_set_visible (O.empty, n == 0);
    gtk_widget_set_visible (O.dots, O.pages > 1);
    O.page = 0;
    gtk_stack_set_transition_type (GTK_STACK (O.stack), GTK_STACK_TRANSITION_TYPE_NONE);
    go_page (0);
    if (O.pages <= 0) {
        gtk_widget_set_opacity (O.prev, 0);
        gtk_widget_set_opacity (O.next, 0);
    }
}

static void
on_pill (GtkToggleButton *b, gpointer data)
{
    if (!gtk_toggle_button_get_active (b))
        return;
    g_free (O.category);
    O.category = g_strdup (data);
    fill_grid ();
}

static void
fill_pills (void)
{
    GtkWidget *c, *first = NULL;
    while ((c = gtk_widget_get_first_child (O.pills)))
        gtk_box_remove (GTK_BOX (O.pills), c);

    for (int i = -1; i < (int) G_N_ELEMENTS (CATS) + 1; i++) {
        const char *id = i < 0 ? "" : i < (int) G_N_ELEMENTS (CATS) ? CATS[i].id : "other";
        const char *label = i < 0 ? "Toutes" : i < (int) G_N_ELEMENTS (CATS) ? CATS[i].label : "Autres";
        gboolean any = i < 0;
        for (guint j = 0; !any && j < O.apps->len; j++)
            any = !strcmp (((App *) g_ptr_array_index (O.apps, j))->category, id);
        if (!any)
            continue;
        GtkWidget *b = gtk_toggle_button_new_with_label (label);
        gtk_widget_add_css_class (b, "korin-pill");
        if (first)
            gtk_toggle_button_set_group (GTK_TOGGLE_BUTTON (b), GTK_TOGGLE_BUTTON (first));
        else
            first = b;
        if (!g_strcmp0 (O.category, id))
            gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (b), TRUE);
        g_signal_connect_data (b, "toggled", G_CALLBACK (on_pill), g_strdup (id), desk_free, 0);
        gtk_box_append (GTK_BOX (O.pills), b);
    }
}

static void
on_search_changed (GtkSearchEntry *e, gpointer data)
{
    const char *q = gtk_editable_get_text (GTK_EDITABLE (O.search));
    gtk_widget_set_sensitive (O.pills, !*q);
    fill_grid ();
}

static void
on_search_activate (GtkSearchEntry *e, gpointer data)
{
    const char *q = gtk_editable_get_text (GTK_EDITABLE (O.search));
    for (guint i = 0; i < O.apps->len; i++) {
        App *a = g_ptr_array_index (O.apps, i);
        if (*q && matches (a, q)) {
            launch (a->info);
            return;
        }
    }
}

static void
show_grid (gboolean show)
{
    if (show == O.grid_open)
        return;
    O.grid_open = show;
    if (show) {
        load_apps ();
        g_free (O.category);
        O.category = g_strdup ("");
        gtk_editable_set_text (GTK_EDITABLE (O.search), "");
        fill_pills ();
        fill_grid ();
        /* (la grille s'arrête au-dessus du dash, qui reste visible et cliquable :
         * « Applications » la referme ; les bureaux sont cachés derrière la recherche) */
        gtk_widget_set_visible (O.desks, FALSE);
        int top = 0;
        if (O.carousel) {
            /* les bureaux se rangent en miniatures en haut ; la grille commence sous eux */
            carousel_call_full ("apps", "{\"on\": true}", &top);
        } else {
            /* (scale s'arrête sous la grille, opaque : sous Wayfire 0.9, il garderait le
             * pointeur et le dash ne recevrait plus les clics) */
            set_scale (FALSE);
            gtk_widget_add_css_class (O.veil, "deep");
        }
        gtk_layer_set_margin (GTK_WINDOW (O.grid_win), GTK_LAYER_SHELL_EDGE_TOP, top);
        /* (la grille monte d'en bas : l'animation repart à chaque ouverture) */
        gtk_widget_remove_css_class (O.grid_body, "rising");
        gtk_window_present (GTK_WINDOW (O.grid_win));
        gtk_widget_add_css_class (O.grid_body, "rising");
        gtk_widget_grab_focus (O.search);
    } else {
        gtk_widget_set_visible (O.grid_win, FALSE);
        gtk_widget_remove_css_class (O.veil, "deep");
        if (O.open && O.carousel) {
            carousel_call ("apps", "{\"on\": false}");
        } else if (O.open) {
            gtk_window_present (GTK_WINDOW (O.desks));
            set_scale (TRUE);
        }
    }
}

static gboolean
on_grid_key (GtkEventControllerKey *k, guint keyval, guint code, GdkModifierType mods, gpointer data)
{
    switch (keyval) {
    case GDK_KEY_Escape:
        if (*gtk_editable_get_text (GTK_EDITABLE (O.search)))
            gtk_editable_set_text (GTK_EDITABLE (O.search), "");
        else
            close_overview ();
        return TRUE;
    case GDK_KEY_Page_Up:
        go_page (O.page - 1);
        return TRUE;
    case GDK_KEY_Page_Down:
        go_page (O.page + 1);
        return TRUE;
    }
    return FALSE;
}

static gboolean
on_grid_scroll (GtkEventControllerScroll *s, double dx, double dy, gpointer data)
{
    /* une page par geste : 350 ms sans cran entre deux gestes (comme Korin) */
    gint64 now = g_get_monotonic_time ();
    gboolean new_gesture = now - O.last_wheel > 350000;
    O.last_wheel = now;
    if (!new_gesture)
        return TRUE;
    double d = fabs (dx) > fabs (dy) ? dx : dy;
    if (d > 0)
        go_page (O.page + 1);
    else if (d < 0)
        go_page (O.page - 1);
    return TRUE;
}

static void
on_grid_background (GtkGestureClick *g, int n, double x, double y, gpointer data)
{
    /* un clic dans le vide de la grille : retour à l'exposé */
    GtkWidget *w = gtk_widget_pick (O.grid_win, x, y, GTK_PICK_DEFAULT);
    if (!w || w == O.grid_win || gtk_widget_has_css_class (w, "korin-grid-page"))
        show_grid (FALSE);
}

/* ---- les fenêtres layer-shell ------------------------------------------------ */

static GtkWidget *
layer_window (const char *ns, gboolean keyboard)
{
    GtkWidget *w = gtk_application_window_new (O.app);
    gtk_widget_add_css_class (w, "korin-overlay");
    gtk_layer_init_for_window (GTK_WINDOW (w));
    gtk_layer_set_namespace (GTK_WINDOW (w), ns);
    gtk_layer_set_layer (GTK_WINDOW (w), GTK_LAYER_SHELL_LAYER_OVERLAY);
    gtk_layer_set_keyboard_mode (GTK_WINDOW (w), keyboard ? GTK_LAYER_SHELL_KEYBOARD_MODE_ON_DEMAND
                                                          : GTK_LAYER_SHELL_KEYBOARD_MODE_NONE);
    return w;
}

static void
build_dash (void)
{
    O.veil = layer_window ("korin-veil", FALSE);
    gtk_widget_add_css_class (O.veil, "korin-veil");
    gtk_layer_set_layer (GTK_WINDOW (O.veil), GTK_LAYER_SHELL_LAYER_BOTTOM);
    for (int e = 0; e < 4; e++)
        gtk_layer_set_anchor (GTK_WINDOW (O.veil), e, TRUE);
    gtk_layer_set_exclusive_zone (GTK_WINDOW (O.veil), -1);
    gtk_widget_set_can_target (O.veil, FALSE);
    gtk_window_set_child (GTK_WINDOW (O.veil), gtk_box_new (GTK_ORIENTATION_VERTICAL, 0));

    O.dash = layer_window ("korin-dash", FALSE);
    gtk_layer_set_anchor (GTK_WINDOW (O.dash), GTK_LAYER_SHELL_EDGE_BOTTOM, TRUE);
    gtk_layer_set_margin (GTK_WINDOW (O.dash), GTK_LAYER_SHELL_EDGE_BOTTOM, 14);
    O.dash_box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_widget_add_css_class (O.dash_box, "korin-dash");
    gtk_window_set_child (GTK_WINDOW (O.dash), O.dash_box);

    O.desks = layer_window ("korin-desks", FALSE);
    gtk_layer_set_anchor (GTK_WINDOW (O.desks), GTK_LAYER_SHELL_EDGE_TOP, TRUE);
    gtk_layer_set_margin (GTK_WINDOW (O.desks), GTK_LAYER_SHELL_EDGE_TOP, 10);
    O.desks_box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_add_css_class (O.desks_box, "korin-desks");
    gtk_window_set_child (GTK_WINDOW (O.desks), O.desks_box);
}

static void
build_grid (void)
{
    O.grid_win = layer_window ("korin-apps", TRUE);
    gtk_widget_add_css_class (O.grid_win, "korin-apps");
    for (int e = 0; e < 4; e++)
        gtk_layer_set_anchor (GTK_WINDOW (O.grid_win), e, TRUE);
    /* (zone exclusive 0 : la grille laisse la barre visible au-dessus d'elle) */
    /* (en bas, la place du dash : 14 + 72 + 14) */
    gtk_layer_set_margin (GTK_WINDOW (O.grid_win), GTK_LAYER_SHELL_EDGE_BOTTOM, 100);

    GtkWidget *root = gtk_box_new (GTK_ORIENTATION_VERTICAL, 14);
    O.grid_body = root;
    gtk_widget_add_css_class (root, "korin-apps-body");
    gtk_widget_set_margin_top (root, 26);
    gtk_widget_set_margin_bottom (root, 16);

    O.search = gtk_search_entry_new ();
    gtk_search_entry_set_placeholder_text (GTK_SEARCH_ENTRY (O.search), "Rechercher une application");
    gtk_widget_add_css_class (O.search, "korin-search");
    gtk_widget_set_halign (O.search, GTK_ALIGN_CENTER);
    gtk_widget_set_size_request (O.search, 360, -1);
    g_signal_connect (O.search, "search-changed", G_CALLBACK (on_search_changed), NULL);
    g_signal_connect (O.search, "activate", G_CALLBACK (on_search_activate), NULL);
    gtk_box_append (GTK_BOX (root), O.search);

    O.pills = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_halign (O.pills, GTK_ALIGN_CENTER);
    gtk_box_append (GTK_BOX (root), O.pills);

    GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_vexpand (row, TRUE);
    O.prev = gtk_button_new_from_icon_name ("go-previous-symbolic");
    O.next = gtk_button_new_from_icon_name ("go-next-symbolic");
    gtk_widget_add_css_class (O.prev, "korin-grid-arrow");
    gtk_widget_add_css_class (O.next, "korin-grid-arrow");
    gtk_widget_set_valign (O.prev, GTK_ALIGN_CENTER);
    gtk_widget_set_valign (O.next, GTK_ALIGN_CENTER);
    g_signal_connect (O.prev, "clicked", G_CALLBACK (on_prev), NULL);
    g_signal_connect (O.next, "clicked", G_CALLBACK (on_next), NULL);
    O.stack = gtk_stack_new ();
    gtk_stack_set_transition_duration (GTK_STACK (O.stack), 240);
    gtk_widget_set_hexpand (O.stack, TRUE);
    gtk_widget_add_css_class (O.stack, "korin-grid-page");
    O.empty = gtk_label_new ("Aucune application ne correspond.");
    gtk_widget_add_css_class (O.empty, "korin-grid-empty");
    GtkWidget *overlay = gtk_overlay_new ();
    gtk_overlay_set_child (GTK_OVERLAY (overlay), O.stack);
    gtk_overlay_add_overlay (GTK_OVERLAY (overlay), O.empty);
    gtk_widget_set_hexpand (overlay, TRUE);
    gtk_widget_set_margin_start (O.prev, 20);
    gtk_widget_set_margin_end (O.next, 20);
    gtk_box_append (GTK_BOX (row), O.prev);
    gtk_box_append (GTK_BOX (row), overlay);
    gtk_box_append (GTK_BOX (row), O.next);
    gtk_box_append (GTK_BOX (root), row);

    O.dots = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign (O.dots, GTK_ALIGN_CENTER);
    gtk_box_append (GTK_BOX (root), O.dots);
    gtk_window_set_child (GTK_WINDOW (O.grid_win), root);

    GtkEventController *key = gtk_event_controller_key_new ();
    gtk_event_controller_set_propagation_phase (key, GTK_PHASE_CAPTURE);
    g_signal_connect (key, "key-pressed", G_CALLBACK (on_grid_key), NULL);
    gtk_widget_add_controller (O.grid_win, key);
    GtkEventController *scroll = gtk_event_controller_scroll_new (GTK_EVENT_CONTROLLER_SCROLL_BOTH_AXES);
    g_signal_connect (scroll, "scroll", G_CALLBACK (on_grid_scroll), NULL);
    gtk_widget_add_controller (O.grid_win, scroll);
    GtkGesture *click = gtk_gesture_click_new ();
    g_signal_connect (click, "released", G_CALLBACK (on_grid_background), NULL);
    gtk_widget_add_controller (O.grid_win, GTK_EVENT_CONTROLLER (click));
}

/* ---- les évènements de Wayfire ----------------------------------------------- */

static void
on_wf_event (JsonObject *ev, gpointer data)
{
    const char *name = json_object_get_string_member_with_default (ev, "event", "");

    if (!strcmp (name, "plugin-activation-state-changed")) {
        const char *plugin = json_object_get_string_member_with_default (ev, "plugin", "");
        gboolean state = json_object_get_boolean_member_with_default (ev, "state", FALSE);
        if (!strcmp (plugin, "korin-overview")) {
            /* le carrousel fini de lui-même (clic sur un bureau, Échap) : la vue se ferme */
            if (!state && O.open && O.carousel)
                close_overview ();
        } else if (!strcmp (plugin, "scale")) {
            /* scale fini de lui-même (Échap, clic sur une fenêtre) : la vue se ferme. Un arrêt
             * demandé par la vue (set_scale) est déjà noté : il ne ferme rien. */
            gboolean unexpected = !state && O.scale_active;
            O.scale_active = state;
            if (unexpected && O.open && !O.grid_open)
                close_overview ();
        }
    } else if (!strcmp (name, "view-mapped") && O.open) {
        /* une app ouvre une fenêtre : retour à la vue normale */
        JsonObject *v = json_object_has_member (ev, "view") ? json_object_get_object_member (ev, "view") : NULL;
        if (v && !g_strcmp0 (json_object_get_string_member_with_default (v, "role", ""), "toplevel"))
            close_overview ();
    } else if (O.open && (!strcmp (name, "view-unmapped") || !strcmp (name, "view-workspace-changed") ||
                          !strcmp (name, "wset-workspace-changed"))) {
        refresh_desks ();
        refresh_dash ();
    }
}

static void
on_dash_file (GFileMonitor *m, GFile *f, GFile *o, GFileMonitorEvent ev, gpointer data)
{
    if (ev == G_FILE_MONITOR_EVENT_CHANGES_DONE_HINT || ev == G_FILE_MONITOR_EVENT_CREATED ||
        ev == G_FILE_MONITOR_EVENT_MOVED_IN || ev == G_FILE_MONITOR_EVENT_RENAMED)
        refresh_dash ();
}

/* ---- l'application -------------------------------------------------------- */

static int
on_command_line (GApplication *app, GApplicationCommandLine *cmd, gpointer data)
{
    g_auto (GStrv) argv = g_application_command_line_get_arguments (cmd, NULL);
    const char *a = argv[1] ? argv[1] : "";

    if (!strcmp (a, "--toggle"))
        O.open ? close_overview () : open_overview (FALSE);
    else if (!strcmp (a, "--open"))
        open_overview (FALSE);
    else if (!strcmp (a, "--apps"))
        O.open && O.grid_open ? close_overview () : open_overview (TRUE);
    else if (!strcmp (a, "--close"))
        close_overview ();
    return 0;
}

static void
on_startup (GApplication *app, gpointer data)
{
    g_autoptr (GError) err = NULL;

    korin_theme_apply_css (korin_theme_current ());
    /* dash.ini changé ailleurs (Réglages › Panel) : le dash suit */
    {
        g_autofree char *dash = g_build_filename (g_get_user_config_dir (), "korin", "dash.ini", NULL);
        g_autoptr (GFile) f = g_file_new_for_path (dash);
        GFileMonitor *mon = g_file_monitor_file (f, G_FILE_MONITOR_WATCH_MOVES, NULL, NULL);
        if (mon)
            g_signal_connect (mon, "changed", G_CALLBACK (on_dash_file), NULL);
    }
    GSimpleAction *open = g_simple_action_new_stateful ("open", NULL, g_variant_new_boolean (FALSE));
    g_simple_action_set_enabled (open, FALSE); /* (un état à lire, pas une commande) */
    g_action_map_add_action (G_ACTION_MAP (app), G_ACTION (open));
    g_object_unref (open);
    build_dash ();
    build_grid ();
    O.events = korin_wfipc_watch (on_wf_event, NULL, &err);
    if (!O.events)
        g_warning ("évènements de Wayfire : %s", err->message);
    g_application_hold (app); /* démon de la session */
}

int
main (int argc, char **argv)
{
    O.app = gtk_application_new ("org.korin.Overview", G_APPLICATION_HANDLES_COMMAND_LINE);
    O.category = g_strdup ("");
    g_signal_connect (O.app, "startup", G_CALLBACK (on_startup), NULL);
    g_signal_connect (O.app, "command-line", G_CALLBACK (on_command_line), NULL);
    int r = g_application_run (G_APPLICATION (O.app), argc, argv);
    g_object_unref (O.app);
    return r;
}
