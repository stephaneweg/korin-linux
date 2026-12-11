/* Réglages › Écran (comme le volet Écran de Korin OS, src/apps/control/applets/display.cpp) :
 *   * la résolution de l'écran, changée à chaud : la liste vient de wlr-randr (les modes de l'écran
 *     d'après son EDID) ; Appliquer l'écrit dans le wayfire.ini de l'utilisateur ([output:<nom>]
 *     mode), Wayfire le relit et l'écran change, puis « Garder cette résolution ? » : sans réponse en
 *     15 s, ou sur Revenir, la taille d'avant revient ;
 *   * la taille des contrôles, Normale ou Tactile (density de theme.ini : touch.css), tout de suite.
 * (La section Interface de Korin OS, Bureau ou Poche, n'existe pas sous Linux : pas de mode Poche.) */
#include <json-glib/json-glib.h>
#include <math.h>
#include <string.h>

#include "korin-applet.h"
#include "korin-theme.h"
#include "korin-wfini.h"

typedef struct {
    int w, h, mhz;
    gboolean preferred, current;
} Mode;

static struct {
    KorinAppletHost *host;
    char *output;             /* le nom de l'écran (HDMI-A-1…) */
    GArray *modes;            /* Mode */
    GtkWidget *res, *normal, *touch;
    char *old_mode;           /* la valeur d'avant, pendant la question (NULL : aucune) */
    gboolean asking;
    int countdown;
    guint timer;
    GtkWidget *dialog, *dialog_label;
} D;

static void
read_modes (void)
{
    const char *argv[] = { "wlr-randr", "--json", NULL };
    g_autofree char *out = korin_applet_run (argv, NULL);
    g_autoptr (JsonParser) p = json_parser_new ();

    g_clear_pointer (&D.output, g_free);
    if (D.modes)
        g_array_set_size (D.modes, 0);
    else
        D.modes = g_array_new (FALSE, FALSE, sizeof (Mode));
    if (!out || !json_parser_load_from_data (p, out, -1, NULL) || !JSON_NODE_HOLDS_ARRAY (json_parser_get_root (p)))
        return;
    JsonArray *outs = json_node_get_array (json_parser_get_root (p));
    for (guint i = 0; i < json_array_get_length (outs) && !D.output; i++) {
        JsonObject *o = json_array_get_object_element (outs, i);
        if (!json_object_get_boolean_member_with_default (o, "enabled", TRUE))
            continue;
        D.output = g_strdup (json_object_get_string_member_with_default (o, "name", ""));
        JsonArray *ms = json_object_get_array_member (o, "modes");
        for (guint j = 0; ms && j < json_array_get_length (ms); j++) {
            JsonObject *m = json_array_get_object_element (ms, j);
            Mode mode = {
                (int) json_object_get_int_member (m, "width"), (int) json_object_get_int_member (m, "height"),
                (int) lround (json_object_get_double_member (m, "refresh") * 1000),
                json_object_get_boolean_member_with_default (m, "preferred", FALSE),
                json_object_get_boolean_member_with_default (m, "current", FALSE),
            };
            gboolean dup = FALSE;   /* une seule ligne par taille : la fréquence la plus haute */
            for (guint k = 0; k < D.modes->len; k++) {
                Mode *x = &g_array_index (D.modes, Mode, k);
                if (x->w == mode.w && x->h == mode.h) {
                    dup = TRUE;
                    if (mode.current || (!x->current && mode.mhz > x->mhz))
                        *x = mode;
                }
            }
            if (!dup)
                g_array_append_val (D.modes, mode);
        }
    }
}

static char *
mode_label (const Mode *m)
{
    return g_strdup_printf ("%dx%d%s", m->w, m->h, m->preferred ? " (natif)" : "");
}

static void
on_changed (GObject *o, GParamSpec *p, gpointer data)
{
    korin_applet_set_dirty (D.host, TRUE);
}

/* ---- la taille des contrôles, tout de suite ---- */

