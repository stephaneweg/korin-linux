/* libkorin-gamepad : voir korin-gamepad.h. */
#include "korin-gamepad.h"

#include <fcntl.h>
#include <gio/gio.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "korin-padkeys.h"

#define BITS(n) (((n) + 63) / 64)
#define TEST(a, b) (((a)[(b) / 64] >> ((b) % 64)) & 1)

const char *const korin_pad_sdl[KORIN_PAD_NB + 4] = {
    "dpup", "dpdown", "dpleft", "dpright", "a", "b", "x", "y", "leftshoulder", "rightshoulder", "lefttrigger",
    "righttrigger", "back", "start", "leftstick", "rightstick", "guide", "leftx", "lefty", "rightx", "righty",
};

/* ---- le fichier des modèles ---- */

char *
korin_pad_db_path (void)
{
    return g_build_filename (g_get_user_config_dir (), "korin", "gamecontrollerdb.txt", NULL);
}

/* (les octets 4 à 7 du GUID : un CRC du nom chez les SDL récents, ignoré à la comparaison) */
static gboolean
same_guid (const char *a, const char *b)
{
    return strlen (a) >= 32 && strlen (b) >= 32 && !strncmp (a, b, 4) && !strncmp (a + 8, b + 8, 24);
}

gboolean
korin_pad_db_save (KorinPad *p, GHashTable *map, GError **error)
{
    g_autofree char *path = korin_pad_db_path ();
    g_autofree char *dir = g_path_get_dirname (path);
    g_autofree char *data = NULL;
    GString *out = g_string_new (NULL);

    g_file_get_contents (path, &data, NULL, NULL);
    g_auto (GStrv) lines = g_strsplit (data ? data : "", "\n", -1);
    for (int i = 0; lines[i]; i++)
        if (*lines[i] && !same_guid (lines[i], p->guid))
            g_string_append_printf (out, "%s\n", lines[i]);
    if (map) {
        g_autofree char *name = g_strdelimit (g_strdup (p->name), ",", ' ');
        g_string_append_printf (out, "%s,%s,", p->guid, name);
        for (guint t = 0; t < G_N_ELEMENTS (korin_pad_sdl); t++) {
            const char *src = g_hash_table_lookup (map, korin_pad_sdl[t]);
            if (src)
                g_string_append_printf (out, "%s:%s,", korin_pad_sdl[t], src);
        }
        g_string_append (out, "platform:Linux,\n");
    }
    g_mkdir_with_parents (dir, 0755);
    gboolean ok = g_file_set_contents (path, out->str, -1, error);
    g_string_free (out, TRUE);
    return ok;
}

/* ---- la disposition habituelle des pilotes Linux (Documentation/input/gamepad.rst) ---- */

static void
put_key (KorinPad *p, const char *t, int code)
{
    if (code < KEY_MAX && p->key_index[code] >= 0)
        g_hash_table_insert (p->map, g_strdup (t), g_strdup_printf ("b%d", p->key_index[code]));
}

static void
put_axis (KorinPad *p, const char *t, int code)
{
    if (p->abs_index[code] >= 0)
        g_hash_table_insert (p->map, g_strdup (t), g_strdup_printf ("a%d", p->abs_index[code]));
}

