/* Réglages › Thème (comme le volet Thème de Korin OS, src/apps/control/applets/theme.cpp) :
 * le thème du bureau (Givre, Onyx Noir), un aperçu (un petit bureau dans les couleurs du
 * thème coché), et la couleur d'accent (les huit de Korin). Appliquer écrit
 * ~/.config/korin/theme.ini : la barre, le fond, la vue d'ensemble et les apps de Korin le
 * suivent tout de suite (korin-theme.c) ; les autres apps GTK à leur relance. */
#include "korin-applet.h"
#include "korin-theme.h"

static struct {
    KorinAppletHost *host;
    const KorinTheme *theme;      /* coché */
    const KorinAccent *accent;    /* choisi (NULL : celui du thème) */
    GtkWidget *preview, *accent_name;
    GtkWidget *swatch[KORIN_ACCENT_COUNT];
    GtkCssProvider *css;
} T;

static void
rgb (cairo_t *cr, guint32 c)
{
    cairo_set_source_rgb (cr, ((c >> 16) & 255) / 255.0, ((c >> 8) & 255) / 255.0, (c & 255) / 255.0);
}

static void
rbox (cairo_t *cr, double x, double y, double w, double h, double r, guint32 c)
{
    cairo_new_sub_path (cr);
    cairo_arc (cr, x + w - r, y + r, r, -G_PI / 2, 0);
    cairo_arc (cr, x + w - r, y + h - r, r, 0, G_PI / 2);
    cairo_arc (cr, x + r, y + h - r, r, G_PI / 2, G_PI);
    cairo_arc (cr, x + r, y + r, r, G_PI, 3 * G_PI / 2);
    cairo_close_path (cr);
    rgb (cr, c);
    cairo_fill (cr);
}

/* L'aperçu (202 x 150, comme celui de Korin OS) : le fond, la barre, une fenêtre, le panel. */
static void
draw_preview (GtkDrawingArea *area, cairo_t *cr, int w, int h, gpointer data)
{
    gboolean dark = T.theme->dark;
    guint32 accent = korin_theme_accent (T.theme, T.accent);
    guint32 bg = dark ? 0x1D222B : 0xD6DEE9, bar = dark ? 0x2A2F38 : 0xF7F8FA, win = dark ? 0x252A33 : 0xF5F6F8;
    guint32 surface = dark ? 0x2E343E : 0xFFFFFF, line = dark ? 0x3A414C : 0xDDE1E7;
    guint32 text = dark ? 0xE6E9EE : 0x1B1F24, text2 = dark ? 0x9AA3B0 : 0x5B6472;

    rbox (cr, 0, 0, w, h, 6, bg);
    rbox (cr, 6, 6, w - 12, 10, 3, bar);
    for (int i = 0; i < 3; i++)
        rbox (cr, 14 + i * 16, 10, 12, 2, 1, text);
    double wx = 20, wy = 26, ww = w - 40, wh = 86;
    rbox (cr, wx, wy, ww, wh, 4, line);
    rbox (cr, wx + 1, wy + 1, ww - 2, wh - 2, 4, win);
    rbox (cr, wx + 10, wy + 8, 40, 2, 1, text);
    cairo_arc (cr, wx + ww - 12, wy + 9, 3.5, 0, 2 * G_PI);
    rgb (cr, 0xE5484D);
    cairo_fill (cr);
    rbox (cr, wx + 10, wy + 26, ww - 20, 26, 3, surface);
    rbox (cr, wx + 16, wy + 32, 92, 3, 1, text);
    rbox (cr, wx + 16, wy + 40, 76, 2, 1, text2);
    rbox (cr, wx + ww - 92, wy + 60, 38, 13, 3, surface);
    rbox (cr, wx + ww - 48, wy + 60, 38, 13, 3, accent);
    double dw = 76, dx = (w - dw) / 2, dy = h - 24;
    rbox (cr, dx, dy, dw, 18, 5, bar);
    guint32 tiles[4] = { 0xE0533F, accent, 0x30A46C, 0xF1A93B };
    for (int i = 0; i < 4; i++)
        rbox (cr, dx + 8 + i * 17, dy + 4, 11, 10, 2, tiles[i]);
}

/* Les pastilles dans les couleurs du thème coché. */
static void
update_swatches (void)
{
    GString *css = g_string_new (NULL);

    for (int i = 0; i < KORIN_ACCENT_COUNT; i++)
        g_string_append_printf (css, "button.korin-swatch.%s { background-color: #%06X; background-image: none; }\n", korin_accents[i].id,
                                korin_theme_accent (T.theme, &korin_accents[i]));
    if (!T.css) {
        T.css = gtk_css_provider_new ();
        gtk_style_context_add_provider_for_display (gdk_display_get_default (), GTK_STYLE_PROVIDER (T.css),
                                                    GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 2);
    }
    gtk_css_provider_load_from_string (T.css, css->str);
    g_string_free (css, TRUE);

    const KorinAccent *shown = T.accent ? T.accent : &korin_accents[0];
    for (int i = 0; i < KORIN_ACCENT_COUNT; i++) {
        if (&korin_accents[i] == shown)
            gtk_widget_add_css_class (T.swatch[i], "selected");
        else
            gtk_widget_remove_css_class (T.swatch[i], "selected");
    }
    gtk_label_set_text (GTK_LABEL (T.accent_name), shown->label);
    gtk_widget_queue_draw (T.preview);
}

