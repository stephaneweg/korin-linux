//
// linux_main.cpp -- Game Library sous Linux : l'entree du programme. Le main.cpp de Korin (src/apps/gamelib) est
// compile tel quel, renomme kport_app_main (-Dmain=kport_app_main) ; ici, avant lui, les chemins de Korin
// (korin_paths.cpp : HOME:/roms -> ~/Korin/roms ; /apps/nesemu.app/main -> l'emulateur porte, a cote), les manettes
// (kport_pads.cpp : WEV_PAD, comme sous Korin OS), et f_spawn d'AppKit, par lequel l'app lance les emulateurs.
//
#include <signal.h>
#include <spawn.h>
#include <string.h>
#include <string>
#include <vector>
#include "korin_port.h"
#include <armpi/kit.h>

extern char **environ;
int kport_app_main ();			// (le main (void) de Korin)
extern "C" void kport_pads_start (void);

// (Game Library ne joue pas de son : le menu « Son » de uikit_gtk.cpp n'existe pas pour elle)
extern "C" int kport_audio_reload_soundfont (const char *) { return 0; }

// f_spawn d'AppKit : chemin de Korin, arguments en une ligne (« --thumb sortie rom », « --full rom ») -> pid. Comme
// sous Korin, la ligne est coupee aux espaces ; les emulateurs (emu_args) la recollent, un chemin avec des espaces
// leur revient donc entier.
static long f_spawn (long path, long args)
{
	std::vector<std::string> words;
	const char *a = (const char *) args;
	std::string w;
	for (; a && *a; a++)
		if (*a == ' ') { if (!w.empty ()) words.push_back (w); w.clear (); }
		else w += *a;
	if (!w.empty ()) words.push_back (w);
	std::vector<char *> argv;
	argv.push_back ((char *) path);
	for (auto &s : words) argv.push_back ((char *) s.c_str ());
	argv.push_back (0);
	pid_t pid;
	// (posix_spawn passe par korin_paths.cpp : /apps/<emu>.app/main -> <bin>/<emu>)
	int r = posix_spawn (&pid, (const char *) path, 0, 0, argv.data (), environ);
	return r ? -r : pid;
}

static const char k_appkit[] = "appkit";
extern "C" void *armpi_kit_open (const char *name, unsigned) { return name && !strcmp (name, "appkit") ? (void *) k_appkit : 0; }
extern "C" void *armpi_kit_fn (const void *kit, unsigned rank) { return kit == k_appkit && rank == 26 ? (void *) f_spawn : 0; }

int main (int argc, char **argv)
{
	kport_setup ("gamelib", argv[0]);
	signal (SIGCHLD, SIG_IGN);			// (les emulateurs lances ne restent pas en zombies)
	kport_tr_add ("No games yet: put ROMs in HOME:/roms or /media/sd1/roms.",
		(std::string ("No games yet: put ROMs in ") + kport_homedir () + "/roms.").c_str ());
	kport_pads_start ();
	(void) argc;
	return kport_app_main ();
}