static void
default_map (KorinPad *p)
{
    if (p->hat_index[0] >= 0) {
        int h = p->hat_index[0];
        g_hash_table_insert (p->map, g_strdup ("dpup"), g_strdup_printf ("h%d.1", h));
        g_hash_table_insert (p->map, g_strdup ("dpdown"), g_strdup_printf ("h%d.4", h));
        g_hash_table_insert (p->map, g_strdup ("dpleft"), g_strdup_printf ("h%d.8", h));
        g_hash_table_insert (p->map, g_strdup ("dpright"), g_strdup_printf ("h%d.2", h));
    } else {
        put_key (p, "dpup", BTN_DPAD_UP);
        put_key (p, "dpdown", BTN_DPAD_DOWN);
        put_key (p, "dpleft", BTN_DPAD_LEFT);
        put_key (p, "dpright", BTN_DPAD_RIGHT);
    }
    put_key (p, "a", BTN_SOUTH);
    put_key (p, "b", BTN_EAST);
    put_key (p, "x", BTN_WEST);
    put_key (p, "y", BTN_NORTH);
    put_key (p, "leftshoulder", BTN_TL);
    put_key (p, "rightshoulder", BTN_TR);
    if (p->abs_index[ABS_Z] >= 0 && p->abs_index[ABS_RZ] >= 0 && p->abs[ABS_Z].minimum >= 0) {
        put_axis (p, "lefttrigger", ABS_Z);
        put_axis (p, "righttrigger", ABS_RZ);
    } else {
        put_key (p, "lefttrigger", BTN_TL2);
        put_key (p, "righttrigger", BTN_TR2);
    }
    put_key (p, "back", BTN_SELECT);
    put_key (p, "start", BTN_START);
    put_key (p, "leftstick", BTN_THUMBL);
    put_key (p, "rightstick", BTN_THUMBR);
    put_key (p, "guide", BTN_MODE);
    put_axis (p, "leftx", ABS_X);
    put_axis (p, "lefty", ABS_Y);
    if (p->abs_index[ABS_RX] >= 0) {
        put_axis (p, "rightx", ABS_RX);
        put_axis (p, "righty", ABS_RY);
    }
}

void
korin_pad_load_map (KorinPad *p)
{
    g_autofree char *path = korin_pad_db_path ();
    g_autofree char *data = NULL;

    g_clear_pointer (&p->map, g_hash_table_unref);
    p->map = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
    p->saved = FALSE;
    if (g_file_get_contents (path, &data, NULL, NULL)) {
        g_auto (GStrv) lines = g_strsplit (data, "\n", -1);
        for (int i = 0; lines[i] && !p->saved; i++) {
            if (!same_guid (lines[i], p->guid))
                continue;
            g_auto (GStrv) f = g_strsplit (lines[i], ",", -1);
            for (int k = 2; f[0] && f[1] && f[k]; k++) {
                char *c = strchr (f[k], ':');
                if (c && strncmp (f[k], "platform", 8))
                    g_hash_table_insert (p->map, g_strndup (f[k], c - f[k]), g_strdup (c + 1));
            }
            p->saved = TRUE;
        }
    }
    if (!p->saved)
        default_map (p);
}

/* ---- une manette ---- */

void
korin_pad_close (KorinPad *p)
{
    if (p->fd > 0)
        close (p->fd);
    g_free (p->path);
    g_free (p->name);
    g_clear_pointer (&p->map, g_hash_table_unref);
    memset (p, 0, sizeof *p);
    p->fd = -1;
}

