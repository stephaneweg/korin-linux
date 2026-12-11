/* Réglages › Wi-Fi (comme le volet Wi-Fi de Korin OS, src/apps/control/applets/wifi.cpp), par
 * NetworkManager (libnm), tenu à jour par ses signaux :
 *   * État : le réseau, l'adresse, la passerelle, le signal ; Déconnecter ;
 *   * Réseaux visibles (le bouton du bas : Actualiser) : signal, cadenas, coche sur le réseau courant ;
 *     un clic déplie la ligne : la clé si le réseau est inconnu et protégé, Se connecter ;
 *   * Réseaux connus : la priorité (- / +), Oublier.
 * Sans appareil Wi-Fi : « Pas de Wi-Fi ». */
#include <NetworkManager.h>
#include <string.h>

#include "korin-applet.h"

static struct {
    KorinAppletHost *host;
    NMClient *client;
    NMDevice *wifi;
    GtkWidget *root, *state, *visible, *known;
    char *open_ssid;           /* la ligne dépliée */
    guint refresh_id;
    gulong sig[4];
} W;

static void refresh (void);

static gboolean
refresh_cb (gpointer data)
{
    W.refresh_id = 0;
    refresh ();
    return G_SOURCE_REMOVE;
}

/* Plusieurs signaux de suite : un seul rafraîchissement. */
static void
queue_refresh (void)
{
    if (!W.refresh_id && W.root)
        W.refresh_id = g_timeout_add (200, refresh_cb, NULL);
}

static char *
ap_ssid (NMAccessPoint *ap)
{
    GBytes *b = nm_access_point_get_ssid (ap);
    return b ? nm_utils_ssid_to_utf8 (g_bytes_get_data (b, NULL), g_bytes_get_size (b)) : NULL;
}

static gboolean
ap_secured (NMAccessPoint *ap)
{
    return nm_access_point_get_wpa_flags (ap) != NM_802_11_AP_SEC_NONE ||
           nm_access_point_get_rsn_flags (ap) != NM_802_11_AP_SEC_NONE ||
           (nm_access_point_get_flags (ap) & NM_802_11_AP_FLAGS_PRIVACY);
}

static const char *
signal_icon (guint8 s)
{
    return s >= 75 ? "network-wireless-signal-excellent-symbolic"
         : s >= 50 ? "network-wireless-signal-good-symbolic"
         : s >= 25 ? "network-wireless-signal-ok-symbolic"
                   : "network-wireless-signal-weak-symbolic";
}

/* La connexion Wi-Fi enregistrée pour ce nom de réseau, ou NULL. */
static NMRemoteConnection *
known_for (const char *ssid)
{
    const GPtrArray *cs = nm_client_get_connections (W.client);

    for (guint i = 0; i < cs->len; i++) {
        NMConnection *c = cs->pdata[i];
        NMSettingWireless *s = nm_connection_get_setting_wireless (c);
        GBytes *b = s ? nm_setting_wireless_get_ssid (s) : NULL;
        if (b && g_bytes_get_size (b) == strlen (ssid) && !memcmp (g_bytes_get_data (b, NULL), ssid, strlen (ssid)))
            return cs->pdata[i];
    }
    return NULL;
}

static void
clear (GtkWidget *box)
{
    GtkWidget *c;
    while ((c = gtk_widget_get_first_child (box)))
        gtk_box_remove (GTK_BOX (box), c);
}

static void
clear_list (GtkWidget *list)
{
    GtkWidget *c;
    while ((c = gtk_widget_get_first_child (list)))
        gtk_list_box_remove (GTK_LIST_BOX (list), c);
}

/* ---- les actions ---- */

static void
done (GObject *src, GAsyncResult *res, gpointer data)
{
    g_autoptr (GError) err = NULL;
    gpointer r = NULL;

    if (NM_IS_CLIENT (src) && data == GINT_TO_POINTER (1))
        r = nm_client_add_and_activate_connection_finish (NM_CLIENT (src), res, &err);
    else if (NM_IS_CLIENT (src))
        r = nm_client_activate_connection_finish (NM_CLIENT (src), res, &err);
    else if (NM_IS_DEVICE (src))
        nm_device_disconnect_finish (NM_DEVICE (src), res, &err);
    else if (NM_IS_REMOTE_CONNECTION (src) && data == GINT_TO_POINTER (2))
        nm_remote_connection_delete_finish (NM_REMOTE_CONNECTION (src), res, &err);
    else if (NM_IS_REMOTE_CONNECTION (src))
        nm_remote_connection_commit_changes_finish (NM_REMOTE_CONNECTION (src), res, &err);
    if (r)
        g_object_unref (r);
    if (err && W.root)
        korin_applet_set_message (W.host, err->message, TRUE);
    queue_refresh ();
}

