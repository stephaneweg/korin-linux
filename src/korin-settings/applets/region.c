/* Réglages › Région et langue (comme le volet Région de Korin OS, src/apps/control/applets/keyboard.cpp),
 * une carte de listes déroulantes :
 *   * la disposition du clavier : tout de suite dans la session (le wayfire.ini de l'utilisateur, que
 *     Wayfire relit), et pour le système (/etc/default/keyboard : console, connexion, nouveaux comptes) ;
 *   * la langue du système (à la prochaine session) ;
 *   * le pays, pour les canaux du Wi-Fi ;
 *   * le fuseau horaire : une région, puis sa ville dans une liste sous la carte.
 * Le système change par settings-helper (pkexec), en une fois. */
#include <string.h>

#include "korin-applet.h"

typedef struct {
    const char *layout, *variant, *label;
} Layout;

static const Layout layouts[] = {
    { "fr", "", "Français" },
    { "be", "", "Belge" },
    { "ch", "fr", "Suisse romand" },
    { "ch", "", "Suisse alémanique" },
    { "ca", "", "Canadien français" },
    { "us", "", "Anglais (US)" },
    { "us", "intl", "Anglais (US, international)" },
    { "gb", "", "Anglais (Royaume-Uni)" },
    { "de", "", "Allemand" },
    { "es", "", "Espagnol" },
    { "it", "", "Italien" },
    { "pt", "", "Portugais" },
    { "nl", "", "Néerlandais" },
};

typedef struct {
    const char *locale, *label;
} Language;

static const Language languages[] = {
    { "fr_FR.UTF-8", "Français (France)" },
    { "fr_BE.UTF-8", "Français (Belgique)" },
    { "fr_CH.UTF-8", "Français (Suisse)" },
    { "fr_LU.UTF-8", "Français (Luxembourg)" },
    { "fr_CA.UTF-8", "Français (Canada)" },
    { "nl_BE.UTF-8", "Nederlands (België)" },
    { "nl_NL.UTF-8", "Nederlands (Nederland)" },
    { "de_DE.UTF-8", "Deutsch (Deutschland)" },
    { "de_AT.UTF-8", "Deutsch (Österreich)" },
    { "es_ES.UTF-8", "Español (España)" },
    { "it_IT.UTF-8", "Italiano (Italia)" },
    { "pt_PT.UTF-8", "Português (Portugal)" },
    { "en_GB.UTF-8", "English (United Kingdom)" },
    { "en_IE.UTF-8", "English (Ireland)" },
    { "en_US.UTF-8", "English (United States)" },
};

typedef struct {
    const char *code, *label;
} Country;

static const Country countries[] = {
    { "BE", "Belgique" }, { "FR", "France" }, { "CH", "Suisse" }, { "LU", "Luxembourg" }, { "CA", "Canada" },
    { "MC", "Monaco" }, { "NL", "Pays-Bas" }, { "DE", "Allemagne" }, { "AT", "Autriche" }, { "ES", "Espagne" },
    { "IT", "Italie" }, { "PT", "Portugal" }, { "GB", "Royaume-Uni" }, { "IE", "Irlande" },
    { "US", "États-Unis" }, { "MA", "Maroc" }, { "SN", "Sénégal" },
};

static struct {
    KorinAppletHost *host;
    GtkWidget *kbd, *lang, *country, *region, *cities;
    char *cur_layout, *cur_variant, *cur_locale, *cur_country, *cur_tz;
    GPtrArray *zones;      /* tous les fuseaux, triés */
    GPtrArray *regions;    /* « Europe »… */
    GPtrArray *shown;      /* les fuseaux de la liste (pointeurs dans zones) */
    char *tz;              /* le fuseau choisi */
} R;

/* ---- l'état actuel ---- */

