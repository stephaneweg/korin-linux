/* La zone d'état de la barre (son, réseau, heure) et les réglages rapides : quick.c. */
#pragma once
#include <gtk/gtk.h>

/* Le bouton de la zone d'état, avec clock (l'étiquette de l'heure) à sa droite. Les actions
 * app.logout, app.reboot et app.poweroff doivent exister (le bouton Éteindre). */
GtkWidget *korin_quick_tray (GtkWidget *clock);
