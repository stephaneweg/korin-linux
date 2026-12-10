/* Thème de Korin Linux : le nom du thème choisi et ses couleurs de fond d'écran.
 * Les couleurs de l'interface sont dans les feuilles CSS de /usr/share/korin/themes
 * (une par thème) ; ce module dit seulement laquelle charger, et donne la palette
 * calme du fond d'écran (docs/DESIGN-ELEGANT.md de Korin OS, § 3 et § 5). */
#pragma once

#include <gtk/gtk.h>

typedef struct {
    const char *id;          /* « givre », « onyx-noir » : nom du fichier CSS */
    const char *label;       /* « Givre », « Onyx Noir » */
    gboolean dark;
    guint32 calm[5];         /* couleurs calmes des cellules du fond (0xRRGGBB) */
    guint32 accent;
} KorinTheme;

/* Lit le thème choisi : ~/.config/korin/theme.ini, puis /etc/korin/theme.ini
 * (clé « theme = givre »). Givre si rien n'est trouvé ou si le nom est inconnu. */
const KorinTheme *korin_theme_current (void);

/* Charge base.css puis la feuille du thème dans l'affichage par défaut. */
void korin_theme_apply_css (const KorinTheme *theme);
