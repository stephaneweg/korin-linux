/* Réglages › Souris et touchpad (comme le volet Souris de Korin OS, src/apps/control/applets/mouse.cpp) :
 *   * la vitesse des souris et celle du touchpad (ou de l'écran tactile), en %, par deux curseurs ;
 *   * l'accélération des souris (un geste vif va plus loin) ;
 *   * pour le touchpad : toucher pour cliquer, défilement naturel ; et le mode gaucher.
 * Tout s'applique aussitôt : [input] du wayfire.ini de l'utilisateur, que Wayfire relit. 100 % : la
 * vitesse de libinput par défaut (0) ; 0 % et 200 % : ses bornes (-1, 1). */
#include <math.h>
#include <stdlib.h>

#include "korin-applet.h"
#include "korin-wfini.h"

static struct {
    KorinAppletHost *host;
    GtkWidget *mouse_pct, *pad_pct;
    gboolean loading;
} M;

static double
get_double (const char *key, double def)
{
    g_autofree char *v = korin_wfini_get ("input", key);
    return v ? g_ascii_strtod (v, NULL) : def;
}

static gboolean
get_bool (const char *key, gboolean def)
{
    g_autofree char *v = korin_wfini_get ("input", key);
    return v ? !g_ascii_strcasecmp (v, "true") || !g_strcmp0 (v, "1") : def;
}

static void
set (const char *key, const char *value)
{
    g_autoptr (GError) err = NULL;

    if (M.loading)
        return;
    if (!korin_wfini_set ("input", key, value, &err))
        korin_applet_set_message (M.host, err->message, TRUE);
}

static void
on_speed (GtkRange *r, gpointer data)
{
    const char *key = data;
    int pct = (int) gtk_range_get_value (r);
    char v[G_ASCII_DTOSTR_BUF_SIZE];
    g_autofree char *t = g_strdup_printf ("%d %%", pct);

    gtk_label_set_text (GTK_LABEL (g_str_has_prefix (key, "mouse") ? M.mouse_pct : M.pad_pct), t);
    set (key, g_ascii_formatd (v, sizeof v, "%.2f", CLAMP (pct / 100.0 - 1, -1, 1)));
}

static void
on_check (GtkCheckButton *b, gpointer data)
{
    const char *key = data;
    gboolean on = gtk_check_button_get_active (b);

    if (!g_strcmp0 (key, "mouse_accel_profile"))
        set (key, on ? "adaptive" : "flat");
    else
        set (key, on ? "true" : "false");
}

static GtkWidget *
speed_row (const char *label, const char *key, double speed, GtkWidget **pct)
{
    GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 10);
    GtkWidget *l = gtk_label_new (label);
    GtkWidget *s = gtk_scale_new_with_range (GTK_ORIENTATION_HORIZONTAL, 0, 200, 5);
    int v = (int) lround ((CLAMP (speed, -1, 1) + 1) * 100);

    gtk_label_set_xalign (GTK_LABEL (l), 0);
    gtk_widget_set_size_request (l, 150, -1);
    gtk_scale_set_draw_value (GTK_SCALE (s), FALSE);
    gtk_scale_add_mark (GTK_SCALE (s), 100, GTK_POS_BOTTOM, NULL);
    gtk_widget_set_hexpand (s, TRUE);
    gtk_range_set_value (GTK_RANGE (s), v);
    g_autofree char *t = g_strdup_printf ("%d %%", v);
    *pct = gtk_label_new (t);
    gtk_widget_set_size_request (*pct, 50, -1);
    gtk_widget_add_css_class (*pct, "korin-hint");
    g_signal_connect (s, "value-changed", G_CALLBACK (on_speed), (gpointer) key);
    gtk_box_append (GTK_BOX (row), l);
    gtk_box_append (GTK_BOX (row), s);
    gtk_box_append (GTK_BOX (row), *pct);
    return row;
}

static GtkWidget *
check (const char *label, const char *key, gboolean on)
{
    GtkWidget *b = gtk_check_button_new_with_label (label);

    gtk_check_button_set_active (GTK_CHECK_BUTTON (b), on);
    g_signal_connect (b, "toggled", G_CALLBACK (on_check), (gpointer) key);
    return b;
}

static GtkWidget *
build (KorinAppletHost *host)
{
    M.host = host;
    M.loading = TRUE;
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
    g_autofree char *accel = korin_wfini_get ("input", "mouse_accel_profile");

    gtk_box_append (GTK_BOX (box), korin_applet_section ("Vitesse"));
    gtk_box_append (GTK_BOX (box), speed_row ("Souris", "mouse_cursor_speed", get_double ("mouse_cursor_speed", 0),
                                              &M.mouse_pct));
    gtk_box_append (GTK_BOX (box), speed_row ("Touchpad, tactile", "touchpad_cursor_speed",
                                              get_double ("touchpad_cursor_speed", 0), &M.pad_pct));
    gtk_box_append (GTK_BOX (box), check ("Accélération des souris (un geste vif va plus loin)", "mouse_accel_profile",
                                          !accel || g_strcmp0 (accel, "flat")));

    GtkWidget *pad = korin_applet_section ("Touchpad");
    gtk_widget_set_margin_top (pad, 10);
    gtk_box_append (GTK_BOX (box), pad);
    gtk_box_append (GTK_BOX (box), check ("Toucher pour cliquer", "tap_to_click", get_bool ("tap_to_click", TRUE)));
    gtk_box_append (GTK_BOX (box), check ("Défilement naturel", "natural_scroll", get_bool ("natural_scroll", FALSE)));

    GtkWidget *other = korin_applet_section ("Boutons");
    gtk_widget_set_margin_top (other, 10);
    gtk_box_append (GTK_BOX (box), other);
    gtk_box_append (GTK_BOX (box), check ("Gaucher (boutons inversés)", "left_handed_mode",
                                          get_bool ("left_handed_mode", FALSE)));
    gtk_box_append (GTK_BOX (box), korin_applet_hint ("Les changements s'appliquent tout de suite."));
    M.loading = FALSE;
    return box;
}

const int korin_applet_abi = KORIN_APPLET_ABI;
const KorinApplet korin_applet = {
    .name = "mouse", .label = "Souris", .title = "Souris et touchpad", .icon = "control", .order = 90,
    .build = build, .apply = NULL,
};
