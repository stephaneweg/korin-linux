/* korin-padkeys : la manette clavier de Korin Linux (le clavier « manette 0 » de HIDManager sous Korin OS).
 * Lancé par la session : il lit les claviers (/dev/input/event*, sans les prendre : les touches gardent leur
 * effet) et tient une manette virtuelle (uinput) dont chaque bouton suit sa touche ([keyboard] de
 * ~/.config/korin/gamepad.ini, Réglages › Manette, relu quand il change ; enabled = false : pas de manette).
 * La croix donne le chapeau, L2 et R2 les gâchettes. Les émulateurs de Korin (libkorin-gamepad) la voient en
 * manette 0 ; les jeux SDL, par sa ligne dans ~/.config/korin/gamecontrollerdb.txt, écrite ici au départ. */
#include <errno.h>
#include <fcntl.h>
#include <gio/gio.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "korin-padkeys.h"

#define BITS(n) (((n) + 63) / 64)
#define TEST(a, b) (((a)[(b) / 64] >> ((b) % 64)) & 1)

/* ce que donne chaque bouton (ordre des bits PAD_*) : -1 la croix, -2 une gâchette */
static const int out_key[KORIN_PADKEYS_NB] = {
    -1, -1, -1, -1, BTN_SOUTH, BTN_EAST, BTN_WEST, BTN_NORTH, BTN_TL, BTN_TR, -2, -2, BTN_SELECT, BTN_START,
    BTN_THUMBL, BTN_THUMBR, BTN_MODE,
};

static int keys[KORIN_PADKEYS_NB];   /* la touche de chaque bouton */
static gboolean held[KORIN_PADKEYS_NB];
static int ui = -1;
static GHashTable *devices;          /* chemin -> GSource */

static void
emit (int type, int code, int value)
{
    struct input_event e = { .type = type, .code = code, .value = value };
    if (ui >= 0 && write (ui, &e, sizeof e) < 0)
        g_warning ("uinput : %s", g_strerror (errno));
}

static void
pad_close (void)
{
    if (ui >= 0) {
        ioctl (ui, UI_DEV_DESTROY);
        close (ui);
        ui = -1;
    }
}

static void
pad_open (void)
{
    struct uinput_setup us = { .id = { .bustype = BUS_USB, .vendor = KORIN_PADKEYS_VENDOR,
                                       .product = KORIN_PADKEYS_PRODUCT, .version = KORIN_PADKEYS_VERSION } };
    static const int btns[] = { BTN_SOUTH, BTN_EAST, BTN_NORTH, BTN_WEST, BTN_TL, BTN_TR,
                                BTN_SELECT, BTN_START, BTN_MODE, BTN_THUMBL, BTN_THUMBR };
    static const struct {
        int code, min, max;
    } axes[] = {
        { ABS_X, -32768, 32767 }, { ABS_Y, -32768, 32767 }, { ABS_Z, 0, 255 }, { ABS_RX, -32768, 32767 },
        { ABS_RY, -32768, 32767 }, { ABS_RZ, 0, 255 }, { ABS_HAT0X, -1, 1 }, { ABS_HAT0Y, -1, 1 },
    };

    if (ui >= 0)
        return;
    ui = open ("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (ui < 0) {
        g_warning ("/dev/uinput : %s (pas de manette clavier)", g_strerror (errno));
        return;
    }
    ioctl (ui, UI_SET_EVBIT, EV_KEY);
    for (size_t i = 0; i < G_N_ELEMENTS (btns); i++)
        ioctl (ui, UI_SET_KEYBIT, btns[i]);
    ioctl (ui, UI_SET_EVBIT, EV_ABS);
    for (size_t i = 0; i < G_N_ELEMENTS (axes); i++) {
        struct uinput_abs_setup a = { .code = axes[i].code,
                                      .absinfo = { .minimum = axes[i].min, .maximum = axes[i].max } };
        ioctl (ui, UI_SET_ABSBIT, axes[i].code);
        ioctl (ui, UI_ABS_SETUP, &a);
    }
    g_strlcpy (us.name, KORIN_PADKEYS_NAME, sizeof us.name);
    if (ioctl (ui, UI_DEV_SETUP, &us) < 0 || ioctl (ui, UI_DEV_CREATE) < 0) {
        g_warning ("uinput : %s", g_strerror (errno));
        close (ui);
        ui = -1;
    }
}

/* sa ligne pour SDL, si le fichier ne l'a pas */
static void
ensure_sdl_line (void)
{
    g_autofree char *path = g_build_filename (g_get_user_config_dir (), "korin", "gamecontrollerdb.txt", NULL);
    g_autofree char *dir = g_path_get_dirname (path);
    g_autofree char *data = NULL;

    g_file_get_contents (path, &data, NULL, NULL);
    if (data && strstr (data, "0300000009120000"))
        return;
    g_autofree char *out = g_strdup_printf ("%s%s%s\n", data ? data : "", data && *data && !g_str_has_suffix (data, "\n") ? "\n" : "",
                                            KORIN_PADKEYS_SDL);
    g_mkdir_with_parents (dir, 0755);
    g_file_set_contents (path, out, -1, NULL);
}

static void
update (int b, gboolean down)
{
    if (held[b] == down)
        return;
    held[b] = down;
    if (out_key[b] == -1) {
        emit (EV_ABS, ABS_HAT0X, held[3] - held[2]);
        emit (EV_ABS, ABS_HAT0Y, held[1] - held[0]);
    } else if (out_key[b] == -2)
        emit (EV_ABS, b == 10 ? ABS_Z : ABS_RZ, down ? 255 : 0);
    else
        emit (EV_KEY, out_key[b], down);
    emit (EV_SYN, SYN_REPORT, 0);
}