static char *
shell_value (const char *path, const char *key)   /* KEY="valeur" d'un fichier à la /etc/default */
{
    g_autofree char *data = NULL;

    if (!g_file_get_contents (path, &data, NULL, NULL))
        return NULL;
    g_auto (GStrv) lines = g_strsplit (data, "\n", -1);
    for (int i = 0; lines[i]; i++) {
        char *l = g_strstrip (lines[i]);
        if (g_str_has_prefix (l, key) && l[strlen (key)] == '=') {
            char *v = l + strlen (key) + 1;
            if (*v == '"' || *v == '\'')
                v++;
            char *e = v + strlen (v);
            if (e > v && (e[-1] == '"' || e[-1] == '\''))
                e[-1] = 0;
            return g_strdup (v);
        }
    }
    return NULL;
}

static void
read_current (void)
{
    g_free (R.cur_layout); g_free (R.cur_variant); g_free (R.cur_locale); g_free (R.cur_country); g_free (R.cur_tz);
    R.cur_layout = shell_value ("/etc/default/keyboard", "XKBLAYOUT");
    R.cur_variant = shell_value ("/etc/default/keyboard", "XKBVARIANT");
    R.cur_locale = shell_value ("/etc/default/locale", "LANG");
    if (!R.cur_locale)
        R.cur_locale = shell_value ("/etc/locale.conf", "LANG");
    R.cur_country = NULL;
    g_autofree char *cmd = NULL;
    if (g_file_get_contents ("/boot/firmware/cmdline.txt", &cmd, NULL, NULL)) {
        char *p = strstr (cmd, "cfg80211.ieee80211_regdom=");
        if (p)
            R.cur_country = g_strndup (p + 26, 2);
    }
    g_autofree char *lt = g_file_read_link ("/etc/localtime", NULL);
    char *z = lt ? strstr (lt, "zoneinfo/") : NULL;
    R.cur_tz = g_strdup (z ? z + 9 : "UTC");
}

/* ---- les fuseaux ---- */

static int
str_cmp (gconstpointer a, gconstpointer b)
{
    return strcmp (*(char *const *) a, *(char *const *) b);
}

static void
load_zones (void)
{
    g_autofree char *data = NULL;

    if (R.zones)
        return;
    R.zones = g_ptr_array_new_with_free_func (g_free);
    R.regions = g_ptr_array_new_with_free_func (g_free);
    if (g_file_get_contents ("/usr/share/zoneinfo/zone1970.tab", &data, NULL, NULL)) {
        g_auto (GStrv) lines = g_strsplit (data, "\n", -1);
        for (int i = 0; lines[i]; i++) {
            if (lines[i][0] == '#' || !lines[i][0])
                continue;
            g_auto (GStrv) f = g_strsplit (lines[i], "\t", 4);
            if (f[0] && f[1] && f[2])
                g_ptr_array_add (R.zones, g_strdup (f[2]));
        }
    }
    g_ptr_array_add (R.zones, g_strdup ("UTC"));
    g_ptr_array_sort (R.zones, str_cmp);
    for (guint i = 0; i < R.zones->len; i++) {
        const char *z = R.zones->pdata[i];
        const char *slash = strchr (z, '/');
        g_autofree char *reg = slash ? g_strndup (z, slash - z) : g_strdup (z);
        gboolean known = FALSE;
        for (guint j = 0; j < R.regions->len && !known; j++)
            known = !strcmp (R.regions->pdata[j], reg);
        if (!known)
            g_ptr_array_add (R.regions, g_steal_pointer (&reg));
    }
}

static void
fill_cities (void)
{
    guint ri = gtk_drop_down_get_selected (GTK_DROP_DOWN (R.region));
    const char *reg = ri < R.regions->len ? R.regions->pdata[ri] : "";
    GtkWidget *child;
    GtkListBoxRow *sel = NULL;

    while ((child = gtk_widget_get_first_child (R.cities)))
        gtk_list_box_remove (GTK_LIST_BOX (R.cities), child);
    g_ptr_array_set_size (R.shown, 0);
    for (guint i = 0; i < R.zones->len; i++) {
        const char *z = R.zones->pdata[i];
        size_t n = strlen (reg);
        if (strncmp (z, reg, n) || (z[n] != '/' && z[n] != 0))
            continue;
        g_autofree char *city = g_strdup (z[n] ? z + n + 1 : z);
        g_strdelimit (city, "_", ' ');
        GtkWidget *l = gtk_label_new (city);
        gtk_label_set_xalign (GTK_LABEL (l), 0);
        gtk_list_box_append (GTK_LIST_BOX (R.cities), l);
        if (!g_strcmp0 (z, R.tz))
            sel = gtk_list_box_get_row_at_index (GTK_LIST_BOX (R.cities), R.shown->len);
        g_ptr_array_add (R.shown, (gpointer) z);
    }
    if (sel)
        gtk_list_box_select_row (GTK_LIST_BOX (R.cities), sel);
}