gboolean
korin_pad_open (KorinPad *p, const char *path)
{
    guint64 keys[BITS (KEY_MAX)] = { 0 }, abs[BITS (ABS_CNT)] = { 0 };
    struct input_id id;
    char name[128] = "";
    int fd = open (path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);

    if (fd < 0)
        return FALSE;
    if (ioctl (fd, EVIOCGBIT (EV_KEY, sizeof keys), keys) < 0 || (!TEST (keys, BTN_GAMEPAD) && !TEST (keys, BTN_JOYSTICK)) ||
        ioctl (fd, EVIOCGID, &id) < 0) {
        close (fd);
        return FALSE;
    }
    ioctl (fd, EVIOCGBIT (EV_ABS, sizeof abs), abs);
    ioctl (fd, EVIOCGNAME (sizeof name - 1), name);
    memset (p, 0, sizeof *p);
    p->fd = fd;
    p->path = g_strdup (path);
    p->name = g_strdup (*name ? name : "Manette");
    p->keyboard = !strcmp (name, KORIN_PADKEYS_NAME);
    unsigned char g[16] = { id.bustype & 0xff, id.bustype >> 8, 0, 0, id.vendor & 0xff, id.vendor >> 8, 0, 0,
                            id.product & 0xff, id.product >> 8, 0, 0, id.version & 0xff, id.version >> 8, 0, 0 };
    for (int i = 0; i < 16; i++)
        g_snprintf (p->guid + 2 * i, 3, "%02x", g[i]);

    /* les numéros de SDL (src/joystick/linux) : les boutons de BTN_JOYSTICK à KEY_MAX, puis de BTN_MISC ;
     * les axes hors chapeaux ; les chapeaux présents */
    for (int i = 0; i < KEY_MAX; i++)
        p->key_index[i] = -1;
    for (int i = BTN_JOYSTICK; i < KEY_MAX; i++)
        if (TEST (keys, i))
            p->key_index[i] = p->nbuttons++;
    for (int i = BTN_MISC; i < BTN_JOYSTICK; i++)
        if (TEST (keys, i))
            p->key_index[i] = p->nbuttons++;
    for (int i = 0; i < ABS_CNT; i++)
        p->abs_index[i] = -1;
    for (int i = 0; i < ABS_MAX; i++) {
        if (i == ABS_HAT0X) {
            i = ABS_HAT3Y;
            continue;
        }
        if (TEST (abs, i)) {
            ioctl (fd, EVIOCGABS (i), &p->abs[i]);
            p->rest[i] = p->abs[i].value;
            p->abs_index[i] = p->naxes++;
        }
    }
    int nh = 0;
    for (int h = 0; h < 4; h++) {
        p->hat_index[h] = -1;
        if (TEST (abs, ABS_HAT0X + 2 * h) || TEST (abs, ABS_HAT0Y + 2 * h))
            p->hat_index[h] = nh++;
    }
    korin_pad_load_map (p);
    return TRUE;
}

gboolean
korin_pad_feed (KorinPad *p, const struct input_event *e)
{
    if (e->type == EV_KEY && e->code >= BTN_MISC && e->code < KEY_MAX) {
        p->pressed[e->code - BTN_MISC] = e->value != 0;
        return TRUE;
    }
    if (e->type == EV_ABS && e->code < ABS_CNT) {
        p->abs[e->code].value = e->value;
        return TRUE;
    }
    return FALSE;
}

int
korin_pad_hat (KorinPad *p, int h)
{
    int x = p->abs[ABS_HAT0X + 2 * h].value, y = p->abs[ABS_HAT0Y + 2 * h].value;
    return (y < 0 ? 1 : 0) | (x > 0 ? 2 : 0) | (y > 0 ? 4 : 0) | (x < 0 ? 8 : 0);
}

double
korin_pad_axis (KorinPad *p, int code)
{
    struct input_absinfo *a = &p->abs[code];
    double span = a->value >= p->rest[code] ? a->maximum - p->rest[code] : p->rest[code] - a->minimum;
    return span > 0 ? (a->value - p->rest[code]) / span : 0;
}

static int
code_of_axis (KorinPad *p, int n)
{
    for (int i = 0; i < ABS_CNT; i++)
        if (p->abs_index[i] == n)
            return i;
    return -1;
}

/* -1..1 : la valeur d'une source d'axe (« a3 », « a4~ ») */
static double
source_axis (KorinPad *p, const char *src)
{
    int n, c;
    if (!src || sscanf (src, "a%d", &n) != 1 || (c = code_of_axis (p, n)) < 0)
        return 0;
    return strchr (src, '~') ? -korin_pad_axis (p, c) : korin_pad_axis (p, c);
}

