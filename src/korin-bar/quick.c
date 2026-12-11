/* La zone d'état de la barre et les réglages rapides (comme /sys/quickmenu, /sys/soundmenu et
 * /sys/wifimenu de Korin OS, docs/DESIGN-ELEGANT.md 6.3) :
 *   * dans la barre, à droite : le haut-parleur (barré si la sortie est coupée), le réseau (barres du
 *     Wi-Fi, filaire, ou hors ligne) et l'heure ; un clic n'importe où dessus ouvre les réglages
 *     rapides, un second les ferme ;
 *   * les réglages rapides, foncés quel que soit le thème (la teinte du dash) : Réglages et Éteindre
 *     en haut ; le volume (le haut-parleur coupe le son ; la flèche ouvre le volet du son) ; deux
 *     tuiles : le réseau (avec le Wi-Fi, un clic déplie la liste des réseaux dessous, sinon les
 *     Réglages) et Ne pas déranger (seulement avec mako : sa mode do-not-disturb) ;
 *   * le volet du son : le volume, Muet, la sortie principale (un clic la choisit), Réglages du son ;
 *   * la liste du Wi-Fi : du plus fort au plus faible, cadenas, coche sur le réseau courant ; un clic
 *     se connecte (réseau connu ou ouvert), ou déplie la ligne avec la clé ; Paramètres Wi-Fi…
 * Le son suit PipeWire (korin-audio : pw-dump -m), le réseau NetworkManager (korin-wifi). */
#include <gtk/gtk.h>
#include <string.h>

#include "korin-audio.h"
#include "korin-wifi.h"
#include "quick.h"

static struct {
    GtkWidget *tray, *speaker_icon, *net_icon;
    /* les réglages rapides */
    GtkWidget *quick, *q_speaker, *q_scale, *q_pct, *net_tile, *net_icon_t, *net_title, *net_sub;
    GtkWidget *dnd_tile, *dnd_sub, *wifi_card, *wifi_state, *wifi_list;
    /* le volet du son */
    GtkWidget *sound, *s_out, *s_scale, *s_pct, *s_mute, *s_list;
    gboolean muted, loading, dnd;
    int volume;
    guint volume_id;
    NMClient *nm;
    NMDevice *wifi;
    char *open_ssid;   /* la ligne du Wi-Fi dépliée (clé) */
    char *msg;         /* « Connexion… », une erreur */
} Q;

static void
spawn (const char *cmd)
{
    g_autoptr (GError) err = NULL;
    if (!g_spawn_command_line_async (cmd, &err))
        g_warning ("%s : %s", cmd, err->message);
}

static GtkWidget *
icon_button (const char *icon, const char *css)
{
    GtkWidget *b = gtk_button_new_from_icon_name (icon);
    gtk_widget_add_css_class (b, css);
    return b;
}

/* =========================================================================================
 *  Le son
 * ========================================================================================= */

static const char *
speaker_name (void)
{
    return Q.muted || Q.volume == 0 ? "audio-volume-muted-symbolic"
         : Q.volume < 34            ? "audio-volume-low-symbolic"
         : Q.volume < 67            ? "audio-volume-medium-symbolic"
                                    : "audio-volume-high-symbolic";
}

static void fill_sound (void);

static void
show_volume (void)
{
    g_autofree char *pct = g_strdup_printf ("%d %%", MAX (Q.volume, 0));

    Q.loading = TRUE;
    gtk_widget_set_visible (Q.speaker_icon, Q.volume >= 0);
    gtk_image_set_from_icon_name (GTK_IMAGE (Q.speaker_icon), speaker_name ());
    gtk_button_set_icon_name (GTK_BUTTON (Q.q_speaker), speaker_name ());
    gtk_range_set_value (GTK_RANGE (Q.q_scale), MAX (Q.volume, 0));
    gtk_range_set_value (GTK_RANGE (Q.s_scale), MAX (Q.volume, 0));
    gtk_label_set_text (GTK_LABEL (Q.q_pct), pct);
    gtk_label_set_text (GTK_LABEL (Q.s_pct), pct);
    gtk_check_button_set_active (GTK_CHECK_BUTTON (Q.s_mute), Q.muted);
    Q.loading = FALSE;
}