static void
on_disconnect (GtkButton *b, gpointer data)
{
    nm_device_disconnect_async (W.wifi, NULL, done, NULL);
}

static void
connect_to (const char *ssid, NMAccessPoint *ap, GtkWidget *key)
{
    NMRemoteConnection *rc = known_for (ssid);

    korin_applet_set_message (W.host, "Connexion en cours…", FALSE);
    if (rc && (!key || !*gtk_editable_get_text (GTK_EDITABLE (key)))) {
        nm_client_activate_connection_async (W.client, NM_CONNECTION (rc), W.wifi, NULL, NULL, done, NULL);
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
    if (ap && ap_secured (ap)) {
        NM80211ApSecurityFlags rsn = nm_access_point_get_rsn_flags (ap);
        gboolean sae = (rsn & NM_802_11_AP_SEC_KEY_MGMT_SAE) && !(rsn & NM_802_11_AP_SEC_KEY_MGMT_PSK);
        NMSettingWirelessSecurity *s_sec = NM_SETTING_WIRELESS_SECURITY (nm_setting_wireless_security_new ());
        g_object_set (s_sec, NM_SETTING_WIRELESS_SECURITY_KEY_MGMT, sae ? "sae" : "wpa-psk",
                      NM_SETTING_WIRELESS_SECURITY_PSK, key ? gtk_editable_get_text (GTK_EDITABLE (key)) : "", NULL);
        nm_connection_add_setting (conn, NM_SETTING (s_sec));
    }
    nm_client_add_and_activate_connection_async (W.client, conn, W.wifi, ap ? nm_object_get_path (NM_OBJECT (ap)) : NULL,
                                                 NULL, done, GINT_TO_POINTER (1));
    g_object_unref (conn);
}

static void
on_connect (GtkWidget *w, gpointer data)
{
    GtkWidget *row = data;
    connect_to (g_object_get_data (G_OBJECT (row), "ssid"), g_object_get_data (G_OBJECT (row), "ap"),
                g_object_get_data (G_OBJECT (row), "key"));
}

static void
on_visible_row (GtkListBox *box, GtkListBoxRow *row, gpointer data)
{
    const char *ssid = g_object_get_data (G_OBJECT (gtk_list_box_row_get_child (row)), "ssid");

    char *next = g_strcmp0 (W.open_ssid, ssid) ? g_strdup (ssid) : NULL;   /* (un 2e clic replie) */

    g_free (W.open_ssid);
    W.open_ssid = next;
    refresh ();
}

static void
on_priority (GtkButton *b, gpointer data)
{
    NMRemoteConnection *rc = g_object_get_data (G_OBJECT (b), "conn");
    NMSettingConnection *s = nm_connection_get_setting_connection (NM_CONNECTION (rc));
    int p = nm_setting_connection_get_autoconnect_priority (s) + GPOINTER_TO_INT (data);

    g_object_set (s, NM_SETTING_CONNECTION_AUTOCONNECT_PRIORITY, CLAMP (p, -999, 999), NULL);
    nm_remote_connection_commit_changes_async (rc, TRUE, NULL, done, NULL);
}

static void
on_forget (GtkButton *b, gpointer data)
{
    nm_remote_connection_delete_async (data, NULL, done, GINT_TO_POINTER (2));
}

/* ---- l'affichage ---- */

static GtkWidget *
state_line (const char *k, const char *v)
{
    GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
    GtkWidget *a = gtk_label_new (k), *b = gtk_label_new (v);

    gtk_label_set_xalign (GTK_LABEL (a), 0);
    gtk_widget_set_size_request (a, 110, -1);
    gtk_widget_add_css_class (a, "korin-hint");
    gtk_label_set_xalign (GTK_LABEL (b), 0);
    gtk_label_set_selectable (GTK_LABEL (b), TRUE);
    gtk_box_append (GTK_BOX (row), a);
    gtk_box_append (GTK_BOX (row), b);
    return row;
}

static void
refresh_state (NMAccessPoint *active)
{
    clear (W.state);
    if (!active || nm_device_get_state (W.wifi) != NM_DEVICE_STATE_ACTIVATED) {
        gtk_box_append (GTK_BOX (W.state), korin_applet_hint (
            nm_device_get_state (W.wifi) > NM_DEVICE_STATE_DISCONNECTED &&
                    nm_device_get_state (W.wifi) < NM_DEVICE_STATE_ACTIVATED ? "Connexion en cours…"
                                                                             : "Pas connecté."));
        return;
    }
    g_autofree char *ssid = ap_ssid (active);
    NMIPConfig *ip = nm_device_get_ip4_config (W.wifi);
    const GPtrArray *addrs = ip ? nm_ip_config_get_addresses (ip) : NULL;
    g_autofree char *addr = addrs && addrs->len ? g_strdup_printf ("%s/%u", nm_ip_address_get_address (addrs->pdata[0]),
                                                                  nm_ip_address_get_prefix (addrs->pdata[0]))
                                                : g_strdup ("—");
    const char *gw = ip ? nm_ip_config_get_gateway (ip) : NULL;
    g_autofree char *sig = g_strdup_printf ("%u %%", nm_access_point_get_strength (active));

    GtkWidget *grid = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
    GtkWidget *lines = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_hexpand (lines, TRUE);
    gtk_box_append (GTK_BOX (lines), state_line ("Réseau", ssid ? ssid : "?"));
    gtk_box_append (GTK_BOX (lines), state_line ("Adresse", addr));
    gtk_box_append (GTK_BOX (lines), state_line ("Passerelle", gw && *gw ? gw : "—"));
    gtk_box_append (GTK_BOX (lines), state_line ("Signal", sig));
    GtkWidget *disc = gtk_button_new_with_label ("Déconnecter");
    gtk_widget_set_valign (disc, GTK_ALIGN_START);
    g_signal_connect (disc, "clicked", G_CALLBACK (on_disconnect), NULL);
    gtk_box_append (GTK_BOX (grid), lines);
    gtk_box_append (GTK_BOX (grid), disc);
    gtk_box_append (GTK_BOX (W.state), grid);
}

static int
strength_cmp (gconstpointer a, gconstpointer b)
{
    return nm_access_point_get_strength (*(NMAccessPoint *const *) b) -
           nm_access_point_get_strength (*(NMAccessPoint *const *) a);
}

static void
refresh_visible (NMAccessPoint *active)
{
    g_autofree char *active_ssid = active ? ap_ssid (active) : NULL;
    const GPtrArray *aps = nm_device_wifi_get_access_points (NM_DEVICE_WIFI (W.wifi));
    g_autoptr (GHashTable) best = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);

    clear_list (W.visible);
    for (guint i = 0; i < aps->len; i++) {   /* un réseau par nom : le point d'accès le plus fort */
        NMAccessPoint *ap = aps->pdata[i];
        char *ssid = ap_ssid (ap);
        NMAccessPoint *old = ssid && *ssid ? g_hash_table_lookup (best, ssid) : NULL;
        if (ssid && *ssid && (!old || nm_access_point_get_strength (ap) > nm_access_point_get_strength (old)))
            g_hash_table_replace (best, ssid, ap);
        else
            g_free (ssid);
    }
    g_autoptr (GPtrArray) list = g_ptr_array_new ();
    GHashTableIter it;
    gpointer k, v;
    g_hash_table_iter_init (&it, best);
    while (g_hash_table_iter_next (&it, &k, &v))
        g_ptr_array_add (list, v);
    g_ptr_array_sort (list, strength_cmp);

    for (guint i = 0; i < list->len; i++) {
        NMAccessPoint *ap = list->pdata[i];
        g_autofree char *ssid = ap_ssid (ap);
        GtkWidget *row = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
        GtkWidget *line = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 10);
        GtkWidget *sig = gtk_image_new_from_icon_name (signal_icon (nm_access_point_get_strength (ap)));
        GtkWidget *name = gtk_label_new (ssid);
        gtk_label_set_xalign (GTK_LABEL (name), 0);
        gtk_label_set_ellipsize (GTK_LABEL (name), PANGO_ELLIPSIZE_END);
        gtk_widget_set_hexpand (name, TRUE);
        gtk_box_append (GTK_BOX (line), sig);
        gtk_box_append (GTK_BOX (line), name);
        if (ap_secured (ap))
            gtk_box_append (GTK_BOX (line), gtk_image_new_from_icon_name ("changes-prevent-symbolic"));
        gboolean current = active_ssid && !strcmp (active_ssid, ssid);
        if (current)
            gtk_box_append (GTK_BOX (line), gtk_image_new_from_icon_name ("object-select-symbolic"));
        gtk_box_append (GTK_BOX (row), line);
        g_object_set_data_full (G_OBJECT (row), "ssid", g_strdup (ssid), g_free);
        g_object_set_data_full (G_OBJECT (row), "ap", g_object_ref (ap), g_object_unref);

        if (!current && !g_strcmp0 (W.open_ssid, ssid)) {   /* la ligne dépliée */
            GtkWidget *join = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
            gtk_widget_set_margin_start (join, 26);
            if (ap_secured (ap) && !known_for (ssid)) {
                GtkWidget *key = gtk_password_entry_new ();
                gtk_password_entry_set_show_peek_icon (GTK_PASSWORD_ENTRY (key), TRUE);
                g_object_set (key, "placeholder-text", "Clé du réseau", NULL);
                gtk_widget_set_hexpand (key, TRUE);
                g_signal_connect (key, "activate", G_CALLBACK (on_connect), row);
                g_object_set_data (G_OBJECT (row), "key", key);
                gtk_box_append (GTK_BOX (join), key);
            } else {
                GtkWidget *l = korin_applet_hint (known_for (ssid) ? "Réseau connu." : "Réseau ouvert.");
                gtk_widget_set_hexpand (l, TRUE);
                gtk_box_append (GTK_BOX (join), l);
            }
            GtkWidget *go = gtk_button_new_with_label ("Se connecter");
            gtk_widget_add_css_class (go, "suggested-action");
            g_signal_connect (go, "clicked", G_CALLBACK (on_connect), row);
            gtk_box_append (GTK_BOX (join), go);
            gtk_box_append (GTK_BOX (row), join);
        }
        gtk_widget_set_margin_top (row, 6);
        gtk_widget_set_margin_bottom (row, 6);
        gtk_list_box_append (GTK_LIST_BOX (W.visible), row);
    }
    if (!list->len)
        gtk_list_box_append (GTK_LIST_BOX (W.visible), korin_applet_hint ("Aucun réseau visible."));
}

