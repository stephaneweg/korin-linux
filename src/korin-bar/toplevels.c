#include "toplevels.h"

#include <gdk/wayland/gdkwayland.h>
#include <gtk/gtk.h>
#include <string.h>

#include "wlr-foreign-toplevel-management-unstable-v1-client-protocol.h"

typedef struct {
    struct zwlr_foreign_toplevel_handle_v1 *handle;
    char *app_id, *title;
    gboolean activated;          /* état reçu, appliqué au « done » */
    gboolean pending_activated;
} Toplevel;

static struct zwlr_foreign_toplevel_manager_v1 *manager;
static GList *toplevels;         /* de Toplevel */
static Toplevel *active;
static KorinActiveChanged changed_cb;
static gpointer changed_data;

static void
notify (void)
{
    if (!changed_cb)
        return;
    if (active) {
        KorinActive a = { active->app_id, active->title };
        changed_cb (&a, changed_data);
    } else {
        changed_cb (NULL, changed_data);
    }
}

static void
on_title (void *data, struct zwlr_foreign_toplevel_handle_v1 *h, const char *title)
{
    Toplevel *t = data;
    g_free (t->title);
    t->title = g_strdup (title);
}

static void
on_app_id (void *data, struct zwlr_foreign_toplevel_handle_v1 *h, const char *app_id)
{
    Toplevel *t = data;
    g_free (t->app_id);
    t->app_id = g_strdup (app_id);
}

static void
on_output_enter (void *data, struct zwlr_foreign_toplevel_handle_v1 *h, struct wl_output *o)
{
}

static void
on_output_leave (void *data, struct zwlr_foreign_toplevel_handle_v1 *h, struct wl_output *o)
{
}

static void
on_state (void *data, struct zwlr_foreign_toplevel_handle_v1 *h, struct wl_array *state)
{
    Toplevel *t = data;
    uint32_t *s;

    t->pending_activated = FALSE;
    wl_array_for_each (s, state)
        if (*s == ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_ACTIVATED)
            t->pending_activated = TRUE;
}

static void
on_done (void *data, struct zwlr_foreign_toplevel_handle_v1 *h)
{
    Toplevel *t = data;

    t->activated = t->pending_activated;
    /* Une fenêtre activée devient l'active (et un nouveau titre se montre) ;
     * l'active qui perd l'activation laisse la barre sans application. */
    if (t->activated) {
        active = t;
        notify ();
    } else if (active == t) {
        active = NULL;
        notify ();
    }
}

static void
on_closed (void *data, struct zwlr_foreign_toplevel_handle_v1 *h)
{
    Toplevel *t = data;

    toplevels = g_list_remove (toplevels, t);
    if (active == t) {
        active = NULL;
        notify ();
    }
    zwlr_foreign_toplevel_handle_v1_destroy (t->handle);
    g_free (t->app_id);
    g_free (t->title);
    g_free (t);
}

static void
on_parent (void *data, struct zwlr_foreign_toplevel_handle_v1 *h,
           struct zwlr_foreign_toplevel_handle_v1 *parent)
{
}

static const struct zwlr_foreign_toplevel_handle_v1_listener handle_listener = {
    .title = on_title,
    .app_id = on_app_id,
    .output_enter = on_output_enter,
    .output_leave = on_output_leave,
    .state = on_state,
    .done = on_done,
    .closed = on_closed,
    .parent = on_parent,
};

static void
on_toplevel (void *data, struct zwlr_foreign_toplevel_manager_v1 *m,
             struct zwlr_foreign_toplevel_handle_v1 *handle)
{
    Toplevel *t = g_new0 (Toplevel, 1);

    t->handle = handle;
    toplevels = g_list_prepend (toplevels, t);
    zwlr_foreign_toplevel_handle_v1_add_listener (handle, &handle_listener, t);
}

static void
on_finished (void *data, struct zwlr_foreign_toplevel_manager_v1 *m)
{
    manager = NULL;
}

static const struct zwlr_foreign_toplevel_manager_v1_listener manager_listener = {
    .toplevel = on_toplevel,
    .finished = on_finished,
};

static void
on_global (void *data, struct wl_registry *reg, uint32_t name, const char *iface, uint32_t version)
{
    if (strcmp (iface, zwlr_foreign_toplevel_manager_v1_interface.name) == 0 && !manager) {
        manager = wl_registry_bind (reg, name, &zwlr_foreign_toplevel_manager_v1_interface,
                                    MIN (version, 3));
        zwlr_foreign_toplevel_manager_v1_add_listener (manager, &manager_listener, NULL);
    }
}

static void
on_global_remove (void *data, struct wl_registry *reg, uint32_t name)
{
}

static const struct wl_registry_listener registry_listener = {
    .global = on_global,
    .global_remove = on_global_remove,
};

gboolean
korin_toplevels_start (KorinActiveChanged cb, gpointer data)
{
    GdkDisplay *display = gdk_display_get_default ();
    struct wl_display *wl;
    struct wl_registry *reg;

    if (!GDK_IS_WAYLAND_DISPLAY (display))
        return FALSE;
    changed_cb = cb;
    changed_data = data;
    wl = gdk_wayland_display_get_wl_display (GDK_WAYLAND_DISPLAY (display));
    reg = wl_display_get_registry (wl);
    wl_registry_add_listener (reg, &registry_listener, NULL);
    wl_display_roundtrip (wl);
    return manager != NULL;
}
