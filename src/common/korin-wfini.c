#include "korin-wfini.h"

#include <stdio.h>
#include <string.h>

char *
korin_wfini_path (void)
{
    return g_build_filename (g_get_user_config_dir (), "korin", "wayfire.ini", NULL);
}

static gboolean
is_section (const char *l, const char *section)
{
    size_t n = strlen (section);
    return l[0] == '[' && !strncmp (l + 1, section, n) && l[n + 1] == ']';
}

static gboolean
is_key (const char *l, const char *key)
{
    size_t n = strlen (key);
    while (*l == ' ' || *l == '\t')
        l++;
    if (strncmp (l, key, n))
        return FALSE;
    l += n;
    while (*l == ' ' || *l == '\t')
        l++;
    return *l == '=';
}

char *
korin_wfini_get (const char *section, const char *key)
{
    g_autofree char *path = korin_wfini_path ();
    g_autofree char *data = NULL;

    if (!g_file_get_contents (path, &data, NULL, NULL) &&
        !g_file_get_contents ("/etc/korin/wayfire.ini", &data, NULL, NULL))
        return NULL;
    g_auto (GStrv) lines = g_strsplit (data, "\n", -1);
    gboolean in = FALSE;
    for (int i = 0; lines[i]; i++) {
        if (lines[i][0] == '[')
            in = is_section (lines[i], section);
        else if (in && is_key (lines[i], key))
            return g_strstrip (g_strdup (strchr (lines[i], '=') + 1));
    }
    return NULL;
}

gboolean
korin_wfini_set (const char *section, const char *key, const char *value, GError **error)
{
    g_autofree char *path = korin_wfini_path ();
    g_autofree char *data = NULL;

    if (!g_file_get_contents (path, &data, NULL, NULL)) {
        /* (pas encore de fichier : celui du système, comme le ferait korin-session) */
        if (!g_file_get_contents ("/etc/korin/wayfire.ini", &data, NULL, error))
            return FALSE;
        g_autofree char *dir = g_path_get_dirname (path);
        g_mkdir_with_parents (dir, 0755);
    }
    g_auto (GStrv) lines = g_strsplit (data, "\n", -1);
    GString *out = g_string_new (NULL);
    gboolean in = FALSE, done = FALSE;
    g_autofree char *line = value ? g_strdup_printf ("%s = %s", key, value) : NULL;

    for (int i = 0; lines[i]; i++) {
        if (lines[i][0] == '[') {
            if (in && !done && line) {   /* fin de la section sans la clé : ajoutée ici */
                g_string_append_printf (out, "%s\n", line);
                done = TRUE;
            }
            in = is_section (lines[i], section);
        } else if (in && is_key (lines[i], key)) {
            if (line && !done)
                g_string_append_printf (out, "%s\n", line);
            done = TRUE;
            continue;
        }
        g_string_append (out, lines[i]);
        if (lines[i + 1])
            g_string_append_c (out, '\n');
    }
    if (!done && line)
        g_string_append_printf (out, "%s[%s]\n%s\n", out->len && out->str[out->len - 1] != '\n' ? "\n" : "",
                                section, line);
    FILE *f = fopen (path, "w");
    if (!f) {
        g_set_error (error, G_FILE_ERROR, G_FILE_ERROR_FAILED, "%s : impossible d'écrire", path);
        g_string_free (out, TRUE);
        return FALSE;
    }
    fputs (out->str, f);
    fclose (f);
    g_string_free (out, TRUE);
    return TRUE;
}
