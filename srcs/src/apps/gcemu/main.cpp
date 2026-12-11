//
// gcemu -- l'emulateur GameCube (docs/EMULATEURS.md) : le coeur d'Onyx (gc/), son recompilateur PowerPC vers A64 compris,
// sur EmuKit, le GX sur OpenGL ES 3.0 par Mesa (gxes.h).
//     gcemu [--full] [--interp] [--nogl] [--gldry] [--log fichier] disque.iso | .gcm | .rvz | .wia | programme.dol
// Quatre threads : la machine (EmuKit), le GX (la FIFO, l'enregistreur), le GL (le contexte y vit : il joue les
// images finies dans la surface de la fenetre), la fenetre (EmuKit : evenements, menus ; elle ne fait jamais de GL,
// pour ne jamais se figer si le GPU ou un autre thread se bloque). Sans GPU : le GX sur la machine, les images
// dessinees par soft.cpp.
//   La trace (--trace, ou le fichier /etc/gcemu-trace) : une ligne par seconde au journal et dans
//   HOME:/gamelib/gc/gcemu-trace.txt, l'etat de chaque thread (voir trace_thread).
//   Le disque reste sur la carte (emu_rom_by_path) : 1,4 Go, lus a la demande par le thread de la machine ; un RVZ ou
//   un WIA de Dolphin (rvz.cpp) est decompresse par groupes a la demande.
//   La carte memoire en A (le fichier de Dolphin et d'Onyx) et le cache des shaders vont dans HOME:/gamelib/gc :
//   rien n'est jamais ecrit a cote du disque, SD1 est intouchable. Un <disque>.sav n'y est que lu, la premiere fois.
//
#include <new>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <sched.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <armgl.h>
#include <armpi/syscall.h>
#include "gc/gc.h"
#include "gxes.h"
#include "soft.h"
#include "rvz.h"
// (les boutons de la console sous d'autres noms : emukit.h fait des PAD_* des macros)
enum
{
	GB_LEFT = gc::Machine::PAD_LEFT, GB_RIGHT = gc::Machine::PAD_RIGHT, GB_DOWN = gc::Machine::PAD_DOWN, GB_UP = gc::Machine::PAD_UP,
	GB_Z = gc::Machine::PAD_Z, GB_R = gc::Machine::PAD_R, GB_L = gc::Machine::PAD_L, GB_A = gc::Machine::PAD_A, GB_B = gc::Machine::PAD_B,
	GB_X = gc::Machine::PAD_X, GB_Y = gc::Machine::PAD_Y, GB_START = gc::Machine::PAD_START
};
#include <emukit.h>

enum { SND_RATE = 44100, FIELDS_STALE = 30 };
static gc::Machine *g_m;
static gxes::Rec g_rec;
static gxes::Player g_pl;
static FILE *g_disc;
static Rvz *g_rvz;					// (un RVZ / WIA : g_disc est alors a lui)
static unsigned char *g_card; static unsigned g_cardSize = gc::Machine::CARD_SIZE;
static bool g_wantJit = true, g_noGl, g_dry;
static gc::Jit *g_jit;
static const char *g_log;
// GL
static void *g_ctx, *g_off, *g_surf; static long g_win; static int g_vx, g_vy, g_vw, g_vh;
static volatile int g_glOn;				// le GX va vers le GPU
static volatile int g_fbNew;				// une image du VI a montrer (le jeu ecrit lui-meme son XFB)
static gc::u32 g_seenWr; static int g_age = 1000;
// <disque>.gxs : les configurations du TEV deja vues, compilees au debut de la partie suivante
enum { GXS_MAGIC = 0x31535847 };
static char g_gxs[544], g_sav[544]; static int g_gxsDone, g_gxsPre, g_gxsCount; static volatile int g_shaderOnly;
static volatile int g_gxStop, g_glStop;
// la zone de l'image, donnee par la fenetre au thread du GL (g_zSeq impair : en cours d'ecriture)
static volatile long g_zWin; static volatile int g_zx, g_zy, g_zw, g_zh; static volatile unsigned g_zSeq;
static volatile long g_shown;				// images montrees par le GL, prises par la fenetre
// la trace : un compteur par thread (un compteur qui ne bouge plus : le thread est bloque), son etat
static bool g_trace;
static volatile unsigned g_machSeq, g_gxSeq, g_glSeq, g_winSeq;
static volatile int g_inFrame;				// la machine est dans runFrame
static volatile long g_glFrames;
static int g_glMode;					// ARMGL_GPU, ARMGL_DRY, ARMGL_SOFT (3 : Korin PC sans GPU Intel)
static void trace_thread (long);
static void trace_put (const char *line);

