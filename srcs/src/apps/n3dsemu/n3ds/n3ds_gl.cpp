//
// n3ds/n3ds_gl.cpp -- le GPU de la 3DS sur Mesa : une cible du jeu est un FBO, tenu d'une image a l'autre ; un lot est
// un programme (GLSL genere par configuration, n3ds_glsl.cpp), ses uniformes, ses textures et son etat. Un programme
// nouveau est compile tant que l'image n'a pas depasse son budget ; sinon le lot passe par son frere reduit, et le
// vrai attend l'image suivante : le jeu ne saccade pas. Cible et lecture sont en octets B G R A, ceux de 0xAARRGGBB.
// Le contexte vit sur le thread de la machine. Partage entre ARMPI (armgl) et le rejeu sur le PC (n3ds_replay.cpp) :
// n3ds_gl_begin prend la fonction qui donne les fonctions de GL.
//
// La compilation (n3ds_gl_setup, ARMPI et Korin PC) : un thread a part, avec un contexte qui partage les objets de
// celui de la machine, compile et lie les programmes complets ; le lot passe en attendant par son frere reduit (ou le
// processeur ombre ses sommets), et le vrai sert des qu'il est pret. Les freres reduits, peu nombreux (la premiere
// texture ou la couleur, le nombre de varyings), sont gardes par leur texte : le thread de la machine ne compile
// presque plus rien, et la camera qui decouvre des objets ne fait plus d'images longues (une liaison sur iris : des
// dizaines de ms). Sans second contexte (le rejeu sur le PC, N3DS_GL_SYNC=1) : comme avant, un budget par image.
//
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <pthread.h>
#include <unistd.h>
#ifdef N3DS_ARMPI
#include "armgl.h"
#endif
#define GL_GLES_PROTOTYPES 0
#include <GLES3/gl3.h>
#include "n3ds/n3ds_gl.h"

using namespace n3ds;

#define GLFN(X) X(ACTIVETEXTURE, ActiveTexture) X(ATTACHSHADER, AttachShader) X(BINDATTRIBLOCATION, BindAttribLocation) X(BINDBUFFER, BindBuffer) \
	X(BINDFRAMEBUFFER, BindFramebuffer) X(BINDRENDERBUFFER, BindRenderbuffer) X(BINDTEXTURE, BindTexture) X(BINDVERTEXARRAY, BindVertexArray) X(BLENDCOLOR, BlendColor) \
	X(BLENDEQUATIONSEPARATE, BlendEquationSeparate) X(BLENDFUNCSEPARATE, BlendFuncSeparate) X(BUFFERDATA, BufferData) X(BUFFERSUBDATA, BufferSubData) \
	X(CHECKFRAMEBUFFERSTATUS, CheckFramebufferStatus) X(CLEAR, Clear) X(CLEARCOLOR, ClearColor) X(CLEARDEPTHF, ClearDepthf) X(CLEARSTENCIL, ClearStencil) \
	X(COLORMASK, ColorMask) X(COMPILESHADER, CompileShader) X(CREATEPROGRAM, CreateProgram) X(CREATESHADER, CreateShader) X(CULLFACE, CullFace) \
	X(DELETEFRAMEBUFFERS, DeleteFramebuffers) X(DELETEPROGRAM, DeleteProgram) X(DELETERENDERBUFFERS, DeleteRenderbuffers) X(DELETESHADER, DeleteShader) X(DELETETEXTURES, DeleteTextures) \
	X(DEPTHFUNC, DepthFunc) X(DEPTHMASK, DepthMask) X(DISABLE, Disable) X(DISABLEVERTEXATTRIBARRAY, DisableVertexAttribArray) X(DRAWARRAYS, DrawArrays) X(DRAWELEMENTS, DrawElements) \
	X(ENABLE, Enable) X(ENABLEVERTEXATTRIBARRAY, EnableVertexAttribArray) X(FINISH, Finish) X(FRAMEBUFFERRENDERBUFFER, FramebufferRenderbuffer) X(FRAMEBUFFERTEXTURE2D, FramebufferTexture2D) \
	X(FRONTFACE, FrontFace) X(GENBUFFERS, GenBuffers) X(GENFRAMEBUFFERS, GenFramebuffers) X(GENRENDERBUFFERS, GenRenderbuffers) X(GENTEXTURES, GenTextures) X(GENVERTEXARRAYS, GenVertexArrays) \
	X(GETERROR, GetError) X(GETSTRING, GetString) X(GETPROGRAMINFOLOG, GetProgramInfoLog) X(GETPROGRAMIV, GetProgramiv) X(GETSHADERINFOLOG, GetShaderInfoLog) X(GETSHADERIV, GetShaderiv) X(GETUNIFORMLOCATION, GetUniformLocation) \
	X(LINKPROGRAM, LinkProgram) X(PIXELSTOREI, PixelStorei) X(READPIXELS, ReadPixels) X(RENDERBUFFERSTORAGE, RenderbufferStorage) X(SCISSOR, Scissor) X(SHADERSOURCE, ShaderSource) \
	X(STENCILFUNC, StencilFunc) X(STENCILMASK, StencilMask) X(STENCILOP, StencilOp) X(TEXIMAGE2D, TexImage2D) X(TEXPARAMETERI, TexParameteri) X(TEXSUBIMAGE2D, TexSubImage2D) \
	X(UNIFORM1I, Uniform1i) X(UNIFORM1IV, Uniform1iv) X(UNIFORM4FV, Uniform4fv) X(USEPROGRAM, UseProgram) X(VERTEXATTRIBPOINTER, VertexAttribPointer) X(VIEWPORT, Viewport)
#define DECL(U, N) static PFNGL##U##PROC gl##N;
GLFN (DECL)

enum { TARGET_MAX = 8, PROG_HASH = 2048, TEX_MAX = 96, ATTR_MAX = 16 };
// (le budget d'une image : au-dela, les programmes nouveaux attendent)
static double g_budgetMs = 3.0;