static void
read_volume (gpointer data)
{
    if (Q.volume_id)   /* (on est en train de glisser : la valeur affichée est la bonne) */
        return;
    Q.volume = korin_audio_volume (&Q.muted);
    show_volume ();
    if (gtk_widget_get_visible (Q.sound))
        fill_sound ();
}

static gboolean
push_volume (gpointer data)
{
    Q.volume_id = 0;
    korin_audio_set_volume (Q.volume);
    return G_SOURCE_REMOVE;
}

static void
on_scale (GtkRange *r, gpointer data)
{
    if (Q.loading)
        return;
    Q.volume = (int) gtk_range_get_value (r);
    if (Q.muted) {
        Q.muted = FALSE;
        korin_audio_set_mute (FALSE);
    }
    show_volume ();
    if (!Q.volume_id)   /* (un glissement : une valeur toutes les 60 ms) */
        Q.volume_id = g_timeout_add (60, push_volume, NULL);
}

static void
on_mute (GtkWidget *w, gpointer data)
{
    if (Q.loading)
        return;
    Q.muted = !Q.muted;
    korin_audio_set_mute (Q.muted);
    show_volume ();
}

static void
on_sink (GtkCheckButton *b, gpointer data)
{
    if (Q.loading || !gtk_check_button_get_active (b))
        return;
    korin_audio_set_default (GPOINTER_TO_INT (data), NULL);
}

static void
fill_sound (void)
{
    g_autofree char *configured = NULL, *current = NULL;
    g_autoptr (GPtrArray) sinks = korin_audio_sinks (&configured, &current);
    GtkWidget *c, *group = NULL;

    Q.loading = TRUE;
    while ((c = gtk_widget_get_first_child (Q.s_list)))
        gtk_box_remove (GTK_BOX (Q.s_list), c);
    gtk_label_set_text (GTK_LABEL (Q.s_out), "aucune sortie");
    for (guint i = 0; sinks && i < sinks->len; i++) {
        KorinSink *s = sinks->pdata[i];
        GtkWidget *r = gtk_check_button_new_with_label (s->label);
        gboolean on = !g_strcmp0 (s->name, current);
        if (group)
            gtk_check_button_set_group (GTK_CHECK_BUTTON (r), GTK_CHECK_BUTTON (group));
        else
            group = r;
        gtk_check_button_set_active (GTK_CHECK_BUTTON (r), on);
        if (on) {
            gtk_label_set_text (GTK_LABEL (Q.s_out), s->label);
            gtk_widget_add_css_class (r, "korin-current");
        }
        g_signal_connect (r, "toggled", G_CALLBACK (on_sink), GINT_TO_POINTER (s->id));
        gtk_box_append (GTK_BOX (Q.s_list), r);
    }
    if (!sinks || !sinks->len) {
        GtkWidget *l = gtk_label_new ("Aucune sortie");
        gtk_widget_add_css_class (l, "dim-label");
        gtk_label_set_xalign (GTK_LABEL (l), 0);
        gtk_box_append (GTK_BOX (Q.s_list), l);
    }
    Q.loading = FALSE;
}

static GtkWidget *
volume_row (GtkWidget **speaker, GtkWidget **scale, GtkWidget **pct)
{
    GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);

    *speaker = icon_button ("audio-volume-high-symbolic", "korin-q-icon");
    gtk_widget_set_tooltip_text (*speaker, "Couper le son");
    g_signal_connect (*speaker, "clicked", G_CALLBACK (on_mute), NULL);
    *scale = gtk_scale_new_with_range (GTK_ORIENTATION_HORIZONTAL, 0, 100, 1);
    gtk_scale_set_draw_value (GTK_SCALE (*scale), FALSE);
    gtk_widget_set_hexpand (*scale, TRUE);
    g_signal_connect (*scale, "value-changed", G_CALLBACK (on_scale), NULL);
    *pct = gtk_label_new ("");
    gtk_widget_add_css_class (*pct, "korin-q-pct");
    gtk_label_set_xalign (GTK_LABEL (*pct), 1);
    gtk_widget_set_size_request (*pct, 44, -1);
    gtk_box_append (GTK_BOX (row), *speaker);
    gtk_box_append (GTK_BOX (row), *scale);
    gtk_box_append (GTK_BOX (row), *pct);
    return row;
}