#if defined(__x86_64__)
static inline void relax () { for (int i = 0; i < 64; i++) __asm__ volatile ("pause"); }
#else
static inline void relax () { for (int i = 0; i < 64; i++) __asm__ volatile ("yield"); }
#endif

// la mémoire du code du JIT. Sur le PC, W^X (28/11/2026) : écrite, jamais exécutable en même temps ; le JIT x86-64 la
// passe en écriture le temps d'écrire un bloc ou un lien, puis en exécution (code_protect). Le JIT AArch64 du Pi
// écrit encore dans un tampon RWX
#if defined(__x86_64__)
static void *code_alloc (unsigned n)
{
	void *p = mmap (0, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	return p == MAP_FAILED ? 0 : p;
}
static bool code_protect (void *p, gc::u32 n, bool writable)
{
	uintptr_t a = (uintptr_t) p & ~(uintptr_t) 4095, e = ((uintptr_t) p + n + 4095) & ~(uintptr_t) 4095;
	return mprotect ((void *) a, e - a, writable ? PROT_READ | PROT_WRITE : PROT_READ | PROT_EXEC) == 0;
}
#else
static void *code_alloc (unsigned n)
{
	void *p = mmap (0, n, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	return p == MAP_FAILED ? 0 : p;
}
#endif
static bool disc_read (void *, gc::u32 off, gc::u32 len, gc::u8 *dst)
{
	return !fseeko (g_disc, off, SEEK_SET) && fread (dst, 1, len, g_disc) == len;
}
static bool rvz_disc_read (void *, gc::u32 off, gc::u32 len, gc::u8 *dst)
{
	return rvz_read (g_rvz, off, len, dst);
}
static bool ends (const char *s, const char *e)
{
	size_t a = strlen (s), b = strlen (e);
	if (a < b) return false;
	for (size_t i = 0; i < b; i++) { char c = s[a - b + i]; if (c >= 'A' && c <= 'Z') c = (char) (c + 32); if (c != e[i]) return false; }
	return true;
}

// le thread du GX : la FIFO a mesure que la machine l'ecrit
static void gx_thread (long)
{
	unsigned idle = 0;
	while (!g_gxStop)
	{
		if (__atomic_load_n (&g_m->gxAsync, __ATOMIC_ACQUIRE) && g_m->gxStep ()) { idle = 0; g_gxSeq = g_gxSeq + 1; continue; }
		if (++idle < 256) relax ();
		else if (idle < 4096) sched_yield ();
		else { struct timespec t = { 0, 1000000 }; nanosleep (&t, 0); }
	}
}

static long load (void *, const unsigned char *, long n)
{
	const char *path = (const char *) emu_rom_path ();
	if (g_rvz) { rvz_close (g_rvz); g_rvz = 0; g_disc = 0; }
	if (g_disc) { fclose (g_disc); g_disc = 0; }
	FILE *f = fopen (path, "rb");
	if (!f) return 0;
	if (!g_card) { g_card = new unsigned char[g_cardSize]; memset (g_card, 0xFF, g_cardSize); }
	g_m->cardInsert (0, g_card, g_cardSize);
	g_m->setAudioRate (SND_RATE);
	bool ok;
	if (ends (path, ".dol"))
	{
		unsigned char *d = new (std::nothrow) unsigned char[n + 1];
		ok = d && fread (d, 1, (size_t) n, f) == (size_t) n && g_m->loadDol (d, (unsigned) n);
		delete [] d;
		fclose (f);
	}
	else
	{
		unsigned char h[4] = { 0, 0, 0, 0 };
		if (fread (h, 1, 4, f) == 4 && rvz_is (h))	// RVZ, WIA : par groupes, a la demande
		{
			const char *err = 0;
			g_rvz = rvz_open (f, &err);
			ok = g_rvz && rvz_disc_size (g_rvz) <= 0xFFFFFFFFu;
			if (ok)
			{
				g_disc = f;
				g_m->discRead = rvz_disc_read;
				ok = g_m->loadDiscImage ((unsigned) rvz_disc_size (g_rvz));
			}
			else
			{
				fprintf (stderr, "gcemu : %s : %s\n", path, err ? err : "?");
				if (!g_rvz) fclose (f);
			}
		}
		else
		{
			g_disc = f;
			g_m->discRead = disc_read;
			ok = g_m->loadDiscImage ((unsigned) n);
		}
	}
	if (!ok) return 0;
	// nos fichiers, sur SD0 : par le nom du disque
	const char *base = path;
	for (const char *q = path; *q; q++) if (*q == '/' || *q == ':') base = q + 1;
	mkdir ("HOME:/gamelib", 0777);
	mkdir ("HOME:/gamelib/gc", 0777);
	snprintf (g_gxs, sizeof g_gxs, "HOME:/gamelib/gc/%s", base);
	char *dot = strrchr (g_gxs, '.');
	if (dot) *dot = 0;
	strcpy (g_sav, g_gxs);
	strcat (g_gxs, ".gxs"); strcat (g_sav, ".sav");
	// la carte : la notre, sinon celle d'a cote du disque, seulement lue
	FILE *cf = fopen (g_sav, "rb");
	if (!cf)
	{
		static char side[544];
		strncpy (side, path, sizeof side - 5);
		char *e = strrchr (side, '.');
		strcpy (e ? e : side + strlen (side), ".sav");
		cf = fopen (side, "rb");
	}
	if (cf) { size_t got = fread (g_card, 1, g_cardSize, cf); fclose (cf); if (got != g_cardSize) memset (g_card, 0xFF, g_cardSize); }
	if (g_glOn && !g_m->gpu)
	{
		FILE *c = fopen (g_gxs, "rb");
		unsigned h[2];
		if (c && fread (h, 4, 2, c) == 2 && h[0] == GXS_MAGIC && h[1] == sizeof (gxes::TevCfg))
		{
			static gxes::TevCfg t;
			while (fread (&t, sizeof t, 1, c) == 1 && g_rec.addCfg (t) >= 0) g_gxsCount++;
		}
		if (c) fclose (c);
		g_gxsDone = g_gxsCount;
	}
	gc::codeAlloc = code_alloc;
#if defined(__x86_64__)
	gc::codeProtect = code_protect;
#endif
	if (g_m->jitEnable ()) g_jit = g_m->jit;
	if (!g_wantJit) g_m->jit = 0;
	static bool traced;
	if (g_trace && !traced) { traced = true; emu_thread ((long) trace_thread, 0, 0x40000, (long) "gc-trace"); }
	return 1;
}

static void frame (void *, unsigned *px, long pitch, long pad, long)
{
	// le GX : sur son thread pour le GPU, ici pour le repli
	bool gl = g_glOn != 0;
	if ((g_m->gpu != 0) != gl)
	{
		g_m->gxSync ();
		g_m->gpu = gl ? (gc::GxGpu *) &g_rec : 0; g_m->gxsDirty = true;
		g_m->gxDoneW = g_m->piFifoWptr & 0x03FFFFFF;
		__atomic_store_n (&g_m->gxAsync, gl, __ATOMIC_RELEASE);
	}
	gc::u32 b = 0;
	if (pad & PAD_A) b |= GB_A;
	if (pad & PAD_X) b |= GB_B;
	if (pad & PAD_B) b |= GB_X;
	if (pad & PAD_Y) b |= GB_Y;
	if (pad & (PAD_L | PAD_R)) b |= GB_Z;
	if (pad & PAD_START) b |= GB_START;
	if (pad & PAD_UP) b |= GB_UP;
	if (pad & PAD_DOWN) b |= GB_DOWN;
	if (pad & PAD_LEFT) b |= GB_LEFT;
	if (pad & PAD_RIGHT) b |= GB_RIGHT;
	int l = 0, r = 0;
	if (pad & PAD_L2) { b |= GB_L; l = 255; }
	if (pad & PAD_R2) { b |= GB_R; r = 255; }
	short ax[4] = { 0, 0, 0, 0 };
	emu_pad_axes (0, (long) ax);
	int x = ax[0] / 10, y = -ax[1] / 10, cx = ax[2] / 10, cy = -ax[3] / 10;
	if (!x && !y)					// (le clavier et la croix : le stick aussi, comme Onyx)
	{
		if (pad & PAD_LEFT) x = -100; else if (pad & PAD_RIGHT) x = 100;
		if (pad & PAD_UP) y = 100; else if (pad & PAD_DOWN) y = -100;
	}
	g_m->setPad (0, b, x, y, cx, cy, l, r);
	g_inFrame = 1;
	g_m->runFrame ();
	g_inFrame = 0;
	g_machSeq = g_machSeq + 1;
	if (gl)
	{
		gc::u32 w = g_rec.wr;
		if (w != g_seenWr) { g_seenWr = w; g_age = 0; } else if (g_age < 1000) g_age++;
		if (g_age >= FIELDS_STALE) g_fbNew = 1;
		emu_frame_same ();
		return;
	}
	if (g_m->gfxReady >= 0 && g_m->xfbIsCopy ())
	{
		const gc::GFrame &F = g_m->gfxFrame[g_m->gfxReady];
		softFrame (*g_m, F, (gc::u32 *) px, 640, 480, pitch);
		emu_frame_size (640, 480);
		return;
	}
	int w = g_m->fbW, h = g_m->fbH;
	if (w > gc::Machine::FB_MAX_W) w = gc::Machine::FB_MAX_W;
	if (h > gc::Machine::FB_MAX_H) h = gc::Machine::FB_MAX_H;
	for (int yy = 0; yy < h; yy++) memcpy ((char *) px + yy * pitch, g_m->fb + yy * w, (size_t) w * 4);
	emu_frame_size (w, h);
}

static long audio (void *, short *lr, long n) { return g_m->audioRead (lr, (int) n); }
static void card_write ()
{
	if (!g_m->card[0].dirty || !g_sav[0]) return;
	g_m->card[0].dirty = false;
	FILE *f = fopen (g_sav, "wb");
	if (!f) return;
	fwrite (g_card, 1, g_cardSize, f);
	fclose (f);
}
// (pas EMD_SAVE : EmuKit ecrit a cote de la ROM)
static void save_thread (long)
{
	for (;;)
	{
		struct timespec t = { 3, 0 };
		nanosleep (&t, 0);
		card_write ();
	}
}
static void reset (void *)
{
	g_m->reset ();
	g_m->jit = g_wantJit ? g_jit : 0;
	g_m->jitFlush = true;
	g_rec.flushPlan ();
}
static void cmd (void *, long id)
{
	if (id == 100) { g_wantJit = !g_wantJit; g_m->jit = g_wantJit ? g_jit : 0; g_m->jitFlush = true; }
}

// ---- le GL : son propre thread -----------------------------------------------------------------------------------
// La fenetre (EmuKit) ne fait que donner la zone de l'image et prendre le nombre d'images montrees : un GPU qui ne
// repond plus, une attente du GX ou de la machine ne figent que l'image, jamais la fenetre (deplacer, fermer, menus).
static void present (void *)
{
	g_pl.mark ("present");
	armgl_swap (g_surf);
}

// (le thread de la fenetre, a chaque tour d'EmuKit) la zone ; -> images montrees depuis le tour d'avant
static long gl_hook (void *, long win, long x, long y, long w, long h)
{
	g_winSeq = g_winSeq + 1;
	if (win != g_zWin || x != g_zx || y != g_zy || w != g_zw || h != g_zh)
	{
		g_zSeq = g_zSeq + 1;			// (impair : en cours)
		__sync_synchronize ();
		g_zWin = win; g_zx = (int) x; g_zy = (int) y; g_zw = (int) w; g_zh = (int) h;
		__sync_synchronize ();
		g_zSeq = g_zSeq + 1;
	}
	return __atomic_exchange_n (&g_shown, 0L, __ATOMIC_ACQ_REL);
}

// les configurations neuves : au bout de <disque>.gxs, des qu'elles sont compilees
static void gxs_append ()
{
	while (g_gxsDone < g_rec.nProg)
	{
		gxes::Prog &p = g_rec.prog[g_gxsDone];
		if (!p.program) break;
		if (p.program != ~0u)
		{
			FILE *c = fopen (g_gxs, g_gxsDone ? "ab" : "wb");
			if (c)
			{
				unsigned h[2] = { GXS_MAGIC, sizeof (gxes::TevCfg) };
				if (!g_gxsDone) fwrite (h, 4, 2, c);
				fwrite (&p.cfg, sizeof p.cfg, 1, c);
				fclose (c);
			}
		}
		g_gxsDone++;
	}
}

static void gl_log ()
{
	static long lastLog = -1;
	if (!g_log || (long) (g_pl.st.frames / 300) == lastLog) return;
	lastLog = g_pl.st.frames / 300;
	FILE *f = fopen (g_log, "a");
	if (!f) return;
	const gxes::Player::Stats &s = g_pl.st;
	fprintf (f, "images %u sautees %u lots %u programmes %d compiles %u repli %u refuses %u compile %llu ms (max %llu) copies %u textures %u, rec %llu sommets, %u laisses\n",
		 s.frames, s.skipped, s.batches, g_rec.nProg, s.compiled, s.fallback, s.failed, (unsigned long long) s.compileUs / 1000, (unsigned long long) s.maxCompileUs / 1000,
		 s.copies, s.uploads, (unsigned long long) g_rec.drawVerts, g_rec.skipped + g_rec.dropped);
	fclose (f);
}

static void gl_thread (long)
{
	g_pl.mark ("current");
	armgl_make_current (g_ctx, g_off);
	unsigned seen = 0;
	while (!g_glStop)
	{
		g_glSeq = g_glSeq + 1;
		unsigned s = g_zSeq;
		if (s != seen && !(s & 1))
		{
			__sync_synchronize ();
			long win = g_zWin; int x = g_zx, y = g_zy, w = g_zw, h = g_zh;
			__sync_synchronize ();
			if (g_zSeq == s)
			{
				seen = s;
				g_pl.mark ("window");
				armgl_make_current (g_ctx, g_off);
				if (g_surf) { armgl_window_free (g_surf); g_surf = 0; }
				g_win = win; g_vx = x; g_vy = y; g_vw = w; g_vh = h;
				if (w > 0 && h > 0) g_surf = armgl_window (win, x, y, w, h);
				if (g_surf) armgl_make_current (g_ctx, g_surf);
				else fprintf (stderr, "gcemu : pas de surface GPU %dx%d\n", w, h);
			}
		}
		if (!g_surf) { g_pl.mark ("idle"); struct timespec t = { 0, 2000000 }; nanosleep (&t, 0); continue; }
		// le cache : quelques programmes par tour, avant qu'un jeu ne les demande
		for (int k = 0; k < 2 && g_gxsPre < g_gxsCount; k++) g_pl.precompile (g_rec, g_gxsPre++);
		gxs_append ();
		long n = g_pl.pump (g_rec, *g_m, present, 0, g_vw, g_vh, 0);
		if (!n && g_fbNew)
		{
			g_fbNew = 0;
			g_pl.showFb (g_m->fb, g_m->fbW, g_m->fbH, g_m->fbW, present, 0, g_vw, g_vh, 0);
			n = 1;
		}
		gl_log ();
		if (n) { __atomic_add_fetch (&g_shown, n, __ATOMIC_ACQ_REL); g_glFrames = g_glFrames + n; }
		else
		{
			g_pl.mark ("idle");
			struct timespec t = { 0, 1000000 };	// (rien de neuf : la machine fait une image en 16 a 20 ms)
			nanosleep (&t, 0);
		}
	}
	g_pl.mark ("stopped");
}

// ---- la trace (--trace, /etc/gcemu-trace) ---------------------------------------------------------------------
// Une ligne par seconde : au journal du noyau (SYS_PRINT) et au bout de HOME:/gamelib/gc/gcemu-trace.txt.
//   mach  images faites cette seconde ; "frame" : dans runFrame, sinon "wait" (la cadence d'EmuKit) ; "gxsync" /
//         "gxroom" : la machine attend le GX ; pc du Gekko ; "n s" : depuis combien de secondes rien n'a bouge
//   gx    pas du GX cette seconde ; "reader" : il attend que le GL prenne une image ; wr/rd de l'anneau
//   gl    images montrees cette seconde ; derniere operation GL commencee (compile, texture, draw, copy, present,
//         window...) et depuis combien de secondes elle n'a pas change ; programmes, compiles, refuses, repli
//   win   tours de la fenetre cette seconde (0 : la fenetre ne tourne plus)
static FILE *g_traceFile;
static long g_traceWriteMs;				// (la duree de l'ecriture de la ligne d'avant)
static long kernel_ms () { return armpi_syscall (0x19, 0, 0, 0, 0, 0, 0); }	// SYS_TIME_MS
static void trace_put (const char *line)
{
	long t = kernel_ms ();
	armpi_syscall (0x60, (long) line, (long) strlen (line), 0, 0, 0, 0);	// SYS_PRINT : le journal
	if (!g_traceFile) g_traceFile = fopen ("HOME:/gamelib/gc/gcemu-trace.txt", "a");
	if (g_traceFile) { fputs (line, g_traceFile); fflush (g_traceFile); }
	g_traceWriteMs = kernel_ms () - t;
}

// (l'immobilite : depuis quand, en ms du noyau, un compteur n'a pas bouge)
struct Still { unsigned seq; long since; void see (unsigned s, long now) { if (s != seq) { seq = s; since = now; } } long secs (long now) const { return (now - since) / 1000; } };

static void trace_thread (long)
{
	long k0 = kernel_ms (), kLast = k0;
	struct timespec t0;
	clock_gettime (CLOCK_MONOTONIC, &t0);
	Still sm = { g_machSeq, k0 }, sx = { g_gxSeq, k0 }, so = { g_pl.opSeq, k0 };
	unsigned m0 = g_machSeq, x0 = g_gxSeq, w0 = g_winSeq;
	long f0 = g_glFrames;
	char line[600];
	snprintf (line, sizeof line, "gcemu trace : GL %s, recompilateur %s\n", g_glOn ? (g_glMode == 3 ? "softpipe" : g_glMode == 2 ? "a blanc" : "GPU") : "non (processeur)",
		  g_m->jit ? "oui" : "non");
	trace_put (line);
	for (;;)
	{
		struct timespec t = { 1, 0 };
		nanosleep (&t, 0);
		long k = kernel_ms ();
		struct timespec n;
		clock_gettime (CLOCK_MONOTONIC, &n);
		long mono = (n.tv_sec - t0.tv_sec) * 1000 + (n.tv_nsec - t0.tv_nsec) / 1000000;
		unsigned m = g_machSeq, x = g_gxSeq, w = g_winSeq, o = g_pl.opSeq;
		long fr = g_glFrames;
		sm.see (m, k); sx.see (x, k); so.see (o, k);
		const char *ms_ = g_inFrame ? (g_m->gxWaiting == 1 ? "gxsync" : g_m->gxWaiting == 2 ? "gxroom" : "frame") : "wait";
		const char *op = (const char *) g_pl.op;
		// (noyau : SYS_TIME_MS ; mono : l'horloge de libposix, le TSC : les deux doivent avancer ensemble ; pas :
		// le temps reel depuis la ligne d'avant, sommeil d'1 s compris)
		snprintf (line, sizeof line,
			  "gcemu %ld.%01ld s (mono %ld.%01ld, pas %ld ms, ecrit %ld ms) : mach %u %s pc %08x %lds | gx %u%s wr %u rd %u %lds | gl %ld %s %lds prog %d/%u ref %u repli %u | win %u\n",
			  (k - k0) / 1000, ((k - k0) / 100) % 10, mono / 1000, (mono / 100) % 10, k - kLast, g_traceWriteMs,
			  m - m0, ms_, (unsigned) g_m->pc, sm.secs (k),
			  x - x0, g_rec.waiting ? " reader" : "", (unsigned) g_rec.wr, (unsigned) g_rec.rd, sx.secs (k),
			  fr - f0, op ? op : "-", so.secs (k), g_rec.nProg, g_pl.st.compiled, g_pl.st.failed, g_pl.st.fallback,
			  w - w0);
		trace_put (line);
		m0 = m; x0 = x; w0 = w; f0 = fr; kLast = k;
	}
}

// le GPU, avant la fenetre : un contexte sur une petite surface, le lecteur et ses shaders communs -> false : le repli
static bool gl_start ()
{
	if (g_noGl) return false;
	// (sans le cache de shaders de Mesa, comme n3dsemu : sur Korin PC sa base de donnees faisait des images de plusieurs
	// secondes ; GC_GL_CACHE=1 pour le garder)
	if (!getenv ("GC_GL_CACHE")) setenv ("MESA_SHADER_CACHE_DISABLE", "true", 0);
	int mode = armgl_init (g_dry ? ARMGL_F_DRY : 0);
	if (mode == ARMGL_NONE) return false;
	g_glMode = mode;
	g_ctx = armgl_context (3, 0, 0);
	g_off = armgl_surface (16, 16);
	if (!g_ctx || !g_off || !armgl_make_current (g_ctx, g_off)) return false;
	if (!g_rec.init () || !g_pl.init ((void *(*) (const char *)) armgl_proc))
	{
		fprintf (stderr, "gcemu : GL refuse : %s\n", g_pl.st.err ? g_pl.st.err : "?");
		return false;
	}
	return true;
}

static emu_desc d = { "GameCube", "*.iso;*.gcm;*.rvz;*.wia;*.dol", 640, 480, gc::Machine::FB_MAX_W, gc::Machine::FB_MAX_H, 59940, SND_RATE, 0,
		      load, frame, audio, reset, 0, 0, "MCPU\nI100\tRecompiler / Interpreter\n", cmd, 0, 0, 0,
		      "Not a GameCube disc image (.iso, .gcm, .rvz, .wia) or program (.dol), or its start failed." };

// (essai, gcemu --shaders fichier.gxs) chaque configuration du fichier passe par Mesa : temps, refus
static int shader_test (const char *path)
{
	FILE *c = fopen (path, "rb");
	unsigned h[2];
	if (!c || fread (h, 4, 2, c) != 2 || h[0] != GXS_MAGIC || h[1] != sizeof (gxes::TevCfg)) { printf ("gcemu : %s : pas un cache\n", path); return 1; }
	static gxes::TevCfg t;
	int n = 0;
	while (fread (&t, sizeof t, 1, c) == 1 && g_rec.addCfg (t) >= 0) n++;
	fclose (c);
	int bad = 0;
	struct timespec a, b;
	clock_gettime (CLOCK_MONOTONIC, &a);
	long worst = 0;
	for (int i = 0; i < n; i++)
	{
		struct timespec x, y;
		clock_gettime (CLOCK_MONOTONIC, &x);
		if (!g_pl.precompile (g_rec, i)) bad++;
		clock_gettime (CLOCK_MONOTONIC, &y);
		long us = (y.tv_sec - x.tv_sec) * 1000000 + (y.tv_nsec - x.tv_nsec) / 1000;
		if (us > worst) worst = us;
		printf ("%d : %u etages, %ld ms\n", i, g_rec.prog[i].cfg.nStages, us / 1000);
	}
	armgl_finish ();
	clock_gettime (CLOCK_MONOTONIC, &b);
	printf ("gcemu : %d shaders, %d refuses, %ld ms en tout, pire %ld ms\n", n, bad, (b.tv_sec - a.tv_sec) * 1000 + (b.tv_nsec - a.tv_nsec) / 1000000, worst / 1000);
	return bad != 0;
}

// (lang/fr.txt, dans le dictionnaire du systeme : ni UIKit ici, lang_tr d'AppKit par son rang)
extern "C" void *__armpi_appkit (unsigned rank);
static const char *lang_text (const char *s)
{
	const char *(*f) (const char *) = (const char *(*) (const char *)) __armpi_appkit (42);
	return f ? f (s) : s;
}

// (essai, gcemu --rvzcheck image.rvz image.iso) : tout le RVZ / WIA relu par blocs de tailles diverses (comme les
// lectures du DVD), puis au hasard, compare a l'ISO d'origine -> 0 si les octets sont les memes
static int rvz_check (const char *rp, const char *ip)
{
	FILE *rf = fopen (rp, "rb"), *iso = fopen (ip, "rb");
	const char *err = 0;
	Rvz *r = rf ? rvz_open (rf, &err) : 0;
	if (!r || !iso) { printf ("gcemu : %s : %s\n", rp, err ? err : "illisible"); return 1; }
	fseeko (iso, 0, SEEK_END);
	unsigned long long size = (unsigned long long) ftello (iso);
	if (size != rvz_disc_size (r)) { printf ("gcemu : tailles differentes (%llu, %llu)\n", size, (unsigned long long) rvz_disc_size (r)); return 1; }
	static unsigned char a[0x40000], b[0x40000];
	unsigned long long off = 0, bad = 0, reads = 0, sum = 0;
	unsigned x = 12345;
	time_t t0 = time (0);
	for (int pass = 0; pass < 2; pass++)
	{
		off = 0;
		for (unsigned long long k = 0; pass ? k < 3000 : off < size; k++)
		{
			x = x * 1103515245u + 12345u;
			unsigned len = 1 + (x >> 8) % sizeof a;
			if (pass) { x = x * 1103515245u + 12345u; off = ((unsigned long long) x << 8 ^ x) % size; }
			if (off + len > size) len = (unsigned) (size - off);
			bool ok = rvz_read (r, off, len, a) && !fseeko (iso, (off_t) off, SEEK_SET) && fread (b, 1, len, iso) == len;
			if (!ok || memcmp (a, b, len)) { if (bad++ < 5) printf ("gcemu : ecart a %llu (%u octets)\n", off, len); }
			for (unsigned i = 0; i < len; i += 4096) sum += a[i];
			reads++;
			if (!pass) off += len;
		}
	}
	printf ("gcemu : %s : %llu lectures, %llu ecarts, %llu octets, %ld s (%llu)\n", rp, reads, bad, size, (long) (time (0) - t0), sum);
	rvz_close (r);
	fclose (iso);
	return bad ? 1 : 0;
}

int main (int argc, char **argv)
{
	if (argc == 4 && !strcmp (argv[1], "--rvzcheck")) return rvz_check (argv[2], argv[3]);
	emukit_kit_open ();
	d.error = lang_text (d.error);
	const char *shaders = 0;
	int n = 1;
	for (int i = 1; i < argc; i++)			// (les nos, le reste pour EmuKit)
	{
		if (!strcmp (argv[i], "--interp")) g_wantJit = false;
		else if (!strcmp (argv[i], "--nogl")) g_noGl = true;
		else if (!strcmp (argv[i], "--gldry")) g_dry = true;
		else if (!strcmp (argv[i], "--log") && i + 1 < argc) g_log = argv[++i];
		else if (!strcmp (argv[i], "--shaders") && i + 1 < argc) shaders = argv[++i];
		else if (!strcmp (argv[i], "--trace")) g_trace = true;
		else argv[n++] = argv[i];
	}
	argc = n;
	if (access ("/etc/gcemu-trace", F_OK) == 0) g_trace = true;
	g_m = new (std::nothrow) gc::Machine;
	if (!g_m) return 1;
	emu_rom_by_path ();
	bool gl = gl_start ();
	if (shaders) return gl ? shader_test (shaders) : (printf ("gcemu : pas de GL\n"), 1);
	if (gl)
	{
		emu_gl_hook ((long) gl_hook, 0);
		g_glOn = 1;
		armgl_make_current (0, 0);		// (le contexte passe au thread du GL ; Mesa y compile : grande pile)
		emu_thread ((long) gl_thread, 0, 0x800000, (long) "gc-gl");
		emu_thread ((long) gx_thread, 0, 0x100000, (long) "gc-gx");
	}
	emu_thread ((long) save_thread, 0, 0x10000, (long) "gc-save");
	long r = emu_run ((long) &d, emu_args (argc, argv));
	// la fin : plus personne n'attend personne (le GX n'attend plus le lecteur), la carte ecrite, puis la sortie sans
	// les destructeurs : la machine, le GX ou le GL peuvent etre encore bloques (EmuKit les abandonne apres 2 s),
	// la fin du process les emporte
	g_rec.quit = 1;
	g_glStop = 1;
	g_gxStop = 1;
	card_write ();
	if (g_trace) trace_put ("gcemu : fin\n");
	fflush (0);
	_exit ((int) r);
}
