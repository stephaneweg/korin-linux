/* Le wayfire.ini de l'utilisateur (~/.config/korin/wayfire.ini, copié de /etc/korin par
 * korin-session) : Wayfire le relit quand il change, ce qui applique un réglage tout de suite. */
#pragma once

#include <glib.h>

char *korin_wfini_path (void);
/* La valeur de « clé » dans [section], NULL si absente. */
char *korin_wfini_get (const char *section, const char *key);
/* Écrit « clé = valeur » dans [section] (créée au besoin), en place (même fichier : le suivi de
 * Wayfire le voit). value NULL : retire la clé. */
gboolean korin_wfini_set (const char *section, const char *key, const char *value, GError **error);