static int
priority_cmp (gconstpointer a, gconstpointer b)
{
    NMSettingConnection *x = nm_connection_get_setting_connection (*(NMConnection *const *) a);
    NMSettingConnection *y = nm_connection_get_setting_connection (*(NMConnection *const *) b);
    return nm_setting_connection_get_autoconnect_priority (y) - nm_setting_connection_get_autoconnect_priority (x);
}

static void
refresh_known (void)
{
    const GPtrArray *cs = nm_client_get_connections (W.client);
    g_autoptr (GPtrArray) list = g_ptr_array_new ();

    clear_list (W.known);
    for (guint i = 0; i < cs->len; i++)
        if (nm_connection_get_setting_wireless (cs->pdata[i]))
            g_ptr_array_add (list, cs->pdata[i]);
    g_ptr_array_sort (list, priority_cmp);
    for (guint i = 0; i < list->len; i++) {
        NMRemoteConnection *rc = list->pdata[i];
        NMSettingConnection *s = nm_connection_get_setting_connection (NM_CONNECTION (rc));
        GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
        GtkWidget *name = gtk_label_new (nm_setting_connection_get_id (s));
        gtk_label_set_xalign (GTK_LABEL (name), 0);
        gtk_widget_set_hexpand (name, TRUE);
        g_autofree char *pr = g_strdup_printf ("priorité %d", nm_setting_connection_get_autoconnect_priority (s));
        GtkWidget *prio = gtk_label_new (pr);
        gtk_widget_add_css_class (prio, "korin-hint");
        GtkWidget *minus = gtk_button_new_with_label ("−"), *plus = gtk_button_new_with_label ("+");
        GtkWidget *forget = gtk_button_new_with_label ("Oublier");
        g_object_set_data (G_OBJECT (minus), "conn", rc);
        g_object_set_data (G_OBJECT (plus), "conn", rc);
        g_signal_connect (minus, "clicked", G_CALLBACK (on_priority), GINT_TO_POINTER (-1));
        g_signal_connect (plus, "clicked", G_CALLBACK (on_priority), GINT_TO_POINTER (1));
        g_signal_connect (forget, "clicked", G_CALLBACK (on_forget), rc);
        gtk_box_append (GTK_BOX (row), name);
        gtk_box_append (GTK_BOX (row), prio);
        gtk_box_append (GTK_BOX (row), minus);
        gtk_box_append (GTK_BOX (row), plus);
        gtk_box_append (GTK_BOX (row), forget);
        gtk_widget_set_margin_top (row, 4);
        gtk_widget_set_margin_bottom (row, 4);
        gtk_list_box_append (GTK_LIST_BOX (W.known), row);
    }
    if (!list->len)
        gtk_list_box_append (GTK_LIST_BOX (W.known), korin_applet_hint ("Aucun réseau connu."));
}

