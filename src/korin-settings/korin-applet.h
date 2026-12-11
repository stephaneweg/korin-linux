/* Le contrat d'un volet (applet) des Réglages de Korin Linux.
 *
 * Chaque section des Réglages est un module /usr/lib/korin/applets/<nom>.so, chargé par
 * korin-settings au démarrage (comme les volets /sys/applets/<nom>.so de Korin OS,
 * src/apps/control/control.h). Le module exporte en C :
 *
 *     const int korin_applet_abi = KORIN_APPLET_ABI;
 *     const KorinApplet korin_applet = { ... };
 *
 * L'hôte montre les volets par ordre (order, puis name) ; un volet dont needs manque
 * n'est pas montré. build construit le contenu du volet à chaque ouverture ; l'hôte appelle
 * apply sur « Appliquer ». Un volet qui applique tout de suite laisse apply à NULL :
 * le bas de la fenêtre n'a alors pas de bouton.
 *
 * Changer KorinApplet ou une fonction de l'hôte : augmenter KORIN_APPLET_ABI. */
#pragma once

#include <gtk/gtk.h>

#define KORIN_APPLET_ABI 1

typedef struct KorinAppletHost KorinAppletHost;

typedef struct {
    const char *name;      /* « korin-settings <nom> » ouvre ce volet */
    const char *label;     /* son libellé dans la liste */
    const char *title;     /* son titre dans le volet */
    const char *icon;      /* nom d'icône */
    int order;             /* place dans la liste (10, 20…) */
    const char *needs;     /* un fichier sans lequel le volet n'est pas montré (NULL : aucun) */
    GtkWidget *(*build) (KorinAppletHost *host);
    void (*apply) (KorinAppletHost *host);   /* NULL : le volet applique tout de suite */
    void (*close) (void);                    /* on quitte le volet (NULL : rien) */
    const char *subtitle;  /* une ligne sous le titre (NULL : aucune) */
} KorinApplet;

/* ---- fournis par korin-settings (exportés : le module les trouve à son chargement) ---- */

/* Le message du bas (NULL : aucun) ; error : en rouge. */
void korin_applet_set_message (KorinAppletHost *host, const char *text, gboolean error);
/* Quelque chose a changé : le message du bas s'efface. */
void korin_applet_set_dirty (KorinAppletHost *host, gboolean dirty);
/* Le libellé du bouton du bas (NULL : « Appliquer »). */
void korin_applet_set_button (KorinAppletHost *host, const char *label);
GtkWindow *korin_applet_window (KorinAppletHost *host);

/* Une commande en root par /usr/lib/korin/settings-helper (pkexec, action
 * org.korin.settings.manage) : argv sans le nom du programme. Rend sa sortie (à libérer),
 * NULL en cas d'échec (error dit pourquoi, la sortie d'erreur du helper comprise). */
char *korin_applet_run_root (const char *const *argv, GError **error);
/* La même, avec input sur son entrée standard (un mot de passe : jamais dans argv). */
char *korin_applet_run_root_input (const char *const *argv, const char *input, GError **error);
/* Une commande ordinaire : sa sortie (à libérer), NULL en cas d'échec. */
char *korin_applet_run (const char *const *argv, GError **error);

/* ---- les pièces des volets, au style de Korin OS ---- */

/* Un titre de section (« Sortie principale préférée »). */
GtkWidget *korin_applet_section (const char *text);
/* Un texte d'aide, gris, sur plusieurs lignes au besoin. */
GtkWidget *korin_applet_hint (const char *text);
/* Une carte de lignes de réglage (GtkListBox) ; une ligne : un libellé à gauche, le contrôle
 * à droite. */
GtkWidget *korin_applet_card (void);
GtkWidget *korin_applet_card_add (GtkWidget *card, const char *label, GtkWidget *control);