static void
on_theme (GtkCheckButton *b, gpointer data)
{
    if (!gtk_check_button_get_active (b))
        return;
    T.theme = data;
    update_swatches ();
    korin_applet_set_dirty (T.host, TRUE);
}

static void
on_swatch (GtkButton *b, gpointer data)
{
    T.accent = data;
    update_swatches ();
    korin_applet_set_dirty (T.host, TRUE);
}

static GtkWidget *
build (KorinAppletHost *host)
{
    T.host = host;
    T.theme = korin_theme_current ();
    T.accent = korin_accent_current ();

    GtkWidget *root = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 24);

    /* à gauche : le thème */
    GtkWidget *left = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
    GtkWidget *head = gtk_label_new ("Thème du bureau");
    gtk_widget_add_css_class (head, "korin-section");
    gtk_label_set_xalign (GTK_LABEL (head), 0);
    gtk_box_append (GTK_BOX (left), head);
    int n;
    const KorinTheme *themes = korin_theme_list (&n);
    GtkWidget *group = NULL;
    for (int i = 0; i < n; i++) {
        GtkWidget *r = gtk_check_button_new_with_label (themes[i].label);
        if (group)
            gtk_check_button_set_group (GTK_CHECK_BUTTON (r), GTK_CHECK_BUTTON (group));
        else
            group = r;
        gtk_check_button_set_active (GTK_CHECK_BUTTON (r), &themes[i] == T.theme);
        g_signal_connect (r, "toggled", G_CALLBACK (on_theme), (gpointer) &themes[i]);
        gtk_box_append (GTK_BOX (left), r);
    }
    GtkWidget *hint = gtk_label_new ("Certaines applications ouvertes ne le prendront qu'à leur relance.");
    gtk_label_set_wrap (GTK_LABEL (hint), TRUE);
    gtk_label_set_xalign (GTK_LABEL (hint), 0);
    gtk_label_set_max_width_chars (GTK_LABEL (hint), 26);
    gtk_widget_add_css_class (hint, "korin-hint");
    gtk_box_append (GTK_BOX (left), hint);

    /* à droite : l'aperçu, l'accent */
    GtkWidget *right = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
    T.preview = gtk_drawing_area_new ();
    gtk_drawing_area_set_content_width (GTK_DRAWING_AREA (T.preview), 202);
    gtk_drawing_area_set_content_height (GTK_DRAWING_AREA (T.preview), 150);
    gtk_drawing_area_set_draw_func (GTK_DRAWING_AREA (T.preview), draw_preview, NULL, NULL);
    gtk_widget_set_halign (T.preview, GTK_ALIGN_START);
    gtk_box_append (GTK_BOX (right), T.preview);
    GtkWidget *cap = gtk_label_new ("Aperçu");
    gtk_label_set_xalign (GTK_LABEL (cap), 0);
    gtk_widget_add_css_class (cap, "korin-hint");
    gtk_box_append (GTK_BOX (right), cap);

    GtkWidget *acc = gtk_label_new ("Couleur d'accent");
    gtk_label_set_xalign (GTK_LABEL (acc), 0);
    gtk_widget_add_css_class (acc, "korin-section");
    gtk_widget_set_margin_top (acc, 10);
    gtk_box_append (GTK_BOX (right), acc);
    GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
    for (int i = 0; i < KORIN_ACCENT_COUNT; i++) {
        T.swatch[i] = gtk_button_new ();
        gtk_widget_add_css_class (T.swatch[i], "korin-swatch");
        gtk_widget_add_css_class (T.swatch[i], korin_accents[i].id);
        gtk_widget_set_tooltip_text (T.swatch[i], korin_accents[i].label);
        g_signal_connect (T.swatch[i], "clicked", G_CALLBACK (on_swatch), (gpointer) &korin_accents[i]);
        gtk_box_append (GTK_BOX (row), T.swatch[i]);
    }
    gtk_box_append (GTK_BOX (right), row);
    T.accent_name = gtk_label_new ("");
    gtk_label_set_xalign (GTK_LABEL (T.accent_name), 0);
    gtk_widget_add_css_class (T.accent_name, "korin-hint");
    gtk_box_append (GTK_BOX (right), T.accent_name);

    gtk_box_append (GTK_BOX (root), left);
    gtk_box_append (GTK_BOX (root), right);
    update_swatches ();
    return root;
}

static void
apply (KorinAppletHost *host)
{
    g_autoptr (GError) err = NULL;

    if (!korin_theme_save (T.theme, T.accent, &err)) {
        korin_applet_set_message (host, err->message, TRUE);
        return;
    }
    korin_applet_set_dirty (host, FALSE);
}

const int korin_applet_abi = KORIN_APPLET_ABI;
const KorinApplet korin_applet = {
    .name = "theme", .label = "Thème", .title = "Thème", .icon = "theme", .order = 10,
    .build = build, .apply = apply,
};