static void
on_city (GtkListBox *box, GtkListBoxRow *row, gpointer data)
{
    if (!row)
        return;
    g_free (R.tz);
    R.tz = g_strdup (R.shown->pdata[gtk_list_box_row_get_index (row)]);
    korin_applet_set_dirty (R.host, TRUE);
}

static void
on_region (GObject *dd, GParamSpec *p, gpointer data)
{
    fill_cities ();
}

static void
on_changed (GObject *dd, GParamSpec *p, gpointer data)
{
    korin_applet_set_dirty (R.host, TRUE);
}

/* ---- le volet ---- */

static GtkWidget *
dropdown (const char *const *labels, guint selected)
{
    GtkWidget *dd = gtk_drop_down_new_from_strings (labels);

    gtk_drop_down_set_selected (GTK_DROP_DOWN (dd), selected);
    g_signal_connect (dd, "notify::selected", G_CALLBACK (on_changed), NULL);
    return dd;
}

static GtkWidget *
build (KorinAppletHost *host)
{
    R.host = host;
    read_current ();
    load_zones ();
    if (!R.shown)
        R.shown = g_ptr_array_new ();
    g_free (R.tz);
    R.tz = g_strdup (R.cur_tz);

    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
    GtkWidget *card = korin_applet_card ();

    /* le clavier ; une disposition inconnue de la liste : la première (Français) */
    const char *kl[G_N_ELEMENTS (layouts) + 1];
    guint ksel = 0;
    for (guint i = 0; i < G_N_ELEMENTS (layouts); i++) {
        kl[i] = layouts[i].label;
        if (!g_strcmp0 (layouts[i].layout, R.cur_layout) && !g_strcmp0 (layouts[i].variant, R.cur_variant ? R.cur_variant : ""))
            ksel = i;
    }
    kl[G_N_ELEMENTS (layouts)] = NULL;
    R.kbd = dropdown (kl, ksel);
    korin_applet_card_add (card, "Disposition du clavier", R.kbd);

    const char *ll[G_N_ELEMENTS (languages) + 1];
    guint lsel = 0;
    for (guint i = 0; i < G_N_ELEMENTS (languages); i++) {
        ll[i] = languages[i].label;
        if (!g_strcmp0 (languages[i].locale, R.cur_locale))
            lsel = i;
    }
    ll[G_N_ELEMENTS (languages)] = NULL;
    R.lang = dropdown (ll, lsel);
    korin_applet_card_add (card, "Langue", R.lang);

    const char *cl[G_N_ELEMENTS (countries) + 1];
    guint csel = 0;
    for (guint i = 0; i < G_N_ELEMENTS (countries); i++) {
        cl[i] = countries[i].label;
        if (!g_strcmp0 (countries[i].code, R.cur_country))
            csel = i;
    }
    cl[G_N_ELEMENTS (countries)] = NULL;
    R.country = dropdown (cl, csel);
    korin_applet_card_add (card, "Pays (Wi-Fi)", R.country);

    const char *rl[R.regions->len + 1];
    guint rsel = 0;
    for (guint i = 0; i < R.regions->len; i++) {
        rl[i] = R.regions->pdata[i];
        if (g_str_has_prefix (R.cur_tz, rl[i]))
            rsel = i;
    }
    rl[R.regions->len] = NULL;
    R.region = gtk_drop_down_new_from_strings (rl);
    gtk_drop_down_set_selected (GTK_DROP_DOWN (R.region), rsel);
    g_signal_connect (R.region, "notify::selected", G_CALLBACK (on_region), NULL);
    korin_applet_card_add (card, "Fuseau horaire (NTP)", R.region);
    gtk_box_append (GTK_BOX (box), card);

    gtk_box_append (GTK_BOX (box), korin_applet_hint ("La langue change à la prochaine session ; certaines applications restent en anglais."));

    R.cities = gtk_list_box_new ();
    gtk_widget_add_css_class (R.cities, "korin-pane-list");
    g_signal_connect (R.cities, "row-selected", G_CALLBACK (on_city), NULL);
    GtkWidget *scroll = gtk_scrolled_window_new ();
    gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scroll), R.cities);
    gtk_widget_set_size_request (scroll, -1, 170);
    gtk_box_append (GTK_BOX (box), scroll);
    fill_cities ();
    korin_applet_set_dirty (host, FALSE);
    return box;
}

