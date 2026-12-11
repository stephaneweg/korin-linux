/* korin-setup : l'assistant de premier démarrage de Korin Linux, à la façon du Setup de Korin OS
 * (docs/PREMIER-DEMARRAGE.md de Korin OS). Étapes : Bienvenue, Région, Clavier, Réseau,
 * Utilisateur, Logiciels, Terminer. Il tourne en root, seul dans une session Wayfire sans
 * raccourcis (/usr/lib/korin/setup-session) ; tout ce qui change la machine est fait à la fin
 * par un seul script, /usr/lib/korin/setup-apply, qui lit les réponses dans un fichier et le
 * mot de passe sur son entrée. */
#include <pwd.h>
#include <stdlib.h>
#include <string.h>

#include "korin-theme.h"
#include "setup.h"

#define OS_NAME "Korin Linux"

/* ---- Données : pays, langues ------------------------------------------- */

typedef struct {
    const char *code, *name, *locale, *layout, *variant, *tz;
} Country;

static const Country countries[] = {
    { "BE", "Belgique", "fr_BE.UTF-8", "be", "", "Europe/Brussels" },
    { "FR", "France", "fr_FR.UTF-8", "fr", "", "Europe/Paris" },
    { "CH", "Suisse", "fr_CH.UTF-8", "ch", "fr", "Europe/Zurich" },
    { "LU", "Luxembourg", "fr_LU.UTF-8", "ch", "fr", "Europe/Luxembourg" },
    { "CA", "Canada", "fr_CA.UTF-8", "ca", "", "America/Toronto" },
    { "MC", "Monaco", "fr_FR.UTF-8", "fr", "", "Europe/Monaco" },
    { "NL", "Pays-Bas", "nl_NL.UTF-8", "us", "", "Europe/Amsterdam" },
    { "DE", "Allemagne", "de_DE.UTF-8", "de", "", "Europe/Berlin" },
    { "AT", "Autriche", "de_AT.UTF-8", "at", "", "Europe/Vienna" },
    { "ES", "Espagne", "es_ES.UTF-8", "es", "", "Europe/Madrid" },
    { "IT", "Italie", "it_IT.UTF-8", "it", "", "Europe/Rome" },
    { "PT", "Portugal", "pt_PT.UTF-8", "pt", "", "Europe/Lisbon" },
    { "GB", "Royaume-Uni", "en_GB.UTF-8", "gb", "", "Europe/London" },
    { "IE", "Irlande", "en_IE.UTF-8", "ie", "", "Europe/Dublin" },
    { "US", "États-Unis", "en_US.UTF-8", "us", "", "America/New_York" },
    { "MA", "Maroc", "fr_FR.UTF-8", "fr", "", "Africa/Casablanca" },
    { "SN", "Sénégal", "fr_FR.UTF-8", "fr", "", "Africa/Dakar" },
};

typedef struct {
    const char *locale, *name;
} Language;

static const Language languages[] = {
    { "fr_BE.UTF-8", "Français (Belgique)" },
    { "fr_FR.UTF-8", "Français (France)" },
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

/* ---- État -------------------------------------------------------------- */

enum { PAGE_WELCOME, PAGE_REGION, PAGE_KEYBOARD, PAGE_NETWORK, PAGE_USER, PAGE_SOFTWARE, PAGE_FINISH,
       PAGE_INSTALL, N_PAGES };

static const char *step_names[] = { "Bienvenue", "Région", "Clavier", "Réseau", "Utilisateur", "Logiciels",
                                    "Terminer" };

typedef struct {
    Answers a;
    GtkWidget *window;
    GtkWidget *stack;
    GtkWidget *steps[PAGE_FINISH + 1];
    GtkWidget *back, *next;
    int page;

    /* Région */
    GtkWidget *country_dd, *lang_dd, *tz_dd;
    GtkStringList *tz_list;
    /* Clavier */
    GtkWidget *layout_dd, *variant_dd;
    GPtrArray *layouts;      /* char * : codes, même ordre que la liste */
    GPtrArray *variants;     /* char * : « layout\tvariant », toutes */
    GPtrArray *cur_variants; /* char * : variantes de la disposition choisie ("" = aucune) */
    gboolean kb_updating;
    /* Utilisateur */
    GtkWidget *fullname, *login, *pass1, *pass2, *autologin, *user_error;
    gboolean login_edited;
    /* Terminer */
    GtkWidget *summary;
    /* Installation */
    GtkWidget *progress, *progress_label, *log, *done_box;
    GtkTextBuffer *log_buf;
} Setup;

static Setup S;

gboolean
setup_dry_run (void)
{
    const char *v = g_getenv ("KORIN_SETUP_DRYRUN");
    return v && *v && !g_str_equal (v, "0");
}

void
setup_run (const char *const *argv)
{
    g_autofree char *line = g_strjoinv (" ", (char **) argv);
    if (setup_dry_run ()) {
        g_print ("[à blanc] %s\n", line);
        return;
    }
    g_autoptr (GError) err = NULL;
    if (!g_spawn_async (NULL, (char **) argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, &err))
        g_warning ("%s : %s", line, err->message);
}

static void
set_str (char **field, const char *value)
{
    g_free (*field);
    *field = g_strdup (value ? value : "");
}

/* ---- Petits outils d'interface ------------------------------------------ */

static GtkWidget *
page_box (const char *title, const char *intro)
{
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 12);
    GtkWidget *t = gtk_label_new (title);
    gtk_widget_add_css_class (t, "setup-title");
    gtk_label_set_xalign (GTK_LABEL (t), 0);
    gtk_box_append (GTK_BOX (box), t);
    if (intro) {
        GtkWidget *i = gtk_label_new (intro);
        gtk_label_set_xalign (GTK_LABEL (i), 0);
        gtk_label_set_wrap (GTK_LABEL (i), TRUE);
        gtk_box_append (GTK_BOX (box), i);
    }
    return box;
}

