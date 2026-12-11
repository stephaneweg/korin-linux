/* Réglages › Manette (comme le volet Manette de Korin OS, src/apps/control/applets/padconf.cpp) :
 *   * onglet Clavier : la manette clavier (le service korin-padkeys, la manette 0 des émulateurs de Korin) ;
 *     la touche de chaque bouton (une ligne touchée, puis la touche ; Échap : annuler, Suppr : aucune) ;
 *     « Par défaut » remet les touches de départ ; [keyboard] de ~/.config/korin/gamepad.ini, relu aussitôt
 *     par korin-padkeys ;
 *   * un onglet par manette branchée (3 au plus) : la manette dessinée et ce qu'elle envoie en direct ;
 *     « Configurer » : appuyer sur chaque bouton demandé, puis pousser les sticks (Échap : ce bouton n'existe
 *     pas, Retour arrière : abandon) ; Oublier retire le modèle.
 * Les modèles vont dans ~/.config/korin/gamecontrollerdb.txt : une ligne SDL par modèle, que lisent les jeux SDL
 * (SDL_GAMECONTROLLERCONFIG_FILE, korin-session) et les émulateurs de Korin (libkorin-gamepad). */
#include <string.h>
#include <unistd.h>

#include "korin-applet.h"
#include "korin-gamepad.h"
#include "korin-padkeys.h"

#define PADS_MAX 3
#define NT (KORIN_PAD_NB + 4)
#define FIRST_STICK KORIN_PAD_NB

static const char *const labels[NT] = {
    "Haut", "Bas", "Gauche", "Droite", "A (bas)", "B (droite)", "X (gauche)", "Y (haut)", "L", "R", "L2", "R2",
    "Sélection", "Start", "L3", "R3", "Début", "Stick gauche ↔", "Stick gauche ↕", "Stick droit ↔", "Stick droit ↕",
};
static const char *const steps[NT] = {
    "le HAUT de la croix", "le BAS de la croix", "la GAUCHE de la croix", "la DROITE de la croix",
    "le bouton du BAS (Xbox A)", "le bouton de DROITE (Xbox B)", "le bouton de GAUCHE (Xbox X)",
    "le bouton du HAUT (Xbox Y)", "l'épaule GAUCHE (L)", "l'épaule DROITE (R)", "la gâchette GAUCHE (L2)",
    "la gâchette DROITE (R2)", "SELECT", "START", "le clic du stick GAUCHE (L3)", "le clic du stick DROIT (R3)", "HOME",
    "le stick GAUCHE vers la DROITE", "le stick GAUCHE vers le BAS", "le stick DROIT vers la DROITE",
    "le stick DROIT vers le BAS",
};

/* la manette dessinée (gp_shape de Korin OS) : le bouton, sa place, sa taille, son texte */
static const struct {
    int t, dx, dy, w, h;
    const char *text;
} shape[] = {
    { 8, 10, 0, 60, 16, "L" },   { 10, 80, 0, 50, 16, "L2" },  { 11, 170, 0, 50, 16, "R2" }, { 9, 230, 0, 60, 16, "R" },
    { 0, 44, 40, 22, 22, "" },   { 1, 44, 84, 22, 22, "" },    { 2, 22, 62, 22, 22, "" },    { 3, 66, 62, 22, 22, "" },
    { 7, 234, 40, 24, 22, "Y" }, { 4, 234, 84, 24, 22, "A" },  { 6, 210, 62, 24, 22, "X" },  { 5, 258, 62, 24, 22, "B" },
    { 12, 112, 56, 34, 14, "SEL" }, { 13, 154, 56, 34, 14, "STA" }, { 16, 136, 34, 28, 14, "H" },
    { 14, 104, 104, 34, 18, "L3" }, { 15, 162, 104, 34, 18, "R3" },
};

