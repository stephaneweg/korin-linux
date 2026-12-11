//
// n3ds/n3ds_pool.cpp -- les aides de l'hote (Machine::parallelBegin, parallelDone, parallelEnd) : des threads POSIX
// qui prennent leur part de l'ombrage des sommets d'un lot et du rendu logiciel. Sur le PC, quand le GPU n'a pas encore
// le programme d'un lot (il se compile a cote, n3ds_gl.cpp), ses sommets sont ombres par le processeur : sur un seul
// coeur, des dizaines de milliers de sommets coutent une image longue (l'intro de A Link Between Worlds).
//
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "n3ds/n3ds.h"

namespace n3ds {

namespace {
struct Pool
{
	pthread_mutex_t mu; pthread_cond_t go, done;
	int n;							// les aides (le thread de la machine est le numero 0)
	void (*fn) (void *, int); void *arg;
	u64 gen; int running;
};
Pool P = { PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER, PTHREAD_COND_INITIALIZER, 0, 0, 0, 0, 0 };

// (un nouveau travail ne part qu'une fois le precedent fini par tous : aucune aide n'en manque un)
void *helper (void *a)
{
	const int id = (int) (long) a;
	u64 seen = 0;
	for (;;)
	{
		pthread_mutex_lock (&P.mu);
		while (P.gen == seen) pthread_cond_wait (&P.go, &P.mu);
		seen = P.gen;
		void (*fn) (void *, int) = P.fn; void *arg = P.arg;
		pthread_mutex_unlock (&P.mu);
		fn (arg, id);
		pthread_mutex_lock (&P.mu);
		if (--P.running == 0) pthread_cond_broadcast (&P.done);
		pthread_mutex_unlock (&P.mu);
	}
	return 0;
}
bool poolBegin (void *, void (*fn) (void *, int), void *arg)
{
	pthread_mutex_lock (&P.mu);
	P.fn = fn; P.arg = arg; P.running = P.n; P.gen++;
	pthread_cond_broadcast (&P.go);
	pthread_mutex_unlock (&P.mu);
	return true;
}
bool poolDone (void *)
{
	pthread_mutex_lock (&P.mu);
	const bool d = P.running == 0;
	pthread_mutex_unlock (&P.mu);
	return d;
}
void poolEnd (void *, void (*fn) (void *, int), void *arg)
{
	fn (arg, 0);
	pthread_mutex_lock (&P.mu);
	while (P.running) pthread_cond_wait (&P.done, &P.mu);
	pthread_mutex_unlock (&P.mu);
}
}

// Les aides de la machine : n (0 : les coeurs de l'hote moins un, 7 au plus) ; N3DS_HELPERS=n pour un autre nombre
int hostHelpers (Machine *m, int n)
{
	if (const char *e = getenv ("N3DS_HELPERS")) n = atoi (e);
	else if (n <= 0) { const long c = sysconf (_SC_NPROCESSORS_ONLN); n = c > 1 ? (int) c - 1 : 0; }
	if (n > 7) n = 7;
	pthread_mutex_lock (&P.mu);
	while (P.n < n)
	{
		pthread_attr_t at;
		pthread_attr_init (&at);
		pthread_attr_setstacksize (&at, 1 << 20);
		pthread_t t;
		const bool ok = pthread_create (&t, &at, helper, (void *) (long) (P.n + 1)) == 0;
		pthread_attr_destroy (&at);
		if (!ok) break;
		P.n++;
	}
	n = P.n;
	pthread_mutex_unlock (&P.mu);
	if (n <= 0) return 0;
	m->parallelBegin = poolBegin; m->parallelDone = poolDone; m->parallelEnd = poolEnd; m->parallelUser = 0; m->helpers = n;
	return n;
}

}