static GtkWidget *
field (GtkWidget *grid, int row, const char *label, GtkWidget *w)
{
    GtkWidget *l = gtk_label_new (label);
    gtk_label_set_xalign (GTK_LABEL (l), 1);
    gtk_widget_add_css_class (l, "setup-field");
    gtk_widget_set_hexpand (w, TRUE);
    gtk_grid_attach (GTK_GRID (grid), l, 0, row, 1, 1);
    gtk_grid_attach (GTK_GRID (grid), w, 1, row, 1, 1);
    return w;
}

static GtkWidget *
form_grid (void)
{
    GtkWidget *g = gtk_grid_new ();
    gtk_grid_set_row_spacing (GTK_GRID (g), 10);
    gtk_grid_set_column_spacing (GTK_GRID (g), 12);
    gtk_widget_set_margin_top (g, 8);
    return g;
}

static guint
dd_selected (GtkWidget *dd)
{
    return gtk_drop_down_get_selected (GTK_DROP_DOWN (dd));
}

static GtkWidget *
dropdown_with_search (GtkStringList *model)
{
    GtkExpression *expr = gtk_property_expression_new (GTK_TYPE_STRING_OBJECT, NULL, "string");
    GtkWidget *dd = gtk_drop_down_new (G_LIST_MODEL (model), expr);
    gtk_drop_down_set_enable_search (GTK_DROP_DOWN (dd), TRUE);
    return dd;
}

/* ---- Clavier : dispositions de xkb, appliquées tout de suite ----------- */

#define XKB_LIST "/usr/share/X11/xkb/rules/evdev.lst"

static void
apply_keyboard_live (void)
{
    const char *ini = g_getenv ("KORIN_SETUP_WAYFIRE_INI");
    g_autofree char *data = NULL;

    /* Wayfire relit son fichier de configuration quand il change : la disposition s'applique
     * à l'assistant lui-même (on peut l'essayer dans le champ de l'étape). */
    if (!ini || !g_file_get_contents (ini, &data, NULL, NULL))
        return;
    g_auto (GStrv) lines = g_strsplit (data, "\n", -1);
    GString *out = g_string_new (NULL);
    for (int i = 0; lines[i]; i++) {
        if (g_str_has_prefix (lines[i], "xkb_layout"))
            g_string_append_printf (out, "xkb_layout = %s", S.a.layout);
        else if (g_str_has_prefix (lines[i], "xkb_variant"))
            g_string_append_printf (out, "xkb_variant = %s", S.a.variant);
        else
            g_string_append (out, lines[i]);
        if (lines[i + 1])
            g_string_append_c (out, '\n');
    }
    /* Écrit en place (même fichier, même inode) : le suivi de Wayfire le voit toujours. */
    FILE *f = fopen (ini, "w");
    if (f) {
        fputs (out->str, f);
        fclose (f);
    }
    g_string_free (out, TRUE);
}

static void
load_xkb (GtkStringList *layout_names)
{
    g_autofree char *data = NULL;
    int section = 0;  /* 1 : layout, 2 : variant */

    S.layouts = g_ptr_array_new_with_free_func (g_free);
    S.variants = g_ptr_array_new_with_free_func (g_free);
    if (!g_file_get_contents (XKB_LIST, &data, NULL, NULL)) {
        static const char *fallback[][2] = { { "be", "Belgian" }, { "fr", "French" }, { "ch", "Swiss" },
                                             { "us", "English (US)" }, { "gb", "English (UK)" },
                                             { "de", "German" } };
        for (guint i = 0; i < G_N_ELEMENTS (fallback); i++) {
            g_ptr_array_add (S.layouts, g_strdup (fallback[i][0]));
            gtk_string_list_append (layout_names, fallback[i][1]);
        }
        return;
    }
    g_auto (GStrv) lines = g_strsplit (data, "\n", -1);
    for (int i = 0; lines[i]; i++) {
        char *l = lines[i];
        if (l[0] == '!') {
            section = g_str_has_prefix (l, "! layout") ? 1 : g_str_has_prefix (l, "! variant") ? 2 : 0;
            continue;
        }
        g_strstrip (l);
        if (!*l || !section)
            continue;
        char *sp = strpbrk (l, " \t");
        if (!sp)
            continue;
        *sp = 0;
        char *desc = g_strstrip (sp + 1);
        if (section == 1) {
            g_ptr_array_add (S.layouts, g_strdup (l));
            g_autofree char *label = g_strdup_printf ("%s (%s)", desc, l);
            gtk_string_list_append (layout_names, label);
        } else {
            /* « azerty  fr: French (AZERTY) » */
            char *colon = strchr (desc, ':');
            if (!colon)
                continue;
            *colon = 0;
            g_ptr_array_add (S.variants, g_strdup_printf ("%s\t%s\t%s", desc, l, g_strstrip (colon + 1)));
        }
    }
}

