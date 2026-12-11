/* libkorin-gamepad : les manettes de Korin Linux, comme les voient les apps de Korin OS (src/inc/gamepad.h) :
 * manette 0 : le clavier (la manette virtuelle de korin-padkeys) ; manettes 1 à 3 : les vraies ; les boutons
 * en masque PAD_* (par leur place sur une manette de type Xbox : PAD_A en bas, PAD_B à droite…).
 * Les réglages sont ceux de Réglages › Manette :
 *   * ~/.config/korin/gamepad.ini [keyboard] : la touche de chaque bouton de la manette clavier ;
 *   * ~/.config/korin/gamecontrollerdb.txt : une ligne SDL par modèle (les jeux SDL lisent la même) ; sans
 *     ligne, la disposition habituelle des pilotes Linux (BTN_SOUTH = A…).
 * Pour un émulateur porté : korin_pads_start (cb) appelle cb (manette, masque) à chaque changement, dans la
 * boucle GLib. Lecture par evdev (/dev/input/event*). */
#pragma once
#include <glib.h>
#include <linux/input.h>

G_BEGIN_DECLS

#define KORIN_PAD_MAX 4
#define KORIN_PAD_NB 17   /* PAD_UP (bit 0) … PAD_HOME (bit 16) */

/* les boutons, dans l'ordre des bits PAD_* : leur nom SDL */
extern const char *const korin_pad_sdl[KORIN_PAD_NB + 4];   /* (+ leftx, lefty, rightx, righty) */

typedef struct {
    char *path, *name, guid[33];
    int fd;
    gboolean keyboard;            /* la manette clavier de korin-padkeys */
    int key_index[KEY_MAX];       /* code -> numéro SDL du bouton (-1) */
    int abs_index[ABS_CNT];       /* code -> numéro SDL de l'axe (-1) */
    int hat_index[4];             /* chapeau 0..3 -> numéro SDL (-1) */
    int nbuttons, naxes;
    struct input_absinfo abs[ABS_CNT];
    int rest[ABS_CNT];            /* la valeur au repos */
    gboolean pressed[KEY_MAX - BTN_MISC];
    GHashTable *map;              /* cible SDL -> source (« b3 », « h0.1 », « a2 », « +a1 », « a4~ ») */
    gboolean saved;               /* map vient du fichier (sinon : la disposition habituelle) */
} KorinPad;

/* ---- une manette ---- */
gboolean korin_pad_open (KorinPad *p, const char *path);   /* FALSE : pas une manette */
void korin_pad_close (KorinPad *p);
void korin_pad_load_map (KorinPad *p);                      /* relit sa ligne (ou la disposition habituelle) */
gboolean korin_pad_feed (KorinPad *p, const struct input_event *e);   /* TRUE : l'état a changé */
double korin_pad_axis (KorinPad *p, int code);              /* -1..1, l'écart au repos */
int korin_pad_hat (KorinPad *p, int h);                     /* 1 haut, 2 droite, 4 bas, 8 gauche */
gboolean korin_pad_source_active (KorinPad *p, const char *src);
guint32 korin_pad_buttons (KorinPad *p);                    /* le masque PAD_* */

/* ---- le fichier des modèles ---- */
char *korin_pad_db_path (void);
gboolean korin_pad_db_save (KorinPad *p, GHashTable *map, GError **error);   /* map NULL : oublier */

/* ---- toutes les manettes (pour une app) ---- */
typedef void (*KorinPadsFunc) (int pad, guint32 buttons, gpointer data);
void korin_pads_start (KorinPadsFunc cb, gpointer data);
void korin_pads_stop (void);
/* (ajout de la version 1.1) les sticks de la manette pad : lx, ly, rx, ry, de -1000 à 1000 ; le rappel de
 * korin_pads_start vient aussi quand ils bougent */
void korin_pads_axes (int pad, gint16 out[4]);

G_END_DECLS