struct Target { u32 color; int w, h; GLuint fbo, tex, depth; u64 used; };
struct Prog { u32 key; GLuint p; bool ok, tried, shared; GLint uU, uC; volatile int state; };	// (state : 1 au thread de compilation, 2 fait)
static struct
{
	Target t[TARGET_MAX]; u64 clock;
	GLuint vbo, vao; u32 vboBytes;
	Prog prog[PROG_HASH];
	GLuint tex[TEX_MAX]; u32 texSerial[TEX_MAX], texW[TEX_MAX], texH[TEX_MAX], texWrap[TEX_MAX]; bool texMade[TEX_MAX];
	GLuint procMap[8], procColor[8]; u32 procSerial[8];
	bool on, nearest;
	int attrs;
	GLint lastC;
	u64 spent;					// le temps de compilation de cette image
	u64 frames, compiled, simple, usDraw, usRead, vsNotReady, usMax, async, redHits, redMade;
} g;
// les freres reduits, par leur texte
enum { RED_MAX = 512 };
static struct { u64 h; GLuint p; GLint uU; bool ok; } g_red[RED_MAX];
// (les essais : ce que les images depuis la derniere demande ont coute, n3ds_gl_frame)
static struct { u64 usProg, usTex, usCall, usRead, texUp, texBytes, redMade, submits, draws; } g_fr;

static u64 usNow () { struct timeval t; gettimeofday (&t, 0); return (u64) t.tv_sec * 1000000ull + (u64) t.tv_usec; }

static GLuint shader (GLenum kind, const char *text)
{
	GLuint s = glCreateShader (kind);
	glShaderSource (s, 1, &text, 0);
	glCompileShader (s);
	GLint ok = 0;
	glGetShaderiv (s, GL_COMPILE_STATUS, &ok);
	if (ok) return s;
	char log[1024];
	glGetShaderInfoLog (s, sizeof log, 0, log);
	fprintf (stderr, "n3ds_gl : shader refuse : %s\n%s\n", log, text);
	glDeleteShader (s);
	return 0;
}

// Le vertex shader des lots que le processeur a ombres : la position, puis les varyings, par vec4. y retourne :
// la ligne 0 du FBO est le haut de l'image.
static void vertexText (char *d, int cap, int nv)
{
	int n = snprintf (d, (size_t) cap, "#version 300 es\nin vec4 a;\n");
	for (int i = 0; i < nv; i++) n += snprintf (d + n, (size_t) (cap - n), "in vec4 a%d;\nout vec4 v%d;\n", i, i);
	n += snprintf (d + n, (size_t) (cap - n), "void main(){gl_Position=vec4(a.x,-a.y,a.z,a.w);\n");
	for (int i = 0; i < nv; i++) n += snprintf (d + n, (size_t) (cap - n), "v%d=a%d;\n", i, i);
	snprintf (d + n, (size_t) (cap - n), "}\n");
}

// apres glLinkProgram : le resultat (attendu s'il n'est pas fini), les uniformes ; false : refuse, p detruit
static bool linkEnd (GLuint p, GLint *uU, GLint *uC)
{
	GLint ok = 0;
	glGetProgramiv (p, GL_LINK_STATUS, &ok);
	if (!ok)
	{
		char log[1024];
		glGetProgramInfoLog (p, sizeof log, 0, log);
		fprintf (stderr, "n3ds_gl : lien refuse : %s\n", log);
		glDeleteProgram (p);
		return false;
	}
	glUseProgram (p);
	*uU = glGetUniformLocation (p, "u");
	const GLint lc = glGetUniformLocation (p, "c");
	if (uC) *uC = lc; else g.lastC = lc;
	for (int i = 0; i < 3; i++) { char nm[4] = { 't', (char) ('0' + i), 0, 0 }; GLint l = glGetUniformLocation (p, nm); if (l >= 0) glUniform1i (l, i); }
	{ GLint l = glGetUniformLocation (p, "tm"); if (l >= 0) glUniform1i (l, 3); l = glGetUniformLocation (p, "tc"); if (l >= 0) glUniform1i (l, 4); }
	return true;
}

// nv : les vec4 de varyings, vi : les vec4 d'entrees d'un vertex shader du jeu (-1 : un lot deja ombre)
static GLuint link (const char *vs, const char *fs, int nv, GLint *uU, int vi = -1, GLint *uC = 0)
{
	GLuint v = shader (GL_VERTEX_SHADER, vs), f = v ? shader (GL_FRAGMENT_SHADER, fs) : 0;
	if (!f) { if (v) glDeleteShader (v); return 0; }
	GLuint p = glCreateProgram ();
	glAttachShader (p, v); glAttachShader (p, f);
	if (vi >= 0) for (int i = 0; i < vi; i++) { char nm[8]; snprintf (nm, sizeof nm, "i%d", i); glBindAttribLocation (p, (GLuint) i, nm); }
	else
	{
		glBindAttribLocation (p, 0, "a");
		for (int i = 0; i < nv; i++) { char nm[8]; snprintf (nm, sizeof nm, "a%d", i); glBindAttribLocation (p, (GLuint) (i + 1), nm); }
	}
	glLinkProgram (p);
	glDeleteShader (v); glDeleteShader (f);
	return linkEnd (p, uU, uC) ? p : 0;
}

static Prog *slot (u32 key)
{
	u32 h = (key * 2654435761u) >> 21;
	for (int i = 0; i < PROG_HASH; i++)
	{
		Prog &p = g.prog[(h + (u32) i) & (PROG_HASH - 1)];
		if (!p.tried || p.key == key) { p.key = key; return &p; }
	}
	return 0;
}

// ---- le thread de compilation
enum { JOBS = 256 };
struct Job { Prog *p; char *vs, *fs; int nv, vi; };
static struct
{
	pthread_mutex_t mu; pthread_cond_t work, idle;
	Job q[JOBS]; int head, tail, busy, threads; bool on;
	void *ctx[4], *surf[4];
} W = { PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER, PTHREAD_COND_INITIALIZER };
static int (*g_makeCurrent) (void *, void *);