static void
fill_variants (void)
{
    GtkStringList *names = gtk_string_list_new (NULL);
    guint sel = 0;

    if (S.cur_variants)
        g_ptr_array_unref (S.cur_variants);
    S.cur_variants = g_ptr_array_new_with_free_func (g_free);
    g_ptr_array_add (S.cur_variants, g_strdup (""));
    gtk_string_list_append (names, "Par défaut");
    for (guint i = 0; i < S.variants->len; i++) {
        g_auto (GStrv) p = g_strsplit (g_ptr_array_index (S.variants, i), "\t", 3);
        if (!g_str_equal (p[0], S.a.layout))
            continue;
        if (g_str_equal (p[1], S.a.variant))
            sel = S.cur_variants->len;
        g_ptr_array_add (S.cur_variants, g_strdup (p[1]));
        gtk_string_list_append (names, p[2]);
    }
    gtk_drop_down_set_model (GTK_DROP_DOWN (S.variant_dd), G_LIST_MODEL (names));
    gtk_drop_down_set_selected (GTK_DROP_DOWN (S.variant_dd), sel);
    g_object_unref (names);
}

static void
select_layout (const char *layout, const char *variant)
{
    S.kb_updating = TRUE;
    set_str (&S.a.layout, layout);
    set_str (&S.a.variant, variant);
    for (guint i = 0; i < S.layouts->len; i++)
        if (g_str_equal (g_ptr_array_index (S.layouts, i), layout))
            gtk_drop_down_set_selected (GTK_DROP_DOWN (S.layout_dd), i);
    fill_variants ();
    S.kb_updating = FALSE;
    apply_keyboard_live ();
}

static void
on_layout (GObject *dd, GParamSpec *p, gpointer data)
{
    if (S.kb_updating)
        return;
    guint i = dd_selected (S.layout_dd);
    if (i >= S.layouts->len)
        return;
    select_layout (g_ptr_array_index (S.layouts, i), "");
}

static void
on_variant (GObject *dd, GParamSpec *p, gpointer data)
{
    if (S.kb_updating || !S.cur_variants)
        return;
    guint i = dd_selected (S.variant_dd);
    if (i >= S.cur_variants->len)
        return;
    set_str (&S.a.variant, g_ptr_array_index (S.cur_variants, i));
    apply_keyboard_live ();
}

static GtkWidget *
keyboard_page (void)
{
    GtkWidget *box = page_box ("Clavier", "Choisissez la disposition de votre clavier. Elle s'applique tout de "
                                          "suite : essayez-la dans le champ ci-dessous.");
    GtkWidget *grid = form_grid ();
    GtkStringList *names = gtk_string_list_new (NULL);

    load_xkb (names);
    S.layout_dd = field (grid, 0, "Disposition", dropdown_with_search (names));
    S.variant_dd = field (grid, 1, "Variante", gtk_drop_down_new_from_strings ((const char *[]) { "Par défaut", NULL }));
    GtkWidget *test = field (grid, 2, "Essai", gtk_entry_new ());
    g_object_set (test, "placeholder-text", "Tapez ici : àéèçù @ # €", NULL);
    g_signal_connect (S.layout_dd, "notify::selected", G_CALLBACK (on_layout), NULL);
    g_signal_connect (S.variant_dd, "notify::selected", G_CALLBACK (on_variant), NULL);
    gtk_box_append (GTK_BOX (box), grid);
    return box;
}

/* ---- Région : pays, langue, fuseau ------------------------------------- */

static void
fill_timezones (const Country *c)
{
    g_autofree char *data = NULL;
    guint n = 0, sel = 0;
    gboolean have_default = FALSE;

    gtk_string_list_splice (S.tz_list, 0, g_list_model_get_n_items (G_LIST_MODEL (S.tz_list)), NULL);
    if (g_file_get_contents ("/usr/share/zoneinfo/zone1970.tab", &data, NULL, NULL)) {
        g_auto (GStrv) lines = g_strsplit (data, "\n", -1);
        for (int i = 0; lines[i]; i++) {
            if (lines[i][0] == '#' || !lines[i][0])
                continue;
            g_auto (GStrv) f = g_strsplit (lines[i], "\t", 4);
            if (!f[0] || !f[1] || !f[2])
                continue;
            g_auto (GStrv) codes = g_strsplit (f[0], ",", -1);
            if (!g_strv_contains ((const char *const *) codes, c->code))
                continue;
            if (g_str_equal (f[2], c->tz)) {
                sel = n;
                have_default = TRUE;
            }
            gtk_string_list_append (S.tz_list, f[2]);
            n++;
        }
    }
    if (!have_default) {
        gtk_string_list_append (S.tz_list, c->tz);
        sel = n;
    }
    gtk_drop_down_set_selected (GTK_DROP_DOWN (S.tz_dd), sel);
}