gboolean
korin_pad_source_active (KorinPad *p, const char *src)
{
    int n, m;
    if (!src)
        return FALSE;
    if (sscanf (src, "b%d", &n) == 1) {
        for (int i = BTN_MISC; i < KEY_MAX; i++)
            if (p->key_index[i] == n)
                return p->pressed[i - BTN_MISC];
    } else if (sscanf (src, "h%d.%d", &n, &m) == 2) {
        for (int h = 0; h < 4; h++)
            if (p->hat_index[h] == n)
                return (korin_pad_hat (p, h) & m) != 0;
    } else {
        int sign = *src == '+' ? 1 : *src == '-' ? -1 : 0;
        double v = source_axis (p, src + (sign != 0));
        return sign ? v * sign > 0.5 : (v > 0.5 || v < -0.5);
    }
    return FALSE;
}

guint32
korin_pad_buttons (KorinPad *p)
{
    guint32 b = 0;

    for (int t = 0; t < KORIN_PAD_NB; t++)
        if (korin_pad_source_active (p, g_hash_table_lookup (p->map, korin_pad_sdl[t])))
            b |= 1u << t;
    /* le stick gauche pousse aussi la croix (les émulateurs n'ont que la croix) */
    double x = source_axis (p, g_hash_table_lookup (p->map, "leftx"));
    double y = source_axis (p, g_hash_table_lookup (p->map, "lefty"));
    b |= (y < -0.5 ? 1u : 0) | (y > 0.5 ? 2u : 0) | (x < -0.5 ? 4u : 0) | (x > 0.5 ? 8u : 0);
    return b;
}

/* ---- toutes les manettes : 0 le clavier, 1 à 3 les autres ---- */

static struct {
    KorinPad pads[KORIN_PAD_MAX];
    guint watch[KORIN_PAD_MAX];
    guint32 last[KORIN_PAD_MAX];
    gint16 axes[KORIN_PAD_MAX][4];
    KorinPadsFunc cb;
    gpointer data;
    GFileMonitor *dir_mon, *db_mon;
    guint scan_id;
} A;

static void pads_scan (void);

static gboolean
on_input (GIOChannel *ch, GIOCondition cond, gpointer data)
{
    int i = GPOINTER_TO_INT (data);
    KorinPad *p = &A.pads[i];
    struct input_event ev[32];
    ssize_t n;

    if (cond & (G_IO_HUP | G_IO_ERR)) {
        A.watch[i] = 0;
        korin_pad_close (p);
        if (A.last[i] && A.cb)
            A.cb (i, 0, A.data);
        A.last[i] = 0;
        memset (A.axes[i], 0, sizeof A.axes[i]);
        return G_SOURCE_REMOVE;
    }
    while ((n = read (p->fd, ev, sizeof ev)) > 0)
        for (size_t k = 0; k < n / sizeof ev[0]; k++)
            korin_pad_feed (p, &ev[k]);
    guint32 b = korin_pad_buttons (p);
    gint16 ax[4];
    korin_pads_axes (i, ax);
    if (b != A.last[i] || memcmp (ax, A.axes[i], sizeof ax)) {
        A.last[i] = b;
        memcpy (A.axes[i], ax, sizeof ax);
        if (A.cb)
            A.cb (i, b, A.data);
    }
    return G_SOURCE_CONTINUE;
}

static void
attach (int i, KorinPad *src)
{
    A.pads[i] = *src;
    GIOChannel *ch = g_io_channel_unix_new (A.pads[i].fd);
    A.watch[i] = g_io_add_watch (ch, G_IO_IN | G_IO_HUP | G_IO_ERR, on_input, GINT_TO_POINTER (i));
    g_io_channel_unref (ch);
}