static void
on_sound_settings (GtkButton *b, gpointer data)
{
    gtk_popover_popdown (GTK_POPOVER (Q.sound));
    spawn ("korin-settings sound");
}

static GtkWidget *
sound_popover (void)
{
    GtkWidget *pop = gtk_popover_new ();
    gtk_widget_add_css_class (pop, "korin-panel-menu");
    gtk_popover_set_has_arrow (GTK_POPOVER (pop), FALSE);
    gtk_popover_set_position (GTK_POPOVER (pop), GTK_POS_BOTTOM);
    gtk_widget_set_halign (pop, GTK_ALIGN_END);

    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_size_request (box, 280, -1);
    GtkWidget *head = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 10);
    GtkWidget *t = gtk_label_new ("Son");
    gtk_widget_add_css_class (t, "korin-panel-title");
    Q.s_out = gtk_label_new ("");
    gtk_widget_add_css_class (Q.s_out, "dim-label");
    gtk_label_set_ellipsize (GTK_LABEL (Q.s_out), PANGO_ELLIPSIZE_END);
    gtk_box_append (GTK_BOX (head), t);
    gtk_box_append (GTK_BOX (head), Q.s_out);
    gtk_box_append (GTK_BOX (box), head);
    gtk_box_append (GTK_BOX (box), gtk_separator_new (GTK_ORIENTATION_HORIZONTAL));
    GtkWidget *speaker;
    gtk_box_append (GTK_BOX (box), volume_row (&speaker, &Q.s_scale, &Q.s_pct));
    Q.s_mute = gtk_check_button_new_with_label ("Muet");
    g_signal_connect (Q.s_mute, "toggled", G_CALLBACK (on_mute), NULL);
    gtk_box_append (GTK_BOX (box), Q.s_mute);
    gtk_box_append (GTK_BOX (box), gtk_separator_new (GTK_ORIENTATION_HORIZONTAL));
    GtkWidget *sec = gtk_label_new ("Sortie principale");
    gtk_widget_add_css_class (sec, "korin-panel-section");
    gtk_label_set_xalign (GTK_LABEL (sec), 0);
    gtk_box_append (GTK_BOX (box), sec);
    Q.s_list = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2);
    gtk_box_append (GTK_BOX (box), Q.s_list);
    gtk_box_append (GTK_BOX (box), gtk_separator_new (GTK_ORIENTATION_HORIZONTAL));
    GtkWidget *more = gtk_button_new_with_label ("Réglages du son…");
    gtk_widget_set_halign (more, GTK_ALIGN_END);
    g_signal_connect (more, "clicked", G_CALLBACK (on_sound_settings), NULL);
    gtk_box_append (GTK_BOX (box), more);
    gtk_popover_set_child (GTK_POPOVER (pop), box);
    return pop;
}

static void
on_chevron (GtkButton *b, gpointer data)
{
    gtk_popover_popdown (GTK_POPOVER (Q.quick));
    fill_sound ();
    gtk_popover_popup (GTK_POPOVER (Q.sound));
}

/* =========================================================================================
 *  Le réseau
 * ========================================================================================= */

static void fill_wifi (void);

static NMAccessPoint *
active_ap (void)
{
    return Q.wifi ? nm_device_wifi_get_active_access_point (NM_DEVICE_WIFI (Q.wifi)) : NULL;
}