static struct {
    KorinAppletHost *host;
    KorinPad kbd;                 /* la manette clavier (path NULL : pas là) */
    KorinPad pads[PADS_MAX];
    guint watch[PADS_MAX + 1];    /* (0 : le clavier) */
    int npads, tab;               /* tab 0 : Clavier, 1.. : les manettes */
    GtkWidget *root, *tabs, *drawing, *raw, *grid, *step, *forget, *enabled;
    GtkEventController *keys;
    int wizard;                   /* l'étape de Configurer (-1 : aucune) */
    int listen;                   /* Clavier : le bouton qui attend sa touche (-1 : aucun) */
    gboolean wait_neutral, loading;
    GHashTable *wmap;
    GFileMonitor *mon;
    guint scan_id;
    char *kkeys[KORIN_PADKEYS_NB];   /* les touches de la manette clavier */
} G = { .wizard = -1, .listen = -1 };

static KorinPad *
cur_pad (void)
{
    if (G.tab == 0)
        return G.kbd.path ? &G.kbd : NULL;
    return G.tab <= G.npads ? &G.pads[G.tab - 1] : NULL;
}

/* =========================================================================================
 *  La manette clavier : gamepad.ini
 * ========================================================================================= */

static void
kbd_load (void)
{
    g_autoptr (GKeyFile) kf = g_key_file_new ();
    g_autofree char *path = korin_padkeys_file ();
    gboolean ok = g_key_file_load_from_file (kf, path, G_KEY_FILE_KEEP_COMMENTS, NULL);

    for (int b = 0; b < KORIN_PADKEYS_NB; b++) {
        g_free (G.kkeys[b]);
        G.kkeys[b] = ok ? g_key_file_get_string (kf, "keyboard", korin_padkeys_buttons[b], NULL) : NULL;
        if (!G.kkeys[b])
            G.kkeys[b] = g_strdup (korin_padkeys_defaults[b]);
        g_strstrip (G.kkeys[b]);
    }
    G.loading = TRUE;
    gtk_check_button_set_active (GTK_CHECK_BUTTON (G.enabled), !ok || !g_key_file_has_key (kf, "keyboard", "enabled", NULL) ||
                                                                 g_key_file_get_boolean (kf, "keyboard", "enabled", NULL));
    G.loading = FALSE;
}

static void
kbd_save (void)
{
    g_autoptr (GKeyFile) kf = g_key_file_new ();
    g_autoptr (GError) err = NULL;
    g_autofree char *path = korin_padkeys_file ();
    g_autofree char *dir = g_path_get_dirname (path);

    g_key_file_load_from_file (kf, path, G_KEY_FILE_KEEP_COMMENTS, NULL);
    g_key_file_set_boolean (kf, "keyboard", "enabled", gtk_check_button_get_active (GTK_CHECK_BUTTON (G.enabled)));
    for (int b = 0; b < KORIN_PADKEYS_NB; b++)
        g_key_file_set_string (kf, "keyboard", korin_padkeys_buttons[b], G.kkeys[b]);
    g_mkdir_with_parents (dir, 0755);
    if (!g_key_file_save_to_file (kf, path, &err))
        korin_applet_set_message (G.host, err->message, TRUE);
}

/* =========================================================================================
 *  Le dessin et l'état en direct
 * ========================================================================================= */

