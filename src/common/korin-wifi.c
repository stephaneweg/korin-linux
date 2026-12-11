/* Le Wi-Fi par NetworkManager : voir korin-wifi.h. */
#include "korin-wifi.h"

#include <string.h>

char *
korin_wifi_ssid (NMAccessPoint *ap)
{
    GBytes *b = nm_access_point_get_ssid (ap);
    return b ? nm_utils_ssid_to_utf8 (g_bytes_get_data (b, NULL), g_bytes_get_size (b)) : NULL;
}

gboolean
korin_wifi_secured (NMAccessPoint *ap)
{
    return nm_access_point_get_wpa_flags (ap) != NM_802_11_AP_SEC_NONE ||
           nm_access_point_get_rsn_flags (ap) != NM_802_11_AP_SEC_NONE ||
           (nm_access_point_get_flags (ap) & NM_802_11_AP_FLAGS_PRIVACY);
}

const char *
korin_wifi_signal_icon (guint8 s)
{
    return s >= 75 ? "network-wireless-signal-excellent-symbolic"
         : s >= 50 ? "network-wireless-signal-good-symbolic"
         : s >= 25 ? "network-wireless-signal-ok-symbolic"
                   : "network-wireless-signal-weak-symbolic";
}

NMDevice *
korin_wifi_device (NMClient *client)
{
    const GPtrArray *devs = client ? nm_client_get_devices (client) : NULL;

    for (guint i = 0; devs && i < devs->len; i++)
        if (NM_IS_DEVICE_WIFI (devs->pdata[i]))
            return devs->pdata[i];
    return NULL;
}

NMRemoteConnection *
korin_wifi_known (NMClient *client, const char *ssid)
{
    const GPtrArray *cs = nm_client_get_connections (client);

    for (guint i = 0; i < cs->len; i++) {
        NMConnection *c = cs->pdata[i];
        NMSettingWireless *s = nm_connection_get_setting_wireless (c);
        GBytes *b = s ? nm_setting_wireless_get_ssid (s) : NULL;
        if (b && g_bytes_get_size (b) == strlen (ssid) && !memcmp (g_bytes_get_data (b, NULL), ssid, strlen (ssid)))
            return cs->pdata[i];
    }
    return NULL;
}

static int
strength_cmp (gconstpointer a, gconstpointer b)
{
    return nm_access_point_get_strength (*(NMAccessPoint *const *) b) -
           nm_access_point_get_strength (*(NMAccessPoint *const *) a);
}

GPtrArray *
korin_wifi_visible (NMDevice *wifi)
{
    GPtrArray *out = g_ptr_array_new ();
    const GPtrArray *aps = wifi ? nm_device_wifi_get_access_points (NM_DEVICE_WIFI (wifi)) : NULL;
    g_autoptr (GHashTable) seen = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
    g_autoptr (GPtrArray) all = g_ptr_array_new ();

    for (guint i = 0; aps && i < aps->len; i++)
        g_ptr_array_add (all, aps->pdata[i]);
    g_ptr_array_sort (all, strength_cmp);
    for (guint i = 0; i < all->len; i++) {
        char *ssid = korin_wifi_ssid (all->pdata[i]);
        if (!ssid || !*ssid || g_hash_table_contains (seen, ssid)) {
            g_free (ssid);
            continue;
        }
        g_hash_table_add (seen, ssid);
        g_ptr_array_add (out, all->pdata[i]);
    }
    return out;
}

void
korin_wifi_connect (NMClient *client, NMDevice *wifi, const char *ssid, NMAccessPoint *ap, const char *key,
                    GAsyncReadyCallback done, gpointer data)
{
    NMRemoteConnection *rc = korin_wifi_known (client, ssid);

    if (rc && (!key || !*key)) {
        nm_client_activate_connection_async (client, NM_CONNECTION (rc), wifi, NULL, NULL, done, data);
        return;
    }
    NMConnection *conn = nm_simple_connection_new ();
    NMSettingConnection *s_con = NM_SETTING_CONNECTION (nm_setting_connection_new ());
    NMSettingWireless *s_wifi = NM_SETTING_WIRELESS (nm_setting_wireless_new ());
    g_autoptr (GBytes) bytes = g_bytes_new (ssid, strlen (ssid));
    g_object_set (s_con, NM_SETTING_CONNECTION_ID, ssid, NM_SETTING_CONNECTION_TYPE, NM_SETTING_WIRELESS_SETTING_NAME,
                  NM_SETTING_CONNECTION_AUTOCONNECT, TRUE, NULL);
    g_object_set (s_wifi, NM_SETTING_WIRELESS_SSID, bytes, NULL);
    nm_connection_add_setting (conn, NM_SETTING (s_con));
    nm_connection_add_setting (conn, NM_SETTING (s_wifi));
    if (ap && korin_wifi_secured (ap)) {
        NM80211ApSecurityFlags rsn = nm_access_point_get_rsn_flags (ap);
        gboolean sae = (rsn & NM_802_11_AP_SEC_KEY_MGMT_SAE) && !(rsn & NM_802_11_AP_SEC_KEY_MGMT_PSK);
        NMSettingWirelessSecurity *s_sec = NM_SETTING_WIRELESS_SECURITY (nm_setting_wireless_security_new ());
        g_object_set (s_sec, NM_SETTING_WIRELESS_SECURITY_KEY_MGMT, sae ? "sae" : "wpa-psk",
                      NM_SETTING_WIRELESS_SECURITY_PSK, key ? key : "", NULL);
        nm_connection_add_setting (conn, NM_SETTING (s_sec));
    }
    nm_client_add_and_activate_connection_async (client, conn, wifi, ap ? nm_object_get_path (NM_OBJECT (ap)) : NULL,
                                                 NULL, done, data);
    g_object_unref (conn);
}

gboolean
korin_wifi_connect_finish (GObject *src, GAsyncResult *res, GError **error)
{
    NMActiveConnection *ac;

    if (g_async_result_is_tagged (res, nm_client_add_and_activate_connection_async))
        ac = nm_client_add_and_activate_connection_finish (NM_CLIENT (src), res, error);
    else
        ac = nm_client_activate_connection_finish (NM_CLIENT (src), res, error);
    if (ac)
        g_object_unref (ac);
    return ac != NULL;
}
