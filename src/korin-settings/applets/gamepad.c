/* Réglages › Manette (comme le volet Manette de Korin OS, src/apps/control/applets/padconf.cpp). Sous Linux,
 * les jeux et les émulateurs lisent les manettes par SDL, qui les reconnaît par une ligne de correspondance
 * (« GUID,nom,a:b0,b:b1,…,platform:Linux, ») : le volet en écrit une par modèle dans
 * ~/.config/korin/gamecontrollerdb.txt, que la session donne à SDL (SDL_GAMECONTROLLERCONFIG_FILE,
 * korin-session).
 *   * un onglet par manette branchée (3 au plus) : ce qu'elle envoie en direct (la manette dessinée, ses
 *     boutons et ses axes bruts) ;
 *   * Configurer : appuyer sur chaque bouton demandé, puis pousser les sticks ; Échap : ce bouton n'existe
 *     pas ; Retour arrière : abandon ; Oublier retire la ligne du modèle.
 * (L'onglet Clavier de Korin OS n'a pas d'équivalent : rien ne lit le clavier comme une manette.)
 * Les manettes se lisent dans /dev/input/event* (evdev), numérotées comme SDL les numérote. */
#include <fcntl.h>
#include <linux/input.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "korin-applet.h"

#define PADS_MAX 3
#define BITS(n) (((n) + 63) / 64)
#define TEST(a, b) (((a)[(b) / 64] >> ((b) % 64)) & 1)

/* les boutons du volet (l'ordre de Korin OS), leur nom pour SDL et pour l'assistant */
typedef struct {
    const char *sdl, *label, *step;
} Target;

static const Target targets[] = {
    { "dpup", "Haut", "le HAUT de la croix" },
    { "dpdown", "Bas", "le BAS de la croix" },
    { "dpleft", "Gauche", "la GAUCHE de la croix" },
    { "dpright", "Droite", "la DROITE de la croix" },
    { "a", "A (bas)", "le bouton du BAS (Xbox A)" },
    { "b", "B (droite)", "le bouton de DROITE (Xbox B)" },
    { "x", "X (gauche)", "le bouton de GAUCHE (Xbox X)" },
    { "y", "Y (haut)", "le bouton du HAUT (Xbox Y)" },
    { "leftshoulder", "L", "l'épaule GAUCHE (L)" },
    { "rightshoulder", "R", "l'épaule DROITE (R)" },
    { "lefttrigger", "L2", "la gâchette GAUCHE (L2)" },
    { "righttrigger", "R2", "la gâchette DROITE (R2)" },
    { "back", "Sélection", "SELECT" },
    { "start", "Start", "START" },
    { "leftstick", "L3", "le clic du stick GAUCHE (L3)" },
    { "rightstick", "R3", "le clic du stick DROIT (R3)" },
    { "guide", "Début", "HOME" },
    /* les sticks : un axe chacun */
    { "leftx", "Stick gauche ↔", "le stick GAUCHE vers la DROITE" },
    { "lefty", "Stick gauche ↕", "le stick GAUCHE vers le BAS" },
    { "rightx", "Stick droit ↔", "le stick DROIT vers la DROITE" },
    { "righty", "Stick droit ↕", "le stick DROIT vers le BAS" },
};
#define NT G_N_ELEMENTS (targets)
#define FIRST_STICK 17

/* la manette dessinée (gp_shape de Korin OS) : la cible, sa place, sa taille, son texte */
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

typedef struct {
    char *path, *name, guid[33];
    int fd;
    guint watch;
    int key_index[KEY_MAX];       /* code -> numéro SDL du bouton (-1) */
    int abs_index[ABS_CNT];       /* code -> numéro SDL de l'axe (-1) */
    int hat_index[4];             /* chapeau 0..3 -> numéro SDL (-1) */
    int nbuttons, naxes;
    struct input_absinfo abs[ABS_CNT];
    int rest[ABS_CNT];            /* la valeur au repos */
    gboolean pressed[KEY_MAX - BTN_MISC];
    GHashTable *map;              /* cible SDL -> source (« b3 », « h0.1 », « a2 », « +a1 ») */
} Pad;

