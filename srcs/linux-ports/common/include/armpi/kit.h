/*
 * armpi/kit.h (ports Linux) -- un kit de Korin ouvert par l'app elle-meme (src/lib/posix/include/armpi/kit.h sous
 * Korin) : sous Linux, chaque port donne les fonctions qu'il prend ainsi (gamelib/linux_main.cpp : f_spawn d'AppKit).
 */
#ifndef ARMPI_KIT_H
#define ARMPI_KIT_H

#ifdef __cplusplus
extern "C" {
#endif

/* le kit (son nom, la version qu'il faut au moins) -> une poignee, 0 : absent */
void *armpi_kit_open (const char *name, unsigned min_version);
/* la fonction de rang rank du kit -> 0 : pas dans ce port */
void *armpi_kit_fn (const void *kit, unsigned rank);

#ifdef __cplusplus
}
#endif
#endif