static void
pads_scan (void)
{
    g_autoptr (GDir) d = g_dir_open ("/dev/input", 0, NULL);
    g_autoptr (GPtrArray) paths = g_ptr_array_new_with_free_func (g_free);
    const char *n;

    while (d && (n = g_dir_read_name (d)))
        if (g_str_has_prefix (n, "event"))
            g_ptr_array_add (paths, g_build_filename ("/dev/input", n, NULL));
    g_ptr_array_sort_values (paths, (GCompareFunc) g_strcmp0);
    for (guint k = 0; k < paths->len; k++) {
        gboolean known = FALSE;
        for (int i = 0; i < KORIN_PAD_MAX; i++)
            known |= A.pads[i].path && !strcmp (A.pads[i].path, paths->pdata[k]);
        KorinPad p;
        if (known || !korin_pad_open (&p, paths->pdata[k]))
            continue;
        int slot = -1;
        if (p.keyboard)
            slot = A.pads[0].path ? -1 : 0;
        else
            for (int i = 1; i < KORIN_PAD_MAX && slot < 0; i++)
                if (!A.pads[i].path)
                    slot = i;
        if (slot < 0)
            korin_pad_close (&p);
        else
            attach (slot, &p);
    }
}

static gboolean
scan_cb (gpointer d)
{
    A.scan_id = 0;
    pads_scan ();
    return G_SOURCE_REMOVE;
}

static void
on_dir (GFileMonitor *m, GFile *f, GFile *o, GFileMonitorEvent ev, gpointer d)
{
    if (ev != G_FILE_MONITOR_EVENT_CREATED && ev != G_FILE_MONITOR_EVENT_DELETED)   /* (un changement de droits : rien) */
        return;
    if (!A.scan_id)   /* (udev donne les droits un peu après l'apparition du fichier) */
        A.scan_id = g_timeout_add (600, scan_cb, NULL);
}

static void
on_db (GFileMonitor *m, GFile *f, GFile *o, GFileMonitorEvent ev, gpointer d)
{
    for (int i = 0; i < KORIN_PAD_MAX; i++)
        if (A.pads[i].path)
            korin_pad_load_map (&A.pads[i]);
}

/* les sticks d'une manette : lx, ly, rx, ry, de -1000 à 1000 (emu_pad_axes de Korin OS), par sa correspondance */
void
korin_pads_axes (int pad, gint16 out[4])
{
    static const char *const n[4] = { "leftx", "lefty", "rightx", "righty" };
    KorinPad *p = pad >= 0 && pad < KORIN_PAD_MAX ? &A.pads[pad] : NULL;

    for (int k = 0; k < 4; k++) {
        double v = p && p->path && p->map ? source_axis (p, g_hash_table_lookup (p->map, n[k])) : 0;
        out[k] = (gint16) (CLAMP (v, -1.0, 1.0) * 1000);
        if (out[k] > -80 && out[k] < 80)   /* (le jeu au repos) */
            out[k] = 0;
    }
}

void
korin_pads_start (KorinPadsFunc cb, gpointer data)
{
    g_autofree char *db = korin_pad_db_path ();
    g_autoptr (GFile) dbf = g_file_new_for_path (db);
    g_autoptr (GFile) dir = g_file_new_for_path ("/dev/input");

    A.cb = cb;
    A.data = data;
    for (int i = 0; i < KORIN_PAD_MAX; i++)
        if (!A.pads[i].path)
            A.pads[i].fd = -1;
    A.dir_mon = g_file_monitor_directory (dir, G_FILE_MONITOR_NONE, NULL, NULL);
    if (A.dir_mon)
        g_signal_connect (A.dir_mon, "changed", G_CALLBACK (on_dir), NULL);
    A.db_mon = g_file_monitor_file (dbf, G_FILE_MONITOR_NONE, NULL, NULL);
    if (A.db_mon)
        g_signal_connect (A.db_mon, "changed", G_CALLBACK (on_db), NULL);
    pads_scan ();
}

void
korin_pads_stop (void)
{
    for (int i = 0; i < KORIN_PAD_MAX; i++) {
        if (A.watch[i])
            g_source_remove (A.watch[i]);
        A.watch[i] = 0;
        if (A.pads[i].path)
            korin_pad_close (&A.pads[i]);
    }
    if (A.scan_id)
        g_source_remove (A.scan_id);
    A.scan_id = 0;
    g_clear_object (&A.dir_mon);
    g_clear_object (&A.db_mon);
    A.cb = NULL;
}