// Un dessin a blanc du programme qu'un thread de compilation vient de lier, dans l'etat de ceux du jeu (une cible RGBA8
// avec profondeur et pochoir, des textures aux unites 0 a 4, ses attributs) : Mesa et le pilote y font la variante du
// programme pour cet etat, que sinon le premier vrai dessin ferait sur le thread de la machine (iris : des centaines
// de ms quand plusieurs programmes arrivent ensemble -- l'intro de A Link Between Worlds)
struct Warm { GLuint fbo, tex, rb, vao, vbo, t[5]; bool made; };
static void warm (Warm &w, GLuint p, int attrs)
{
	if (!w.made)
	{
		w.made = true;
		glGenTextures (1, &w.tex); glBindTexture (GL_TEXTURE_2D, w.tex);
		glTexImage2D (GL_TEXTURE_2D, 0, GL_RGBA8, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0);
		glGenRenderbuffers (1, &w.rb); glBindRenderbuffer (GL_RENDERBUFFER, w.rb);
		glRenderbufferStorage (GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, 64, 64);
		glGenFramebuffers (1, &w.fbo); glBindFramebuffer (GL_FRAMEBUFFER, w.fbo);
		glFramebufferTexture2D (GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, w.tex, 0);
		glFramebufferRenderbuffer (GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, w.rb);
		static const u32 px = 0xFFFFFFFFu; static const float one = 1.0f;
		glGenTextures (5, w.t);
		for (int i = 0; i < 5; i++)
		{
			glActiveTexture (GL_TEXTURE0 + (GLenum) i);
			glBindTexture (GL_TEXTURE_2D, w.t[i]);
			if (i == 3) glTexImage2D (GL_TEXTURE_2D, 0, GL_R32F, 1, 1, 0, GL_RED, GL_FLOAT, &one);
			else glTexImage2D (GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, &px);
			glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		}
		glGenVertexArrays (1, &w.vao); glBindVertexArray (w.vao);
		glGenBuffers (1, &w.vbo); glBindBuffer (GL_ARRAY_BUFFER, w.vbo);
		glBufferData (GL_ARRAY_BUFFER, 3 * ATTR_MAX * 16, 0, GL_STATIC_DRAW);
		glFrontFace (GL_CW);
		glEnable (GL_DEPTH_TEST); glDepthFunc (GL_LESS);
	}
	glBindFramebuffer (GL_FRAMEBUFFER, w.fbo);
	glViewport (0, 0, 64, 64);
	glUseProgram (p);
	glBindVertexArray (w.vao); glBindBuffer (GL_ARRAY_BUFFER, w.vbo);
	if (attrs > ATTR_MAX) attrs = ATTR_MAX;
	for (int k = 0; k < ATTR_MAX; k++)
		if (k < attrs) { glEnableVertexAttribArray ((GLuint) k); glVertexAttribPointer ((GLuint) k, 4, GL_FLOAT, GL_FALSE, attrs * 16, (const void *) (size_t) (16 * k)); }
		else glDisableVertexAttribArray ((GLuint) k);
	glDrawArrays (GL_TRIANGLES, 0, 3);
	glFinish ();
}

static __attribute__ ((unused)) void *compiler (void *arg)
{
	static Warm warms[4];
	static const bool noWarm = getenv ("N3DS_GL_NOWARM") != 0;
	const int me = (int) (long) arg;
	g_makeCurrent (W.ctx[me], W.surf[me]);
	for (;;)
	{
		pthread_mutex_lock (&W.mu);
		while (W.head == W.tail) pthread_cond_wait (&W.work, &W.mu);
		const Job j = W.q[W.head];
		W.head = (W.head + 1) % JOBS;
		W.busy++;
		pthread_mutex_unlock (&W.mu);
		GLint uU = -1, uC = -1;
		const GLuint pr = link (j.vs, j.fs, j.nv, &uU, j.vi, &uC);
		if (pr && !noWarm) warm (warms[me], pr, j.vi >= 0 ? j.vi : j.nv + 1);
		glUseProgram (0);
		j.p->p = pr; j.p->uU = uU; j.p->uC = uC; j.p->ok = pr != 0;
		__atomic_store_n (&j.p->state, 2, __ATOMIC_RELEASE);
		free (j.vs); free (j.fs);
		pthread_mutex_lock (&W.mu);
		W.busy--;
		if (W.head == W.tail && !W.busy) pthread_cond_broadcast (&W.idle);
		pthread_mutex_unlock (&W.mu);
	}
	return 0;
}

// (le thread de la machine) aux threads de compilation ; false : la file est pleine. first : en tete de file (un
// vertex shader : tant qu'il manque, le processeur ombre les sommets de ses lots)
static bool submit (Prog *p, const char *vs, const char *fs, int nv, int vi, bool first = false)
{
	pthread_mutex_lock (&W.mu);
	const int next = (W.tail + 1) % JOBS;
	if (next == W.head) { pthread_mutex_unlock (&W.mu); return false; }
	Job *j;
	if (first) { W.head = (W.head + JOBS - 1) % JOBS; j = &W.q[W.head]; }
	else { j = &W.q[W.tail]; W.tail = next; }
	j->p = p; j->vs = strdup (vs); j->fs = strdup (fs); j->nv = nv; j->vi = vi;
	p->state = 1; p->tried = true;
	pthread_cond_signal (&W.work);
	pthread_mutex_unlock (&W.mu);
	g.async++;
	return true;
}

// ---- la compilation parallele du pilote (GL_KHR_parallel_shader_compile : iris) : le programme est lie dans le
// contexte de la machine -- iris ne partage pas ses shaders entre contextes (caps.shareable_shaders) : ce qu'un autre
// contexte compile ne lui sert pas --, le pilote en fait le code sur ses threads, on demande s'il a fini sans attendre.
// Le travail du GLSL au NIR reste sur ce thread : un budget par image.
static bool g_par;
enum { COMPLETION_STATUS = 0x91B1 };
static bool parSubmit (Prog *p, const char *vs, const char *fs, int nv, int vi)
{
	if ((double) g.spent > g_budgetMs * 1000.0) return false;
	const u64 t1 = usNow ();
	GLuint v = glCreateShader (GL_VERTEX_SHADER), f = glCreateShader (GL_FRAGMENT_SHADER);
	glShaderSource (v, 1, &vs, 0); glCompileShader (v);
	glShaderSource (f, 1, &fs, 0); glCompileShader (f);
	GLuint pr = glCreateProgram ();
	glAttachShader (pr, v); glAttachShader (pr, f);
	if (vi >= 0) for (int i = 0; i < vi; i++) { char nm[8]; snprintf (nm, sizeof nm, "i%d", i); glBindAttribLocation (pr, (GLuint) i, nm); }
	else
	{
		glBindAttribLocation (pr, 0, "a");
		for (int i = 0; i < nv; i++) { char nm[8]; snprintf (nm, sizeof nm, "a%d", i); glBindAttribLocation (pr, (GLuint) (i + 1), nm); }
	}
	glLinkProgram (pr);
	glDeleteShader (v); glDeleteShader (f);
	p->p = pr; p->tried = true; p->state = 1;
	g.spent += usNow () - t1; g.async++;
	return true;
}
// encore en compilation ? (le pilote a fini : le programme est pris)
static bool pending (Prog *p)
{
	if (__atomic_load_n (&p->state, __ATOMIC_ACQUIRE) != 1) return false;
	if (!g_par) return true;
	GLint done = 0;
	glGetProgramiv (p->p, COMPLETION_STATUS, &done);
	if (!done) return true;
	GLint uU = -1, uC = -1;
	p->ok = linkEnd (p->p, &uU, &uC);
	if (!p->ok) p->p = 0;
	p->uU = uU; p->uC = uC; p->state = 2;
	return false;
}
static bool submitAny (Prog *p, const char *vs, const char *fs, int nv, int vi, bool first)
{
	return g_par ? parSubmit (p, vs, fs, nv, vi) : submit (p, vs, fs, nv, vi, first);
}

