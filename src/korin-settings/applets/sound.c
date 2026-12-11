/* Réglages › Son (comme le volet Son de Korin OS, src/apps/control/applets/sound.cpp), par PipeWire :
 *   * la sortie principale préférée : Automatique (WirePlumber choisit) ou l'une des sorties ;
 *   * le volume de la sortie principale, par un curseur, changé aussitôt (wpctl) ;
 *   * le micro I2S (INMP441) au démarrage (config.txt, par settings-helper) ;
 *   * un son d'essai (un la 440 Hz en triangle, 0,6 s) en appliquant.
 * Les sorties et la sortie choisie viennent de pw-dump. */
#include <json-glib/json-glib.h>
#include <math.h>
#include <string.h>

#include "korin-applet.h"

#define CONFIG_TXT "/boot/firmware/config.txt"
#define MIC_MARK "# korin-i2smic début"

typedef struct {
    int id;
    char *name, *label;
} Sink;

static struct {
    KorinAppletHost *host;
    GPtrArray *sinks;             /* Sink * */
    char *configured;             /* le nom de la sortie choisie (NULL : automatique) */
    GtkWidget *auto_radio;
    GPtrArray *radios;            /* une par sortie */
    GtkWidget *scale, *percent, *mic, *test;
    gboolean mic_on, no_test;   /* (no_test : la case décochée, gardée d'une ouverture à l'autre) */
    guint volume_id;
} S;

static void
sink_free (gpointer p)
{
    Sink *s = p;
    g_free (s->name);
    g_free (s->label);
    g_free (s);
}

/* Les sorties (Audio/Sink) et la sortie choisie, d'après pw-dump. */
static gboolean
read_pipewire (void)
{
    const char *argv[] = { "pw-dump", NULL };
    g_autofree char *out = korin_applet_run (argv, NULL);
    g_autoptr (JsonParser) p = json_parser_new ();

    g_clear_pointer (&S.sinks, g_ptr_array_unref);
    g_clear_pointer (&S.configured, g_free);
    S.sinks = g_ptr_array_new_with_free_func (sink_free);
    if (!out || !json_parser_load_from_data (p, out, -1, NULL) || !JSON_NODE_HOLDS_ARRAY (json_parser_get_root (p)))
        return FALSE;
    JsonArray *objs = json_node_get_array (json_parser_get_root (p));
    for (guint i = 0; i < json_array_get_length (objs); i++) {
        JsonObject *o = json_array_get_object_element (objs, i);
        const char *type = json_object_get_string_member_with_default (o, "type", "");
        if (g_str_has_suffix (type, ":Node") && json_object_has_member (o, "info")) {
            JsonObject *info = json_object_get_object_member (o, "info");
            JsonObject *props = json_object_has_member (info, "props") ? json_object_get_object_member (info, "props")
                                                                      : NULL;
            if (!props || g_strcmp0 (json_object_get_string_member_with_default (props, "media.class", ""),
                                     "Audio/Sink"))
                continue;
            Sink *s = g_new0 (Sink, 1);
            s->id = json_object_get_int_member (o, "id");
            s->name = g_strdup (json_object_get_string_member_with_default (props, "node.name", ""));
            s->label = g_strdup (json_object_get_string_member_with_default (
                props, "node.description", json_object_get_string_member_with_default (props, "node.nick", s->name)));
            g_ptr_array_add (S.sinks, s);
        } else if (g_str_has_suffix (type, ":Metadata") && json_object_has_member (o, "props") &&
                   !g_strcmp0 (json_object_get_string_member_with_default (
                                   json_object_get_object_member (o, "props"), "metadata.name", ""), "default") &&
                   json_object_has_member (o, "metadata")) {
            JsonArray *md = json_object_get_array_member (o, "metadata");
            for (guint j = 0; j < json_array_get_length (md); j++) {
                JsonObject *e = json_array_get_object_element (md, j);
                if (g_strcmp0 (json_object_get_string_member_with_default (e, "key", ""),
                               "default.configured.audio.sink"))
                    continue;
                JsonNode *v = json_object_get_member (e, "value");
                if (v && JSON_NODE_HOLDS_OBJECT (v))
                    S.configured = g_strdup (json_object_get_string_member_with_default (json_node_get_object (v),
                                                                                         "name", NULL));
            }
        }
    }
    return TRUE;
}

/* ---- le volume, tout de suite ---- */

static int
read_volume (void)
{
    const char *argv[] = { "wpctl", "get-volume", "@DEFAULT_AUDIO_SINK@", NULL };
    g_autofree char *out = korin_applet_run (argv, NULL);
    const char *v = out ? strstr (out, "Volume:") : NULL;

    return v ? (int) lround (g_ascii_strtod (v + 7, NULL) * 100) : -1;
}

