/* Client de l'IPC de Wayfire (korin-wfipc.h). */
#include <gio/gio.h>
#include <gio/gunixsocketaddress.h>
#include <string.h>

#include "korin-wfipc.h"

struct KorinWfIpc {
    GSocketConnection *conn;
    GInputStream *in;
    GOutputStream *out;
    /* évènements */
    KorinWfEvent cb;
    gpointer cb_data;
    guint8 head[4];
    guint8 *body;
};

#define MAX_MESSAGE (16 * 1024 * 1024)

KorinWfIpc *
korin_wfipc_connect (GError **error)
{
    /* Un programme lancé par D-Bus ou depuis la Console n'a pas WAYFIRE_SOCKET :
     * Wayfire 0.9 le met dans /tmp/wayfire-$WAYLAND_DISPLAY.socket. */
    g_autofree char *guess = NULL;
    const char *path = g_getenv ("WAYFIRE_SOCKET");
    if (!path || !*path) {
        const char *disp = g_getenv ("WAYLAND_DISPLAY");
        guess = g_strdup_printf ("/tmp/wayfire-%s.socket", disp && *disp ? disp : "wayland-1");
        if (!g_file_test (guess, G_FILE_TEST_EXISTS)) {
            g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                         "WAYFIRE_SOCKET n'est pas défini et %s n'existe pas", guess);
            return NULL;
        }
        path = guess;
    }
    g_autoptr (GSocketClient) client = g_socket_client_new ();
    g_autoptr (GSocketAddress) addr = g_unix_socket_address_new (path);
    GSocketConnection *conn = g_socket_client_connect (client, G_SOCKET_CONNECTABLE (addr), NULL, error);
    if (!conn)
        return NULL;
    KorinWfIpc *ipc = g_new0 (KorinWfIpc, 1);
    ipc->conn = conn;
    ipc->in = g_io_stream_get_input_stream (G_IO_STREAM (conn));
    ipc->out = g_io_stream_get_output_stream (G_IO_STREAM (conn));
    return ipc;
}

void
korin_wfipc_close (KorinWfIpc *ipc)
{
    if (!ipc)
        return;
    g_io_stream_close (G_IO_STREAM (ipc->conn), NULL, NULL);
    g_object_unref (ipc->conn);
    g_free (ipc->body);
    g_free (ipc);
}

static gboolean
send_message (KorinWfIpc *ipc, const char *method, JsonNode *data, GError **error)
{
    g_autoptr (JsonBuilder) b = json_builder_new ();
    json_builder_begin_object (b);
    json_builder_set_member_name (b, "method");
    json_builder_add_string_value (b, method);
    json_builder_set_member_name (b, "data");
    if (data)
        json_builder_add_value (b, json_node_copy (data));
    else {
        json_builder_begin_object (b);
        json_builder_end_object (b);
    }
    json_builder_end_object (b);
    g_autoptr (JsonNode) root = json_builder_get_root (b);
    g_autofree char *text = json_to_string (root, FALSE);
    guint32 len = strlen (text);
    guint8 head[4] = { len & 0xff, (len >> 8) & 0xff, (len >> 16) & 0xff, (len >> 24) & 0xff };
    return g_output_stream_write_all (ipc->out, head, 4, NULL, NULL, error) &&
           g_output_stream_write_all (ipc->out, text, len, NULL, NULL, error);
}

static JsonNode *
parse_body (const guint8 *body, gsize len, GError **error)
{
    g_autoptr (JsonParser) p = json_parser_new ();
    if (!json_parser_load_from_data (p, (const char *) body, len, error))
        return NULL;
    return json_node_copy (json_parser_get_root (p));
}

JsonNode *
korin_wfipc_call (KorinWfIpc *ipc, const char *method, JsonNode *data, GError **error)
{
    guint8 head[4];

    if (!send_message (ipc, method, data, error))
        return NULL;
    if (!g_input_stream_read_all (ipc->in, head, 4, NULL, NULL, error))
        return NULL;
    guint32 len = head[0] | head[1] << 8 | head[2] << 16 | (guint32) head[3] << 24;
    if (len > MAX_MESSAGE) {
        g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "réponse trop longue");
        return NULL;
    }
    g_autofree guint8 *body = g_malloc (len + 1);
    if (!g_input_stream_read_all (ipc->in, body, len, NULL, NULL, error))
        return NULL;
    JsonNode *res = parse_body (body, len, error);
    if (res && JSON_NODE_HOLDS_OBJECT (res)) {
        JsonObject *o = json_node_get_object (res);
        if (json_object_has_member (o, "error")) {
            g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED, "%s : %s", method,
                         json_object_get_string_member_with_default (o, "error", "erreur"));
            json_node_unref (res);
            return NULL;
        }
    }
    return res;
}

gboolean
korin_wfipc_call_simple (KorinWfIpc *ipc, const char *method, const char *data_json)
{
    g_autoptr (GError) err = NULL;
    g_autoptr (JsonNode) data = data_json ? json_from_string (data_json, &err) : NULL;
    if (err) {
        g_warning ("%s : %s", method, err->message);
        return FALSE;
    }
    g_autoptr (JsonNode) res = korin_wfipc_call (ipc, method, data, &err);
    if (!res)
        g_warning ("%s", err ? err->message : method);
    return res != NULL;
}

/* ---- évènements ---- */

static void read_head (KorinWfIpc *ipc);

static void
on_body (GObject *src, GAsyncResult *res, gpointer data)
{
    KorinWfIpc *ipc = data;
    gsize n = 0;
    guint32 len = ipc->head[0] | ipc->head[1] << 8 | ipc->head[2] << 16 | (guint32) ipc->head[3] << 24;

    if (!g_input_stream_read_all_finish (G_INPUT_STREAM (src), res, &n, NULL) || n != len)
        return; /* Wayfire est parti */
    g_autoptr (JsonNode) node = parse_body (ipc->body, len, NULL);
    if (node && JSON_NODE_HOLDS_OBJECT (node) && json_object_has_member (json_node_get_object (node), "event"))
        ipc->cb (json_node_get_object (node), ipc->cb_data);
    read_head (ipc);
}

static void
on_head (GObject *src, GAsyncResult *res, gpointer data)
{
    KorinWfIpc *ipc = data;
    gsize n = 0;

    if (!g_input_stream_read_all_finish (G_INPUT_STREAM (src), res, &n, NULL) || n != 4)
        return;
    guint32 len = ipc->head[0] | ipc->head[1] << 8 | ipc->head[2] << 16 | (guint32) ipc->head[3] << 24;
    if (len > MAX_MESSAGE)
        return;
    g_free (ipc->body);
    ipc->body = g_malloc (len + 1);
    g_input_stream_read_all_async (ipc->in, ipc->body, len, G_PRIORITY_DEFAULT, NULL, on_body, ipc);
}

static void
read_head (KorinWfIpc *ipc)
{
    g_input_stream_read_all_async (ipc->in, ipc->head, 4, G_PRIORITY_DEFAULT, NULL, on_head, ipc);
}

KorinWfIpc *
korin_wfipc_watch (KorinWfEvent cb, gpointer data, GError **error)
{
    KorinWfIpc *ipc = korin_wfipc_connect (error);
    if (!ipc)
        return NULL;
    /* (la réponse à « watch » arrive avant les évènements ; elle n'a pas de membre « event ») */
    if (!send_message (ipc, "window-rules/events/watch", NULL, error)) {
        korin_wfipc_close (ipc);
        return NULL;
    }
    ipc->cb = cb;
    ipc->cb_data = data;
    read_head (ipc);
    return ipc;
}
