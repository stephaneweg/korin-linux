/*
 * emukit_kport.h -- EmuKit (src/kits/emukit/emukit.c) compile pour Linux, dans libkorin-emukit.so : a la place de
 * korin_kit.h et des relais des kits. Les appels systeme de Korin dont le kit se sert (horloge, sommeil, memoire,
 * fils, messages) et les fonctions d'AppKit (fichiers, chaines) sont refaits dans emukit_kport.cpp ; UIKit et AudioKit
 * sont ceux des ports (uikit_gtk.cpp, audiokit_fluid.cpp), lies dans la meme bibliotheque.
 *
 * Pas d'en-tete du systeme ici : emukit.c definit lui-meme O_READ, O_TRUNC... avec les valeurs de Korin.
 */
#ifndef EMUKIT_KPORT_H
#define EMUKIT_KPORT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* les appels systeme de Korin que fait le kit (numeros propres a cette couche) */
enum {
	SYS_EXIT = 1, SYS_LIB_OPEN, SYS_PRINT, SYS_SLEEP, SYS_YIELD, SYS_TIME_MS, SYS_VM_MAP,
	SYS_THREAD_CREATE_EX, SYS_THREAD_EXIT, SYS_THREAD_JOIN, SYS_VM_UNMAP,	/* (SYS_VM_UNMAP : GpuKit, gpukit_kport.h) */
};
long kport_emu_sys (long n, long a, long b, long c, long d, long e, long f);
#define korin_sys6(n, a, b, c, d, e, f) kport_emu_sys ((n), (long) (a), (long) (b), (long) (c), (long) (d), (long) (e), (long) (f))
#define korin_sys0(n) korin_sys6 ((n), 0, 0, 0, 0, 0, 0)
#define korin_sys1(n, a) korin_sys6 ((n), (a), 0, 0, 0, 0, 0)
#define korin_sys2(n, a, b) korin_sys6 ((n), (a), (b), 0, 0, 0, 0)
#define korin_sys3(n, a, b, c) korin_sys6 ((n), (a), (b), (c), 0, 0, 0)
#define korin_sys4(n, a, b, c, d) korin_sys6 ((n), (a), (b), (c), (d), 0, 0)

/* l'horloge du kit (em_now) : microsecondes, monotone */
uint64_t kport_emu_now (void);
/* ui_surface_pixels des ports (quatre valeurs : pixels, pas, largeur, hauteur) */
void kport_surface_pixels4 (long surf, long *out);

#define KIT_APPKIT_FUNCTIONS 0
#define KIT_UIKIT_FUNCTIONS 0
#define KIT_AUDIOKIT_FUNCTIONS 0

/* AppKit : les chemins de Korin (HOME:/roms...) traduits par korin_paths.cpp */
long f_open (long path, long flags);
long f_read (long fd, long buf, long n);
long f_write (long fd, long buf, long n);
long f_close (long fd);
long f_stat (long path, long out);
long f_mkdir (long path);
long f_kit_load (long name);
long str_cat (long d, long s);
long mem_move (long d, long s, long n);
long fmt_dec (long v, long buf);
size_t strlen (const char *s);

/* UIKit (uikit_gtk.cpp) et AudioKit (audiokit_fluid.cpp) */
long ui_init (long vars);
long ui_screen (long buf);
long ui_window_ex (long x, long y, long w, long h, long title, long flags);
long ui_window_use (long id);
long ui_window_close (long id);
long ui_close (void);
long ui_resize (long w, long h);
long ui_min_size (long w, long h);
long ui_maximize (void);
long ui_title (long t);
long ui_tokens (void);
long ui_on_resize (long fn, long ctx);
long ui_menu (long spec);
long ui_menu_state (long id, long st);
long ui_menu_key (long x);
long ui_message (long title, long text, long kind);
long ui_file_filter (long f);
long ui_file_open (long dir, long buf, long cap);
long ui_fill (long x, long y, long w, long h, long color);
long ui_update_all (void);
long ui_event (long ms);
long ui_w_event (long x);
long ui_pointer_lock (long on);
long ui_surface (long x, long y, long w, long h, long fmt);
long ui_surface_move (long s, long x, long y, long w, long h);
long ui_surface_free (long s);
long ui_surface_damage (long s, long x, long y, long w, long h);
long ak_open (long rate, long channels, long bits, long out);
long ak_write (long s, long buf, long n);
long ak_pending (long s);
long ak_latency (long s, long n);
long ak_close (long s);

#ifdef __cplusplus
}
#endif
#endif
