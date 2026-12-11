/* Le Wi-Fi de Korin Linux, par NetworkManager (libnm) : partagé par Réglages › Wi-Fi et les réglages
 * rapides de la barre. */
#pragma once
#include <NetworkManager.h>

char *korin_wifi_ssid (NMAccessPoint *ap);                 /* (à libérer ; NULL : réseau caché) */
gboolean korin_wifi_secured (NMAccessPoint *ap);
const char *korin_wifi_signal_icon (guint8 strength);      /* une icône symbolique */
NMDevice *korin_wifi_device (NMClient *client);            /* le premier appareil Wi-Fi, ou NULL */
NMRemoteConnection *korin_wifi_known (NMClient *client, const char *ssid);

/* Les réseaux visibles, un par nom, du plus fort au plus faible (des NMAccessPoint, non référencés). */
GPtrArray *korin_wifi_visible (NMDevice *wifi);

/* Se connecter : la connexion connue si key est vide, sinon une nouvelle (clé WPA/SAE si le réseau est
 * protégé). done : un GAsyncReadyCallback ; korin_wifi_connect_finish dit l'erreur. */
void korin_wifi_connect (NMClient *client, NMDevice *wifi, const char *ssid, NMAccessPoint *ap, const char *key,
                         GAsyncReadyCallback done, gpointer data);
gboolean korin_wifi_connect_finish (GObject *src, GAsyncResult *res, GError **error);
