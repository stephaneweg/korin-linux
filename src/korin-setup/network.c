/* Étape Réseau : l'état du câble et les réseaux Wi-Fi autour, par NetworkManager (libnm).
 * La connexion créée ici est celle du système : elle sert ensuite à tous les comptes. */
#include <NetworkManager.h>
#include <string.h>

#include "setup.h"

typedef struct {
    NMClient *client;
    NMDevice *wifi;            /* premier appareil Wi-Fi, ou NULL */
    GtkWidget *wired;          /* état du câble */
    GtkWidget *list;
    GtkWidget *status;
    GtkWidget *join;           /* zone « mot de passe + Se connecter » */
    GtkWidget *join_label;
    GtkWidget *password;
    GtkWidget *connect;
    char *ssid;                /* réseau choisi */
    gboolean secured;
    gboolean sae_only;
} Net;

static Net net;

/* ---- Lignes de la liste ------------------------------------------------- */

static const char *
bars (guint8 strength)
{
    if (strength >= 75) return "▂▄▆█";
    if (strength >= 50) return "▂▄▆ ";
    if (strength >= 25) return "▂▄  ";
    return "▂   ";
}

static char *
ap_ssid (NMAccessPoint *ap)
{
    GBytes *b = nm_access_point_get_ssid (ap);
    if (!b)
        return NULL;
    return nm_utils_ssid_to_utf8 (g_bytes_get_data (b, NULL), g_bytes_get_size (b));
}

static gboolean
ap_secured (NMAccessPoint *ap)
{
    return nm_access_point_get_wpa_flags (ap) != NM_802_11_AP_SEC_NONE ||
           nm_access_point_get_rsn_flags (ap) != NM_802_11_AP_SEC_NONE ||
           (nm_access_point_get_flags (ap) & NM_802_11_AP_FLAGS_PRIVACY);
}

static gboolean
ap_sae_only (NMAccessPoint *ap)
{
    NM80211ApSecurityFlags rsn = nm_access_point_get_rsn_flags (ap);
    return (rsn & NM_802_11_AP_SEC_KEY_MGMT_SAE) && !(rsn & NM_802_11_AP_SEC_KEY_MGMT_PSK);
}

static void
refresh_list (void)
{
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child (net.list)))
        gtk_list_box_remove (GTK_LIST_BOX (net.list), child);
    if (!net.wifi)
        return;

    NMAccessPoint *active = nm_device_wifi_get_active_access_point (NM_DEVICE_WIFI (net.wifi));
    g_autofree char *active_ssid = active ? ap_ssid (active) : NULL;
    const GPtrArray *aps = nm_device_wifi_get_access_points (NM_DEVICE_WIFI (net.wifi));
    g_autoptr (GHashTable) best = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);

    /* Un réseau par nom, le point d'accès le plus fort. */
    for (guint i = 0; i < aps->len; i++) {
        NMAccessPoint *ap = g_ptr_array_index (aps, i);
        char *ssid = ap_ssid (ap);
        if (!ssid || !*ssid) { g_free (ssid); continue; }
        NMAccessPoint *old = g_hash_table_lookup (best, ssid);
        if (!old || nm_access_point_get_strength (ap) > nm_access_point_get_strength (old))
            g_hash_table_replace (best, ssid, ap);
        else
            g_free (ssid);
    }

    GList *values = g_hash_table_get_values (best);
    /* Du plus fort au plus faible (quelques dizaines de réseaux au plus). */
    for (GList *l = values; l; l = l->next)
        for (GList *m = l->next; m; m = m->next)
            if (nm_access_point_get_strength (m->data) > nm_access_point_get_strength (l->data)) {
                gpointer t = l->data; l->data = m->data; m->data = t;
            }

    for (GList *l = values; l; l = l->next) {
        NMAccessPoint *ap = l->data;
        g_autofree char *ssid = ap_ssid (ap);
        GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 10);
        GtkWidget *sig = gtk_label_new (bars (nm_access_point_get_strength (ap)));
        GtkWidget *name = gtk_label_new (ssid);
        GtkWidget *lock = gtk_label_new (ap_secured (ap) ? "🔒" : "");
        GtkWidget *mark = gtk_label_new (active_ssid && g_str_equal (active_ssid, ssid) ? "✓" : "");

        gtk_widget_add_css_class (sig, "setup-signal");
        gtk_label_set_xalign (GTK_LABEL (name), 0);
        gtk_widget_set_hexpand (name, TRUE);
        gtk_box_append (GTK_BOX (row), sig);
        gtk_box_append (GTK_BOX (row), name);
        gtk_box_append (GTK_BOX (row), lock);
        gtk_box_append (GTK_BOX (row), mark);
        gtk_widget_set_margin_top (row, 6);
        gtk_widget_set_margin_bottom (row, 6);
        gtk_widget_set_margin_start (row, 8);
        gtk_widget_set_margin_end (row, 8);
        g_object_set_data_full (G_OBJECT (row), "ssid", g_strdup (ssid), g_free);
        g_object_set_data (G_OBJECT (row), "secured", GINT_TO_POINTER (ap_secured (ap)));
        g_object_set_data (G_OBJECT (row), "sae-only", GINT_TO_POINTER (ap_sae_only (ap)));
        gtk_list_box_append (GTK_LIST_BOX (net.list), row);
    }
    g_list_free (values);
}

