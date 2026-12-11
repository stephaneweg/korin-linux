/* Le son de Korin Linux, par PipeWire (pw-dump, wpctl) : partagé par Réglages › Son et les
 * réglages rapides de la barre. */
#pragma once
#include <glib.h>

typedef struct {
    int id;
    char *name;    /* node.name */
    char *label;   /* node.description */
} KorinSink;

/* Les sorties (Audio/Sink, des KorinSink à libérer avec le tableau) ; *configured : le nom de la
 * sortie choisie (NULL : automatique, à libérer), *current : celui de la sortie en service (à
 * libérer). NULL si PipeWire ne répond pas. */
GPtrArray *korin_audio_sinks (char **configured, char **current);

/* Le volume de la sortie en service, en % (-1 sans son) ; *muted : coupé. */
int korin_audio_volume (gboolean *muted);
void korin_audio_set_volume (int percent);
void korin_audio_set_mute (gboolean muted);
/* La sortie préférée : id d'une sortie, ou -1 pour automatique. */
gboolean korin_audio_set_default (int id, GError **error);

/* Appelle cb (au plus une fois par 150 ms) quand PipeWire change (pw-dump -m) ; tant que le
 * programme tourne. */
void korin_audio_watch (void (*cb) (gpointer), gpointer data);