static gboolean
set_volume (gpointer data)
{
    g_autofree char *v = g_strdup_printf ("%d%%", (int) gtk_range_get_value (GTK_RANGE (S.scale)));
    const char *argv[] = { "wpctl", "set-volume", "@DEFAULT_AUDIO_SINK@", v, NULL };

    S.volume_id = 0;
    g_spawn_async (NULL, (char **) argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL);
    return G_SOURCE_REMOVE;
}

static void
on_volume (GtkRange *r, gpointer data)
{
    g_autofree char *t = g_strdup_printf ("%d %%", (int) gtk_range_get_value (r));

    gtk_label_set_text (GTK_LABEL (S.percent), t);
    if (!S.volume_id)   /* (un glissement donne beaucoup de valeurs : une toutes les 60 ms) */
        S.volume_id = g_timeout_add (60, set_volume, NULL);
}

/* ---- le son d'essai ---- */

static void
play_test (void)
{
    enum { RATE = 48000, N = RATE * 6 / 10 };
    g_autofree gint16 *pcm = g_new (gint16, N);

    for (int i = 0; i < N; i++) {
        double ph = fmod (i * 440.0 / RATE, 1.0);
        double tri = ph < 0.5 ? 4 * ph - 1 : 3 - 4 * ph;
        double env = MIN (1.0, MIN (i, N - i) / (RATE * 0.02));   /* sans clic au début ni à la fin */
        pcm[i] = (gint16) (tri * env * 9000);
    }
    guint8 h[44];
    guint32 data = N * 2;
    memcpy (h, "RIFF", 4);
    guint32 v32 = 36 + data; memcpy (h + 4, &v32, 4);
    memcpy (h + 8, "WAVEfmt ", 8);
    v32 = 16; memcpy (h + 16, &v32, 4);
    guint16 v16 = 1; memcpy (h + 20, &v16, 2);   /* PCM */
    v16 = 1; memcpy (h + 22, &v16, 2);           /* mono */
    v32 = RATE; memcpy (h + 24, &v32, 4);
    v32 = RATE * 2; memcpy (h + 28, &v32, 4);
    v16 = 2; memcpy (h + 32, &v16, 2);
    v16 = 16; memcpy (h + 34, &v16, 2);
    memcpy (h + 36, "data", 4);
    memcpy (h + 40, &data, 4);

    g_autofree char *path = g_build_filename (g_get_user_runtime_dir (), "korin-test-sound.wav", NULL);
    g_autoptr (GByteArray) b = g_byte_array_new ();
    g_byte_array_append (b, h, 44);
    g_byte_array_append (b, (guint8 *) pcm, data);
    if (!g_file_set_contents (path, (char *) b->data, b->len, NULL))
        return;
    const char *argv[] = { "pw-play", path, NULL };
    g_spawn_async (NULL, (char **) argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL);
}

/* ---- le volet ---- */

static gboolean
mic_configured (void)
{
    g_autofree char *cfg = NULL;

    return g_file_get_contents (CONFIG_TXT, &cfg, NULL, NULL) && strstr (cfg, MIC_MARK);
}

static void
changed (GtkWidget *w, gpointer data)
{
    korin_applet_set_dirty (S.host, TRUE);
}