static void
refresh (void)
{
    if (!W.root || !W.wifi)
        return;
    NMAccessPoint *active = nm_device_wifi_get_active_access_point (NM_DEVICE_WIFI (W.wifi));
    refresh_state (active);
    refresh_visible (active);
    refresh_known ();
}

static void
on_nm_change (void)
{
    queue_refresh ();
}

static GtkWidget *
list_box (GtkWidget **list)
{
    *list = gtk_list_box_new ();
    gtk_list_box_set_selection_mode (GTK_LIST_BOX (*list), GTK_SELECTION_NONE);
    gtk_widget_add_css_class (*list, "korin-pane-list");
    return *list;
}

static GtkWidget *
build (KorinAppletHost *host)
{
    W.host = host;
    W.root = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
    korin_applet_set_button (host, "Actualiser");

    if (!W.client)
        W.client = nm_client_new (NULL, NULL);
    W.wifi = NULL;
    if (W.client && nm_client_get_nm_running (W.client)) {
        const GPtrArray *devs = nm_client_get_devices (W.client);
        for (guint i = 0; i < devs->len && !W.wifi; i++)
            if (NM_IS_DEVICE_WIFI (devs->pdata[i]))
                W.wifi = devs->pdata[i];
    }
    if (!W.wifi) {
        gtk_box_append (GTK_BOX (W.root), korin_applet_hint (W.client && nm_client_get_nm_running (W.client)
                                                                 ? "Pas de Wi-Fi."
                                                                 : "Le service réseau (NetworkManager) ne répond pas."));
        return W.root;
    }
    if (!W.sig[0]) {
        W.sig[0] = g_signal_connect_swapped (W.wifi, "access-point-added", G_CALLBACK (on_nm_change), NULL);
        W.sig[1] = g_signal_connect_swapped (W.wifi, "access-point-removed", G_CALLBACK (on_nm_change), NULL);
        W.sig[2] = g_signal_connect_swapped (W.wifi, "state-changed", G_CALLBACK (on_nm_change), NULL);
        W.sig[3] = g_signal_connect_swapped (W.client, "connection-added", G_CALLBACK (on_nm_change), NULL);
        g_signal_connect_swapped (W.client, "connection-removed", G_CALLBACK (on_nm_change), NULL);
    }

    gtk_box_append (GTK_BOX (W.root), korin_applet_section ("État"));
    W.state = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2);
    gtk_box_append (GTK_BOX (W.root), W.state);
    GtkWidget *vis = korin_applet_section ("Réseaux visibles");
    gtk_widget_set_margin_top (vis, 8);
    gtk_box_append (GTK_BOX (W.root), vis);
    gtk_box_append (GTK_BOX (W.root), list_box (&W.visible));
    gtk_list_box_set_activate_on_single_click (GTK_LIST_BOX (W.visible), TRUE);
    g_signal_connect (W.visible, "row-activated", G_CALLBACK (on_visible_row), NULL);
    GtkWidget *kn = korin_applet_section ("Réseaux connus");
    gtk_widget_set_margin_top (kn, 8);
    gtk_box_append (GTK_BOX (W.root), kn);
    gtk_box_append (GTK_BOX (W.root), list_box (&W.known));
    refresh ();
    nm_device_wifi_request_scan_async (NM_DEVICE_WIFI (W.wifi), NULL, NULL, NULL);
    return W.root;
}

static void
apply (KorinAppletHost *host)   /* « Actualiser » : un nouveau balayage */
{
    if (W.wifi)
        nm_device_wifi_request_scan_async (NM_DEVICE_WIFI (W.wifi), NULL, NULL, NULL);
    korin_applet_set_message (host, "Recherche des réseaux…", FALSE);
}

static void
close_pane (void)
{
    W.root = NULL;   /* (les signaux restent branchés ; sans volet, ils ne font rien) */
    g_clear_handle_id (&W.refresh_id, g_source_remove);
}

const int korin_applet_abi = KORIN_APPLET_ABI;
const KorinApplet korin_applet = {
    .name = "wifi", .label = "Wi-Fi", .title = "Wi-Fi", .icon = "wifi", .order = 50,
    .build = build, .apply = apply, .close = close_pane,
};