static void
draw_pad (GtkDrawingArea *area, cairo_t *cr, int w, int h, gpointer data)
{
    KorinPad *p = cur_pad ();
    GdkRGBA fg, accent;
    double ox = (w - 300) / 2.0, oy = 4;

    gtk_widget_get_color (GTK_WIDGET (area), &fg);
    gdk_rgba_parse (&accent, "#3B82F6");
    GHashTable *map = G.wizard >= 0 ? G.wmap : p ? p->map : NULL;
    for (guint i = 0; i < G_N_ELEMENTS (shape); i++) {
        double x = ox + shape[i].dx, y = oy + shape[i].dy, bw = shape[i].w, bh = shape[i].h, r = MIN (bh / 2, 6);
        gboolean on = p && map && korin_pad_source_active (p, g_hash_table_lookup (map, korin_pad_sdl[shape[i].t]));
        gboolean asked = G.wizard == shape[i].t || G.listen == shape[i].t;
        cairo_new_sub_path (cr);
        cairo_arc (cr, x + bw - r, y + r, r, -G_PI / 2, 0);
        cairo_arc (cr, x + bw - r, y + bh - r, r, 0, G_PI / 2);
        cairo_arc (cr, x + r, y + bh - r, r, G_PI / 2, G_PI);
        cairo_arc (cr, x + r, y + r, r, G_PI, 3 * G_PI / 2);
        cairo_close_path (cr);
        if (on || asked) {
            cairo_set_source_rgba (cr, accent.red, accent.green, accent.blue, asked && !on ? 0.35 : 1);
            cairo_fill_preserve (cr);
        }
        cairo_set_source_rgba (cr, fg.red, fg.green, fg.blue, 0.55);
        cairo_set_line_width (cr, 1);
        cairo_stroke (cr);
        if (*shape[i].text) {
            cairo_text_extents_t e;
            cairo_select_font_face (cr, "Inter", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
            cairo_set_font_size (cr, 9);
            cairo_text_extents (cr, shape[i].text, &e);
            cairo_move_to (cr, x + (bw - e.width) / 2 - e.x_bearing, y + (bh - e.height) / 2 - e.y_bearing);
            if (on)
                cairo_set_source_rgb (cr, 1, 1, 1);
            else
                gdk_cairo_set_source_rgba (cr, &fg);
            cairo_show_text (cr, shape[i].text);
        }
    }
}

static void
show_raw (void)
{
    KorinPad *p = cur_pad ();
    GString *s;
    gboolean any = FALSE;

    if (!p) {
        gtk_label_set_text (GTK_LABEL (G.raw), G.tab == 0 ? "La manette clavier n'est pas en service." : "");
        return;
    }
    s = g_string_new ("Boutons :");
    for (int i = BTN_MISC; i < KEY_MAX; i++)
        if (p->key_index[i] >= 0 && p->pressed[i - BTN_MISC]) {
            g_string_append_printf (s, " b%d", p->key_index[i]);
            any = TRUE;
        }
    if (!any)
        g_string_append (s, " —");
    g_string_append (s, "    Axes :");
    for (int i = 0; i < ABS_CNT; i++)
        if (p->abs_index[i] >= 0)
            g_string_append_printf (s, " a%d %+.0f%%", p->abs_index[i], korin_pad_axis (p, i) * 100);
    for (int h = 0; h < 4; h++)
        if (p->hat_index[h] >= 0)
            g_string_append_printf (s, " h%d %d", p->hat_index[h], korin_pad_hat (p, h));
    gtk_label_set_text (GTK_LABEL (G.raw), s->str);
    g_string_free (s, TRUE);
}

/* =========================================================================================
 *  Configurer (une manette)
 * ========================================================================================= */

static void refresh (void);
static void wizard_next (void);
static void wizard_end (gboolean save);

/* ce qui vient de bouger devient la source de l'étape */
static char *
captured (KorinPad *p, const struct input_event *e)
{
    if (e->type == EV_KEY && e->value == 1 && e->code < KEY_MAX && p->key_index[e->code] >= 0)
        return g_strdup_printf ("b%d", p->key_index[e->code]);
    if (e->type != EV_ABS)
        return NULL;
    if (e->code >= ABS_HAT0X && e->code <= ABS_HAT3Y) {
        int h = (e->code - ABS_HAT0X) / 2, m = korin_pad_hat (p, h);
        return m && p->hat_index[h] >= 0 ? g_strdup_printf ("h%d.%d", p->hat_index[h], m) : NULL;
    }
    if (p->abs_index[e->code] < 0)
        return NULL;
    double v = korin_pad_axis (p, e->code);
    if (v < 0.6 && v > -0.6)
        return NULL;
    int n = p->abs_index[e->code];
    if (G.wizard >= FIRST_STICK)   /* un stick : l'axe, retourné s'il a bougé à l'envers */
        return g_strdup_printf (v > 0 ? "a%d" : "a%d~", n);
    if (p->rest[e->code] <= p->abs[e->code].minimum)   /* une gâchette : l'axe entier */
        return g_strdup_printf ("a%d", n);
    return g_strdup_printf (v > 0 ? "+a%d" : "-a%d", n);
}

static gboolean
neutral (KorinPad *p)
{
    for (int i = 0; i < KEY_MAX - BTN_MISC; i++)
        if (p->pressed[i])
            return FALSE;
    for (int i = 0; i < ABS_CNT; i++)
        if (p->abs_index[i] >= 0 && (korin_pad_axis (p, i) > 0.3 || korin_pad_axis (p, i) < -0.3))
            return FALSE;
    for (int h = 0; h < 4; h++)
        if (korin_pad_hat (p, h))
            return FALSE;
    return TRUE;
}

static gboolean
on_pad_input (GIOChannel *ch, GIOCondition cond, gpointer data)
{
    int slot = GPOINTER_TO_INT (data);
    KorinPad *p = slot == 0 ? &G.kbd : &G.pads[slot - 1];
    struct input_event ev[32];
    ssize_t n;

    if (cond & (G_IO_HUP | G_IO_ERR)) {
        G.watch[slot] = 0;
        return G_SOURCE_REMOVE;
    }
    while ((n = read (p->fd, ev, sizeof ev)) > 0) {
        for (size_t i = 0; i < n / sizeof ev[0]; i++) {
            korin_pad_feed (p, &ev[i]);
            if (G.wizard < 0 || p != cur_pad ())
                continue;
            if (G.wait_neutral) {
                G.wait_neutral = !neutral (p);
                continue;
            }
            char *src = captured (p, &ev[i]);
            if (src) {
                g_hash_table_insert (G.wmap, g_strdup (korin_pad_sdl[G.wizard]), src);
                G.wait_neutral = TRUE;
                wizard_next ();
            }
        }
    }
    if (G.root && p == cur_pad ()) {
        show_raw ();
        gtk_widget_queue_draw (G.drawing);
    }
    return G_SOURCE_CONTINUE;
}

static void
show_step (void)
{
    const char *t;
    g_autofree char *f = NULL;

    if (G.tab == 0)
        t = G.listen >= 0 ? "Appuyez sur la touche (Échap : annuler, Suppr : aucune touche)."
                          : "Touchez une ligne, puis la touche de ce bouton. Les touches gardent leur effet ; les jeux "
                            "et les émulateurs voient en plus une manette.";
    else if (G.wizard >= FIRST_STICK)
        t = f = g_strdup_printf ("Poussez %s, puis lâchez.   Échap : pas de stick. Retour arrière : abandon.", steps[G.wizard]);
    else if (G.wizard >= 0)
        t = f = g_strdup_printf ("Appuyez sur %s.   Échap : ce bouton n'existe pas. Retour arrière : abandon.", steps[G.wizard]);
    else if (cur_pad ())
        t = cur_pad ()->saved ? "Ce modèle est configuré. Configurer : le refaire, bouton par bouton."
                              : "Ce modèle a la disposition habituelle. Configurer : appuyer sur chaque bouton demandé.";
    else
        t = "Aucune manette vue ici : branchez-la.";
    gtk_label_set_text (GTK_LABEL (G.step), t);
}

static void
wizard_next (void)
{
    G.wizard++;
    if (G.wizard >= NT) {
        wizard_end (TRUE);
        return;
    }
    show_step ();
    refresh ();
}

static void
wizard_end (gboolean save)
{
    KorinPad *p = cur_pad ();
    g_autoptr (GError) err = NULL;

    G.wizard = -1;
    if (save && G.root && p) {
        if (korin_pad_db_save (p, G.wmap, &err)) {
            korin_pad_load_map (p);
            korin_applet_set_message (G.host, "Enregistré : les jeux l'utilisent à leur prochain lancement.", FALSE);
        } else
            korin_applet_set_message (G.host, err->message, TRUE);
    } else if (G.root)
        korin_applet_set_message (G.host, "Configuration abandonnée.", FALSE);
    g_clear_pointer (&G.wmap, g_hash_table_unref);
    if (!G.root)
        return;
    gtk_widget_set_sensitive (G.tabs, TRUE);
    show_step ();
    refresh ();
}

static void
start_wizard (void)
{
    KorinPad *p = cur_pad ();

    if (!p || G.wizard >= 0)
        return;
    for (int i = 0; i < ABS_CNT; i++)   /* (le repos : maintenant, manette lâchée) */
        if (p->abs_index[i] >= 0)
            p->rest[i] = p->abs[i].value;
    G.wmap = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
    G.wait_neutral = FALSE;
    gtk_widget_set_sensitive (G.tabs, FALSE);
    korin_applet_set_message (G.host, NULL, FALSE);
    wizard_next ();
}

static void
on_forget (GtkButton *b, gpointer data)
{
    KorinPad *p = cur_pad ();
    g_autoptr (GError) err = NULL;

    if (!p || G.tab == 0)
        return;
    if (!korin_pad_db_save (p, NULL, &err)) {
        korin_applet_set_message (G.host, err->message, TRUE);
        return;
    }
    korin_pad_load_map (p);
    korin_applet_set_message (G.host, "Ce modèle est oublié : il reprend la disposition habituelle.", FALSE);
    show_step ();
    refresh ();
}

/* =========================================================================================
 *  Le clavier : Échap, Retour arrière (Configurer) ; la touche d'un bouton (Clavier)
 * ========================================================================================= */

static gboolean
on_key (GtkEventControllerKey *k, guint keyval, guint code, GdkModifierType st, gpointer data)
{
    if (G.wizard >= 0) {
        if (keyval == GDK_KEY_Escape) {
            wizard_next ();
            return TRUE;
        }
        if (keyval == GDK_KEY_BackSpace) {
            wizard_end (FALSE);
            return TRUE;
        }
        return FALSE;
    }
    if (G.listen < 0)
        return FALSE;
    int b = G.listen;
    G.listen = -1;
    if (keyval != GDK_KEY_Escape) {
        g_free (G.kkeys[b]);
        /* (le code matériel de GDK sous Wayland : le code evdev + 8) */
        G.kkeys[b] = keyval == GDK_KEY_Delete ? g_strdup ("none") : korin_padkeys_name ((int) code - 8);
        kbd_save ();
    }
    show_step ();
    refresh ();
    return TRUE;
}

static void
on_key_button (GtkButton *btn, gpointer data)
{
    G.listen = GPOINTER_TO_INT (data);
    show_step ();
    refresh ();
}

static void
on_enabled (GtkCheckButton *b, gpointer data)
{
    if (!G.loading)
        kbd_save ();
}

/* =========================================================================================
 *  Les manettes, les onglets, la grille
 * ========================================================================================= */

static void
refresh (void)
{
    GtkWidget *c;
    KorinPad *p = cur_pad ();

    while ((c = gtk_widget_get_first_child (G.grid)))
        gtk_grid_remove (GTK_GRID (G.grid), c);
    if (G.tab == 0) {   /* Clavier : deux colonnes, la touche de chaque bouton */
        for (int b = 0; b < KORIN_PADKEYS_NB; b++) {
            GtkWidget *l = gtk_label_new (labels[b]);
            GtkWidget *k = gtk_button_new_with_label (G.listen == b ? "…" : G.kkeys[b]);
            gtk_label_set_xalign (GTK_LABEL (l), 0);
            gtk_widget_add_css_class (k, "korin-key");
            if (G.listen == b)
                gtk_widget_add_css_class (k, "asked");
            gtk_widget_set_size_request (k, 110, -1);
            g_signal_connect (k, "clicked", G_CALLBACK (on_key_button), GINT_TO_POINTER (b));
            gtk_grid_attach (GTK_GRID (G.grid), l, (b / 9) * 2, b % 9, 1, 1);
            gtk_grid_attach (GTK_GRID (G.grid), k, (b / 9) * 2 + 1, b % 9, 1, 1);
        }
    } else {   /* une manette : trois colonnes, la source de chaque bouton */
        GHashTable *map = G.wizard >= 0 ? G.wmap : p ? p->map : NULL;
        for (int t = 0; t < NT; t++) {
            GtkWidget *l = gtk_label_new (labels[t]);
            const char *src = map ? g_hash_table_lookup (map, korin_pad_sdl[t]) : NULL;
            GtkWidget *v = gtk_label_new (src ? src : "none");
            gtk_label_set_xalign (GTK_LABEL (l), 0);
            gtk_widget_add_css_class (v, "korin-key");
            gtk_widget_set_size_request (v, 90, -1);
            if (t == G.wizard)
                gtk_widget_add_css_class (v, "asked");
            gtk_grid_attach (GTK_GRID (G.grid), l, (t / 7) * 2, t % 7, 1, 1);
            gtk_grid_attach (GTK_GRID (G.grid), v, (t / 7) * 2 + 1, t % 7, 1, 1);
        }
    }
    gtk_widget_set_visible (G.enabled, G.tab == 0);
    gtk_widget_set_visible (G.forget, G.tab != 0);
    gtk_widget_set_sensitive (G.forget, p && p->saved && G.wizard < 0);
    korin_applet_set_button (G.host, G.tab == 0 ? "Par défaut" : "Configurer");
    show_raw ();
    gtk_widget_queue_draw (G.drawing);
}

static void
on_tab (GtkToggleButton *b, gpointer data)
{
    if (!gtk_toggle_button_get_active (b))
        return;
    G.tab = GPOINTER_TO_INT (data);
    G.listen = -1;
    korin_applet_set_message (G.host, NULL, FALSE);
    show_step ();
    refresh ();
}

static void
fill_tabs (void)
{
    GtkWidget *c, *group = NULL;

    while ((c = gtk_widget_get_first_child (G.tabs)))
        gtk_box_remove (GTK_BOX (G.tabs), c);
    for (int i = 0; i <= MAX (G.npads, 1); i++) {
        g_autofree char *t = i ? g_strdup_printf ("Manette %d", i) : g_strdup ("Clavier");
        GtkWidget *b = gtk_toggle_button_new_with_label (t);
        gtk_widget_add_css_class (b, "korin-tab");
        if (i && i <= G.npads)
            gtk_widget_set_tooltip_text (b, G.pads[i - 1].name);
        if (group)
            gtk_toggle_button_set_group (GTK_TOGGLE_BUTTON (b), GTK_TOGGLE_BUTTON (group));
        else
            group = b;
        gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (b), i == G.tab);
        g_signal_connect (b, "toggled", G_CALLBACK (on_tab), GINT_TO_POINTER (i));
        gtk_box_append (GTK_BOX (G.tabs), b);
    }
    show_step ();
    refresh ();
}