// la file videe et le thread au repos (avant de toucher aux programmes : remise a zero, fin)
static void drain ()
{
	if (!W.on) return;
	pthread_mutex_lock (&W.mu);
	while (W.head != W.tail || W.busy) pthread_cond_wait (&W.idle, &W.mu);
	pthread_mutex_unlock (&W.mu);
}

// Le frere reduit d'un programme, garde par son texte : beaucoup de configurations ont le meme
static Prog *reducedOf (Prog *q, const char *fs, int nv)
{
	if (q->tried) return q->ok ? q : 0;
	u64 h = 1469598103934665603ull ^ (u64) nv;
	for (const char *c = fs; *c; c++) h = (h ^ (u8) *c) * 1099511628211ull;
	int at = (int) (h % RED_MAX), free_ = -1;
	for (int i = 0; i < RED_MAX; i++)
	{
		const int k = (at + i) % RED_MAX;
		if (g_red[k].h == h && h) { q->p = g_red[k].p; q->uU = g_red[k].uU; q->ok = g_red[k].ok; q->tried = q->shared = true; g.redHits++; return q->ok ? q : 0; }
		if (!g_red[k].h) { free_ = k; break; }
	}
	static char vs[4096];
	vertexText (vs, sizeof vs, nv);
	q->p = link (vs, fs, nv, &q->uU);
	q->tried = true; q->ok = q->p != 0;
	g.simple++; g.redMade++;
	if (free_ >= 0) { g_red[free_].h = h; g_red[free_].p = q->p; g_red[free_].uU = q->uU; g_red[free_].ok = q->ok; q->shared = true; }
	return q->ok ? q : 0;
}

// Le programme d'un lot. Le budget depasse : le frere reduit, sauf si c'est la derniere image a l'attendre.
static Prog *program (const GpuFrame *f, const GpuBatch &b, u64 t0, bool &reduced)
{
	const u32 key = b.program << 12 | (u32) (b.vprog + 1);
	Prog *p = slot (key << 1);
	reduced = false;
	if (!p) return 0;
	const GpuProgramInfo &P = f->programs[b.program];
	const char *text = (const char *) P.words;
	(void) t0;
	if (W.on || g_par)
	{
		// (le vrai, des qu'il est pret ; sinon le frere reduit, et le vrai part a la compilation)
		if (p->tried && !pending (p))
		{
			if (p->ok) return p;
			if (b.vprog >= 0) return 0;
		}
		else if (!p->tried && b.vprog < 0)
		{
			static char vs[4096];
			vertexText (vs, sizeof vs, (int) (P.nVary + 3) / 4);
			submitAny (p, vs, text, (int) (P.nVary + 3) / 4, -1, false);
		}
		if (b.vprog >= 0) return 0;				// (vsReady l'a dit pret : ne vient pas ici)
		reduced = true;
		Prog *q = slot (key << 1 | 1);
		return q ? reducedOf (q, text + strlen (text) + 1, (int) (P.nVary + 3) / 4) : 0;
	}
	if (p->tried) return p->ok ? p : 0;
	if ((double) g.spent > g_budgetMs * 1000.0 && b.vprog < 0)
	{
		Prog *q = slot (key << 1 | 1);
		reduced = true;
		if (!q) return 0;
		if (!q->tried)
		{
			static char vs[4096];
			vertexText (vs, sizeof vs, (int) (P.nVary + 3) / 4);
			q->p = link (vs, text + strlen (text) + 1, (int) (P.nVary + 3) / 4, &q->uU);
			q->tried = true; q->ok = q->p != 0;
			g.simple++;
		}
		return q->ok ? q : 0;
	}
	p->tried = true;
	const u64 t1 = usNow ();
	if (b.vprog >= 0)
	{
		const GpuVProgramInfo &V = f->vprograms[b.vprog];
		p->p = link ((const char *) V.vs, text, (int) (P.nVary + 3) / 4, &p->uU, (int) (V.inputs + 3) / 4);
		p->uC = g.lastC;
	}
	else
	{
		static char vs[4096];
		vertexText (vs, sizeof vs, (int) (P.nVary + 3) / 4);
		p->p = link (vs, text, (int) (P.nVary + 3) / 4, &p->uU);
	}
	p->ok = p->p != 0;
	g.compiled++;
	g.spent += usNow () - t1;
	return p->ok ? p : 0;
}

// (Machine::gpuVSReady) le vertex shader d'un lot : compile tant que l'image a du temps, sinon le processeur ombre
static bool vsReady (void *, u32 vprog, const GpuVProgramInfo *v, u32 program, const GpuProgramInfo *f)
{
	Prog *p = slot ((program << 12 | (vprog + 1)) << 1);
	if (!p) return false;
	if (W.on || g_par)
	{
		if (p->tried) return !pending (p) && p->ok;
		if (!submitAny (p, (const char *) v->vs, (const char *) f->words, (int) (f->nVary + 3) / 4, (int) (v->inputs + 3) / 4, true)) g.vsNotReady++;
		return false;
	}
	if (p->tried) return p->ok;
	if ((double) g.spent > g_budgetMs * 1000.0) { g.vsNotReady++; return false; }
	p->tried = true;
	const u64 t1 = usNow ();
	p->p = link ((const char *) v->vs, (const char *) f->words, (int) (f->nVary + 3) / 4, &p->uU, (int) (v->inputs + 3) / 4);
	p->uC = g.lastC;
	p->ok = p->p != 0;
	g.compiled++;
	g.spent += usNow () - t1;
	return p->ok;
}