static struct {
    KorinAppletHost *host;
    Pad pads[PADS_MAX];
    int npads, cur;
    GtkWidget *root, *tabs, *body, *drawing, *raw, *grid, *step, *config, *forget;
    GtkEventController *keys;
    int wizard;                   /* l'étape (-1 : pas d'assistant) */
    gboolean wait_neutral;
    GHashTable *wmap;
    GFileMonitor *mon;
} G = { .wizard = -1 };

/* ---- le fichier de correspondances ---- */

static char *
db_path (void)
{
    return g_build_filename (g_get_user_config_dir (), "korin", "gamecontrollerdb.txt", NULL);
}

/* (les octets 4 à 7 du GUID : un CRC du nom chez les SDL récents, ignoré à la comparaison) */
static gboolean
same_guid (const char *a, const char *b)
{
    return strlen (a) >= 32 && strlen (b) >= 32 && !strncmp (a, b, 4) && !strncmp (a + 8, b + 8, 24);
}

static void
load_map (Pad *p)
{
    g_autofree char *path = db_path ();
    g_autofree char *data = NULL;

    g_clear_pointer (&p->map, g_hash_table_unref);
    p->map = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
    if (!g_file_get_contents (path, &data, NULL, NULL))
        return;
    g_auto (GStrv) lines = g_strsplit (data, "\n", -1);
    for (int i = 0; lines[i]; i++) {
        if (!same_guid (lines[i], p->guid))
            continue;
        g_auto (GStrv) f = g_strsplit (lines[i], ",", -1);
        for (int k = 2; f[0] && f[1] && f[k]; k++) {
            char *c = strchr (f[k], ':');
            if (c && strncmp (f[k], "platform", 8))
                g_hash_table_insert (p->map, g_strndup (f[k], c - f[k]), g_strdup (c + 1));
        }
    }
}

static gboolean
save_line (Pad *p, GHashTable *map, GError **error)
{
    g_autofree char *path = db_path ();
    g_autofree char *dir = g_path_get_dirname (path);
    g_autofree char *data = NULL;
    GString *out = g_string_new (NULL);

    g_file_get_contents (path, &data, NULL, NULL);
    g_auto (GStrv) lines = g_strsplit (data ? data : "", "\n", -1);
    for (int i = 0; lines[i]; i++)
        if (*lines[i] && !same_guid (lines[i], p->guid))
            g_string_append_printf (out, "%s\n", lines[i]);
    if (map) {
        g_autofree char *name = g_strdelimit (g_strdup (p->name), ",", ' ');
        g_string_append_printf (out, "%s,%s,", p->guid, name);
        for (guint t = 0; t < NT; t++) {
            const char *src = g_hash_table_lookup (map, targets[t].sdl);
            if (src)
                g_string_append_printf (out, "%s:%s,", targets[t].sdl, src);
        }
        g_string_append (out, "platform:Linux,\n");
    }
    g_mkdir_with_parents (dir, 0755);
    gboolean ok = g_file_set_contents (path, out->str, -1, error);
    g_string_free (out, TRUE);
    return ok;
}

/* ---- les manettes ---- */

static void
pad_close (Pad *p)
{
    if (p->watch)
        g_source_remove (p->watch);
    if (p->fd >= 0)
        close (p->fd);
    g_free (p->path);
    g_free (p->name);
    g_clear_pointer (&p->map, g_hash_table_unref);
    memset (p, 0, sizeof *p);
    p->fd = -1;
}