static void
show_network (void)
{
    NMActiveConnection *pc = Q.nm && nm_client_get_nm_running (Q.nm) ? nm_client_get_primary_connection (Q.nm) : NULL;
    const char *type = pc ? nm_active_connection_get_connection_type (pc) : NULL;
    NMAccessPoint *ap = active_ap ();
    const char *icon, *title, *sub;
    g_autofree char *ssid = NULL, *addr = NULL;

    if (pc && !g_strcmp0 (type, NM_SETTING_WIRELESS_SETTING_NAME) && ap) {
        ssid = korin_wifi_ssid (ap);
        icon = korin_wifi_signal_icon (nm_access_point_get_strength (ap));
        title = "Wi-Fi";
        sub = ssid ? ssid : "connecté";
    } else if (pc) {
        NMIPConfig *ip = nm_active_connection_get_ip4_config (pc);
        GPtrArray *a = ip ? nm_ip_config_get_addresses (ip) : NULL;
        if (a && a->len)
            addr = g_strdup (nm_ip_address_get_address (a->pdata[0]));
        icon = "network-wired-symbolic";
        title = "Filaire";
        sub = addr ? addr : "connecté";
    } else {
        icon = Q.wifi ? "network-wireless-offline-symbolic" : "network-offline-symbolic";
        title = Q.wifi ? "Wi-Fi" : "Réseau";
        sub = Q.wifi ? "non connecté" : "hors ligne";
    }
    gtk_image_set_from_icon_name (GTK_IMAGE (Q.net_icon), icon);
    gtk_image_set_from_icon_name (GTK_IMAGE (Q.net_icon_t), icon);
    gtk_label_set_text (GTK_LABEL (Q.net_title), title);
    gtk_label_set_text (GTK_LABEL (Q.net_sub), sub);
    if (pc)
        gtk_widget_add_css_class (Q.net_tile, "active");
    else
        gtk_widget_remove_css_class (Q.net_tile, "active");
    if (gtk_widget_get_visible (Q.wifi_card))
        fill_wifi ();
}

static guint net_id;

static gboolean
net_changed_cb (gpointer data)
{
    net_id = 0;
    show_network ();
    return G_SOURCE_REMOVE;
}

static void
net_changed (void)
{
    if (!net_id)
        net_id = g_timeout_add (200, net_changed_cb, NULL);
}

static void
connected (GObject *src, GAsyncResult *res, gpointer data)
{
    g_autoptr (GError) err = NULL;

    g_clear_pointer (&Q.msg, g_free);
    if (!korin_wifi_connect_finish (src, res, &err))
        Q.msg = g_strdup (err->message);
    else
        g_clear_pointer (&Q.open_ssid, g_free);
    net_changed ();
}

static void
connect_row (GtkWidget *row)
{
    GtkWidget *key = g_object_get_data (G_OBJECT (row), "key");

    g_free (Q.msg);
    Q.msg = g_strdup ("Connexion…");
    korin_wifi_connect (Q.nm, Q.wifi, g_object_get_data (G_OBJECT (row), "ssid"), g_object_get_data (G_OBJECT (row), "ap"),
                        key ? gtk_editable_get_text (GTK_EDITABLE (key)) : NULL, connected, NULL);
    fill_wifi ();
}

static void
on_key_connect (GtkWidget *w, gpointer row)
{
    connect_row (row);
}

static void
on_wifi_row (GtkListBox *box, GtkListBoxRow *lrow, gpointer data)
{
    GtkWidget *row = gtk_list_box_row_get_child (lrow);
    const char *ssid = g_object_get_data (G_OBJECT (row), "ssid");
    NMAccessPoint *ap = g_object_get_data (G_OBJECT (row), "ap");

    if (!ssid)
        return;
    if (ap == active_ap ())
        return;
    /* connu ou ouvert : tout de suite ; sinon la ligne s'ouvre avec la clé (un 2e clic la replie) */
    if (korin_wifi_known (Q.nm, ssid) || !korin_wifi_secured (ap)) {
        connect_row (row);
        return;
    }
    char *next = g_strcmp0 (Q.open_ssid, ssid) ? g_strdup (ssid) : NULL;
    g_free (Q.open_ssid);
    Q.open_ssid = next;
    fill_wifi ();
}