static void
attach (int slot, KorinPad *p)
{
    GIOChannel *ch = g_io_channel_unix_new (p->fd);
    G.watch[slot] = g_io_add_watch (ch, G_IO_IN | G_IO_HUP | G_IO_ERR, on_pad_input, GINT_TO_POINTER (slot));
    g_io_channel_unref (ch);
}

static void
close_all (void)
{
    for (int i = 0; i <= PADS_MAX; i++) {
        if (G.watch[i])
            g_source_remove (G.watch[i]);
        G.watch[i] = 0;
    }
    if (G.kbd.path)
        korin_pad_close (&G.kbd);
    for (int i = 0; i < G.npads; i++)
        korin_pad_close (&G.pads[i]);
    G.npads = 0;
}

static void
scan (void)
{
    g_autoptr (GDir) d = g_dir_open ("/dev/input", 0, NULL);
    g_autoptr (GPtrArray) paths = g_ptr_array_new_with_free_func (g_free);
    const char *n;

    if (G.wizard >= 0)
        return;
    close_all ();
    while (d && (n = g_dir_read_name (d)))
        if (g_str_has_prefix (n, "event"))
            g_ptr_array_add (paths, g_build_filename ("/dev/input", n, NULL));
    g_ptr_array_sort_values (paths, (GCompareFunc) g_strcmp0);
    for (guint i = 0; i < paths->len; i++) {
        KorinPad p;
        if (!korin_pad_open (&p, paths->pdata[i]))
            continue;
        if (p.keyboard && !G.kbd.path) {
            G.kbd = p;
            attach (0, &G.kbd);
        } else if (!p.keyboard && G.npads < PADS_MAX) {
            G.pads[G.npads] = p;
            attach (G.npads + 1, &G.pads[G.npads]);
            G.npads++;
        } else
            korin_pad_close (&p);
    }
    if (G.tab > MAX (G.npads, 1))
        G.tab = 0;
    if (G.root)
        fill_tabs ();
}

