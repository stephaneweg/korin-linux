/* korin-wallpaper : le fond d'écran de Korin Linux, des cellules de Voronoï
 * « facettes douces » aux couleurs calmes du thème (docs/DESIGN-ELEGANT.md de Korin OS, § 5.1).
 * Une surface layer-shell de fond par écran, peinte une fois à sa taille. */
#include <gtk/gtk.h>
#include <gtk4-layer-shell.h>
#include <math.h>

#include "korin-theme.h"

typedef struct {
    float x, y;
    guint32 color;
} Seed;

/* ton(c, t) de Korin : t = 128 laisse la couleur, au-dessus éclaircit, en dessous assombrit. */
static guint8
tone_channel (guint8 v, int t)
{
    int r = t >= 128 ? v + (255 - v) * (t - 128) / 127 : v * t / 128;
    return CLAMP (r, 0, 255);
}

static guint32
tone (guint32 c, int t)
{
    return (guint32) tone_channel (c >> 16, t) << 16 | (guint32) tone_channel ((c >> 8) & 0xff, t) << 8 |
           tone_channel (c & 0xff, t);
}

static Seed *
make_seeds (int w, int h, const KorinTheme *theme, int *count)
{
    int n = CLAMP ((int) lround ((double) w * h / 28000.0), 8, 64);
    double min = 0.62 * sqrt ((double) w * h / n);
    Seed *s = g_new (Seed, n);
    int got = 0;

    for (int i = 0; i < n; i++) {
        for (int tries = 0; tries < 200; tries++) {
            float x = g_random_double_range (-20, w + 20);
            float y = g_random_double_range (-20, h + 20);
            gboolean ok = TRUE;
            for (int j = 0; j < got && ok; j++)
                ok = hypot (s[j].x - x, s[j].y - y) >= min;
            if (ok || tries == 199) {
                s[got].x = x;
                s[got].y = y;
                s[got].color = theme->calm[g_random_int_range (0, 5)];
                got++;
                break;
            }
        }
    }
    *count = got;
    return s;
}

static GdkTexture *
paint (int w, int h, const KorinTheme *theme)
{
    int n;
    g_autofree Seed *seeds = make_seeds (w, h, theme, &n);
    int stride = w * 4;
    guint8 *pix = g_malloc ((gsize) stride * h);

    for (int y = 0; y < h; y++) {
        int relief = theme->dark ? 128 - 24 * y / h : 136 - 30 * y / h;
        for (int x = 0; x < w; x++) {
            /* Les deux graines les plus proches. */
            float d1 = G_MAXFLOAT, d2 = G_MAXFLOAT;
            int g1 = 0, g2 = 0;
            for (int i = 0; i < n; i++) {
                float dx = seeds[i].x - x, dy = seeds[i].y - y;
                float d = dx * dx + dy * dy;
                if (d < d1) {
                    d2 = d1; g2 = g1;
                    d1 = d; g1 = i;
                } else if (d < d2) {
                    d2 = d; g2 = i;
                }
            }
            /* Distance à la médiatrice de g1 g2 : (d2² − d1²) / (2 |g2 − g1|). */
            float gap = hypotf (seeds[g2].x - seeds[g1].x, seeds[g2].y - seeds[g1].y);
            gboolean edge = gap > 0 && (d2 - d1) / (2 * gap) < 1.0f;
            guint32 c = tone (seeds[g1].color, edge ? 134 : relief);
            guint8 *p = pix + (gsize) y * stride + x * 4;
            p[0] = c >> 16; p[1] = (c >> 8) & 0xff; p[2] = c & 0xff; p[3] = 0xff;
        }
    }
    g_autoptr (GBytes) bytes = g_bytes_new_take (pix, (gsize) stride * h);
    return gdk_memory_texture_new (w, h, GDK_MEMORY_R8G8B8A8, bytes, stride);
}

typedef struct {
    GtkWidget *picture;
    const KorinTheme *theme;
    int w, h;
} Wall;

/* Peint à la taille réelle de la surface, une fois qu'elle est connue, et de nouveau si elle change. */
static gboolean
check_size (GtkWidget *widget, GdkFrameClock *clock, gpointer data)
{
    Wall *wall = data;
    int scale = gtk_widget_get_scale_factor (widget);
    int w = gtk_widget_get_width (widget) * scale;
    int h = gtk_widget_get_height (widget) * scale;

    if (w > 0 && h > 0 && (w != wall->w || h != wall->h)) {
        wall->w = w;
        wall->h = h;
        g_autoptr (GdkTexture) tex = paint (w, h, wall->theme);
        gtk_picture_set_paintable (GTK_PICTURE (wall->picture), GDK_PAINTABLE (tex));
    }
    return G_SOURCE_CONTINUE;
}

static GList *walls;

/* Le thème a changé (Réglages > Thème) : chaque fond se repeint à la prochaine image. */
static void
theme_changed (gpointer data)
{
    for (GList *l = walls; l; l = l->next) {
        Wall *wall = l->data;
        wall->theme = korin_theme_current ();
        wall->w = wall->h = 0;
    }
}

static void
add_output (GtkApplication *app, GdkMonitor *monitor, const KorinTheme *theme)
{
    Wall *wall = g_new0 (Wall, 1);
    walls = g_list_prepend (walls, wall);
    GtkWidget *win = gtk_application_window_new (app);

    wall->theme = theme;
    gtk_layer_init_for_window (GTK_WINDOW (win));
    gtk_layer_set_namespace (GTK_WINDOW (win), "korin-wallpaper");
    gtk_layer_set_layer (GTK_WINDOW (win), GTK_LAYER_SHELL_LAYER_BACKGROUND);
    gtk_layer_set_monitor (GTK_WINDOW (win), monitor);
    gtk_layer_set_exclusive_zone (GTK_WINDOW (win), -1);
    for (int e = 0; e < GTK_LAYER_SHELL_EDGE_ENTRY_NUMBER; e++)
        gtk_layer_set_anchor (GTK_WINDOW (win), e, TRUE);

    wall->picture = gtk_picture_new ();
    gtk_picture_set_content_fit (GTK_PICTURE (wall->picture), GTK_CONTENT_FIT_FILL);
    gtk_window_set_child (GTK_WINDOW (win), wall->picture);
    gtk_widget_add_tick_callback (wall->picture, check_size, wall, NULL);
    gtk_window_present (GTK_WINDOW (win));
}

static void
activate (GtkApplication *app, gpointer data)
{
    const KorinTheme *theme = korin_theme_current ();
    GListModel *monitors = gdk_display_get_monitors (gdk_display_get_default ());

    korin_theme_apply_css (theme);   /* (pour suivre le fichier du thème) */
    korin_theme_on_change (theme_changed, NULL);

    for (guint i = 0; i < g_list_model_get_n_items (monitors); i++) {
        g_autoptr (GdkMonitor) m = g_list_model_get_item (monitors, i);
        add_output (app, m, theme);
    }
}

int
main (int argc, char **argv)
{
    g_autoptr (GtkApplication) app = gtk_application_new ("org.korin.Wallpaper", G_APPLICATION_DEFAULT_FLAGS);

    g_signal_connect (app, "activate", G_CALLBACK (activate), NULL);
    return g_application_run (G_APPLICATION (app), argc, argv);
}