static void
fill_wifi (void)
{
    GtkWidget *c;
    NMAccessPoint *cur = active_ap ();

    while ((c = gtk_widget_get_first_child (Q.wifi_list)))
        gtk_list_box_remove (GTK_LIST_BOX (Q.wifi_list), c);
    gtk_label_set_text (GTK_LABEL (Q.wifi_state), Q.msg ? Q.msg : !Q.wifi ? "pas de Wi-Fi" : cur ? "connecté" : "");
    g_autoptr (GPtrArray) aps = korin_wifi_visible (Q.wifi);
    for (guint i = 0; i < aps->len && i < 8; i++) {
        NMAccessPoint *ap = aps->pdata[i];
        g_autofree char *ssid = korin_wifi_ssid (ap);
        GtkWidget *row = gtk_box_new (GTK_ORIENTATION_VERTICAL, 4);
        GtkWidget *line = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
        GtkWidget *sig = gtk_image_new_from_icon_name (korin_wifi_signal_icon (nm_access_point_get_strength (ap)));
        GtkWidget *l = gtk_label_new (ssid);
        gtk_label_set_xalign (GTK_LABEL (l), 0);
        gtk_label_set_ellipsize (GTK_LABEL (l), PANGO_ELLIPSIZE_END);
        gtk_widget_set_hexpand (l, TRUE);
        gtk_box_append (GTK_BOX (line), sig);
        gtk_box_append (GTK_BOX (line), l);
        if (korin_wifi_secured (ap))
            gtk_box_append (GTK_BOX (line), gtk_image_new_from_icon_name ("system-lock-screen-symbolic"));
        if (ap == cur) {
            gtk_widget_add_css_class (l, "korin-current");
            gtk_box_append (GTK_BOX (line), gtk_image_new_from_icon_name ("object-select-symbolic"));
        }
        gtk_box_append (GTK_BOX (row), line);
        g_object_set_data_full (G_OBJECT (row), "ssid", g_strdup (ssid), g_free);
        g_object_set_data (G_OBJECT (row), "ap", ap);
        if (!g_strcmp0 (Q.open_ssid, ssid)) {
            GtkWidget *kl = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
            GtkWidget *key = gtk_password_entry_new ();
            gtk_password_entry_set_show_peek_icon (GTK_PASSWORD_ENTRY (key), TRUE);
            g_object_set (key, "placeholder-text", "Clé du réseau", NULL);
            gtk_widget_set_hexpand (key, TRUE);
            GtkWidget *go = gtk_button_new_with_label ("Se connecter");
            gtk_widget_add_css_class (go, "suggested-action");
            g_signal_connect (go, "clicked", G_CALLBACK (on_key_connect), row);
            g_signal_connect (key, "activate", G_CALLBACK (on_key_connect), row);
            g_object_set_data (G_OBJECT (row), "key", key);
            gtk_box_append (GTK_BOX (kl), key);
            gtk_box_append (GTK_BOX (kl), go);
            gtk_box_append (GTK_BOX (row), kl);
        }
        gtk_list_box_append (GTK_LIST_BOX (Q.wifi_list), row);
        if (!g_strcmp0 (Q.open_ssid, ssid))
            gtk_list_box_row_set_activatable (GTK_LIST_BOX_ROW (gtk_widget_get_parent (row)), TRUE);
    }
    if (!aps->len) {
        GtkWidget *l = gtk_label_new (Q.wifi ? "Recherche…" : "Aucun réseau visible");
        gtk_widget_add_css_class (l, "dim-label");
        gtk_label_set_xalign (GTK_LABEL (l), 0);
        gtk_list_box_append (GTK_LIST_BOX (Q.wifi_list), l);
    }
}

static void
on_net_tile (GtkButton *b, gpointer data)
{
    if (!Q.wifi) {   /* (sans Wi-Fi : les Réglages) */
        gtk_popover_popdown (GTK_POPOVER (Q.quick));
        spawn ("korin-settings wifi");
        return;
    }
    gboolean open = !gtk_widget_get_visible (Q.wifi_card);
    gtk_widget_set_visible (Q.wifi_card, open);
    if (open) {
        g_clear_pointer (&Q.msg, g_free);
        nm_device_wifi_request_scan_async (NM_DEVICE_WIFI (Q.wifi), NULL, NULL, NULL);
        fill_wifi ();
    }
}

static void
on_wifi_settings (GtkButton *b, gpointer data)
{
    gtk_popover_popdown (GTK_POPOVER (Q.quick));
    spawn ("korin-settings wifi");
}