static Target *target (u32 color, int w, int h)
{
	Target *o = &g.t[0];
	g.clock++;
	for (int i = 0; i < TARGET_MAX; i++)
	{
		Target &t = g.t[i];
		if (t.color == color && t.w == w && t.h == h && t.fbo) { t.used = g.clock; return &t; }
		if (t.used < o->used) o = &t;
	}
	Target &t = *o;
	if (t.fbo) { glDeleteFramebuffers (1, &t.fbo); glDeleteTextures (1, &t.tex); glDeleteRenderbuffers (1, &t.depth); }
	t.color = color; t.w = w; t.h = h; t.used = g.clock;
	glGenFramebuffers (1, &t.fbo); glGenTextures (1, &t.tex); glGenRenderbuffers (1, &t.depth);
	glActiveTexture (GL_TEXTURE0);
	glBindTexture (GL_TEXTURE_2D, t.tex);
	glTexImage2D (GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glBindRenderbuffer (GL_RENDERBUFFER, t.depth);
	glRenderbufferStorage (GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, w, h);
	glBindFramebuffer (GL_FRAMEBUFFER, t.fbo);
	glFramebufferTexture2D (GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.tex, 0);
	glFramebufferRenderbuffer (GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, t.depth);
	if (glCheckFramebufferStatus (GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) fprintf (stderr, "n3ds_gl : FBO incomplet\n");
	return &t;
}

static void texture (int unit, const GpuTextureInfo &T, int slotIdx, u32 flags)
{
	glActiveTexture (GL_TEXTURE0 + (GLenum) unit);
	if (!g.tex[slotIdx]) glGenTextures (1, &g.tex[slotIdx]);
	glBindTexture (GL_TEXTURE_2D, g.tex[slotIdx]);
	if (!g.texMade[slotIdx] || g.texW[slotIdx] != T.w || g.texH[slotIdx] != T.h)
	{
		glTexImage2D (GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei) T.w, (GLsizei) T.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, T.px);
		g_fr.texUp++; g_fr.texBytes += (u64) T.w * T.h * 4;
		glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		g.texMade[slotIdx] = true; g.texW[slotIdx] = T.w; g.texH[slotIdx] = T.h; g.texSerial[slotIdx] = T.serial; g.texWrap[slotIdx] = ~0u;
	}
	else if (g.texSerial[slotIdx] != T.serial)
	{
		glTexSubImage2D (GL_TEXTURE_2D, 0, 0, 0, (GLsizei) T.w, (GLsizei) T.h, GL_RGBA, GL_UNSIGNED_BYTE, T.px);
		g.texSerial[slotIdx] = T.serial;
		g_fr.texUp++; g_fr.texBytes += (u64) T.w * T.h * 4;
	}
	const u32 wrap = (flags >> 13 & 15) | (g.nearest ? 0 : (flags & 3) << 4);
	if (g.texWrap[slotIdx] != wrap)
	{
		static const GLint W[3] = { GL_REPEAT, GL_CLAMP_TO_EDGE, GL_MIRRORED_REPEAT };
		glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, W[wrap & 3]);
		glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, W[wrap >> 2 & 3]);
		glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (wrap & 16) ? GL_LINEAR : GL_NEAREST);
		glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (wrap & 32) ? GL_LINEAR : GL_NEAREST);
		g.texWrap[slotIdx] = wrap;
	}
}

// les tables de la texture procedurale : deux textures de plus, unites 3 et 4
static void procTables (const GpuProcInfo &P, int s)
{
	const bool fresh = !g.procMap[s];
	if (fresh) { glGenTextures (1, &g.procMap[s]); glGenTextures (1, &g.procColor[s]); }
	glActiveTexture (GL_TEXTURE3);
	glBindTexture (GL_TEXTURE_2D, g.procMap[s]);
	if (fresh)
	{
		glTexImage2D (GL_TEXTURE_2D, 0, GL_R32F, 128, 4, 0, GL_RED, GL_FLOAT, P.map);
		glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	}
	else if (g.procSerial[s] != P.serial) glTexSubImage2D (GL_TEXTURE_2D, 0, 0, 0, 128, 4, GL_RED, GL_FLOAT, P.map);
	glActiveTexture (GL_TEXTURE4);
	glBindTexture (GL_TEXTURE_2D, g.procColor[s]);
	if (fresh)
	{
		glTexImage2D (GL_TEXTURE_2D, 0, GL_RGBA8, 256, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, P.colors);
		glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	}
	else if (g.procSerial[s] != P.serial) glTexSubImage2D (GL_TEXTURE_2D, 0, 0, 0, 256, 1, GL_RGBA, GL_UNSIGNED_BYTE, P.colors);
	g.procSerial[s] = P.serial;
}

static void stateOf (const GpuBatch &b)
{
	static const GLenum ZF[8] = { GL_LESS, GL_ALWAYS, GL_EQUAL, GL_LEQUAL, GL_GREATER, GL_NOTEQUAL, GL_GEQUAL, GL_ALWAYS };
	const u32 zf = b.flags & 7;
	if (zf == 7 && (b.flags & 8)) glDisable (GL_DEPTH_TEST);
	else { glEnable (GL_DEPTH_TEST); glDepthFunc (ZF[zf]); }
	glDepthMask ((b.flags & 8) ? GL_FALSE : GL_TRUE);
	if (b.flags & (16 | 32)) { glEnable (GL_CULL_FACE); glCullFace ((b.flags & 16) ? GL_BACK : GL_FRONT); }
	else glDisable (GL_CULL_FACE);
	// (cible en B G R A : le rouge du jeu est le bit 2 d'ici)
	glColorMask ((b.wmask & 4) ? GL_FALSE : GL_TRUE, (b.wmask & 2) ? GL_FALSE : GL_TRUE, (b.wmask & 1) ? GL_FALSE : GL_TRUE, (b.wmask & 8) ? GL_FALSE : GL_TRUE);
	if (b.blend)
	{
		static const GLenum F[15] = { GL_ZERO, GL_ONE, GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR, GL_DST_COLOR, GL_ONE_MINUS_DST_COLOR, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA,
			GL_DST_ALPHA, GL_ONE_MINUS_DST_ALPHA, GL_CONSTANT_COLOR, GL_ONE_MINUS_CONSTANT_COLOR, GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_ALPHA, GL_SRC_ALPHA_SATURATE };
		static const GLenum E[5] = { GL_FUNC_ADD, GL_FUNC_SUBTRACT, GL_FUNC_REVERSE_SUBTRACT, GL_MIN, GL_MAX };
		glEnable (GL_BLEND);
		glBlendFuncSeparate (F[b.blend >> 4 & 15 & 15] , F[b.blend >> 8 & 15], F[b.blend >> 12 & 15], F[b.blend >> 16 & 15]);
		glBlendEquationSeparate (E[b.blend >> 20 & 7], E[b.blend >> 24 & 7]);
		glBlendColor ((float) (b.blendColor >> 16 & 255) / 255.0f, (float) (b.blendColor >> 8 & 255) / 255.0f, (float) (b.blendColor & 255) / 255.0f, (float) (b.blendColor >> 24) / 255.0f);
	}
	else glDisable (GL_BLEND);
	if (b.scissor[2] || b.scissor[3]) { glEnable (GL_SCISSOR_TEST); glScissor (b.scissor[0], b.scissor[1], b.scissor[2], b.scissor[3]); }
	else glDisable (GL_SCISSOR_TEST);
	if (b.stencil[0])
	{
		static const GLenum SF[8] = { GL_NEVER, GL_ALWAYS, GL_EQUAL, GL_NOTEQUAL, GL_LESS, GL_LEQUAL, GL_GREATER, GL_GEQUAL };
		static const GLenum SO[8] = { GL_KEEP, GL_ZERO, GL_REPLACE, GL_INCR, GL_DECR, GL_INVERT, GL_INCR_WRAP, GL_DECR_WRAP };
		glEnable (GL_STENCIL_TEST);
		glStencilFunc (SF[b.stencil[0] >> 4 & 7], (GLint) (b.stencil[0] >> 8 & 255), b.stencil[0] >> 16 & 255);
		glStencilMask (b.stencil[1] & 255);
		glStencilOp (SO[b.stencil[1] >> 8 & 7], SO[b.stencil[1] >> 12 & 7], SO[b.stencil[1] >> 16 & 7]);
	}
	else glDisable (GL_STENCIL_TEST);
}

