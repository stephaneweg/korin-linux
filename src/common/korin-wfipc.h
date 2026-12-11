/* Client de l'IPC de Wayfire (plugin ipc, socket $WAYFIRE_SOCKET) : un message est une
 * longueur sur 4 octets (petit-boutiste) suivie du JSON {"method": …, "data": {…}} ; la
 * réponse a la même forme. Les méthodes viennent des plugins : « scale/toggle_all »,
 * « expo/toggle », « vswitch/set-workspace », « window-rules/list-views »… */
#pragma once

#include <json-glib/json-glib.h>

typedef struct KorinWfIpc KorinWfIpc;

/* NULL si $WAYFIRE_SOCKET manque ou ne répond pas. */
KorinWfIpc *korin_wfipc_connect (GError **error);
void korin_wfipc_close (KorinWfIpc *ipc);

/* Appel synchrone ; data peut être NULL (objet vide). Rend la réponse (à libérer par
 * json_node_unref), NULL en cas d'erreur (réponse {"error": …} comprise). */
JsonNode *korin_wfipc_call (KorinWfIpc *ipc, const char *method, JsonNode *data, GError **error);

/* Raccourci : appel sans attendre de valeur utile ; FALSE en cas d'erreur. */
gboolean korin_wfipc_call_simple (KorinWfIpc *ipc, const char *method, const char *data_json);

/* Les évènements (window-rules/events/watch) sur une connexion à part : cb est appelée
 * dans la boucle principale pour chaque évènement (objet JSON, « event » = son nom). */
typedef void (*KorinWfEvent) (JsonObject *event, gpointer data);
KorinWfIpc *korin_wfipc_watch (KorinWfEvent cb, gpointer data, GError **error);