static gboolean
pad_open (Pad *p, const char *path)
{
    guint64 keys[BITS (KEY_MAX)] = { 0 }, abs[BITS (ABS_CNT)] = { 0 };
    struct input_id id;
    char name[128] = "";
    int fd = open (path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);

    if (fd < 0)
        return FALSE;
    if (ioctl (fd, EVIOCGBIT (EV_KEY, sizeof keys), keys) < 0 || (!TEST (keys, BTN_GAMEPAD) && !TEST (keys, BTN_JOYSTICK)) ||
        ioctl (fd, EVIOCGID, &id) < 0) {
        close (fd);
        return FALSE;
    }
    ioctl (fd, EVIOCGBIT (EV_ABS, sizeof abs), abs);
    ioctl (fd, EVIOCGNAME (sizeof name - 1), name);
    memset (p, 0, sizeof *p);
    p->fd = fd;
    p->path = g_strdup (path);
    p->name = g_strdup (*name ? name : "Manette");
    unsigned char g[16] = { id.bustype & 0xff, id.bustype >> 8, 0, 0, id.vendor & 0xff, id.vendor >> 8, 0, 0,
                            id.product & 0xff, id.product >> 8, 0, 0, id.version & 0xff, id.version >> 8, 0, 0 };
    for (int i = 0; i < 16; i++)
        g_snprintf (p->guid + 2 * i, 3, "%02x", g[i]);

    /* les numéros de SDL (src/joystick/linux) : les boutons de BTN_JOYSTICK à KEY_MAX, puis de BTN_MISC ;
     * les axes hors chapeaux ; les chapeaux présents */
    for (int i = 0; i < KEY_MAX; i++)
        p->key_index[i] = -1;
    for (int i = BTN_JOYSTICK; i < KEY_MAX; i++)
        if (TEST (keys, i))
            p->key_index[i] = p->nbuttons++;
    for (int i = BTN_MISC; i < BTN_JOYSTICK; i++)
        if (TEST (keys, i))
            p->key_index[i] = p->nbuttons++;
    for (int i = 0; i < ABS_CNT; i++)
        p->abs_index[i] = -1;
    for (int i = 0; i < ABS_MAX; i++) {
        if (i == ABS_HAT0X) {
            i = ABS_HAT3Y;
            continue;
        }
        if (TEST (abs, i)) {
            ioctl (fd, EVIOCGABS (i), &p->abs[i]);
            p->rest[i] = p->abs[i].value;
            p->abs_index[i] = p->naxes++;
        }
    }
    int nh = 0;
    for (int h = 0; h < 4; h++) {
        p->hat_index[h] = -1;
        if (TEST (abs, ABS_HAT0X + 2 * h) || TEST (abs, ABS_HAT0Y + 2 * h))
            p->hat_index[h] = nh++;
    }
    load_map (p);
    return TRUE;
}

/* ---- l'état en direct ---- */

static int
hat_mask (Pad *p, int h)
{
    int x = p->abs[ABS_HAT0X + 2 * h].value, y = p->abs[ABS_HAT0Y + 2 * h].value;
    return (y < 0 ? 1 : 0) | (x > 0 ? 2 : 0) | (y > 0 ? 4 : 0) | (x < 0 ? 8 : 0);
}

/* -1..1 : l'écart au repos, rapporté à la course */
static double
axis_norm (Pad *p, int code)
{
    struct input_absinfo *a = &p->abs[code];
    double span = a->value >= p->rest[code] ? a->maximum - p->rest[code] : p->rest[code] - a->minimum;
    return span > 0 ? (a->value - p->rest[code]) / span : 0;
}

static int
code_of_axis (Pad *p, int n)
{
    for (int i = 0; i < ABS_CNT; i++)
        if (p->abs_index[i] == n)
            return i;
    return -1;
}

static gboolean
source_active (Pad *p, const char *src)
{
    int n, m;
    if (!src)
        return FALSE;
    if (sscanf (src, "b%d", &n) == 1) {
        for (int i = BTN_MISC; i < KEY_MAX; i++)
            if (p->key_index[i] == n)
                return p->pressed[i - BTN_MISC];
    } else if (sscanf (src, "h%d.%d", &n, &m) == 2) {
        for (int h = 0; h < 4; h++)
            if (p->hat_index[h] == n)
                return (hat_mask (p, h) & m) != 0;
    } else {
        int sign = *src == '+' ? 1 : *src == '-' ? -1 : 0;
        if (sscanf (src + (sign != 0), "a%d", &n) == 1) {
            int c = code_of_axis (p, n);
            double v = c >= 0 ? axis_norm (p, c) : 0;
            return sign ? v * sign > 0.5 : (v > 0.5 || v < -0.5);
        }
    }
    return FALSE;
}

