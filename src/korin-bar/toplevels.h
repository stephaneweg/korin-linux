/* Suivi des fenêtres ouvertes par wlr-foreign-toplevel-management (plugin
 * foreign-toplevel de Wayfire) : la barre y lit la fenêtre active. */
#pragma once

#include <glib.h>

typedef struct {
    char *app_id;   /* « org.gnome.Nautilus », « foot »… (peut être NULL) */
    char *title;
} KorinActive;

/* Appelée à chaque changement de fenêtre active ; active vaut NULL s'il n'y en a pas. */
typedef void (*KorinActiveChanged) (const KorinActive *active, gpointer data);

/* Rend FALSE si le compositeur n'offre pas le protocole. */
gboolean korin_toplevels_start (KorinActiveChanged cb, gpointer data);
