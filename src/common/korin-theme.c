#include "korin-theme.h"

#include <string.h>

#ifndef KORIN_DATADIR
#define KORIN_DATADIR "/usr/share/korin"
#endif

static const KorinTheme themes[] = {
    { "givre", "Givre", FALSE,
      { 0xD6DEE9, 0xDCE3ED, 0xD1DAE6, 0xE1E7EF, 0xCDD7E4 }, 0x2F74E0 },
    { "onyx-noir", "Onyx Noir", TRUE,
      { 0x1A1E26, 0x1D222B, 0x181C23, 0x20252F, 0x1B2029 }, 0x3D86DA },
};

const KorinAccent korin_accents[KORIN_ACCENT_COUNT] = {
    { "bleu", "Bleu", 0x2563D8, 0x2F72DC },
    { "orange", "Rouge orangé", 0xCF3F0A, 0xD04510 },
    { "vert", "Vert", 0x2E8B3E, 0x57B65F },
    { "jaune", "Jaune", 0xE69A0F, 0xFFB52E },
    { "violet", "Violet", 0x7340E0, 0x7E52E6 },
    { "fuchsia", "Fuchsia", 0xC2188F, 0xD12A9C },
    { "sarcelle", "Sarcelle", 0x0B7F7A, 0x0D827C },
    { "graphite", "Graphite", 0x3E4A5B, 0xA4AEBD },
};

char *
korin_theme_user_file (void)
{
    return g_build_filename (g_get_user_config_dir (), "korin", "theme.ini", NULL);
}

static char *
read_key (const char *path, const char *key)
{
    g_autoptr (GKeyFile) kf = g_key_file_new ();
    g_autofree char *data = NULL;
    gsize len = 0;

    if (!g_file_get_contents (path, &data, &len, NULL))
        return NULL;
    /* Fichier sans section, à la Korin : on lui en donne une. */
    g_autofree char *withgroup = g_strconcat ("[korin]\n", data, NULL);
    if (!g_key_file_load_from_data (kf, withgroup, -1, G_KEY_FILE_NONE, NULL))
        return NULL;
    char *v = g_key_file_get_string (kf, "korin", key, NULL);
    if (v)
        g_strstrip (v);
    return v;
}

/* La valeur de l'utilisateur, sinon celle de /etc/korin. */
static char *
setting (const char *key)
{
    g_autofree char *user = korin_theme_user_file ();
    char *v = read_key (user, key);

    return v ? v : read_key ("/etc/korin/theme.ini", key);
}

const KorinTheme *
korin_theme_list (int *count)
{
    *count = G_N_ELEMENTS (themes);
    return themes;
}

const KorinTheme *
korin_theme_find (const char *id)
{
    for (guint i = 0; id && i < G_N_ELEMENTS (themes); i++)
        if (g_ascii_strcasecmp (id, themes[i].id) == 0 || g_ascii_strcasecmp (id, themes[i].label) == 0)
            return &themes[i];
    return NULL;
}

const KorinTheme *
korin_theme_current (void)
{
    g_autofree char *name = setting ("theme");
    const KorinTheme *t = korin_theme_find (name);

    return t ? t : &themes[0];
}

const KorinAccent *
korin_accent_current (void)
{
    g_autofree char *name = setting ("accent");

    for (int i = 0; name && i < KORIN_ACCENT_COUNT; i++)
        if (g_ascii_strcasecmp (name, korin_accents[i].id) == 0)
            return &korin_accents[i];
    return NULL;
}

guint32
korin_theme_accent (const KorinTheme *theme, const KorinAccent *accent)
{
    if (!accent)
        return theme->accent;
    return theme->dark ? accent->dark : accent->light;
}

gboolean
korin_theme_touch (void)
{
    g_autofree char *d = setting ("density");
    return d && !g_ascii_strcasecmp (d, "touch");
}

static gboolean
save_all (const KorinTheme *theme, const KorinAccent *accent, gboolean touch, GError **error)
{
    g_autofree char *path = korin_theme_user_file ();
    g_autofree char *dir = g_path_get_dirname (path);
    g_autofree char *text = g_strdup_printf ("# Thème du bureau Korin (Réglages > Thème, Écran)\ntheme = %s\n%s%s%sdensity = %s\n",
                                             theme->id, accent ? "accent = " : "", accent ? accent->id : "",
                                             accent ? "\n" : "", touch ? "touch" : "normal");

    g_mkdir_with_parents (dir, 0755);
    return g_file_set_contents (path, text, -1, error);
}

gboolean
korin_theme_save (const KorinTheme *theme, const KorinAccent *accent, GError **error)
{
    return save_all (theme, accent, korin_theme_touch (), error);
}

gboolean
korin_theme_save_touch (gboolean touch, GError **error)
{
    return save_all (korin_theme_current (), korin_accent_current (), touch, error);
}

/* ---- les feuilles chargées, et leur rechargement ---- */

