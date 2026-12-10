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

static char *
read_theme_key (const char *path)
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
    char *v = g_key_file_get_string (kf, "korin", "theme", NULL);
    if (v)
        g_strstrip (v);
    return v;
}

const KorinTheme *
korin_theme_current (void)
{
    g_autofree char *user = g_build_filename (g_get_user_config_dir (), "korin", "theme.ini", NULL);
    g_autofree char *name = read_theme_key (user);

    if (!name)
        name = read_theme_key ("/etc/korin/theme.ini");
    if (name) {
        for (guint i = 0; i < G_N_ELEMENTS (themes); i++)
            if (g_ascii_strcasecmp (name, themes[i].id) == 0 ||
                g_ascii_strcasecmp (name, themes[i].label) == 0)
                return &themes[i];
    }
    return &themes[0];
}

static void
load_css (const char *file)
{
    g_autofree char *path = g_build_filename (KORIN_DATADIR, "themes", file, NULL);
    GtkCssProvider *p = gtk_css_provider_new ();

    gtk_css_provider_load_from_path (p, path);
    gtk_style_context_add_provider_for_display (gdk_display_get_default (), GTK_STYLE_PROVIDER (p),
                                                GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref (p);
}

void
korin_theme_apply_css (const KorinTheme *theme)
{
    g_autofree char *file = g_strconcat (theme->id, ".css", NULL);

    /* La feuille du thème définit les couleurs, base.css s'en sert : thème d'abord. */
    load_css (file);
    load_css ("windows.css");
    load_css ("base.css");
    g_object_set (gtk_settings_get_default (), "gtk-application-prefer-dark-theme", theme->dark, NULL);
}
