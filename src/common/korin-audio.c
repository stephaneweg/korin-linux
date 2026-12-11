/* Le son par PipeWire : voir korin-audio.h. */
#include "korin-audio.h"

#include <gio/gio.h>
#include <json-glib/json-glib.h>
#include <math.h>
#include <string.h>

static char *
run (const char *const *argv)
{
    char *out = NULL;
    int status = 0;

    if (!g_spawn_sync (NULL, (char **) argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, &out,
                       NULL, &status, NULL) ||
        !g_spawn_check_wait_status (status, NULL)) {
        g_free (out);
        return NULL;
    }
    return out;
}

static void
sink_free (gpointer p)
{
    KorinSink *s = p;
    g_free (s->name);
    g_free (s->label);
    g_free (s);
}

static char *
metadata_name (JsonArray *md, const char *key)
{
    for (guint j = 0; j < json_array_get_length (md); j++) {
        JsonObject *e = json_array_get_object_element (md, j);
        if (g_strcmp0 (json_object_get_string_member_with_default (e, "key", ""), key))
            continue;
        JsonNode *v = json_object_get_member (e, "value");
        if (v && JSON_NODE_HOLDS_OBJECT (v))
            return g_strdup (json_object_get_string_member_with_default (json_node_get_object (v), "name", NULL));
    }
    return NULL;
}

GPtrArray *
korin_audio_sinks (char **configured, char **current)
{
    const char *argv[] = { "pw-dump", NULL };
    g_autofree char *out = run (argv);
    g_autoptr (JsonParser) p = json_parser_new ();

    if (configured)
        *configured = NULL;
    if (current)
        *current = NULL;
    if (!out || !json_parser_load_from_data (p, out, -1, NULL) || !JSON_NODE_HOLDS_ARRAY (json_parser_get_root (p)))
        return NULL;
    GPtrArray *sinks = g_ptr_array_new_with_free_func (sink_free);
    JsonArray *objs = json_node_get_array (json_parser_get_root (p));
    for (guint i = 0; i < json_array_get_length (objs); i++) {
        JsonObject *o = json_array_get_object_element (objs, i);
        const char *type = json_object_get_string_member_with_default (o, "type", "");
        if (g_str_has_suffix (type, ":Node") && json_object_has_member (o, "info")) {
            JsonObject *info = json_object_get_object_member (o, "info");
            JsonObject *props = info && json_object_has_member (info, "props") ? json_object_get_object_member (info, "props")
                                                                               : NULL;
            if (!props || g_strcmp0 (json_object_get_string_member_with_default (props, "media.class", ""), "Audio/Sink"))
                continue;
            KorinSink *s = g_new0 (KorinSink, 1);
            s->id = json_object_get_int_member (o, "id");
            s->name = g_strdup (json_object_get_string_member_with_default (props, "node.name", ""));
            s->label = g_strdup (json_object_get_string_member_with_default (
                props, "node.description", json_object_get_string_member_with_default (props, "node.nick", s->name)));
            g_ptr_array_add (sinks, s);
        } else if (g_str_has_suffix (type, ":Metadata") && json_object_has_member (o, "props") &&
                   !g_strcmp0 (json_object_get_string_member_with_default (json_object_get_object_member (o, "props"),
                                                                           "metadata.name", ""),
                               "default") &&
                   json_object_has_member (o, "metadata")) {
            JsonArray *md = json_object_get_array_member (o, "metadata");
            if (configured)
                *configured = metadata_name (md, "default.configured.audio.sink");
            if (current)
                *current = metadata_name (md, "default.audio.sink");
        }
    }
    return sinks;
}

int
korin_audio_volume (gboolean *muted)
{
    const char *argv[] = { "wpctl", "get-volume", "@DEFAULT_AUDIO_SINK@", NULL };
    g_autofree char *out = run (argv);
    const char *v = out ? strstr (out, "Volume:") : NULL;

    if (muted)
        *muted = out && strstr (out, "[MUTED]");
    return v ? (int) lround (g_ascii_strtod (v + 7, NULL) * 100) : -1;
}

static void
spawn (const char *const *argv)
{
    g_spawn_async (NULL, (char **) argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL,
                   NULL, NULL, NULL, NULL);
}

void
korin_audio_set_volume (int percent)
{
    g_autofree char *v = g_strdup_printf ("%d%%", CLAMP (percent, 0, 150));
    const char *argv[] = { "wpctl", "set-volume", "@DEFAULT_AUDIO_SINK@", v, NULL };
    spawn (argv);
}

void
korin_audio_set_mute (gboolean muted)
{
    const char *argv[] = { "wpctl", "set-mute", "@DEFAULT_AUDIO_SINK@", muted ? "1" : "0", NULL };
    spawn (argv);
}

gboolean
korin_audio_set_default (int id, GError **error)
{
    g_autofree char *num = g_strdup_printf ("%d", id);
    const char *set[] = { "wpctl", "set-default", num, NULL };
    const char *unset[] = { "pw-metadata", "-d", "0", "default.configured.audio.sink", NULL };
    int status = 0;

    if (!g_spawn_sync (NULL, (char **) (id < 0 ? unset : set), NULL,
                       G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, NULL,
                       NULL, &status, error))
        return FALSE;
    return g_spawn_check_wait_status (status, error);
}

/* ---- le suivi : pw-dump -m écrit du JSON à chaque changement ; on n'en lit que le rythme ---- */

typedef struct {
    void (*cb) (gpointer);
    gpointer data;
    guint id;
    char buf[4096];
} Watch;

static gboolean
fire (gpointer p)
{
    Watch *w = p;
    w->id = 0;
    w->cb (w->data);
    return G_SOURCE_REMOVE;
}

static void
on_read (GObject *src, GAsyncResult *res, gpointer p)
{
    Watch *w = p;
    gssize n = g_input_stream_read_finish (G_INPUT_STREAM (src), res, NULL);

    if (n <= 0)
        return;   /* (PipeWire arrêté : plus de suivi) */
    if (!w->id)
        w->id = g_timeout_add (150, fire, w);
    g_input_stream_read_async (G_INPUT_STREAM (src), w->buf, sizeof w->buf, G_PRIORITY_LOW, NULL, on_read, w);
}

void
korin_audio_watch (void (*cb) (gpointer), gpointer data)
{
    GSubprocess *p = g_subprocess_new (G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE, NULL,
                                       "pw-dump", "-m", "-N", NULL);
    if (!p)
        return;
    Watch *w = g_new0 (Watch, 1);
    w->cb = cb;
    w->data = data;
    g_input_stream_read_async (g_subprocess_get_stdout_pipe (p), w->buf, sizeof w->buf, G_PRIORITY_LOW, NULL, on_read, w);
}