static void
refresh_wired (void)
{
    const GPtrArray *devs = nm_client_get_devices (net.client);
    const char *text = "Pas de câble réseau branché.";

    for (guint i = 0; i < devs->len; i++) {
        NMDevice *d = g_ptr_array_index (devs, i);
        if (NM_IS_DEVICE_ETHERNET (d) && nm_device_get_state (d) == NM_DEVICE_STATE_ACTIVATED) {
            text = "Connecté par câble : rien d'autre à faire ici.";
            break;
        }
    }
    gtk_label_set_text (GTK_LABEL (net.wired), text);
}

static void
on_wifi_state (NMDevice *dev, guint new_state, guint old_state, guint reason, gpointer data)
{
    switch (new_state) {
    case NM_DEVICE_STATE_ACTIVATED: {
        g_autofree char *msg = g_strdup_printf ("Connecté à « %s ».", net.ssid ? net.ssid : "");
        gtk_label_set_text (GTK_LABEL (net.status), msg);
        gtk_widget_set_visible (net.join, FALSE);
        refresh_list ();
        break;
    }
    case NM_DEVICE_STATE_FAILED:
        gtk_label_set_text (GTK_LABEL (net.status),
                            reason == NM_DEVICE_STATE_REASON_NO_SECRETS
                                ? "Échec de la connexion : le mot de passe est-il juste ?"
                                : "Échec de la connexion.");
        gtk_widget_set_sensitive (net.connect, TRUE);
        break;
    case NM_DEVICE_STATE_PREPARE:
    case NM_DEVICE_STATE_CONFIG:
    case NM_DEVICE_STATE_NEED_AUTH:
    case NM_DEVICE_STATE_IP_CONFIG:
        gtk_label_set_text (GTK_LABEL (net.status), "Connexion en cours…");
        break;
    default:
        break;
    }
    refresh_wired ();
}

/* ---- Se connecter ------------------------------------------------------- */

static void
on_row_activated (GtkListBox *box, GtkListBoxRow *row, gpointer data)
{
    GtkWidget *child = gtk_list_box_row_get_child (row);

    g_free (net.ssid);
    net.ssid = g_strdup (g_object_get_data (G_OBJECT (child), "ssid"));
    net.secured = GPOINTER_TO_INT (g_object_get_data (G_OBJECT (child), "secured"));
    net.sae_only = GPOINTER_TO_INT (g_object_get_data (G_OBJECT (child), "sae-only"));

    g_autofree char *label = g_strdup_printf ("Réseau « %s »", net.ssid);
    gtk_label_set_text (GTK_LABEL (net.join_label), label);
    gtk_widget_set_visible (net.password, net.secured);
    gtk_editable_set_text (GTK_EDITABLE (net.password), "");
    gtk_widget_set_sensitive (net.connect, TRUE);
    gtk_widget_set_visible (net.join, TRUE);
    if (net.secured)
        gtk_widget_grab_focus (net.password);
}

static void
on_activated (GObject *src, GAsyncResult *res, gpointer data)
{
    g_autoptr (GError) err = NULL;
    NMActiveConnection *ac = nm_client_add_and_activate_connection_finish (NM_CLIENT (src), res, &err);

    if (!ac) {
        g_autofree char *msg = g_strdup_printf ("Échec de la connexion : %s", err->message);
        gtk_label_set_text (GTK_LABEL (net.status), msg);
        gtk_widget_set_sensitive (net.connect, TRUE);
        return;
    }
    g_object_unref (ac);
}

static void
on_connect (GtkButton *b, gpointer data)
{
    if (!net.ssid || !net.wifi)
        return;

    NMConnection *conn = nm_simple_connection_new ();
    NMSettingConnection *s_con = NM_SETTING_CONNECTION (nm_setting_connection_new ());
    NMSettingWireless *s_wifi = NM_SETTING_WIRELESS (nm_setting_wireless_new ());
    g_autoptr (GBytes) ssid = g_bytes_new (net.ssid, strlen (net.ssid));

    g_object_set (s_con, NM_SETTING_CONNECTION_ID, net.ssid,
                  NM_SETTING_CONNECTION_TYPE, NM_SETTING_WIRELESS_SETTING_NAME,
                  NM_SETTING_CONNECTION_AUTOCONNECT, TRUE, NULL);
    g_object_set (s_wifi, NM_SETTING_WIRELESS_SSID, ssid, NULL);
    nm_connection_add_setting (conn, NM_SETTING (s_con));
    nm_connection_add_setting (conn, NM_SETTING (s_wifi));

    if (net.secured) {
        NMSettingWirelessSecurity *s_sec = NM_SETTING_WIRELESS_SECURITY (nm_setting_wireless_security_new ());
        g_object_set (s_sec,
                      NM_SETTING_WIRELESS_SECURITY_KEY_MGMT, net.sae_only ? "sae" : "wpa-psk",
                      NM_SETTING_WIRELESS_SECURITY_PSK, gtk_editable_get_text (GTK_EDITABLE (net.password)),
                      NULL);
        nm_connection_add_setting (conn, NM_SETTING (s_sec));
    }

    gtk_widget_set_sensitive (net.connect, FALSE);
    gtk_label_set_text (GTK_LABEL (net.status), "Connexion en cours…");
    nm_client_add_and_activate_connection_async (net.client, conn, net.wifi, NULL, NULL, on_activated, NULL);
    g_object_unref (conn);
}