static void
on_country (GObject *dd, GParamSpec *p, gpointer data)
{
    guint i = dd_selected (S.country_dd);
    if (i >= G_N_ELEMENTS (countries))
        return;
    const Country *c = &countries[i];

    set_str (&S.a.country, c->code);
    for (guint j = 0; j < G_N_ELEMENTS (languages); j++)
        if (g_str_equal (languages[j].locale, c->locale))
            gtk_drop_down_set_selected (GTK_DROP_DOWN (S.lang_dd), j);
    fill_timezones (c);
    select_layout (c->layout, c->variant);

    /* Les canaux Wi-Fi permis dépendent du pays : réglés tout de suite pour l'étape Réseau. */
    const char *argv[] = { "iw", "reg", "set", c->code, NULL };
    setup_run (argv);
}

static GtkWidget *
region_page (void)
{
    GtkWidget *box = page_box ("Région", "Le pays propose la langue, le fuseau horaire et le clavier ; changez-les "
                                         "si besoin.");
    GtkWidget *grid = form_grid ();
    GtkStringList *cn = gtk_string_list_new (NULL);
    GtkStringList *ln = gtk_string_list_new (NULL);

    for (guint i = 0; i < G_N_ELEMENTS (countries); i++)
        gtk_string_list_append (cn, countries[i].name);
    for (guint i = 0; i < G_N_ELEMENTS (languages); i++)
        gtk_string_list_append (ln, languages[i].name);
    S.tz_list = gtk_string_list_new (NULL);

    S.country_dd = field (grid, 0, "Pays", dropdown_with_search (cn));
    S.lang_dd = field (grid, 1, "Langue", gtk_drop_down_new (G_LIST_MODEL (ln), NULL));
    S.tz_dd = field (grid, 2, "Fuseau horaire", gtk_drop_down_new (G_LIST_MODEL (g_object_ref (S.tz_list)), NULL));
    gtk_box_append (GTK_BOX (box), grid);
    return box;
}

/* ---- Utilisateur -------------------------------------------------------- */

static void
on_fullname (GtkEditable *e, gpointer data)
{
    if (S.login_edited)
        return;
    /* Le prénom, en minuscules sans accents : « Stéphane Dupont » → « stephane ». */
    g_autofree char *ascii = g_str_to_ascii (gtk_editable_get_text (e), "C");
    GString *login = g_string_new (NULL);
    for (const char *p = ascii; *p && *p != ' '; p++)
        if (g_ascii_isalnum (*p))
            g_string_append_c (login, g_ascii_tolower (*p));
    g_signal_handlers_block_matched (S.login, G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL, &S.login_edited);
    gtk_editable_set_text (GTK_EDITABLE (S.login), login->str);
    g_signal_handlers_unblock_matched (S.login, G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL, &S.login_edited);
    g_string_free (login, TRUE);
}

static void
on_login_changed (GtkEditable *e, gpointer flag)
{
    *(gboolean *) flag = *gtk_editable_get_text (e) != 0;
}

static GtkWidget *
user_page (void)
{
    GtkWidget *box = page_box ("Utilisateur", "Votre compte sur cet appareil. Le mot de passe sert aussi pour les "
                                              "tâches d'administration (sudo).");
    GtkWidget *grid = form_grid ();

    S.fullname = field (grid, 0, "Nom complet", gtk_entry_new ());
    S.login = field (grid, 1, "Identifiant", gtk_entry_new ());
    S.pass1 = field (grid, 2, "Mot de passe", gtk_password_entry_new ());
    S.pass2 = field (grid, 3, "Confirmation", gtk_password_entry_new ());
    gtk_password_entry_set_show_peek_icon (GTK_PASSWORD_ENTRY (S.pass1), TRUE);
    gtk_password_entry_set_show_peek_icon (GTK_PASSWORD_ENTRY (S.pass2), TRUE);
    S.autologin = gtk_check_button_new_with_label ("Ouvrir ma session sans mot de passe au démarrage");
    gtk_check_button_set_active (GTK_CHECK_BUTTON (S.autologin), TRUE);
    gtk_grid_attach (GTK_GRID (grid), S.autologin, 1, 4, 1, 1);
    S.user_error = gtk_label_new ("");
    gtk_widget_add_css_class (S.user_error, "setup-error");
    gtk_label_set_xalign (GTK_LABEL (S.user_error), 0);
    gtk_grid_attach (GTK_GRID (grid), S.user_error, 1, 5, 1, 1);

    g_signal_connect (S.fullname, "changed", G_CALLBACK (on_fullname), NULL);
    g_signal_connect (S.login, "changed", G_CALLBACK (on_login_changed), &S.login_edited);
    gtk_box_append (GTK_BOX (box), grid);
    return box;
}

