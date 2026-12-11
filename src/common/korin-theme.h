/* Thème de Korin Linux : le nom du thème choisi, sa couleur d'accent et ses couleurs de
 * fond d'écran. Les couleurs de l'interface sont dans les feuilles CSS de
 * /usr/share/korin/themes (une par thème) ; ce module dit laquelle charger, y ajoute
 * l'accent choisi, et donne la palette calme du fond d'écran (docs/DESIGN-ELEGANT.md de
 * Korin OS, § 3 et § 5). */
#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

typedef struct {
    const char *id;          /* « givre », « onyx-noir » : nom du fichier CSS */
    const char *label;       /* « Givre », « Onyx Noir » */
    gboolean dark;
    guint32 calm[5];         /* couleurs calmes des cellules du fond (0xRRGGBB) */
    guint32 accent;          /* l'accent du thème, sans choix (0xRRGGBB) */
} KorinTheme;

/* Les couleurs d'accent de Korin OS (uk_accents de UIKit), dans l'ordre du volet Thème. */
typedef struct {
    const char *id;          /* « bleu »… : la valeur de « accent = » */
    const char *label;       /* « Bleu »… */
    guint32 light, dark;     /* sa valeur dans Givre, dans Onyx Noir */
} KorinAccent;

#define KORIN_ACCENT_COUNT 8
extern const KorinAccent korin_accents[KORIN_ACCENT_COUNT];

/* Le fichier du thème de l'utilisateur : ~/.config/korin/theme.ini. */
char *korin_theme_user_file (void);

/* Lit le thème choisi : ~/.config/korin/theme.ini, puis /etc/korin/theme.ini
 * (clé « theme = givre »). Givre si rien n'est trouvé ou si le nom est inconnu. */
const KorinTheme *korin_theme_current (void);
const KorinTheme *korin_theme_find (const char *id);
const KorinTheme *korin_theme_list (int *count);

/* L'accent choisi (clé « accent = bleu ») : NULL s'il n'y en a pas (celui du thème). */
const KorinAccent *korin_accent_current (void);
/* La couleur d'accent effective d'un thème avec cet accent (NULL : celui du thème). */
guint32 korin_theme_accent (const KorinTheme *theme, const KorinAccent *accent);

/* La taille des contrôles (clé « density = normal | touch ») : TRUE pour Tactile (touch.css). */
gboolean korin_theme_touch (void);

/* Écrit le thème et l'accent (NULL : aucun) dans le fichier de l'utilisateur (la taille des
 * contrôles est gardée). */
gboolean korin_theme_save (const KorinTheme *theme, const KorinAccent *accent, GError **error);
/* Écrit la taille des contrôles (le thème et l'accent sont gardés). */
gboolean korin_theme_save_touch (gboolean touch, GError **error);

/* Charge base.css, la feuille du thème et l'accent dans l'affichage par défaut, puis suit
 * le fichier de l'utilisateur : un changement (volet Thème des Réglages) recharge tout,
 * et appelle la fonction de korin_theme_on_change s'il y en a une. */
void korin_theme_apply_css (const KorinTheme *theme);
void korin_theme_on_change (void (*changed) (gpointer data), gpointer data);

G_END_DECLS