static GtkWidget *
build (KorinAppletHost *host)
{
    S.host = host;
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);

    if (!read_pipewire ()) {
        gtk_box_append (GTK_BOX (box), korin_applet_hint ("Le service du son (PipeWire) ne répond pas."));
        return box;
    }

    gtk_box_append (GTK_BOX (box), korin_applet_section ("Sortie principale préférée"));
    g_clear_pointer (&S.radios, g_ptr_array_unref);
    S.radios = g_ptr_array_new ();
    S.auto_radio = gtk_check_button_new_with_label ("Automatique");
    gtk_check_button_set_active (GTK_CHECK_BUTTON (S.auto_radio), S.configured == NULL);
    g_signal_connect (S.auto_radio, "toggled", G_CALLBACK (changed), NULL);
    gtk_box_append (GTK_BOX (box), S.auto_radio);
    for (guint i = 0; i < S.sinks->len; i++) {
        Sink *s = S.sinks->pdata[i];
        GtkWidget *r = gtk_check_button_new_with_label (s->label);
        gtk_check_button_set_group (GTK_CHECK_BUTTON (r), GTK_CHECK_BUTTON (S.auto_radio));
        gtk_check_button_set_active (GTK_CHECK_BUTTON (r), !g_strcmp0 (S.configured, s->name));
        g_signal_connect (r, "toggled", G_CALLBACK (changed), NULL);
        g_ptr_array_add (S.radios, r);
        gtk_box_append (GTK_BOX (box), r);
    }
    if (!S.sinks->len)
        gtk_box_append (GTK_BOX (box), korin_applet_hint ("Aucune sortie son."));

    GtkWidget *vol = korin_applet_section ("Volume principal");
    gtk_widget_set_margin_top (vol, 10);
    gtk_box_append (GTK_BOX (box), vol);
    GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_append (GTK_BOX (row), gtk_image_new_from_icon_name ("audio-volume-high-symbolic"));
    S.scale = gtk_scale_new_with_range (GTK_ORIENTATION_HORIZONTAL, 0, 100, 1);
    gtk_scale_set_draw_value (GTK_SCALE (S.scale), FALSE);
    gtk_widget_set_size_request (S.scale, 260, -1);
    S.percent = gtk_label_new ("");
    gtk_widget_add_css_class (S.percent, "korin-hint");
    gtk_box_append (GTK_BOX (row), S.scale);
    gtk_box_append (GTK_BOX (row), S.percent);
    gtk_box_append (GTK_BOX (box), row);
    int v = read_volume ();
    gtk_range_set_value (GTK_RANGE (S.scale), v < 0 ? 0 : MIN (v, 100));
    g_autofree char *t = g_strdup_printf ("%d %%", v < 0 ? 0 : v);
    gtk_label_set_text (GTK_LABEL (S.percent), t);
    gtk_widget_set_sensitive (row, v >= 0);
    g_signal_connect (S.scale, "value-changed", G_CALLBACK (on_volume), NULL);

    GtkWidget *mic = korin_applet_section ("Micro et essai");
    gtk_widget_set_margin_top (mic, 10);
    gtk_box_append (GTK_BOX (box), mic);
    S.mic_on = mic_configured ();
    S.mic = gtk_check_button_new_with_label ("Micro I2S (INMP441)");
    gtk_check_button_set_active (GTK_CHECK_BUTTON (S.mic), S.mic_on);
    gtk_widget_set_visible (S.mic, g_file_test (CONFIG_TXT, G_FILE_TEST_EXISTS));
    g_signal_connect (S.mic, "toggled", G_CALLBACK (changed), NULL);
    gtk_box_append (GTK_BOX (box), S.mic);
    S.test = gtk_check_button_new_with_label ("Son d'essai en appliquant");
    gtk_check_button_set_active (GTK_CHECK_BUTTON (S.test), !S.no_test);
    gtk_box_append (GTK_BOX (box), S.test);
    if (gtk_widget_get_visible (S.mic))
        gtk_box_append (GTK_BOX (box), korin_applet_hint ("Micro : au redémarrage."));
    return box;
}

static void
apply (KorinAppletHost *host)
{
    g_autoptr (GError) err = NULL;

    if (!S.sinks)
        return;
    /* la sortie préférée */
    const Sink *want = NULL;
    for (guint i = 0; i < S.radios->len; i++)
        if (gtk_check_button_get_active (S.radios->pdata[i]))
            want = S.sinks->pdata[i];
    if (!want && S.configured) {
        const char *argv[] = { "pw-metadata", "-d", "0", "default.configured.audio.sink", NULL };
        g_free (korin_applet_run (argv, &err));
    } else if (want && g_strcmp0 (want->name, S.configured)) {
        g_autofree char *id = g_strdup_printf ("%d", want->id);
        const char *argv[] = { "wpctl", "set-default", id, NULL };
        g_free (korin_applet_run (argv, &err));
    }
    if (err) {
        korin_applet_set_message (host, err->message, TRUE);
        return;
    }
    g_free (S.configured);
    S.configured = want ? g_strdup (want->name) : NULL;

    /* le micro I2S (root) */
    gboolean mic = gtk_widget_get_visible (S.mic) && gtk_check_button_get_active (GTK_CHECK_BUTTON (S.mic));
    if (gtk_widget_get_visible (S.mic) && mic != S.mic_on) {
        const char *argv[] = { "i2smic", mic ? "on" : "off", NULL };
        g_free (korin_applet_run_root (argv, &err));
        if (err) {
            korin_applet_set_message (host, err->message, TRUE);
            return;
        }
        S.mic_on = mic;
        korin_applet_set_message (host, "Le micro changera au prochain démarrage.", FALSE);
    }
    S.no_test = !gtk_check_button_get_active (GTK_CHECK_BUTTON (S.test));
    if (!S.no_test)
        play_test ();
}

const int korin_applet_abi = KORIN_APPLET_ABI;
const KorinApplet korin_applet = {
    .name = "sound", .label = "Son", .title = "Son", .icon = "sound", .order = 70,
    .build = build, .apply = apply,
};