static gboolean
check_user (void)
{
    const char *full = gtk_editable_get_text (GTK_EDITABLE (S.fullname));
    const char *login = gtk_editable_get_text (GTK_EDITABLE (S.login));
    const char *p1 = gtk_editable_get_text (GTK_EDITABLE (S.pass1));
    const char *p2 = gtk_editable_get_text (GTK_EDITABLE (S.pass2));
    const char *err = NULL;

    if (!g_regex_match_simple ("^[a-z_][a-z0-9_-]{0,31}$", login, 0, 0))
        err = "L'identifiant : des minuscules sans accents, des chiffres, « - » ou « _ », 32 au plus.";
    else if (getpwnam (login))
        err = "Cet identifiant est déjà pris par le système.";
    else if (!*p1)
        err = "Choisissez un mot de passe.";
    else if (!g_str_equal (p1, p2))
        err = "Les deux mots de passe ne sont pas les mêmes.";
    else if (strchr (full, ':') || strchr (full, ','))
        err = "Le nom complet ne peut pas contenir « : » ni « , ».";

    gtk_label_set_text (GTK_LABEL (S.user_error), err ? err : "");
    if (err)
        return FALSE;
    set_str (&S.a.fullname, full);
    set_str (&S.a.login, login);
    set_str (&S.a.password, p1);
    S.a.autologin = gtk_check_button_get_active (GTK_CHECK_BUTTON (S.autologin));
    return TRUE;
}

/* ---- Terminer et installer ---------------------------------------------- */

static void
collect_region (void)
{
    guint l = dd_selected (S.lang_dd);
    if (l < G_N_ELEMENTS (languages))
        set_str (&S.a.locale, languages[l].locale);
    GtkStringObject *tz = gtk_drop_down_get_selected_item (GTK_DROP_DOWN (S.tz_dd));
    if (tz)
        set_str (&S.a.timezone, gtk_string_object_get_string (tz));
}

static void
fill_summary (void)
{
    GString *s = g_string_new (NULL);
    guint l = dd_selected (S.lang_dd), c = dd_selected (S.country_dd);

    software_collect (&S.a);
    g_string_append_printf (s, "Pays : %s\n", c < G_N_ELEMENTS (countries) ? countries[c].name : S.a.country);
    g_string_append_printf (s, "Langue : %s\n", l < G_N_ELEMENTS (languages) ? languages[l].name : S.a.locale);
    g_string_append_printf (s, "Fuseau horaire : %s\n", S.a.timezone);
    g_string_append_printf (s, "Clavier : %s%s%s\n", S.a.layout, *S.a.variant ? ", " : "", S.a.variant);
    g_string_append_printf (s, "Compte : %s (%s)%s\n", S.a.fullname, S.a.login,
                            S.a.autologin ? ", ouvert au démarrage" : "");
    g_string_append_printf (s, "Logiciels : %s\n",
                            S.a.packages->len ? "" : "aucun");
    for (guint i = 0; i < S.a.packages->len; i++)
        g_string_append_printf (s, "%s%s", i ? ", " : "    ", (char *) g_ptr_array_index (S.a.packages, i));
    gtk_label_set_text (GTK_LABEL (S.summary), s->str);
    g_string_free (s, TRUE);
}

static GtkWidget *
finish_page (void)
{
    GtkWidget *box = page_box ("Terminer", "Voici ce qui va être réglé. « Installer » applique tout, installe les "
                                           "logiciels choisis, puis l'appareil redémarre sur votre session.");
    S.summary = gtk_label_new ("");
    gtk_label_set_xalign (GTK_LABEL (S.summary), 0);
    gtk_label_set_wrap (GTK_LABEL (S.summary), TRUE);
    gtk_label_set_selectable (GTK_LABEL (S.summary), FALSE);
    gtk_widget_add_css_class (S.summary, "setup-summary");
    gtk_box_append (GTK_BOX (box), S.summary);
    return box;
}

static void
log_line (const char *line)
{
    GtkTextIter end;
    gtk_text_buffer_get_end_iter (S.log_buf, &end);
    gtk_text_buffer_insert (S.log_buf, &end, line, -1);
    gtk_text_buffer_insert (S.log_buf, &end, "\n", 1);
    gtk_text_buffer_get_end_iter (S.log_buf, &end);
    GtkTextMark *mark = gtk_text_buffer_create_mark (S.log_buf, NULL, &end, FALSE);
    gtk_text_view_scroll_mark_onscreen (GTK_TEXT_VIEW (S.log), mark);
    gtk_text_buffer_delete_mark (S.log_buf, mark);
}

static void read_next (GDataInputStream *in);

static void
on_line (GObject *src, GAsyncResult *res, gpointer data)
{
    GDataInputStream *in = G_DATA_INPUT_STREAM (src);
    g_autofree char *line = g_data_input_stream_read_line_finish_utf8 (in, res, NULL, NULL);

    if (!line) {
        g_object_unref (in);
        return;
    }
    /* « @@ 42 Texte » : avancement ; le reste va au journal. */
    if (g_str_has_prefix (line, "@@ ")) {
        char *end = NULL;
        double pct = g_ascii_strtod (line + 3, &end);
        gtk_progress_bar_set_fraction (GTK_PROGRESS_BAR (S.progress), CLAMP (pct / 100.0, 0, 1));
        if (end && *end)
            gtk_label_set_text (GTK_LABEL (S.progress_label), g_strstrip (end));
    }
    log_line (line);
    read_next (in);
}