static gboolean
scan_cb (gpointer data)
{
    G.scan_id = 0;
    scan ();
    return G_SOURCE_REMOVE;
}

static void
on_input_dir (GFileMonitor *m, GFile *f, GFile *o, GFileMonitorEvent ev, gpointer data)
{
    if (ev != G_FILE_MONITOR_EVENT_CREATED && ev != G_FILE_MONITOR_EVENT_DELETED)   /* (un changement de droits : rien) */
        return;
    if (!G.scan_id)   /* (une manette branchée : udev donne les droits un peu après) */
        G.scan_id = g_timeout_add (600, scan_cb, NULL);
}

static GtkWidget *
build (KorinAppletHost *host)
{
    G.host = host;
    G.kbd.fd = -1;
    G.root = gtk_box_new (GTK_ORIENTATION_VERTICAL, 10);

    G.tabs = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_box_append (GTK_BOX (G.root), G.tabs);

    GtkWidget *top = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 16);
    G.drawing = gtk_drawing_area_new ();
    gtk_drawing_area_set_content_width (GTK_DRAWING_AREA (G.drawing), 304);
    gtk_drawing_area_set_content_height (GTK_DRAWING_AREA (G.drawing), 130);
    gtk_drawing_area_set_draw_func (GTK_DRAWING_AREA (G.drawing), draw_pad, NULL, NULL);
    gtk_box_append (GTK_BOX (top), G.drawing);
    GtkWidget *side = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_valign (side, GTK_ALIGN_CENTER);
    G.enabled = gtk_check_button_new_with_label ("Manette clavier en service");
    g_signal_connect (G.enabled, "toggled", G_CALLBACK (on_enabled), NULL);
    G.forget = gtk_button_new_with_label ("Oublier");
    g_signal_connect (G.forget, "clicked", G_CALLBACK (on_forget), NULL);
    gtk_box_append (GTK_BOX (side), G.enabled);
    gtk_box_append (GTK_BOX (side), G.forget);
    gtk_box_append (GTK_BOX (top), side);
    gtk_box_append (GTK_BOX (G.root), top);

    G.raw = korin_applet_hint ("");
    gtk_box_append (GTK_BOX (G.root), G.raw);
    G.grid = gtk_grid_new ();
    gtk_grid_set_row_spacing (GTK_GRID (G.grid), 4);
    gtk_grid_set_column_spacing (GTK_GRID (G.grid), 16);
    gtk_box_append (GTK_BOX (G.root), G.grid);
    G.step = korin_applet_hint ("");
    gtk_label_set_wrap (GTK_LABEL (G.step), TRUE);
    gtk_box_append (GTK_BOX (G.root), G.step);

    G.keys = gtk_event_controller_key_new ();
    gtk_event_controller_set_propagation_phase (G.keys, GTK_PHASE_CAPTURE);
    g_signal_connect (G.keys, "key-pressed", G_CALLBACK (on_key), NULL);
    gtk_widget_add_controller (GTK_WIDGET (korin_applet_window (host)), G.keys);

    g_autoptr (GFile) dir = g_file_new_for_path ("/dev/input");
    G.mon = g_file_monitor_directory (dir, G_FILE_MONITOR_NONE, NULL, NULL);
    if (G.mon)
        g_signal_connect (G.mon, "changed", G_CALLBACK (on_input_dir), NULL);
    kbd_load ();
    scan ();
    fill_tabs ();
    return G.root;
}

