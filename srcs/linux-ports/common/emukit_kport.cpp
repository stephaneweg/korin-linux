//
// emukit_kport.cpp -- ce dont EmuKit (src/kits/emukit/emukit.c, compile avec -DKPORT_EMUKIT) a besoin sous Linux, en
// plus de UIKit et AudioKit des ports : les appels systeme de Korin (horloge, sommeil, memoire, fils), les fonctions
// d'AppKit (fichiers par les chemins de Korin, chaines), l'entree du kit (emukit_kit_open), et les manettes.
//
// Les manettes : comme sous Korin OS, des evenements WEV_PAD a la fenetre qui a le clavier (manette 0 : le clavier,
// 1 a 3 : les autres). Sous Korin Linux (KPORT_KORIN_GAMEPAD), libkorin-gamepad les lit avec les reglages de
// Reglages > Manette (le clavier est la manette virtuelle de korin-padkeys) ; ailleurs (Fedora), le clavier seul, avec
// les touches de depart de Korin (fleches, A B X Y L R, Retour arriere = Select, Entree = Start).
//
// Tout se passe sur le fil de la fenetre (la boucle de GLib que fait tourner ui_event), sauf l'horloge et les fils.
//
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <glib.h>

#include "korin_port.h"
#ifdef KPORT_KORIN_GAMEPAD
#include <korin-gamepad.h>
#endif

extern "C" {
// uikit_gtk.cpp
extern __thread long uikit__ret[4];
long ui_surface_pixels (long s);
long ui_tr (long s);
void kport_post_pad (long win, int pad, unsigned buttons, long axes);
extern void (*kport_focus_hook) (long win, int on);
extern void (*kport_key_hook) (int hid, int press);
}

// ---- les appels systeme de Korin (emukit_kport.h) ----------------------------------------------------------------

enum {
	SYS_EXIT = 1, SYS_LIB_OPEN, SYS_PRINT, SYS_SLEEP, SYS_YIELD, SYS_TIME_MS, SYS_VM_MAP,
	SYS_THREAD_CREATE_EX, SYS_THREAD_EXIT, SYS_THREAD_JOIN,
};

#define MAX_THREADS 16
static pthread_t s_threads[MAX_THREADS];
static bool s_used[MAX_THREADS];
struct ThreadStart { long entry, arg; char name[16]; };

static void *thread_main (void *p)
{
	ThreadStart st = *(ThreadStart *) p;
	delete (ThreadStart *) p;
	if (st.name[0]) pthread_setname_np (pthread_self (), st.name);
	((void (*) (long)) st.entry) (st.arg);		// (em_tramp : ne revient pas, SYS_THREAD_EXIT)
	return 0;
}

extern "C" uint64_t kport_emu_now (void)
{
	struct timespec t;
	clock_gettime (CLOCK_MONOTONIC, &t);
	return (uint64_t) t.tv_sec * 1000000u + (uint64_t) t.tv_nsec / 1000u;
}