static void
read_next (GDataInputStream *in)
{
    g_data_input_stream_read_line_async (in, G_PRIORITY_DEFAULT, NULL, on_line, NULL);
}

static void
on_reboot (GtkButton *b, gpointer data)
{
    const char *argv[] = { "systemctl", "reboot", NULL };
    setup_run (argv);
    if (setup_dry_run ())
        gtk_window_close (GTK_WINDOW (S.window));
}

static void start_apply (void);

static void
on_retry (GtkButton *b, gpointer data)
{
    gtk_widget_set_visible (S.done_box, FALSE);
    start_apply ();
}

static void
on_apply_done (GObject *src, GAsyncResult *res, gpointer data)
{
    GSubprocess *proc = G_SUBPROCESS (src);
    g_autoptr (GError) err = NULL;
    GtkWidget *child;

    g_subprocess_wait_finish (proc, res, &err);
    while ((child = gtk_widget_get_first_child (S.done_box)))
        gtk_box_remove (GTK_BOX (S.done_box), child);

    if (!err && g_subprocess_get_successful (proc)) {
        GtkWidget *b = gtk_button_new_with_label ("Redémarrer");
        gtk_widget_add_css_class (b, "suggested-action");
        g_signal_connect (b, "clicked", G_CALLBACK (on_reboot), NULL);
        gtk_progress_bar_set_fraction (GTK_PROGRESS_BAR (S.progress), 1);
        gtk_label_set_text (GTK_LABEL (S.progress_label), "C'est prêt. " OS_NAME " redémarre sur votre session.");
        gtk_box_append (GTK_BOX (S.done_box), b);
    } else {
        GtkWidget *b = gtk_button_new_with_label ("Réessayer");
        g_signal_connect (b, "clicked", G_CALLBACK (on_retry), NULL);
        gtk_label_set_text (GTK_LABEL (S.progress_label), "Quelque chose a échoué : voir le journal.");
        gtk_box_append (GTK_BOX (S.done_box), b);
    }
    gtk_widget_set_visible (S.done_box, TRUE);
}

static char *
write_answers (GError **err)
{
    g_autoptr (GKeyFile) kf = g_key_file_new ();
    g_autofree char *pkgs = NULL;
    const char *dir = setup_dry_run () ? g_get_user_runtime_dir () : "/run/korin-setup";
    char *path = g_build_filename (dir, "answers.ini", NULL);

    g_ptr_array_add (S.a.packages, NULL);
    pkgs = g_strjoinv (" ", (char **) S.a.packages->pdata);
    g_ptr_array_remove_index (S.a.packages, S.a.packages->len - 1);

    g_key_file_set_string (kf, "setup", "country", S.a.country);
    g_key_file_set_string (kf, "setup", "locale", S.a.locale);
    g_key_file_set_string (kf, "setup", "timezone", S.a.timezone);
    g_key_file_set_string (kf, "setup", "layout", S.a.layout);
    g_key_file_set_string (kf, "setup", "variant", S.a.variant);
    g_key_file_set_string (kf, "setup", "fullname", S.a.fullname);
    g_key_file_set_string (kf, "setup", "login", S.a.login);
    g_key_file_set_boolean (kf, "setup", "autologin", S.a.autologin);
    g_key_file_set_string (kf, "setup", "packages", pkgs);

    g_mkdir_with_parents (dir, 0700);
    if (!g_key_file_save_to_file (kf, path, err)) {
        g_free (path);
        return NULL;
    }
    return path;
}

static void
start_apply (void)
{
    g_autoptr (GError) err = NULL;
    g_autofree char *answers = write_answers (&err);
    const char *script = g_getenv ("KORIN_SETUP_APPLY");

    if (!script)
        script = "/usr/lib/korin/setup-apply";
    if (!answers) {
        log_line (err->message);
        return;
    }
    gtk_progress_bar_set_fraction (GTK_PROGRESS_BAR (S.progress), 0);
    gtk_label_set_text (GTK_LABEL (S.progress_label), "Préparation…");

    GSubprocess *proc = g_subprocess_new (G_SUBPROCESS_FLAGS_STDIN_PIPE | G_SUBPROCESS_FLAGS_STDOUT_PIPE |
                                              G_SUBPROCESS_FLAGS_STDERR_MERGE,
                                          &err, script, answers, NULL);
    if (!proc) {
        log_line (err->message);
        return;
    }
    /* Le mot de passe passe par l'entrée du script : jamais sur la ligne de commande ni dans un fichier. */
    GOutputStream *in = g_subprocess_get_stdin_pipe (proc);
    g_autofree char *pw = g_strconcat (S.a.password, "\n", NULL);
    g_output_stream_write_all (in, pw, strlen (pw), NULL, NULL, NULL);
    g_output_stream_close (in, NULL, NULL);
    memset (pw, 0, strlen (pw));

    GDataInputStream *out = g_data_input_stream_new (g_subprocess_get_stdout_pipe (proc));
    read_next (out);
    g_subprocess_wait_async (proc, NULL, on_apply_done, NULL);
}

