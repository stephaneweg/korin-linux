//
// kport_pads.cpp -- les manettes des apps de Korin OS portees (EmuKit, Game Library) : comme sous Korin OS, des
// evenements WEV_PAD a la fenetre qui a le clavier (manette 0 : le clavier, 1 a 3 : les autres). Sous Korin Linux
// (KPORT_KORIN_GAMEPAD), libkorin-gamepad les lit avec les reglages de Reglages > Manette (le clavier est la manette
// virtuelle de korin-padkeys) ; ailleurs (Fedora), le clavier seul, avec les touches de depart de Korin (fleches,
// A B X Y L R, Retour arriere = Select, Entree = Start). KORIN_PAD_TRACE=1 : chaque etat, sur la sortie d'erreur.
//
// kport_pads_start () : au debut du programme, avant la premiere fenetre.
//
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <glib.h>
#ifdef KPORT_KORIN_GAMEPAD
#include <korin-gamepad.h>
#endif

extern "C" {
// uikit_gtk.cpp
void kport_post_pad (long win, int pad, unsigned buttons, long axes);
extern void (*kport_focus_hook) (long win, int on);
extern void (*kport_key_hook) (int hid, int press);
}

// ---- les manettes -------------------------------------------------------------------------------------------------

static long s_win;			// la fenetre qui a le clavier (0 : aucune des notres)
static unsigned s_btn[4];
static long s_axes[4];

static int s_trace = -1;		// KORIN_PAD_TRACE=1 : chaque etat de manette, sur la sortie d'erreur

static void post (int pad)
{
	if (s_trace < 0) s_trace = getenv ("KORIN_PAD_TRACE") != 0;
	if (s_trace) fprintf (stderr, "korin : manette %d %05x%s\n", pad, s_btn[pad], s_win ? "" : " (pas au clavier : gardee)");
	if (s_win) kport_post_pad (s_win, pad, s_btn[pad], s_axes[pad]);
}

// une fenetre de l'app prend ou perd le clavier : ce qui est tenu lui revient (Elegant fait de meme)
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

extern "C" void kport_pads_start (void)
{
	kport_focus_hook = on_focus;
#ifdef KPORT_KORIN_GAMEPAD
	korin_pads_start (on_pads, 0);
#else
	kport_key_hook = on_key;
#endif
}