static void
on_nm_notify (GObject *o, GParamSpec *p, gpointer data)
{
    net_changed ();
}

static void
watch_device (void)
{
    NMDevice *w = korin_wifi_device (Q.nm);

    if (w == Q.wifi)
        return;
    if (Q.wifi)
        g_signal_handlers_disconnect_by_data (Q.wifi, &Q);
    Q.wifi = w;
    if (w) {
        g_signal_connect_swapped (w, "access-point-added", G_CALLBACK (net_changed), &Q);
        g_signal_connect_swapped (w, "access-point-removed", G_CALLBACK (net_changed), &Q);
        g_signal_connect (w, "notify::active-access-point", G_CALLBACK (on_nm_notify), &Q);
        g_signal_connect (w, "notify::state", G_CALLBACK (on_nm_notify), &Q);
    }
}

static void
on_devices (NMClient *c, NMDevice *d, gpointer data)
{
    watch_device ();
    net_changed ();
}

static gboolean
signal_tick (gpointer data)   /* (la force du signal change sans autre signal) */
{
    show_network ();
    return G_SOURCE_CONTINUE;
}

static void
nm_ready (GObject *src, GAsyncResult *res, gpointer data)
{
    Q.nm = nm_client_new_finish (res, NULL);
    if (!Q.nm) {
        show_network ();
        return;
    }
    g_signal_connect (Q.nm, "notify::primary-connection", G_CALLBACK (on_nm_notify), NULL);
    g_signal_connect (Q.nm, "notify::nm-running", G_CALLBACK (on_nm_notify), NULL);
    g_signal_connect (Q.nm, "device-added", G_CALLBACK (on_devices), NULL);
    g_signal_connect (Q.nm, "device-removed", G_CALLBACK (on_devices), NULL);
    watch_device ();
    show_network ();
    g_timeout_add_seconds (20, signal_tick, NULL);
}

/* =========================================================================================
 *  Ne pas déranger (mako)
 * ========================================================================================= */

static void
show_dnd (void)
{
    gtk_label_set_text (GTK_LABEL (Q.dnd_sub), Q.dnd ? "Activé" : "Désactivé");
    if (Q.dnd)
        gtk_widget_add_css_class (Q.dnd_tile, "active");
    else
        gtk_widget_remove_css_class (Q.dnd_tile, "active");
}

static void
on_dnd (GtkButton *b, gpointer data)
{
    Q.dnd = !Q.dnd;
    spawn (Q.dnd ? "makoctl mode -a do-not-disturb" : "makoctl mode -r do-not-disturb");
    show_dnd ();
}

static void
read_dnd (void)
{
    g_autofree char *out = NULL;
    if (g_spawn_command_line_sync ("makoctl mode", &out, NULL, NULL, NULL))
        Q.dnd = out && strstr (out, "do-not-disturb");
    show_dnd ();
}

/* =========================================================================================
 *  Les réglages rapides
 * ========================================================================================= */

static GtkWidget *
tile (const char *icon, GtkWidget **img, GtkWidget **title, GtkWidget **sub, const char *t)
{
    GtkWidget *b = gtk_button_new ();
    GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
    GtkWidget *text = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);

    gtk_widget_add_css_class (b, "korin-tile");
    gtk_widget_set_hexpand (b, TRUE);
    *img = gtk_image_new_from_icon_name (icon);
    *title = gtk_label_new (t);
    *sub = gtk_label_new ("");
    gtk_widget_add_css_class (*title, "korin-tile-title");
    gtk_widget_add_css_class (*sub, "korin-tile-sub");
    gtk_label_set_xalign (GTK_LABEL (*title), 0);
    gtk_label_set_xalign (GTK_LABEL (*sub), 0);
    gtk_label_set_ellipsize (GTK_LABEL (*title), PANGO_ELLIPSIZE_END);
    gtk_label_set_ellipsize (GTK_LABEL (*sub), PANGO_ELLIPSIZE_END);
    gtk_box_append (GTK_BOX (text), *title);
    gtk_box_append (GTK_BOX (text), *sub);
    gtk_box_append (GTK_BOX (row), *img);
    gtk_box_append (GTK_BOX (row), text);
    gtk_button_set_child (GTK_BUTTON (b), row);
    return b;
}