static GtkWidget *
install_page (void)
{
    GtkWidget *box = page_box ("Installation", NULL);
    GtkWidget *scroll = gtk_scrolled_window_new ();
    GtkWidget *exp = gtk_expander_new ("Détails");

    S.progress_label = gtk_label_new ("");
    gtk_label_set_xalign (GTK_LABEL (S.progress_label), 0);
    S.progress = gtk_progress_bar_new ();
    S.log = gtk_text_view_new ();
    S.log_buf = gtk_text_view_get_buffer (GTK_TEXT_VIEW (S.log));
    gtk_text_view_set_editable (GTK_TEXT_VIEW (S.log), FALSE);
    gtk_text_view_set_monospace (GTK_TEXT_VIEW (S.log), TRUE);
    gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scroll), S.log);
    gtk_widget_set_vexpand (scroll, TRUE);
    gtk_expander_set_child (GTK_EXPANDER (exp), scroll);
    gtk_widget_set_vexpand (exp, TRUE);
    S.done_box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign (S.done_box, GTK_ALIGN_END);
    gtk_widget_set_visible (S.done_box, FALSE);

    gtk_box_append (GTK_BOX (box), S.progress_label);
    gtk_box_append (GTK_BOX (box), S.progress);
    gtk_box_append (GTK_BOX (box), exp);
    /* (S.done_box, Redémarrer ou Réessayer, va dans la barre du bas, hors du défilement :
     * sur un petit écran, il reste visible sans descendre) */
    return box;
}

/* ---- Bienvenue ------------------------------------------------------------ */

static GtkWidget *
welcome_page (void)
{
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 16);
    GtkWidget *logo = gtk_label_new ("◆");
    GtkWidget *title = gtk_label_new ("Bienvenue dans " OS_NAME);
    GtkWidget *intro = gtk_label_new ("Quelques questions pour préparer votre Raspberry Pi : votre région, votre "
                                      "clavier, le réseau, votre compte et les logiciels à installer.");

    gtk_widget_set_valign (box, GTK_ALIGN_CENTER);
    gtk_widget_set_vexpand (box, TRUE);
    gtk_widget_add_css_class (logo, "setup-logo");
    gtk_widget_add_css_class (title, "setup-welcome");
    gtk_label_set_wrap (GTK_LABEL (intro), TRUE);
    gtk_label_set_justify (GTK_LABEL (intro), GTK_JUSTIFY_CENTER);
    gtk_box_append (GTK_BOX (box), logo);
    gtk_box_append (GTK_BOX (box), title);
    gtk_box_append (GTK_BOX (box), intro);
    return box;
}

/* ---- Navigation ----------------------------------------------------------- */

static void
show_page (int page)
{
    char name[8];

    S.page = page;
    g_snprintf (name, sizeof name, "%d", page);
    gtk_stack_set_visible_child_name (GTK_STACK (S.stack), name);
    for (int i = 0; i <= PAGE_FINISH; i++) {
        gtk_widget_remove_css_class (S.steps[i], "current");
        gtk_widget_remove_css_class (S.steps[i], "done");
        if (i == MIN (page, PAGE_FINISH))
            gtk_widget_add_css_class (S.steps[i], "current");
        else if (i < page)
            gtk_widget_add_css_class (S.steps[i], "done");
    }
    gtk_widget_set_visible (S.back, page > PAGE_WELCOME && page < PAGE_INSTALL);
    gtk_widget_set_visible (S.next, page < PAGE_INSTALL);
    gtk_button_set_label (GTK_BUTTON (S.next), page == PAGE_FINISH   ? "Installer"
                                               : page == PAGE_WELCOME ? "Commencer"
                                                                      : "Suivant");
    if (page == PAGE_USER)
        gtk_widget_grab_focus (S.fullname);
    if (page == PAGE_SOFTWARE)
        software_refresh ();
}

static void
on_next (GtkButton *b, gpointer data)
{
    switch (S.page) {
    case PAGE_REGION:
        collect_region ();
        break;
    case PAGE_USER:
        if (!check_user ())
            return;
        break;
    case PAGE_SOFTWARE:
        collect_region ();
        fill_summary ();
        break;
    case PAGE_FINISH:
        show_page (PAGE_INSTALL);
        start_apply ();
        return;
    }
    show_page (S.page + 1);
}

static void
on_back (GtkButton *b, gpointer data)
{
    if (S.page > PAGE_WELCOME)
        show_page (S.page - 1);
}

/* Le premier écran est-il plus petit que la fenêtre de l'assistant (860 x 580, avec
 * la barre de titre et les marges) ? */
static gboolean
screen_is_small (void)
{
    GListModel *mons = gdk_display_get_monitors (gdk_display_get_default ());
    g_autoptr (GdkMonitor) m = g_list_model_get_item (mons, 0);
    GdkRectangle r;

    if (!m)
        return FALSE;
    gdk_monitor_get_geometry (m, &r);
    return r.width < 960 || r.height < 680;
}