static void
on_density (GtkToggleButton *b, gpointer data)
{
    g_autoptr (GError) err = NULL;

    if (!gtk_toggle_button_get_active (b) || GPOINTER_TO_INT (data) == korin_theme_touch ())
        return;
    if (!korin_theme_save_touch (GPOINTER_TO_INT (data), &err))
        korin_applet_set_message (D.host, err->message, TRUE);
}

/* ---- « Garder cette résolution ? » ---- */

static void
answer (gboolean keep)
{
    if (!D.asking)
        return;
    D.asking = FALSE;
    g_clear_handle_id (&D.timer, g_source_remove);
    g_autofree char *section = g_strdup_printf ("output:%s", D.output);
    if (!keep)
        korin_wfini_set (section, "mode", D.old_mode, NULL);
    g_clear_pointer (&D.old_mode, g_free);
    if (D.dialog)
        gtk_window_destroy (GTK_WINDOW (D.dialog));
    D.dialog = NULL;
    korin_applet_set_message (D.host, keep ? "Résolution gardée." : "La résolution d'avant est revenue.", FALSE);
    read_modes ();   /* (la taille en service a changé, ou pas) */
}

static gboolean
tick (gpointer data)
{
    if (--D.countdown <= 0) {
        D.timer = 0;
        answer (FALSE);
        return G_SOURCE_REMOVE;
    }
    g_autofree char *t = g_strdup_printf ("Sans réponse, l'écran revient à la résolution d'avant dans %d s.",
                                          D.countdown);
    gtk_label_set_text (GTK_LABEL (D.dialog_label), t);
    return G_SOURCE_CONTINUE;
}

static void on_keep (GtkButton *b, gpointer data) { answer (TRUE); }
static void on_revert (GtkButton *b, gpointer data) { answer (FALSE); }

static gboolean
on_dialog_close (GtkWindow *w, gpointer data)
{
    D.dialog = NULL;
    answer (FALSE);
    return FALSE;
}

static void
ask_keep (void)
{
    D.dialog = gtk_window_new ();
    gtk_window_set_title (GTK_WINDOW (D.dialog), "Écran");
    gtk_window_set_transient_for (GTK_WINDOW (D.dialog), korin_applet_window (D.host));
    gtk_window_set_modal (GTK_WINDOW (D.dialog), TRUE);
    gtk_window_set_resizable (GTK_WINDOW (D.dialog), FALSE);
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_add_css_class (box, "korin-pane");
    GtkWidget *q = korin_applet_section ("Garder cette résolution ?");
    D.dialog_label = korin_applet_hint ("");
    GtkWidget *buttons = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign (buttons, GTK_ALIGN_END);
    GtkWidget *revert = gtk_button_new_with_label ("Revenir");
    GtkWidget *keep = gtk_button_new_with_label ("Garder");
    gtk_widget_add_css_class (keep, "suggested-action");
    g_signal_connect (revert, "clicked", G_CALLBACK (on_revert), NULL);
    g_signal_connect (keep, "clicked", G_CALLBACK (on_keep), NULL);
    gtk_box_append (GTK_BOX (buttons), revert);
    gtk_box_append (GTK_BOX (buttons), keep);
    gtk_box_append (GTK_BOX (box), q);
    gtk_box_append (GTK_BOX (box), D.dialog_label);
    gtk_box_append (GTK_BOX (box), buttons);
    gtk_window_set_child (GTK_WINDOW (D.dialog), box);
    g_signal_connect (D.dialog, "close-request", G_CALLBACK (on_dialog_close), NULL);
    D.countdown = 16;
    tick (NULL);
    D.timer = g_timeout_add_seconds (1, tick, NULL);
    gtk_window_present (GTK_WINDOW (D.dialog));
}

/* ---- le volet ---- */

