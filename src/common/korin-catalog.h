/* Le catalogue des logiciels de Korin Linux (catalog.ini du dépôt korin-linux-packages,
 * copie dans l'image : /usr/share/korin/setup/packages.ini). Format :
 *
 *   [category:<id>]  name, description            une catégorie, dans l'ordre du fichier
 *   [<id>]           name, description, packages, default, category
 *
 * Lu par la Logithèque (korin-software). */
#pragma once

#include <glib.h>

typedef struct {
    char *id;
    char *name;
    char *description;
    GPtrArray *items; /* de KorinCatalogItem (à la catégorie) */
} KorinCatalogCategory;

typedef struct {
    char *id;
    char *name;
    char *description;
    char **packages; /* paquets Debian */
    gboolean preselected;
    KorinCatalogCategory *category;
} KorinCatalogItem;

typedef struct {
    GPtrArray *categories; /* de KorinCatalogCategory */
    GPtrArray *items;      /* de KorinCatalogItem */
} KorinCatalog;

/* NULL si le fichier est illisible ou ne propose rien. */
KorinCatalog *korin_catalog_load (const char *path, GError **error);
void korin_catalog_free (KorinCatalog *catalog);
G_DEFINE_AUTOPTR_CLEANUP_FUNC (KorinCatalog, korin_catalog_free)

/* Un nom de paquet Debian acceptable (rien qui puisse passer pour une option d'apt). */
gboolean korin_package_name_valid (const char *name);

/* L'adresse du catalogue en ligne et la copie de l'image. */
#define KORIN_CATALOG_URL "https://stephaneweg.github.io/korin-linux-packages/pi4/catalog.ini"