static void
draw_pad (GtkDrawingArea *area, cairo_t *cr, int w, int h, gpointer data)
{
    Pad *p = G.npads ? &G.pads[G.cur] : NULL;
    GtkWidget *wd = GTK_WIDGET (area);
    GdkRGBA fg, accent;
    double ox = (w - 300) / 2.0, oy = 4;

    gtk_widget_get_color (wd, &fg);
    gdk_rgba_parse (&accent, "#3B82F6");
    GHashTable *map = G.wizard >= 0 ? G.wmap : p ? p->map : NULL;
    for (guint i = 0; i < G_N_ELEMENTS (shape); i++) {
        double x = ox + shape[i].dx, y = oy + shape[i].dy, bw = shape[i].w, bh = shape[i].h, r = MIN (bh / 2, 6);
        gboolean on = p && map && source_active (p, g_hash_table_lookup (map, targets[shape[i].t].sdl));
        gboolean asked = G.wizard == shape[i].t;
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
show_raw (Pad *p)
{
    GString *s = g_string_new ("Boutons :");
    gboolean any = FALSE;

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
            g_string_append_printf (s, " a%d %+.0f%%", p->abs_index[i], axis_norm (p, i) * 100);
    for (int h = 0; h < 4; h++)
        if (p->hat_index[h] >= 0)
            g_string_append_printf (s, " h%d %d", p->hat_index[h], hat_mask (p, h));
    gtk_label_set_text (GTK_LABEL (G.raw), s->str);
    g_string_free (s, TRUE);
}

static void refresh_grid (void);
static void wizard_next (void);

/* l'assistant : ce qui vient de bouger devient la source de l'étape */
static char *
captured (Pad *p, struct input_event *e)
{
    if (e->type == EV_KEY && e->value == 1 && e->code < KEY_MAX && p->key_index[e->code] >= 0)
        return g_strdup_printf ("b%d", p->key_index[e->code]);
    if (e->type != EV_ABS)
        return NULL;
    if (e->code >= ABS_HAT0X && e->code <= ABS_HAT3Y) {
        int h = (e->code - ABS_HAT0X) / 2, m = hat_mask (p, h);
        return m && p->hat_index[h] >= 0 ? g_strdup_printf ("h%d.%d", p->hat_index[h], m) : NULL;
    }
    if (p->abs_index[e->code] < 0)
        return NULL;
    double v = axis_norm (p, e->code);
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
neutral (Pad *p)
{
    for (int i = 0; i < KEY_MAX - BTN_MISC; i++)
        if (p->pressed[i])
            return FALSE;
    for (int i = 0; i < ABS_CNT; i++)
        if (p->abs_index[i] >= 0 && (axis_norm (p, i) > 0.3 || axis_norm (p, i) < -0.3))
            return FALSE;
    for (int h = 0; h < 4; h++)
        if (hat_mask (p, h))
            return FALSE;
    return TRUE;
}

static gboolean
on_pad_input (GIOChannel *ch, GIOCondition cond, gpointer data)
{
    Pad *p = data;
    struct input_event ev[32];
    ssize_t n;

    if (cond & (G_IO_HUP | G_IO_ERR)) {
        p->watch = 0;
        return G_SOURCE_REMOVE;
    }
    while ((n = read (p->fd, ev, sizeof ev)) > 0) {
        for (size_t i = 0; i < n / sizeof ev[0]; i++) {
            struct input_event *e = &ev[i];
            if (e->type == EV_KEY && e->code >= BTN_MISC && e->code < KEY_MAX)
                p->pressed[e->code - BTN_MISC] = e->value != 0;
            else if (e->type == EV_ABS && e->code < ABS_CNT)
                p->abs[e->code].value = e->value;
            if (G.wizard < 0 || p != &G.pads[G.cur])
                continue;
            if (G.wait_neutral) {
                G.wait_neutral = !neutral (p);
                continue;
            }
            char *src = captured (p, e);
            if (src) {
                g_hash_table_insert (G.wmap, g_strdup (targets[G.wizard].sdl), src);
                G.wait_neutral = TRUE;
                wizard_next ();
            }
        }
    }
    if (G.root && p == &G.pads[G.cur]) {
        show_raw (p);
        gtk_widget_queue_draw (G.drawing);
    }
    return G_SOURCE_CONTINUE;
}

static void
watch_pad (Pad *p)
{
    GIOChannel *ch = g_io_channel_unix_new (p->fd);
    p->watch = g_io_add_watch (ch, G_IO_IN | G_IO_HUP | G_IO_ERR, on_pad_input, p);
    g_io_channel_unref (ch);
}

/* ---- l'affichage ---- */

static void
refresh_grid (void)
{
    GtkWidget *c;
    Pad *p = G.npads ? &G.pads[G.cur] : NULL;
    GHashTable *map = G.wizard >= 0 ? G.wmap : p ? p->map : NULL;

    while ((c = gtk_widget_get_first_child (G.grid)))
        gtk_grid_remove (GTK_GRID (G.grid), c);
    for (guint t = 0; t < NT; t++) {
        GtkWidget *l = gtk_label_new (targets[t].label);
        const char *src = map ? g_hash_table_lookup (map, targets[t].sdl) : NULL;
        GtkWidget *v = gtk_label_new (src ? src : "none");
        gtk_label_set_xalign (GTK_LABEL (l), 0);
        gtk_widget_add_css_class (v, "korin-key");
        gtk_widget_set_size_request (v, 90, -1);
        if ((int) t == G.wizard)
            gtk_widget_add_css_class (v, "asked");
        gtk_grid_attach (GTK_GRID (G.grid), l, (t / 7) * 2, t % 7, 1, 1);
        gtk_grid_attach (GTK_GRID (G.grid), v, (t / 7) * 2 + 1, t % 7, 1, 1);
    }
}

static void
show_step (void)
{
    if (G.wizard < 0) {
        gtk_label_set_text (GTK_LABEL (G.step),
                            G.npads ? "Configurer : appuyer sur chaque bouton demandé. Les jeux et les émulateurs (SDL) "
                                      "utilisent ce qui est enregistré."
                                    : "Aucune manette vue ici : branchez-la.");
        return;
    }
    g_autofree char *t = g_strdup_printf ("Appuyez sur %s.   Échap : ce bouton n'existe pas. Retour arrière : abandon.",
                                          targets[G.wizard].step);
    if (G.wizard >= FIRST_STICK) {
        g_free (t);
        t = g_strdup_printf ("Poussez %s, puis lâchez.   Échap : pas de stick. Retour arrière : abandon.",
                             targets[G.wizard].step);
    }
    gtk_label_set_text (GTK_LABEL (G.step), t);
}

static void wizard_end (gboolean save);

static void
wizard_next (void)
{
    G.wizard++;
    if (G.wizard >= (int) NT) {
        wizard_end (TRUE);
        return;
    }
    show_step ();
    refresh_grid ();
    gtk_widget_queue_draw (G.drawing);
}

static gboolean
on_key (GtkEventControllerKey *k, guint keyval, guint code, GdkModifierType st, gpointer data)
{
    if (G.wizard < 0)
        return FALSE;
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

static void
wizard_end (gboolean save)
{
    Pad *p = &G.pads[G.cur];
    g_autoptr (GError) err = NULL;

    G.wizard = -1;
    if (G.keys) {
        gtk_widget_remove_controller (GTK_WIDGET (korin_applet_window (G.host)), G.keys);
        G.keys = NULL;
    }
    if (save && G.root) {
        if (save_line (p, G.wmap, &err)) {
            load_map (p);
            korin_applet_set_message (G.host, "Enregistré : les jeux l'utilisent à leur prochain lancement.", FALSE);
        } else
            korin_applet_set_message (G.host, err->message, TRUE);
    } else if (G.root)
        korin_applet_set_message (G.host, "Configuration abandonnée.", FALSE);
    g_clear_pointer (&G.wmap, g_hash_table_unref);
    if (!G.root)
        return;
    gtk_widget_set_sensitive (G.config, TRUE);
    gtk_widget_set_sensitive (G.tabs, TRUE);
    show_step ();
    refresh_grid ();
    gtk_widget_queue_draw (G.drawing);
}

static void
on_config (GtkButton *b, gpointer data)
{
    Pad *p = &G.pads[G.cur];

    if (!G.npads)
        return;
    for (int i = 0; i < ABS_CNT; i++)   /* (le repos : maintenant, manette lâchée) */
        if (p->abs_index[i] >= 0)
            p->rest[i] = p->abs[i].value;
    G.wmap = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
    G.wizard = -1;
    G.wait_neutral = FALSE;
    G.keys = gtk_event_controller_key_new ();
    gtk_event_controller_set_propagation_phase (G.keys, GTK_PHASE_CAPTURE);
    g_signal_connect (G.keys, "key-pressed", G_CALLBACK (on_key), NULL);
    gtk_widget_add_controller (GTK_WIDGET (korin_applet_window (G.host)), G.keys);
    gtk_widget_set_sensitive (G.config, FALSE);
    gtk_widget_set_sensitive (G.tabs, FALSE);
    korin_applet_set_message (G.host, NULL, FALSE);
    wizard_next ();
}

static void
on_forget (GtkButton *b, gpointer data)
{
    Pad *p = &G.pads[G.cur];
    g_autoptr (GError) err = NULL;

    if (!G.npads)
        return;
    if (!save_line (p, NULL, &err)) {
        korin_applet_set_message (G.host, err->message, TRUE);
        return;
    }
    load_map (p);
    korin_applet_set_message (G.host, "Ce modèle est oublié : SDL reprend ce qu'il connaît.", FALSE);
    refresh_grid ();
    gtk_widget_queue_draw (G.drawing);
}

static void scan (void);

static void
on_tab (GtkToggleButton *b, gpointer data)
{
    if (!gtk_toggle_button_get_active (b))
        return;
    G.cur = GPOINTER_TO_INT (data);
    refresh_grid ();
    gtk_widget_queue_draw (G.drawing);
    if (G.npads)
        show_raw (&G.pads[G.cur]);
}

static void
fill_tabs (void)
{
    GtkWidget *c, *group = NULL;

    while ((c = gtk_widget_get_first_child (G.tabs)))
        gtk_box_remove (GTK_BOX (G.tabs), c);
    for (int i = 0; i < MAX (G.npads, 1); i++) {
        g_autofree char *t = g_strdup_printf ("Manette %d", i + 1);
        GtkWidget *b = gtk_toggle_button_new_with_label (t);
        gtk_widget_add_css_class (b, "korin-tab");
        if (i < G.npads)
            gtk_widget_set_tooltip_text (b, G.pads[i].name);
        if (group)
            gtk_toggle_button_set_group (GTK_TOGGLE_BUTTON (b), GTK_TOGGLE_BUTTON (group));
        else
            group = b;
        gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (b), i == G.cur);
        g_signal_connect (b, "toggled", G_CALLBACK (on_tab), GINT_TO_POINTER (i));
        gtk_box_append (GTK_BOX (G.tabs), b);
    }
    gtk_widget_set_sensitive (G.config, G.npads > 0);
    gtk_widget_set_sensitive (G.forget, G.npads > 0);
    gtk_label_set_text (GTK_LABEL (G.raw), "");
    if (G.npads)
        show_raw (&G.pads[G.cur]);
    show_step ();
    refresh_grid ();
    gtk_widget_queue_draw (G.drawing);
}

static void
scan (void)
{
    g_autoptr (GDir) d = g_dir_open ("/dev/input", 0, NULL);
    const char *n;
    g_autoptr (GPtrArray) paths = g_ptr_array_new_with_free_func (g_free);

    if (G.wizard >= 0)
        return;
    for (int i = 0; i < G.npads; i++)
        pad_close (&G.pads[i]);
    G.npads = 0;
    while (d && (n = g_dir_read_name (d)))
        if (g_str_has_prefix (n, "event"))
            g_ptr_array_add (paths, g_build_filename ("/dev/input", n, NULL));
    g_ptr_array_sort_values (paths, (GCompareFunc) g_strcmp0);
    for (guint i = 0; i < paths->len && G.npads < PADS_MAX; i++)
        if (pad_open (&G.pads[G.npads], paths->pdata[i]))
            watch_pad (&G.pads[G.npads++]);
    if (G.cur >= MAX (G.npads, 1))
        G.cur = 0;
    if (G.root)
        fill_tabs ();
}

static guint scan_id;

static gboolean
scan_cb (gpointer data)
{
    scan_id = 0;
    scan ();
    return G_SOURCE_REMOVE;
}

static void
on_input_dir (GFileMonitor *m, GFile *f, GFile *o, GFileMonitorEvent ev, gpointer data)
{
    if (!scan_id)   /* (une manette branchée : udev donne les droits un peu après) */
        scan_id = g_timeout_add (600, scan_cb, NULL);
}

static GtkWidget *
build (KorinAppletHost *host)
{
    G.host = host;
    for (int i = 0; i < PADS_MAX; i++)
        if (!G.pads[i].path)
            G.pads[i].fd = -1;
    G.root = gtk_box_new (GTK_ORIENTATION_VERTICAL, 10);

    G.tabs = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_box_append (GTK_BOX (G.root), G.tabs);

    GtkWidget *top = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 16);
    G.drawing = gtk_drawing_area_new ();
    gtk_drawing_area_set_content_width (GTK_DRAWING_AREA (G.drawing), 304);
    gtk_drawing_area_set_content_height (GTK_DRAWING_AREA (G.drawing), 130);
    gtk_drawing_area_set_draw_func (GTK_DRAWING_AREA (G.drawing), draw_pad, NULL, NULL);
    gtk_box_append (GTK_BOX (top), G.drawing);
    GtkWidget *btns = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_valign (btns, GTK_ALIGN_CENTER);
    G.config = gtk_button_new_with_label ("Configurer");
    G.forget = gtk_button_new_with_label ("Oublier");
    g_signal_connect (G.config, "clicked", G_CALLBACK (on_config), NULL);
    g_signal_connect (G.forget, "clicked", G_CALLBACK (on_forget), NULL);
    gtk_box_append (GTK_BOX (btns), G.config);
    gtk_box_append (GTK_BOX (btns), G.forget);
    gtk_box_append (GTK_BOX (top), btns);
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

    if (!G.mon) {
        g_autoptr (GFile) dir = g_file_new_for_path ("/dev/input");
        G.mon = g_file_monitor_directory (dir, G_FILE_MONITOR_NONE, NULL, NULL);
        if (G.mon)
            g_signal_connect (G.mon, "changed", G_CALLBACK (on_input_dir), NULL);
    }
    scan ();
    fill_tabs ();
    return G.root;
}

static void
close_pane (void)
{
    G.root = NULL;
    if (G.wizard >= 0)
        wizard_end (FALSE);
    for (int i = 0; i < G.npads; i++)
        pad_close (&G.pads[i]);
    G.npads = 0;
    if (scan_id)
        g_source_remove (scan_id);
    scan_id = 0;
    g_clear_object (&G.mon);
}

const int korin_applet_abi = KORIN_APPLET_ABI;
const KorinApplet korin_applet = {
    .name = "padconf", .label = "Manette", .title = "Manette", .icon = "padconf", .order = 80,
    .subtitle = "Les boutons de la manette, pour les jeux et les émulateurs.",
    .build = build, .apply = NULL, .close = close_pane,
};