static void
activate (GtkApplication *app, gpointer data)
{
    korin_theme_apply_css (korin_theme_current ());

    S.a.packages = g_ptr_array_new_with_free_func (g_free);
    S.window = gtk_application_window_new (app);
    gtk_window_set_title (GTK_WINDOW (S.window), "Bienvenue dans " OS_NAME);
    /* Un écran plus petit que la fenêtre (le PocketTerm35 : 640 x 480) : elle le
     * remplit, sans la colonne des étapes, et les pages défilent. */
    gboolean small = screen_is_small ();
    gtk_window_set_default_size (GTK_WINDOW (S.window), 860, 580);
    gtk_window_set_resizable (GTK_WINDOW (S.window), small);
    if (small)
        gtk_window_maximize (GTK_WINDOW (S.window));
    gtk_window_set_deletable (GTK_WINDOW (S.window), setup_dry_run ());
    gtk_widget_add_css_class (S.window, "korin-setup");
    /* Barre de titre au style des fenêtres de Korin (windows.css). */
    GtkWidget *hb = gtk_header_bar_new ();
    gtk_header_bar_set_title_widget (GTK_HEADER_BAR (hb), gtk_label_new ("Bienvenue dans " OS_NAME));
    gtk_widget_add_css_class (gtk_header_bar_get_title_widget (GTK_HEADER_BAR (hb)), "title");
    gtk_window_set_titlebar (GTK_WINDOW (S.window), hb);

    GtkWidget *root = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);

    /* Colonne des étapes. */
    GtkWidget *side = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2);
    GtkWidget *brand = gtk_label_new ("◆ " OS_NAME);
    gtk_widget_add_css_class (side, "setup-side");
    gtk_widget_add_css_class (brand, "setup-brand");
    gtk_label_set_xalign (GTK_LABEL (brand), 0);
    gtk_box_append (GTK_BOX (side), brand);
    for (int i = 0; i <= PAGE_FINISH; i++) {
        S.steps[i] = gtk_label_new (step_names[i]);
        gtk_label_set_xalign (GTK_LABEL (S.steps[i]), 0);
        gtk_widget_add_css_class (S.steps[i], "setup-step");
        gtk_box_append (GTK_BOX (side), S.steps[i]);
    }
    gtk_box_append (GTK_BOX (root), side);
    gtk_widget_set_visible (side, !small);

    /* Pages et boutons. */
    GtkWidget *main = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_hexpand (main, TRUE);
    gtk_widget_add_css_class (main, "setup-main");
    S.stack = gtk_stack_new ();
    gtk_stack_set_transition_type (GTK_STACK (S.stack), GTK_STACK_TRANSITION_TYPE_CROSSFADE);
    gtk_widget_set_vexpand (S.stack, TRUE);
    GtkWidget *pages[N_PAGES] = {
        welcome_page (), region_page (), keyboard_page (), network_page_new (),
        user_page (), software_page_new (), finish_page (), install_page (),
    };
    for (int i = 0; i < N_PAGES; i++) {
        char name[8];
        g_snprintf (name, sizeof name, "%d", i);
        gtk_stack_add_named (GTK_STACK (S.stack), pages[i], name);
    }
    /* (sur un petit écran, une page plus haute que la fenêtre défile) */
    GtkWidget *scroll = gtk_scrolled_window_new ();
    gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand (scroll, TRUE);
    gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scroll), S.stack);
    gtk_box_append (GTK_BOX (main), scroll);

    GtkWidget *buttons = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign (buttons, GTK_ALIGN_END);
    gtk_widget_add_css_class (buttons, "setup-buttons");
    S.back = gtk_button_new_with_label ("Précédent");
    S.next = gtk_button_new_with_label ("Suivant");
    gtk_widget_add_css_class (S.next, "suggested-action");
    g_signal_connect (S.back, "clicked", G_CALLBACK (on_back), NULL);
    g_signal_connect (S.next, "clicked", G_CALLBACK (on_next), NULL);
    gtk_box_append (GTK_BOX (buttons), S.back);
    gtk_box_append (GTK_BOX (buttons), S.next);
    gtk_box_append (GTK_BOX (buttons), S.done_box);
    gtk_box_append (GTK_BOX (main), buttons);
    gtk_box_append (GTK_BOX (root), main);

    gtk_window_set_child (GTK_WINDOW (S.window), root);

    /* Belgique par défaut : le premier pays de la liste. */
    g_signal_connect (S.country_dd, "notify::selected", G_CALLBACK (on_country), NULL);
    on_country (NULL, NULL, NULL);
    collect_region ();

    /* KORIN_SETUP_PAGE=n : ouvre l'assistant sur une étape (essais, captures). */
    const char *start = g_getenv ("KORIN_SETUP_PAGE");
    show_page (start ? CLAMP (atoi (start), 0, N_PAGES - 1) : PAGE_WELCOME);
    gtk_window_present (GTK_WINDOW (S.window));
}

int
main (int argc, char **argv)
{
    g_autoptr (GtkApplication) app = gtk_application_new ("org.korin.Setup", G_APPLICATION_DEFAULT_FLAGS);

    g_signal_connect (app, "activate", G_CALLBACK (activate), NULL);
    return g_application_run (G_APPLICATION (app), argc, argv);
}