static void
on_settings (GtkButton *b, gpointer data)
{
    gtk_popover_popdown (GTK_POPOVER (Q.quick));
    spawn ("korin-settings");
}

static GtkWidget *
power_button (void)
{
    GMenu *menu = g_menu_new ();
    g_menu_append (menu, "Fermer la session", "app.logout");
    g_menu_append (menu, "Redémarrer", "app.reboot");
    g_menu_append (menu, "Éteindre", "app.poweroff");
    GtkWidget *b = gtk_menu_button_new ();
    gtk_menu_button_set_icon_name (GTK_MENU_BUTTON (b), "system-shutdown-symbolic");
    gtk_menu_button_set_menu_model (GTK_MENU_BUTTON (b), G_MENU_MODEL (menu));
    gtk_menu_button_set_always_show_arrow (GTK_MENU_BUTTON (b), FALSE);
    gtk_widget_add_css_class (b, "korin-round");
    gtk_widget_set_tooltip_text (b, "Éteindre");
    GtkPopover *pop = gtk_menu_button_get_popover (GTK_MENU_BUTTON (b));
    gtk_widget_add_css_class (GTK_WIDGET (pop), "korin-menu");
    gtk_popover_set_has_arrow (pop, FALSE);
    g_object_unref (menu);
    return b;
}

static void
on_quick_shown (GtkWidget *w, gpointer data)
{
    read_volume (NULL);
    show_network ();
    if (gtk_widget_get_visible (Q.dnd_tile))
        read_dnd ();
}

static void
on_quick_closed (GtkPopover *p, gpointer data)
{
    gtk_widget_set_visible (Q.wifi_card, FALSE);
    g_clear_pointer (&Q.open_ssid, g_free);
    g_clear_pointer (&Q.msg, g_free);
}