/* le bouton du bas : Par défaut (Clavier) ou Configurer (une manette) */
static void
apply (KorinAppletHost *host)
{
    if (G.tab != 0) {
        start_wizard ();
        return;
    }
    for (int b = 0; b < KORIN_PADKEYS_NB; b++) {
        g_free (G.kkeys[b]);
        G.kkeys[b] = g_strdup (korin_padkeys_defaults[b]);
    }
    kbd_save ();
    korin_applet_set_message (host, "Les touches de départ sont remises.", FALSE);
    refresh ();
}

static void
close_pane (void)
{
    G.root = NULL;
    if (G.wizard >= 0)
        wizard_end (FALSE);
    G.listen = -1;
    if (G.keys)
        gtk_widget_remove_controller (GTK_WIDGET (korin_applet_window (G.host)), G.keys);
    G.keys = NULL;
    close_all ();
    if (G.scan_id)
        g_source_remove (G.scan_id);
    G.scan_id = 0;
    g_clear_object (&G.mon);
}

const int korin_applet_abi = KORIN_APPLET_ABI;
const KorinApplet korin_applet = {
    .name = "padconf", .label = "Manette", .title = "Manette", .icon = "padconf", .order = 80,
    .subtitle = "Les boutons de la manette et du clavier, pour les jeux et les émulateurs.",
    .build = build, .apply = apply, .close = close_pane,
};