static gboolean
on_key (GIOChannel *ch, GIOCondition cond, gpointer data)
{
    struct input_event ev[32];
    ssize_t n;
    int fd = g_io_channel_unix_get_fd (ch);

    if (cond & (G_IO_HUP | G_IO_ERR)) {   /* (clavier débranché) */
        g_hash_table_steal (devices, data);
        g_free (data);
        return G_SOURCE_REMOVE;
    }
    while ((n = read (fd, ev, sizeof ev)) > 0)
        for (size_t i = 0; i < n / sizeof ev[0]; i++)
            if (ev[i].type == EV_KEY && ev[i].value != 2)   /* (2 : la répétition) */
                for (int b = 0; b < KORIN_PADKEYS_NB; b++)
                    if (keys[b] && keys[b] == ev[i].code)
                        update (b, ev[i].value == 1);
    return G_SOURCE_CONTINUE;
}

/* les claviers : les touches A et Espace, et pas notre manette */
static void
scan (void)
{
    g_autoptr (GDir) d = g_dir_open ("/dev/input", 0, NULL);
    const char *n;

    while (d && (n = g_dir_read_name (d))) {
        if (!g_str_has_prefix (n, "event"))
            continue;
        g_autofree char *path = g_build_filename ("/dev/input", n, NULL);
        if (g_hash_table_contains (devices, path))
            continue;
        int fd = open (path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        guint64 kb[BITS (KEY_MAX)] = { 0 };
        char name[128] = "";
        if (fd < 0)
            continue;
        ioctl (fd, EVIOCGNAME (sizeof name - 1), name);
        if (ioctl (fd, EVIOCGBIT (EV_KEY, sizeof kb), kb) < 0 || !TEST (kb, KEY_A) || !TEST (kb, KEY_SPACE) ||
            !strcmp (name, KORIN_PADKEYS_NAME)) {
            close (fd);
            continue;
        }
        GIOChannel *ch = g_io_channel_unix_new (fd);
        g_io_channel_set_close_on_unref (ch, TRUE);
        char *key = g_strdup (path);
        guint id = g_io_add_watch (ch, G_IO_IN | G_IO_HUP | G_IO_ERR, on_key, key);
        g_io_channel_unref (ch);
        g_hash_table_insert (devices, key, GUINT_TO_POINTER (id));
    }
}

static void
load (void)
{
    g_autoptr (GKeyFile) kf = g_key_file_new ();
    g_autofree char *path = korin_padkeys_file ();
    gboolean ok = g_key_file_load_from_file (kf, path, G_KEY_FILE_NONE, NULL);
    gboolean enabled = !ok || !g_key_file_has_key (kf, "keyboard", "enabled", NULL) ||
                       g_key_file_get_boolean (kf, "keyboard", "enabled", NULL);

    for (int b = 0; b < KORIN_PADKEYS_NB; b++) {
        g_autofree char *v = ok ? g_key_file_get_string (kf, "keyboard", korin_padkeys_buttons[b], NULL) : NULL;
        update (b, FALSE);
        keys[b] = korin_padkeys_code (v ? g_strstrip (v) : korin_padkeys_defaults[b]);
    }
    if (enabled)
        pad_open ();
    else
        pad_close ();
}

static guint rescan_id;

static gboolean
rescan_cb (gpointer d)
{
    rescan_id = 0;
    scan ();
    return G_SOURCE_REMOVE;
}

static void
on_dir (GFileMonitor *m, GFile *f, GFile *o, GFileMonitorEvent ev, gpointer d)
{
    if (ev != G_FILE_MONITOR_EVENT_CREATED && ev != G_FILE_MONITOR_EVENT_DELETED)   /* (un changement de droits : rien) */
        return;
    if (!rescan_id)
        rescan_id = g_timeout_add (600, rescan_cb, NULL);
}

static void
on_conf (GFileMonitor *m, GFile *f, GFile *o, GFileMonitorEvent ev, gpointer d)
{
    if (ev == G_FILE_MONITOR_EVENT_CHANGES_DONE_HINT || ev == G_FILE_MONITOR_EVENT_CREATED ||
        ev == G_FILE_MONITOR_EVENT_DELETED)
        load ();
}

static void
source_remove (gpointer p)
{
    g_source_remove (GPOINTER_TO_UINT (p));
}

int
main (void)
{
    g_autoptr (GMainLoop) loop = g_main_loop_new (NULL, FALSE);
    g_autofree char *conf = korin_padkeys_file ();
    g_autoptr (GFile) cf = g_file_new_for_path (conf);
    g_autoptr (GFile) dir = g_file_new_for_path ("/dev/input");

    devices = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, source_remove);
    ensure_sdl_line ();
    load ();
    scan ();
    GFileMonitor *cm = g_file_monitor_file (cf, G_FILE_MONITOR_NONE, NULL, NULL);
    GFileMonitor *dm = g_file_monitor_directory (dir, G_FILE_MONITOR_NONE, NULL, NULL);
    if (cm)
        g_signal_connect (cm, "changed", G_CALLBACK (on_conf), NULL);
    if (dm)
        g_signal_connect (dm, "changed", G_CALLBACK (on_dir), NULL);
    g_main_loop_run (loop);
    pad_close ();
    return 0;
}