static GtkWidget *
build (KorinAppletHost *host)
{
    D.host = host;
    read_modes ();
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
    GtkWidget *card = korin_applet_card ();

    if (D.output && D.modes->len) {
        GPtrArray *labels = g_ptr_array_new_with_free_func (g_free);
        guint sel = 0;
        for (guint i = 0; i < D.modes->len; i++) {
            Mode *m = &g_array_index (D.modes, Mode, i);
            g_ptr_array_add (labels, mode_label (m));
            if (m->current)
                sel = i;
        }
        g_ptr_array_add (labels, NULL);
        D.res = gtk_drop_down_new_from_strings ((const char *const *) labels->pdata);
        g_ptr_array_unref (labels);
        gtk_drop_down_set_selected (GTK_DROP_DOWN (D.res), sel);
        g_signal_connect (D.res, "notify::selected", G_CALLBACK (on_changed), NULL);
        korin_applet_card_add (card, "Résolution", D.res);
        gtk_box_append (GTK_BOX (box), card);
        gtk_box_append (GTK_BOX (box), korin_applet_hint ("Le natif est le plus net."));
    } else {
        D.res = NULL;
        gtk_box_append (GTK_BOX (box), korin_applet_hint ("La résolution ne se lit pas (wlr-randr)."));
    }

    GtkWidget *sec = korin_applet_section ("Interface");
    gtk_widget_set_margin_top (sec, 10);
    gtk_box_append (GTK_BOX (box), sec);
    GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
    GtkWidget *l = gtk_label_new ("Taille des contrôles");
    gtk_label_set_xalign (GTK_LABEL (l), 0);
    gtk_widget_set_hexpand (l, TRUE);
    GtkWidget *seg = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class (seg, "linked");
    gtk_widget_add_css_class (seg, "korin-segmented");
    D.normal = gtk_toggle_button_new_with_label ("Normale");
    D.touch = gtk_toggle_button_new_with_label ("Tactile");
    gtk_toggle_button_set_group (GTK_TOGGLE_BUTTON (D.touch), GTK_TOGGLE_BUTTON (D.normal));
    gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (korin_theme_touch () ? D.touch : D.normal), TRUE);
    g_signal_connect (D.normal, "toggled", G_CALLBACK (on_density), GINT_TO_POINTER (FALSE));
    g_signal_connect (D.touch, "toggled", G_CALLBACK (on_density), GINT_TO_POINTER (TRUE));
    gtk_box_append (GTK_BOX (seg), D.normal);
    gtk_box_append (GTK_BOX (seg), D.touch);
    gtk_box_append (GTK_BOX (row), l);
    gtk_box_append (GTK_BOX (row), seg);
    gtk_box_append (GTK_BOX (box), row);
    gtk_box_append (GTK_BOX (box), korin_applet_hint ("Tactile : des boutons et des lignes plus grands, pour le doigt."));
    korin_applet_set_dirty (host, FALSE);
    return box;
}

static void
apply (KorinAppletHost *host)
{
    if (!D.res || D.asking)
        return;
    Mode *m = &g_array_index (D.modes, Mode, gtk_drop_down_get_selected (GTK_DROP_DOWN (D.res)));
    if (m->current)
        return;
    g_autofree char *section = g_strdup_printf ("output:%s", D.output);
    g_autofree char *value = g_strdup_printf ("%dx%d@%d", m->w, m->h, m->mhz);
    g_autoptr (GError) err = NULL;

    g_free (D.old_mode);
    D.old_mode = korin_wfini_get (section, "mode");
    if (!korin_wfini_set (section, "mode", value, &err)) {
        korin_applet_set_message (host, err->message, TRUE);
        return;
    }
    D.asking = TRUE;
    ask_keep ();
}

static void
close_pane (void)
{
    answer (FALSE);   /* (on quitte le volet pendant la question : comme Revenir) */
}

const int korin_applet_abi = KORIN_APPLET_ABI;
const KorinApplet korin_applet = {
    .name = "ecran", .label = "Écran", .title = "Écran", .icon = "ecran", .order = 30,
    .build = build, .apply = apply, .close = close_pane,
};