static GtkWidget *
quick_popover (void)
{
    GtkWidget *pop = gtk_popover_new ();
    gtk_widget_add_css_class (pop, "korin-quick");
    gtk_popover_set_has_arrow (GTK_POPOVER (pop), FALSE);
    gtk_popover_set_position (GTK_POPOVER (pop), GTK_POS_BOTTOM);
    gtk_widget_set_halign (pop, GTK_ALIGN_END);
    g_signal_connect (pop, "show", G_CALLBACK (on_quick_shown), NULL);
    g_signal_connect (pop, "closed", G_CALLBACK (on_quick_closed), NULL);

    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 14);
    gtk_widget_set_size_request (box, 336, -1);

    /* Réglages, Éteindre */
    GtkWidget *top = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_widget_set_halign (top, GTK_ALIGN_END);
    GtkWidget *gear = icon_button ("emblem-system-symbolic", "korin-round");
    gtk_widget_set_tooltip_text (gear, "Réglages");
    g_signal_connect (gear, "clicked", G_CALLBACK (on_settings), NULL);
    gtk_box_append (GTK_BOX (top), gear);
    gtk_box_append (GTK_BOX (top), power_button ());
    gtk_box_append (GTK_BOX (box), top);

    /* le volume ; la flèche : le volet du son */
    GtkWidget *vol = volume_row (&Q.q_speaker, &Q.q_scale, &Q.q_pct);
    GtkWidget *chev = icon_button ("go-next-symbolic", "korin-q-icon");
    gtk_widget_set_tooltip_text (chev, "Sorties du son");
    g_signal_connect (chev, "clicked", G_CALLBACK (on_chevron), NULL);
    gtk_box_append (GTK_BOX (vol), chev);
    gtk_box_append (GTK_BOX (box), vol);

    /* les tuiles */
    GtkWidget *tiles = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_box_set_homogeneous (GTK_BOX (tiles), TRUE);
    Q.net_tile = tile ("network-offline-symbolic", &Q.net_icon_t, &Q.net_title, &Q.net_sub, "Réseau");
    g_signal_connect (Q.net_tile, "clicked", G_CALLBACK (on_net_tile), NULL);
    gtk_box_append (GTK_BOX (tiles), Q.net_tile);
    GtkWidget *img, *title;
    Q.dnd_tile = tile ("weather-clear-night-symbolic", &img, &title, &Q.dnd_sub, "Ne pas déranger");
    g_signal_connect (Q.dnd_tile, "clicked", G_CALLBACK (on_dnd), NULL);
    g_autofree char *mako = g_find_program_in_path ("makoctl");
    gtk_widget_set_visible (Q.dnd_tile, mako != NULL);
    gtk_box_append (GTK_BOX (tiles), Q.dnd_tile);
    gtk_box_append (GTK_BOX (box), tiles);

    /* la liste du Wi-Fi, dépliée par la tuile du réseau */
    Q.wifi_card = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_add_css_class (Q.wifi_card, "korin-q-card");
    GtkWidget *wh = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 10);
    GtkWidget *wt = gtk_label_new ("Wi-Fi");
    gtk_widget_add_css_class (wt, "korin-tile-title");
    Q.wifi_state = gtk_label_new ("");
    gtk_widget_add_css_class (Q.wifi_state, "korin-tile-sub");
    gtk_label_set_ellipsize (GTK_LABEL (Q.wifi_state), PANGO_ELLIPSIZE_END);
    gtk_box_append (GTK_BOX (wh), wt);
    gtk_box_append (GTK_BOX (wh), Q.wifi_state);
    gtk_box_append (GTK_BOX (Q.wifi_card), wh);
    Q.wifi_list = gtk_list_box_new ();
    gtk_widget_add_css_class (Q.wifi_list, "korin-q-list");
    g_signal_connect (Q.wifi_list, "row-activated", G_CALLBACK (on_wifi_row), NULL);
    gtk_box_append (GTK_BOX (Q.wifi_card), Q.wifi_list);
    GtkWidget *param = gtk_button_new_with_label ("Paramètres Wi-Fi…");
    gtk_widget_add_css_class (param, "korin-q-link");
    gtk_widget_set_halign (param, GTK_ALIGN_START);
    g_signal_connect (param, "clicked", G_CALLBACK (on_wifi_settings), NULL);
    gtk_box_append (GTK_BOX (Q.wifi_card), param);
    gtk_widget_set_visible (Q.wifi_card, FALSE);
    gtk_box_append (GTK_BOX (box), Q.wifi_card);

    gtk_popover_set_child (GTK_POPOVER (pop), box);
    return pop;
}

static void
on_tray (GtkButton *b, gpointer data)
{
    if (gtk_widget_get_visible (Q.quick) || gtk_widget_get_visible (Q.sound)) {
        gtk_popover_popdown (GTK_POPOVER (Q.quick));
        gtk_popover_popdown (GTK_POPOVER (Q.sound));
        return;
    }
    gtk_popover_popup (GTK_POPOVER (Q.quick));
}

GtkWidget *
korin_quick_tray (GtkWidget *clock)
{
    GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 10);

    Q.speaker_icon = gtk_image_new_from_icon_name ("audio-volume-high-symbolic");
    Q.net_icon = gtk_image_new_from_icon_name ("network-offline-symbolic");
    gtk_box_append (GTK_BOX (row), Q.speaker_icon);
    gtk_box_append (GTK_BOX (row), Q.net_icon);
    gtk_box_append (GTK_BOX (row), clock);
    Q.tray = gtk_button_new ();
    gtk_widget_add_css_class (Q.tray, "korin-tray");
    gtk_button_set_child (GTK_BUTTON (Q.tray), row);
    g_signal_connect (Q.tray, "clicked", G_CALLBACK (on_tray), NULL);

    Q.quick = quick_popover ();
    Q.sound = sound_popover ();
    gtk_widget_set_parent (Q.quick, Q.tray);
    gtk_widget_set_parent (Q.sound, Q.tray);

    Q.volume = korin_audio_volume (&Q.muted);
    show_volume ();
    korin_audio_watch (read_volume, NULL);
    nm_client_new_async (NULL, nm_ready, NULL);
    return Q.tray;
}