static bool glDraw (void *, const GpuFrame *f, u32 *pixels)
{
	const u64 t0 = usNow ();
	Target *t = target (f->color, f->w, f->h);
	glBindFramebuffer (GL_FRAMEBUFFER, t->fbo);
	glViewport (0, 0, f->w, f->h);
	glDisable (GL_SCISSOR_TEST);
	glColorMask (GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	glDepthMask (GL_TRUE);
	glStencilMask (255);
	GLbitfield clear = GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT;
	if (f->stale && f->fillOn)
	{
		glClearColor ((float) (f->fill & 255) / 255.0f, (float) (f->fill >> 8 & 255) / 255.0f, (float) (f->fill >> 16 & 255) / 255.0f, (float) (f->fill >> 24) / 255.0f);
		clear |= GL_COLOR_BUFFER_BIT;
	}
	else if (f->stale)
	{
		glActiveTexture (GL_TEXTURE0);
		glBindTexture (GL_TEXTURE_2D, t->tex);
		glTexSubImage2D (GL_TEXTURE_2D, 0, 0, 0, f->w, f->h, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
	}
	glClearDepthf (1.0f); glClearStencil (0);
	glClear (clear);
	glFrontFace (GL_CW);						// (y retourne dans le vertex shader)
	const u32 bytes = f->nFloats * 4;
	glBindBuffer (GL_ARRAY_BUFFER, g.vbo);
	if (bytes > g.vboBytes) { g.vboBytes = bytes + bytes / 2; glBufferData (GL_ARRAY_BUFFER, g.vboBytes, 0, GL_STREAM_DRAW); }
	glBufferSubData (GL_ARRAY_BUFFER, 0, bytes, f->v);
	GLuint last = 0;
	for (u32 i = 0; i < f->nb; i++)
	{
		const GpuBatch &b = f->b[i];
		if (!b.count) continue;
		bool reduced;
		const u64 tp = usNow (), made0 = g.redMade, sub0 = g.async;
		Prog *p = program (f, b, t0, reduced);
		const u64 tq = usNow ();
		g_fr.usProg += tq - tp; g_fr.redMade += g.redMade - made0; g_fr.submits += g.async - sub0; g_fr.draws++;
		if (!p) return false;
		if (p->p != last) { glUseProgram (p->p); last = p->p; }
		if (p->uU >= 0 && b.nUni) glUniform1iv (p->uU, (GLsizei) b.nUni, (const GLint *) (f->u + b.uni));
		if (b.vprog >= 0 && p->uC >= 0 && b.vsNUni) glUniform4fv (p->uC, (GLsizei) (b.vsNUni / 4), (const GLfloat *) (f->u + b.vsUni));
		stateOf (b);
		for (int k = 0; k < 3; k++) if (b.tex[k] >= 0) texture (k, f->textures[b.tex[k]], b.tex[k], b.texFlags[k]);
		const u64 tr = usNow ();
		g_fr.usTex += tr - tq;
		if (b.proc >= 0 && (u32) b.proc < f->nProcs) procTables (f->procs[b.proc], b.proc);
		const GLsizei stride = (GLsizei) b.stride * 4;
		const char *base = (const char *) (size_t) (b.off * 4);
		const int attrs = (int) (b.stride + 3) / 4;
		for (int k = g.attrs; k < attrs; k++) glEnableVertexAttribArray ((GLuint) k);
		for (int k = attrs; k < g.attrs; k++) glDisableVertexAttribArray ((GLuint) k);
		g.attrs = attrs;
		for (int k = 0; k < attrs && k < ATTR_MAX; k++)
		{
			const int left = (int) b.stride - 4 * k;
			glVertexAttribPointer ((GLuint) k, left < 4 ? left : 4, GL_FLOAT, GL_FALSE, stride, base + 16 * k);
		}
		if (b.nVerts) glDrawElements (GL_TRIANGLES, (GLsizei) b.count, GL_UNSIGNED_INT, (const void *) (size_t) ((b.off + b.nVerts * b.stride) * 4));
		else glDrawArrays (GL_TRIANGLES, 0, (GLsizei) b.count);
		g_fr.usCall += usNow () - tr;
	}
	glDisable (GL_SCISSOR_TEST);
	const u64 t1 = usNow ();
	glPixelStorei (GL_PACK_ALIGNMENT, 4);
	glReadPixels (0, 0, f->w, f->h, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
	const u64 t2 = usNow ();
	g.frames++; g.usDraw += t1 - t0; g.usRead += t2 - t1; g.spent = 0; g_fr.usRead += t2 - t1;
	if (t2 - t0 > g.usMax) g.usMax = t2 - t0;
	return glGetError () == GL_NO_ERROR;
}

bool n3ds_gl_draw (const GpuFrame *f, u32 *pixels) { return glDraw (0, f, pixels); }
void n3ds_gl_reset ()
{
	drain ();
	for (int i = 0; i < PROG_HASH; i++) { if (g.prog[i].p && !g.prog[i].shared) glDeleteProgram (g.prog[i].p); memset (&g.prog[i], 0, sizeof g.prog[i]); }
	for (int i = 0; i < RED_MAX; i++) { if (g_red[i].p) glDeleteProgram (g_red[i].p); memset (&g_red[i], 0, sizeof g_red[i]); }
}

bool n3ds_gl_begin (void *(*proc) (const char *), Machine *m)
{
	bool ok = true;
#define LOAD(U, N) gl##N = (PFNGL##U##PROC) proc ("gl" #N); if (!gl##N) { fprintf (stderr, "n3ds_gl : pas de gl" #N "\n"); ok = false; }
	GLFN (LOAD)
	if (!ok) return false;
	drain ();							// (une remise a zero : rien n'est en cours de compilation)
	memset (&g, 0, sizeof g);
	memset (g_red, 0, sizeof g_red);
	glGenVertexArrays (1, &g.vao); glBindVertexArray (g.vao);
	glGenBuffers (1, &g.vbo);
	glBindBuffer (GL_ARRAY_BUFFER, g.vbo);
	glBindBuffer (GL_ELEMENT_ARRAY_BUFFER, g.vbo);
	g.on = true;
	if (getenv ("N3DS_GL_NOBUDGET")) g_budgetMs = 1e9;
	g.nearest = getenv ("N3DS_GL_NEAREST") != 0;		// (pour comparer au rendu logiciel, qui ne filtre pas)
	if (m)
	{
		m->gpuDraw = glDraw; m->gpuUser = 0;
		m->gpuVS = !getenv ("N3DS_GL_NOVS"); m->gpuIndexed = m->gpuVS; m->gpuVSReady = vsReady;
		// (sans aides de l'hote, comme sur le Pi : ce thread seul ; sinon elles ombrent les sommets que le GPU n'a pas encore)
		if (!m->parallelBegin) m->parallelBegin = [] (void *, void (*) (void *, int), void *) { return false; };
	}
	return true;
}

// Une image plus longue que voulu (N3DS_SLOW=ms, l'app et le banc) : ou est passe son temps, en une ligne. before :
// les compteurs du coeur au debut de l'image ; n3ds_gl_mark les y prend et remet ceux de GL a zero.
static Machine::Gsp g_before;
void n3ds_gl_mark (const Machine *m) { g_before = m->gsp; memset (&g_fr, 0, sizeof g_fr); }
void n3ds_gl_slow (const Machine *m, int frame, double ms, FILE *o)
{
	const Machine::Gsp &G = m->gsp, &G0 = g_before;
	const double lists = (double) (G.usLists - G0.usLists) / 1000.0, tr = (double) (G.usTransfers - G0.usTransfers) / 1000.0;
	fprintf (o, "n3dsemu : image %d, %.1f ms : processeur et systeme %.1f, listes %.1f (ombrage %.1f, %llu sommets au processeur), transferts %.1f (GPU %.1f) ; "
		 "GL : %llu lots, programmes %.1f ms (%llu reduits faits, %llu envoyes a compiler, file %d), textures %.1f ms (%llu, %llu Ko), appels %.1f ms, lecture %.1f ms\n",
		 frame, ms, ms - lists - tr, lists, (double) (G.usShade - G0.usShade) / 1000.0, (unsigned long long) (G.vsNot[1] + G.vsNot[2] + G.vsNot[3] - G0.vsNot[1] - G0.vsNot[2] - G0.vsNot[3]),
		 tr, (double) (G.usGpu - G0.usGpu) / 1000.0, (unsigned long long) g_fr.draws, (double) g_fr.usProg / 1000.0, (unsigned long long) g_fr.redMade,
		 (unsigned long long) g_fr.submits, (W.tail - W.head + JOBS) % JOBS + W.busy, (double) g_fr.usTex / 1000.0, (unsigned long long) g_fr.texUp,
		 (unsigned long long) (g_fr.texBytes >> 10), (double) g_fr.usCall / 1000.0, (double) g_fr.usRead / 1000.0);
}

// (les essais) ce que les images ont coute depuis le dernier appel, en une ligne ; puis remis a zero
void n3ds_gl_frame (char *d, int cap)
{
	snprintf (d, (size_t) cap, "GL : %llu lots, programmes %.1f ms (%llu reduits faits, %llu au thread), textures %.1f ms (%llu, %llu Ko), appels %.1f ms, lecture %.1f ms",
		  (unsigned long long) g_fr.draws, (double) g_fr.usProg / 1000.0, (unsigned long long) g_fr.redMade, (unsigned long long) g_fr.submits, (double) g_fr.usTex / 1000.0,
		  (unsigned long long) g_fr.texUp, (unsigned long long) (g_fr.texBytes >> 10), (double) g_fr.usCall / 1000.0, (double) g_fr.usRead / 1000.0);
	memset (&g_fr, 0, sizeof g_fr);
}

void n3ds_gl_say (FILE *o)
{
	if (g.frames) fprintf (o, "n3ds_gl : %llu images, %llu programmes (%llu au thread de compilation), %llu reduits (%llu faits, %llu repris), %.2f ms par image, lecture %.2f ms, la plus longue %.2f ms\n",
			      (unsigned long long) g.frames, (unsigned long long) g.compiled, (unsigned long long) g.async, (unsigned long long) g.simple, (unsigned long long) g.redMade,
			      (unsigned long long) g.redHits, (double) g.usDraw / (double) g.frames / 1000.0, (double) g.usRead / (double) g.frames / 1000.0, (double) g.usMax / 1000.0);
}

int n3ds_gl_dry;

// Le thread de compilation (ARMPI, Korin PC, le banc EGL de l'hote) : ctx partage les objets du contexte de la machine,
// makeCurrent le rend courant sur le thread ; une grande pile (Mesa y compile). false : un budget par image.
// (une fois par thread : chacun son contexte, 4 au plus ; tools : n3ds_gl_threads)
bool n3ds_gl_async (void *(*proc) (const char *), void *ctx, void *surf, int (*makeCurrent) (void *, void *))
{
	if (!ctx || !surf || W.threads >= 4) { if (!W.on) fprintf (stderr, "n3ds_gl : pas de thread de compilation, un budget par image\n"); return W.on; }
	(void) proc;
	g_makeCurrent = makeCurrent;
	W.ctx[W.threads] = ctx; W.surf[W.threads] = surf;
	pthread_attr_t at;
	pthread_attr_init (&at);
	pthread_attr_setstacksize (&at, 8 << 20);
	pthread_t t;
	if (pthread_create (&t, &at, compiler, (void *) (long) W.threads) == 0) { W.threads++; W.on = true; }
	pthread_attr_destroy (&at);
	if (!W.on) fprintf (stderr, "n3ds_gl : pas de thread de compilation, un budget par image\n");
	return W.on;
}
// La methode de compilation, apres n3ds_gl_begin (le contexte de la machine courant) : N3DS_GL_MODE=sync (un budget par
// image), workers (des threads a contexte partage : les pilotes qui partagent leurs shaders, llvmpipe), parallel (la
// compilation parallele du pilote : iris) ; par defaut, workers pour llvmpipe, parallel pour les autres. newWorker
// donne le contexte partage et la surface d'un thread.
static void chooseMode (void *(*proc) (const char *), bool (*newWorker) (void **ctx, void **surf), int (*makeCurrent) (void *, void *))
{
	const char *r = (const char *) glGetString (GL_RENDERER), *e = getenv ("N3DS_GL_MODE");
	const char *mode = getenv ("N3DS_GL_SYNC") ? "sync" : e ? e : r && strstr (r, "llvmpipe") ? "workers" : "parallel";
	if (!strcmp (mode, "parallel"))
	{
		void (*maxThreads) (GLuint) = (void (*) (GLuint)) proc ("glMaxShaderCompilerThreadsKHR");
		if (maxThreads) maxThreads (0xFFFFFFFFu);
		g_par = true;
	}
	else if (!strcmp (mode, "workers"))
		for (int i = n3ds_gl_threads (); i > 0; i--) { void *c = 0, *sf = 0; if (newWorker (&c, &sf)) n3ds_gl_async (proc, c, sf, makeCurrent); }
	fprintf (stderr, "n3ds_gl : %s, compilation %s\n", r ? r : "?", g_par ? "parallele du pilote" : W.on ? "par des threads a contexte partage" : "dans l'image (un budget)");
}

// combien de threads de compilation : la moitie des coeurs de l'hote, de 1 a 3 (N3DS_GL_THREADS=n)
int n3ds_gl_threads ()
{
	if (const char *e = getenv ("N3DS_GL_THREADS")) { const int n = atoi (e); return n < 1 ? 1 : n > 4 ? 4 : n; }
	const long c = sysconf (_SC_NPROCESSORS_ONLN);
	return c >= 6 ? 3 : c >= 4 ? 2 : 1;
}

#ifdef N3DS_ARMPI
static void *g_ctx, *g_surf;
int n3ds_gl_setup (Machine *m)
{
	if (!g_ctx)
	{
		// Sans le cache de shaders de Mesa : sur Korin PC, sa base de donnees (un fichier verrouille, vide sur disque a
		// chaque shader) faisait des images de 1 a 3,5 s dans l'intro de A Link Between Worlds, que l'utilisateur ne
		// voit plus sans elle (30/11/2026) ; iris compile assez vite (72 ms au plus sur cette intro, cache vide).
		// N3DS_GL_CACHE=1 : le cache quand meme.
		if (!getenv ("N3DS_GL_CACHE")) setenv ("MESA_SHADER_CACHE_DISABLE", "true", 0);
		const int mode = armgl_init (n3ds_gl_dry ? ARMGL_F_DRY : 0);
		if (mode == ARMGL_NONE) { fprintf (stderr, "n3ds_gl : pas de GPU, rendu logiciel\n"); return 0; }
		g_ctx = armgl_context (3, 0, 0);
		g_surf = armgl_surface (16, 16);
		if (!g_ctx || !g_surf || !armgl_make_current (g_ctx, g_surf)) { g_ctx = 0; return 0; }
		if (!n3ds_gl_begin (armgl_proc, m)) return 0;
		if (!n3ds_gl_dry)
			chooseMode (armgl_proc, [] (void **c, void **sf) { *c = armgl_context (3, 0, g_ctx); *sf = *c ? armgl_surface (16, 16) : 0; return *sf != 0; }, armgl_make_current);
		return 1;
	}
	return n3ds_gl_begin (armgl_proc, m) ? 1 : 0;
}
void n3ds_gl_quit (Machine *) { n3ds_gl_say (stderr); }
#elif defined(N3DS_EGL)
// (le banc de l'hote, tools/emu/build_n3ds_egl.sh : le Mesa du systeme par EGL, sans ecran -- llvmpipe)
#include <EGL/egl.h>
#include <EGL/eglext.h>
static EGLDisplay g_dpy;
static void *eglProc (const char *n) { return (void *) eglGetProcAddress (n); }
static int eglCurrent (void *ctx, void *surf) { return eglMakeCurrent (g_dpy, (EGLSurface) surf, (EGLSurface) surf, (EGLContext) ctx); }
int n3ds_gl_setup (Machine *m)
{
	static EGLContext x;
	if (!x)
	{
		static const EGLint cfg[] = { EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_DEPTH_SIZE, 24, EGL_NONE };
		static const EGLint at[] = { EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 0, EGL_NONE };
		const EGLint pb[] = { EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE };
		PFNEGLGETPLATFORMDISPLAYEXTPROC gd = (PFNEGLGETPLATFORMDISPLAYEXTPROC) eglGetProcAddress ("eglGetPlatformDisplayEXT");
		g_dpy = gd (0x31DD, EGL_DEFAULT_DISPLAY, NULL);		// (EGL_PLATFORM_SURFACELESS_MESA)
		EGLConfig c; EGLint n;
		if (!eglInitialize (g_dpy, NULL, NULL) || !eglChooseConfig (g_dpy, cfg, &c, 1, &n) || !n) return 0;
		eglBindAPI (EGL_OPENGL_ES_API);
		EGLSurface sf = eglCreatePbufferSurface (g_dpy, c, pb);
		x = eglCreateContext (g_dpy, c, EGL_NO_CONTEXT, at);
		if (!eglMakeCurrent (g_dpy, sf, sf, x)) return 0;
		if (!n3ds_gl_begin (eglProc, m)) return 0;
		static EGLConfig cf; cf = c;
		chooseMode (eglProc, [] (void **ctx, void **surf)
		{
			static const EGLint a2[] = { EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 0, EGL_NONE };
			const EGLint p2[] = { EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE };
			*ctx = eglCreateContext (g_dpy, cf, x, a2); *surf = eglCreatePbufferSurface (g_dpy, cf, p2);
			return *ctx != 0 && *surf != 0;
		}, eglCurrent);
		return 1;
	}
	return n3ds_gl_begin (eglProc, m) ? 1 : 0;
}
void n3ds_gl_quit (Machine *) { n3ds_gl_say (stderr); }
#else
int n3ds_gl_setup (Machine *) { return 0; }
void n3ds_gl_quit (Machine *) {}
#endif