static GPtrArray *providers;
static GFileMonitor *monitor;
static guint reload_id;
static void (*on_change) (gpointer);
static gpointer on_change_data;

static guint32
mix (guint32 a, guint32 b, int t)   /* a vers b, t sur 256 (ui_mix de UIKit) */
{
    guint32 r = 0;

    for (int s = 0; s < 24; s += 8) {
        int ca = (a >> s) & 255, cb = (b >> s) & 255;
        r |= (guint32) (ca + (cb - ca) * t / 256) << s;
    }
    return r;
}

static guint32
tone (guint32 c, int t)             /* c x t/128 (ui_tone de UIKit) */
{
    guint32 r = 0;

    for (int s = 0; s < 24; s += 8)
        r |= (guint32) MIN (255, (int) ((c >> s) & 255) * t / 128) << s;
    return r;
}

static void
add_provider (GtkCssProvider *p, guint priority)
{
    gtk_style_context_add_provider_for_display (gdk_display_get_default (), GTK_STYLE_PROVIDER (p), priority);
    g_ptr_array_add (providers, p);
}

static void
load_css (const char *file)
{
    g_autofree char *path = g_build_filename (KORIN_DATADIR, "themes", file, NULL);
    GtkCssProvider *p = gtk_css_provider_new ();

    gtk_css_provider_load_from_path (p, path);
    add_provider (p, GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
}

/* L'accent choisi : ses nuances comme les calcule UIKit (accent_set), au-dessus des feuilles. */
static void
load_accent (const KorinTheme *theme, const KorinAccent *accent)
{
    if (!accent)
        return;
    guint32 a = korin_theme_accent (theme, accent);
    guint32 light = theme->dark ? mix (0x1D2128, a, 64) : mix (0xFFFFFF, a, 30);
    guint32 dark = tone (a, 104);
    g_autofree char *css = g_strdup_printf (
        "@define-color korin_accent #%06X;\n@define-color korin_accent_light #%06X;\n"
        "@define-color korin_accent_dark #%06X;\n@define-color korin_menu_open #%06X;\n"
        "@define-color accent_bg_color #%06X;\n@define-color accent_color #%06X;\n",
        a, light, dark, light, a, theme->dark ? a : dark);
    GtkCssProvider *p = gtk_css_provider_new ();

    gtk_css_provider_load_from_string (p, css);
    add_provider (p, GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 1);
}

static void
unload (void)
{
    for (guint i = 0; providers && i < providers->len; i++)
        gtk_style_context_remove_provider_for_display (gdk_display_get_default (),
                                                       GTK_STYLE_PROVIDER (providers->pdata[i]));
    if (providers)
        g_ptr_array_set_size (providers, 0);
}

static void
load (const KorinTheme *theme)
{
    g_autofree char *file = g_strconcat (theme->id, ".css", NULL);

    if (!providers)
        providers = g_ptr_array_new_with_free_func (g_object_unref);
    /* La feuille du thème définit les couleurs, base.css s'en sert : thème d'abord. */
    load_css (file);
    load_css ("windows.css");
    load_css ("base.css");
    if (korin_theme_touch ())   /* Tactile : des contrôles plus grands (comme density = touch de Korin OS) */
        load_css ("touch.css");
    load_accent (theme, korin_accent_current ());
    g_object_set (gtk_settings_get_default (), "gtk-application-prefer-dark-theme", theme->dark, NULL);
}

static gboolean
reload (gpointer data)
{
    reload_id = 0;
    unload ();
    load (korin_theme_current ());
    if (on_change)
        on_change (on_change_data);
    return G_SOURCE_REMOVE;
}

static void
on_file (GFileMonitor *m, GFile *f, GFile *other, GFileMonitorEvent ev, gpointer data)
{
    if (ev != G_FILE_MONITOR_EVENT_CHANGES_DONE_HINT && ev != G_FILE_MONITOR_EVENT_CREATED &&
        ev != G_FILE_MONITOR_EVENT_DELETED && ev != G_FILE_MONITOR_EVENT_RENAMED &&
        ev != G_FILE_MONITOR_EVENT_MOVED_IN)
        return;
    if (!reload_id)   /* (un enregistrement fait plusieurs évènements) */
        reload_id = g_timeout_add (150, reload, NULL);
}

void
korin_theme_apply_css (const KorinTheme *theme)
{
    unload ();
    load (theme);
    if (!monitor) {
        g_autofree char *path = korin_theme_user_file ();
        g_autoptr (GFile) f = g_file_new_for_path (path);
        monitor = g_file_monitor_file (f, G_FILE_MONITOR_WATCH_MOVES, NULL, NULL);
        if (monitor)
            g_signal_connect (monitor, "changed", G_CALLBACK (on_file), NULL);
    }
}

void
korin_theme_on_change (void (*changed) (gpointer data), gpointer data)
{
    on_change = changed;
    on_change_data = data;
}