static void
on_scan (GtkButton *b, gpointer data)
{
    if (net.wifi)
        nm_device_wifi_request_scan_async (NM_DEVICE_WIFI (net.wifi), NULL, NULL, NULL);
}

static void
on_ap_changed (NMDeviceWifi *dev, GObject *ap, gpointer data)
{
    refresh_list ();
}

static void
on_client (GObject *src, GAsyncResult *res, gpointer data)
{
    g_autoptr (GError) err = NULL;

    net.client = nm_client_new_finish (res, &err);
    if (!net.client || !nm_client_get_nm_running (net.client)) {
        gtk_label_set_text (GTK_LABEL (net.wired), "NetworkManager ne répond pas : étape à passer.");
        return;
    }

    const GPtrArray *devs = nm_client_get_devices (net.client);
    for (guint i = 0; i < devs->len && !net.wifi; i++)
        if (NM_IS_DEVICE_WIFI (g_ptr_array_index (devs, i)))
            net.wifi = g_ptr_array_index (devs, i);

    refresh_wired ();
    if (!net.wifi) {
        gtk_label_set_text (GTK_LABEL (net.status), "Aucun appareil Wi-Fi.");
        return;
    }
    g_signal_connect (net.wifi, "access-point-added", G_CALLBACK (on_ap_changed), NULL);
    g_signal_connect (net.wifi, "access-point-removed", G_CALLBACK (on_ap_changed), NULL);
    g_signal_connect (net.wifi, "state-changed", G_CALLBACK (on_wifi_state), NULL);
    on_scan (NULL, NULL);
    refresh_list ();
}

GtkWidget *
network_page_new (void)
{
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 12);
    GtkWidget *title = gtk_label_new ("Réseau");
    GtkWidget *head = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *wifi_title = gtk_label_new ("Réseaux Wi-Fi");
    GtkWidget *scan = gtk_button_new_with_label ("Rechercher");
    GtkWidget *scroll = gtk_scrolled_window_new ();

    gtk_widget_add_css_class (title, "setup-title");
    gtk_label_set_xalign (GTK_LABEL (title), 0);
    gtk_box_append (GTK_BOX (box), title);

    net.wired = gtk_label_new ("Recherche du réseau…");
    gtk_label_set_xalign (GTK_LABEL (net.wired), 0);
    gtk_box_append (GTK_BOX (box), net.wired);

    gtk_widget_add_css_class (wifi_title, "setup-row-title");
    gtk_label_set_xalign (GTK_LABEL (wifi_title), 0);
    gtk_widget_set_hexpand (wifi_title, TRUE);
    gtk_box_append (GTK_BOX (head), wifi_title);
    gtk_box_append (GTK_BOX (head), scan);
    g_signal_connect (scan, "clicked", G_CALLBACK (on_scan), NULL);
    gtk_box_append (GTK_BOX (box), head);

    net.list = gtk_list_box_new ();
    gtk_widget_add_css_class (net.list, "setup-list");
    g_signal_connect (net.list, "row-activated", G_CALLBACK (on_row_activated), NULL);
    gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scroll), net.list);
    gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand (scroll, TRUE);
    gtk_box_append (GTK_BOX (box), scroll);

    net.join = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
    net.join_label = gtk_label_new ("");
    net.password = gtk_password_entry_new ();
    gtk_password_entry_set_show_peek_icon (GTK_PASSWORD_ENTRY (net.password), TRUE);
    g_object_set (net.password, "placeholder-text", "Mot de passe", NULL);
    gtk_widget_set_hexpand (net.password, TRUE);
    net.connect = gtk_button_new_with_label ("Se connecter");
    gtk_widget_add_css_class (net.connect, "suggested-action");
    g_signal_connect (net.connect, "clicked", G_CALLBACK (on_connect), NULL);
    g_signal_connect_swapped (net.password, "activate", G_CALLBACK (on_connect), NULL);
    gtk_box_append (GTK_BOX (net.join), net.join_label);
    gtk_box_append (GTK_BOX (net.join), net.password);
    gtk_box_append (GTK_BOX (net.join), net.connect);
    gtk_widget_set_visible (net.join, FALSE);
    gtk_box_append (GTK_BOX (box), net.join);

    net.status = gtk_label_new ("");
    gtk_label_set_xalign (GTK_LABEL (net.status), 0);
    gtk_widget_add_css_class (net.status, "setup-row-sub");
    gtk_box_append (GTK_BOX (box), net.status);

    nm_client_new_async (NULL, on_client, NULL);
    return box;
}
