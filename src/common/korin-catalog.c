/* Lecture du catalogue des logiciels (korin-catalog.h). */
#include <string.h>

#include "korin-catalog.h"

static void
category_free (gpointer p)
{
    KorinCatalogCategory *c = p;
    g_free (c->id);
    g_free (c->name);
    g_free (c->description);
    g_ptr_array_unref (c->items);
    g_free (c);
}

static void
item_free (gpointer p)
{
    KorinCatalogItem *i = p;
    g_free (i->id);
    g_free (i->name);
    g_free (i->description);
    g_strfreev (i->packages);
    g_free (i);
}

void
korin_catalog_free (KorinCatalog *catalog)
{
    if (!catalog)
        return;
    g_ptr_array_unref (catalog->items);
    g_ptr_array_unref (catalog->categories);
    g_free (catalog);
}

gboolean
korin_package_name_valid (const char *name)
{
    if (!name || (!g_ascii_islower (name[0]) && !g_ascii_isdigit (name[0])))
        return FALSE;
    for (const char *p = name; *p; p++)
        if (!g_ascii_islower (*p) && !g_ascii_isdigit (*p) && !strchr ("+.-", *p))
            return FALSE;
    return TRUE;
}

static KorinCatalogCategory *
category_new (KorinCatalog *cat, const char *id, const char *name, const char *desc)
{
    KorinCatalogCategory *c = g_new0 (KorinCatalogCategory, 1);
    c->id = g_strdup (id);
    c->name = g_strdup (name ? name : id);
    c->description = g_strdup (desc ? desc : "");
    c->items = g_ptr_array_new ();
    g_ptr_array_add (cat->categories, c);
    return c;
}

static KorinCatalogCategory *
category_find (KorinCatalog *cat, const char *id)
{
    for (guint i = 0; id && i < cat->categories->len; i++) {
        KorinCatalogCategory *c = g_ptr_array_index (cat->categories, i);
        if (!strcmp (c->id, id))
            return c;
    }
    return NULL;
}

KorinCatalog *
korin_catalog_load (const char *path, GError **error)
{
    g_autoptr (GKeyFile) kf = g_key_file_new ();

    if (!g_key_file_load_from_file (kf, path, G_KEY_FILE_NONE, error))
        return NULL;
    KorinCatalog *cat = g_new0 (KorinCatalog, 1);
    cat->categories = g_ptr_array_new_with_free_func (category_free);
    cat->items = g_ptr_array_new_with_free_func (item_free);

    g_auto (GStrv) groups = g_key_file_get_groups (kf, NULL);
    for (int i = 0; groups[i]; i++) {
        if (!g_str_has_prefix (groups[i], "category:"))
            continue;
        g_autofree char *name = g_key_file_get_string (kf, groups[i], "name", NULL);
        g_autofree char *desc = g_key_file_get_string (kf, groups[i], "description", NULL);
        category_new (cat, groups[i] + 9, name, desc);
    }
    for (int i = 0; groups[i]; i++) {
        if (g_str_has_prefix (groups[i], "category:"))
            continue;
        g_autofree char *name = g_key_file_get_string (kf, groups[i], "name", NULL);
        g_autofree char *pkgs = g_key_file_get_string (kf, groups[i], "packages", NULL);
        g_autofree char *catid = g_key_file_get_string (kf, groups[i], "category", NULL);
        if (!name || !pkgs)
            continue;
        g_auto (GStrv) parts = g_strsplit_set (g_strstrip (pkgs), " \t", -1);
        g_autoptr (GPtrArray) valid = g_ptr_array_new ();
        for (int j = 0; parts[j]; j++)
            if (korin_package_name_valid (parts[j]))
                g_ptr_array_add (valid, g_strdup (parts[j]));
        if (!valid->len)
            continue;
        g_ptr_array_add (valid, NULL);

        KorinCatalogItem *it = g_new0 (KorinCatalogItem, 1);
        it->id = g_strdup (groups[i]);
        it->name = g_steal_pointer (&name);
        it->description = g_key_file_get_string (kf, groups[i], "description", NULL);
        if (!it->description)
            it->description = g_strdup ("");
        it->packages = (char **) g_ptr_array_free (g_steal_pointer (&valid), FALSE);
        it->preselected = g_key_file_get_boolean (kf, groups[i], "default", NULL);
        it->category = category_find (cat, catid);
        if (!it->category)
            it->category = category_find (cat, "other");
        if (!it->category)
            it->category = category_new (cat, "other", "Autres", NULL);
        g_ptr_array_add (it->category->items, it);
        g_ptr_array_add (cat->items, it);
    }
    if (!cat->items->len) {
        g_set_error (error, G_FILE_ERROR, G_FILE_ERROR_INVAL, "%s ne propose aucun logiciel", path);
        korin_catalog_free (cat);
        return NULL;
    }
    return cat;
}