/* La disposition dans le wayfire.ini de l'utilisateur, réécrit en place : Wayfire le relit. */
static void
keyboard_live (const Layout *k)
{
    g_autofree char *ini = g_build_filename (g_get_user_config_dir (), "korin", "wayfire.ini", NULL);
    g_autofree char *data = NULL;

    if (!g_file_get_contents (ini, &data, NULL, NULL))
        return;
    g_auto (GStrv) lines = g_strsplit (data, "\n", -1);
    GString *out = g_string_new (NULL);
    for (int i = 0; lines[i]; i++) {
        if (g_str_has_prefix (lines[i], "xkb_layout"))
            g_string_append_printf (out, "xkb_layout = %s", k->layout);
        else if (g_str_has_prefix (lines[i], "xkb_variant"))
            g_string_append_printf (out, "xkb_variant = %s", k->variant);
        else
            g_string_append (out, lines[i]);
        if (lines[i + 1])
            g_string_append_c (out, '\n');
    }
    FILE *f = fopen (ini, "w");
    if (f) {
        fputs (out->str, f);
        fclose (f);
    }
    g_string_free (out, TRUE);
}

static void
apply (KorinAppletHost *host)
{
    const Layout *k = &layouts[gtk_drop_down_get_selected (GTK_DROP_DOWN (R.kbd))];
    const Language *l = &languages[gtk_drop_down_get_selected (GTK_DROP_DOWN (R.lang))];
    const Country *c = &countries[gtk_drop_down_get_selected (GTK_DROP_DOWN (R.country))];
    g_autoptr (GPtrArray) argv = g_ptr_array_new ();
    gboolean lang_changed = g_strcmp0 (l->locale, R.cur_locale) != 0;

    if (g_strcmp0 (k->layout, R.cur_layout) || g_strcmp0 (k->variant, R.cur_variant ? R.cur_variant : "")) {
        g_ptr_array_add (argv, "keyboard");
        g_ptr_array_add (argv, (char *) k->layout);
        g_ptr_array_add (argv, (char *) k->variant);
        g_ptr_array_add (argv, "--");
    }
    if (lang_changed) {
        g_ptr_array_add (argv, "locale");
        g_ptr_array_add (argv, (char *) l->locale);
        g_ptr_array_add (argv, "--");
    }
    if (g_strcmp0 (c->code, R.cur_country)) {
        g_ptr_array_add (argv, "country");
        g_ptr_array_add (argv, (char *) c->code);
        g_ptr_array_add (argv, "--");
    }
    if (R.tz && g_strcmp0 (R.tz, R.cur_tz)) {
        g_ptr_array_add (argv, "timezone");
        g_ptr_array_add (argv, R.tz);
    }
    keyboard_live (k);   /* (sans droits : la session de l'utilisateur) */
    if (argv->len) {
        g_autoptr (GError) err = NULL;
        g_ptr_array_add (argv, NULL);
        g_free (korin_applet_run_root ((const char *const *) argv->pdata, &err));
        if (err) {
            korin_applet_set_message (host, err->message, TRUE);
            return;
        }
    }
    read_current ();
    korin_applet_set_message (host, lang_changed ? "La langue changera à la prochaine session." : NULL, FALSE);
}

const int korin_applet_abi = KORIN_APPLET_ABI;
const KorinApplet korin_applet = {
    .name = "clavier", .label = "Région", .title = "Région et langue", .icon = "clavier", .order = 20,
    .subtitle = "Clavier, langue et heure de cet appareil.",
    .build = build, .apply = apply,
};
