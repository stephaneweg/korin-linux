/* korin-setup : l'assistant de premier démarrage de Korin Linux. */
#pragma once

#include <gtk/gtk.h>

/* Les réponses de l'utilisateur, appliquées à la fin par /usr/lib/korin/setup-apply. */
typedef struct {
    char *country;      /* code ISO : « BE » */
    char *locale;       /* « fr_BE.UTF-8 » */
    char *timezone;     /* « Europe/Brussels » */
    char *layout;       /* disposition xkb : « be » */
    char *variant;      /* variante xkb, « » pour aucune */
    char *fullname;
    char *login;
    char *password;
    gboolean autologin;
    GPtrArray *packages; /* paquets Debian choisis (char *) */
} Answers;

/* KORIN_SETUP_DRYRUN=1 : rien n'est changé sur la machine, les actions sont seulement écrites. */
gboolean setup_dry_run (void);

/* Lance une commande sans attendre (rien en mode à blanc, sauf l'afficher). */
void setup_run (const char *const *argv);

/* Pages construites par network.c et software.c. */
GtkWidget *network_page_new (void);
GtkWidget *software_page_new (void);
/* Lit le catalogue en ligne (une fois ; la liste de l'image reste s'il ne répond pas). */
void software_refresh (void);
/* Remplit answers->packages avec ce qui est coché. */
void software_collect (Answers *answers);