extern "C" long kport_emu_sys (long n, long a, long b, long c, long d, long e, long f)
{
	(void) c; (void) d; (void) e;
	switch (n)
	{
	case SYS_EXIT: exit ((int) a);
	case SYS_LIB_OPEN: return 0;					// (les kits sont la, lies avec le kit)
	case SYS_PRINT: return write (2, (const void *) a, (size_t) b);
	case SYS_SLEEP: usleep ((useconds_t) a * 1000); return 0;
	case SYS_YIELD: sched_yield (); return 0;
	case SYS_TIME_MS: return (long) (kport_emu_now () / 1000);
	case SYS_VM_MAP:
	{
		void *p = mmap (0, (size_t) b, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		return p == MAP_FAILED ? -ENOMEM : (long) p;
	}
	case SYS_THREAD_CREATE_EX:
	{
		// fonction, argument (le sommet de pile d'em_tramp), pile, TLS, priorite, nom : la pile de Korin ne sert pas,
		// celle du fil fait 8 Mo comme elle (n64emu compile ses shaders sur ce fil)
		int i = 0;
		while (i < MAX_THREADS && s_used[i]) i++;
		if (i == MAX_THREADS) return -EAGAIN;
		ThreadStart *st = new ThreadStart { a, b, {0} };
		if (f) snprintf (st->name, sizeof st->name, "%s", (const char *) f);
		pthread_attr_t at;
		pthread_attr_init (&at);
		pthread_attr_setstacksize (&at, 8u << 20);
		int r = pthread_create (&s_threads[i], &at, thread_main, st);
		pthread_attr_destroy (&at);
		if (r) { delete st; return -r; }
		s_used[i] = true;
		return i;
	}
	case SYS_THREAD_EXIT: pthread_exit (0);
	case SYS_THREAD_JOIN:
		if (a < 0 || a >= MAX_THREADS || !s_used[a]) return -EINVAL;
		pthread_join (s_threads[a], 0);
		s_used[a] = false;
		return 0;
	}
	return -ENOSYS;
}

extern "C" void kport_surface_pixels4 (long surf, long *out)
{
	ui_surface_pixels (surf);
	for (int i = 0; i < 4; i++) out[i] = uikit__ret[i];
}

// ---- AppKit : fichiers (chemins de Korin) et chaines ------------------------------------------------------------

extern "C" long f_open (long path, long flags)
{
	char buf[PATH_MAX];
	int fl = (flags & 2) ? ((flags & 1) ? O_RDWR : O_WRONLY) : O_RDONLY;
	if (flags & 4) fl |= O_CREAT;
	if (flags & 8) fl |= O_TRUNC;
	int fd = open (kport_path ((const char *) path, buf, sizeof buf), fl | O_CLOEXEC, 0644);
	return fd < 0 ? -errno : fd;
}
extern "C" long f_read (long fd, long buf, long n) { ssize_t r = read ((int) fd, (void *) buf, (size_t) n); return r < 0 ? -errno : r; }
extern "C" long f_write (long fd, long buf, long n) { ssize_t r = write ((int) fd, (const void *) buf, (size_t) n); return r < 0 ? -errno : r; }
extern "C" long f_close (long fd) { return close ((int) fd) < 0 ? -errno : 0; }
extern "C" long f_stat (long path, long out)
{
	char buf[PATH_MAX];
	struct stat st;
	if (stat (kport_path ((const char *) path, buf, sizeof buf), &st) < 0) return -errno;
	((long *) out)[0] = (long) st.st_size;
	((long *) out)[1] = S_ISDIR (st.st_mode) ? 0x10 : 0;		// (ATTR_DIR de Korin)
	return 0;
}
extern "C" long f_mkdir (long path)
{
	char buf[PATH_MAX];
	return mkdir (kport_path ((const char *) path, buf, sizeof buf), 0755) < 0 ? -errno : 0;
}
extern "C" long f_kit_load (long) { return 0; }
// destination, source -> sur le 0 final (une copie, comme str_cat d'AppKit)
extern "C" long str_cat (long d, long s)
{
	char *p = (char *) d;
	const char *q = (const char *) s;
	while ((*p = *q++)) p++;
	return (long) p;
}
extern "C" long mem_move (long d, long s, long n) { memmove ((void *) d, (const void *) s, (size_t) n); return d; }
// valeur, tampon -> apres le dernier chiffre
extern "C" long fmt_dec (long v, long buf)
{
	int n = sprintf ((char *) buf, "%ld", v);
	return buf + n;
}

// lang_tr d'AppKit (rang 42) : les apps de Korin le prennent par __armpi_appkit (les mots de lang/fr.txt)
static const char *lang_tr (const char *s) { return (const char *) ui_tr ((long) s); }
extern "C" void *__armpi_appkit (unsigned rank) { return rank == 42 ? (void *) lang_tr : 0; }

// ---- les manettes -------------------------------------------------------------------------------------------------

static long s_win;			// la fenetre qui a le clavier (0 : aucune des notres)
static unsigned s_btn[4];
static long s_axes[4];

static int s_trace = -1;		// KORIN_EMU_TRACE=1 : chaque etat de manette, sur la sortie d'erreur

static void post (int pad)
{
	if (s_trace < 0) s_trace = getenv ("KORIN_EMU_TRACE") != 0;
	if (s_trace) fprintf (stderr, "emukit : manette %d %05x%s\n", pad, s_btn[pad], s_win ? "" : " (pas au clavier : gardee)");
	if (s_win) kport_post_pad (s_win, pad, s_btn[pad], s_axes[pad]);
}

// une fenetre de l'emulateur prend ou perd le clavier : ce qui est tenu lui revient (Elegant fait de meme)
static void on_focus (long win, int on)
{
	if (on) s_win = win;
	else if (s_win == win) s_win = 0;
	if (on)
		for (int i = 0; i < 4; i++)
			if (s_btn[i] || s_axes[i]) post (i);
}

#ifdef KPORT_KORIN_GAMEPAD
static void on_pads (int pad, guint32 buttons, gpointer)
{
	if (pad < 0 || pad >= 4) return;
	gint16 ax[4];
	korin_pads_axes (pad, ax);
	s_btn[pad] = buttons;
	memcpy (&s_axes[pad], ax, 8);
	post (pad);
}
#else
// le clavier en manette 0 : codes HID des touches de depart de Korin (/etc/gamepad.ini [keyboard])
static void on_key (int hid, int press)
{
	static const struct { int hid; unsigned bit; } K[] = {
		{ 0x52, 1u << 0 }, { 0x51, 1u << 1 }, { 0x50, 1u << 2 }, { 0x4F, 1u << 3 },		// fleches
		{ 0x04, 1u << 4 }, { 0x05, 1u << 5 }, { 0x1B, 1u << 6 }, { 0x1C, 1u << 7 },		// a b x y
		{ 0x0F, 1u << 8 }, { 0x15, 1u << 9 }, { 0x2A, 1u << 12 }, { 0x28, 1u << 13 },	// l r Retour arriere Entree
	};
	for (auto &k : K)
		if (k.hid == hid)
		{
			unsigned b = press ? s_btn[0] | k.bit : s_btn[0] & ~k.bit;
			if (b != s_btn[0]) { s_btn[0] = b; post (0); }
		}
}
#endif

// ---- l'entree du kit ----------------------------------------------------------------------------------------------

extern "C" int emukit_kit_open (void)
{
	char exe[PATH_MAX];
	ssize_t n = readlink ("/proc/self/exe", exe, sizeof exe - 1);
	exe[n > 0 ? n : 0] = 0;
	const char *name = strrchr (exe, '/');
	kport_setup (name ? name + 1 : "emu", exe);
	// (le nom du programme : l'app-id Wayland, que la barre de Korin Linux relie a l'entree .desktop et a ses menus)
	g_set_prgname (kport_app ());
	kport_focus_hook = on_focus;
#ifdef KPORT_KORIN_GAMEPAD
	korin_pads_start (on_pads, 0);
#else
	kport_key_hook = on_key;
#endif
	return 1;
}
